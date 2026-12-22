#include "ChessGuiSessionAdapter.h"
#include "ChessAutomaticAdvanceResult.h"
#include "ChessGuiSavePolicy.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessJsonProtocol.h"
#include "ChessReplayJson.h"
#include "ChessReplayScreen.h"
#include "ChessReplayTimeline.h"
#include "ChessRewardRules.h"
#include "ChessSelectionData.h"
#include "HeadlessBattleRunner.h"

#include <catch2/catch_test_macros.hpp>

#include <format>
#include <string>

using namespace KysChess;
using namespace KysChess::Test;

TEST_CASE("Replay takeover keeps the source slot's favorites without carrying over hub coordinates", "[chess][gui][replay]")
{
    const ChessSaveSceneState live{.favoriteRoleIds = std::set{11, 23}};
    const ChessSaveSceneState slot{.inSubMap = 53, .favoriteRoleIds = std::set{9}};
    CHECK(chessReplayFavorites(slot, &live) == slot.favoriteRoleIds);
    CHECK(chessReplayFavorites(slot, nullptr) == slot.favoriteRoleIds);
    CHECK_FALSE(chessReplayFavorites(ChessSaveSceneState{}, &live));
    CHECK(chessReplayFavorites(std::nullopt, &live) == live.favoriteRoleIds);
    CHECK_FALSE(chessReplayFavorites(std::nullopt, nullptr));
}

TEST_CASE("Replay and live reports use the battle identity even after the campaign", "[chess][gui][replay]")
{
    PreparedChessBattle battle;
    CHECK(chessBattleReportContext(battle, 9) == "第 10 關");
    battle.kind = PreparedChessBattleKind::Challenge;
    battle.stableBattleId = "單騎遠征";
    CHECK(chessBattleReportContext(battle, 10) == "挑戰 · 單騎遠征");
    battle.kind = PreparedChessBattleKind::Standalone;
    CHECK(chessBattleReportContext(battle, 10) == "獨立戰鬥");
    battle.layout = PreparedChessBattleLayout::PvpArena;
    CHECK(chessBattleReportContext(battle, 10) == "演武");
}

TEST_CASE("Replay seeks restore the same playable prefix as replay-prefix", "[chess][gui][replay]")
{
    const auto content = configuredMapChoiceContent();
    ChessGameSession original(content, 0x1234);
    for (int i = 0; i < 70; ++i)
        REQUIRE(original.submitAndDrain({.type = ChessActionType::SetShopLocked, .value = i % 2 == 0}).accepted);
    prepareMapChoice(original);
    REQUIRE(original.submitAndDrain(firstMap(original)).accepted);
    REQUIRE(original.submitAndDrain({ChessActionType::StartBattle}).accepted);
    const auto save = ChessSessionCheckpoint::capture(original, 15);
    ChessReplayTimeline timeline(content, save);
    timeline.advanceVerification();
    CHECK_FALSE(timeline.ready());
    REQUIRE(timeline.verifying());
    while (timeline.verifying()) timeline.advanceVerification();
    INFO(timeline.error());
    REQUIRE(timeline.ready());
    const int end = timeline.count();
    REQUIRE(end == 77);
    CHECK(timeline.step(73).upgrade);
    CHECK(timeline.jump(0, 1) == 74);
    CHECK(timeline.jump(end, -1) == 74);
    CHECK(timeline.jump(74, 1) == end);
    CHECK(timeline.jump(74, -1) == 0);
    for (int k = end; k >= 0; --k)
    {
        CAPTURE(k);
        const auto expected = ChessReplayVerifier::reconstructPrefix(content, save.replay, k);
        REQUIRE(expected.verification.valid);
        const auto actual = timeline.restore(k);
        REQUIRE(actual);
        CHECK(actual->state() == expected.reconstructedSession->state());
        CHECK(actual->random().state() == expected.reconstructedSession->random().state());
        CHECK(actual->exportReplay() == expected.reconstructedSession->exportReplay());
    }

    const auto& battle = timeline.step(end).battle;
    REQUIRE(battle);
    const auto& report = original.lastBattleResult()->report;
    CHECK(battle->summary.outcome == original.state().lastBattleOutcome);
    CHECK(battle->report.battleEndFrame() == report.battleEndFrame());
    CHECK(battle->report.events().empty());
    REQUIRE(battle->report.stats().size() == report.stats().size());
    for (const auto& [id, stats] : report.stats())
        CHECK(battle->report.stats().at(id).damageDealt == stats.damageDealt);

    // Continue from a map choice that normal GUI save slots cannot load.
    const auto atMap = timeline.restore(end - 2);
    REQUIRE(atMap);
    REQUIRE_FALSE(isChessGuiStateContinuable(atMap->state()));
    const auto prefix = ChessSessionCheckpoint::capture(*atMap, 0);
    ChessGameSession live(content, prefix.random.rootSeed, prefix.state.options);
    REQUIRE(prefix.restore(live) == ChessCheckpointError::None);
    const auto& maps = live.state().preparedBattle->mapCandidates;
    REQUIRE(maps.size() > 1);
    REQUIRE(live.submitAndDrain({.type = ChessActionType::ChooseMap, .mapId = maps.back()}).accepted);
    REQUIRE(live.submitAndDrain({ChessActionType::StartBattle}).accepted);
    REQUIRE(live.exportReplay());
    CHECK(live.exportReplay() != original.exportReplay());
    CHECK(ChessReplayVerifier::verify(content, *live.exportReplay()).valid);
    CHECK(timeline.restore(end)->exportReplay() == original.exportReplay());
}

TEST_CASE("Replay chapters distinguish repeated fights and retain recorded surrender frames", "[chess][gui][replay]")
{
    const auto content = singlePieceChallengeContent();
    ChessGameSession session(content, 31);
    buyAndDeploy(session);
    for (int frame : {0, 7})
    {
        REQUIRE(session.submitAndDrain({.type = ChessActionType::StartChallenge, .challengeName = "單騎遠征"}).accepted);
        REQUIRE(session.submitAndDrain({.type = ChessActionType::StartBattle, .surrenderFrame = frame}).accepted);
    }
    ChessReplayTimeline timeline(content, ChessSessionCheckpoint::capture(session, 1));
    while (timeline.verifying()) timeline.advanceVerification();
    INFO(timeline.error());
    REQUIRE(timeline.ready());
    CHECK(timeline.jump(0, 1) == 2);
    CHECK(timeline.jump(2, 1) == 4);
    CHECK(timeline.jump(6, -1) == 4);
    for (int k : {4, 6})
    {
        REQUIRE(timeline.step(k).battle);
        const auto& recorded = timeline.decision(k);
        CHECK(timeline.step(k).battle->report.battleEndFrame() == recorded.action.surrenderFrame);
        auto watch = timeline.restore(k - 1);
        REQUIRE(watch);
        REQUIRE(watch->beginAction(recorded.action).transitionPending);
        while (watch->transitionPending()) watch->advanceAutomatic(1);
        CHECK(watch->journal().evidenceHash() == recorded.evidenceHash);
        const auto skipped = timeline.restore(k);
        REQUIRE(skipped);
        CHECK(watch->state() == skipped->state());
        CHECK(watch->random().state() == skipped->random().state());
        CHECK(watch->exportReplay() == skipped->exportReplay());
    }
}

TEST_CASE("Replay requires a valid recording and matching snapshot even at the opening", "[chess][gui][replay]")
{
    const auto content = managementContent();
    ChessGameSession session(content, 84);
    auto save = ChessSessionCheckpoint::capture(session, 1);
    SECTION("No decisions")
    {
        ChessReplayTimeline timeline(content, save);
        while (timeline.verifying()) timeline.advanceVerification();
        REQUIRE(timeline.ready());
        CHECK(timeline.count() == 0);
        REQUIRE(timeline.restore(0));
        CHECK(timeline.restore(0)->exportReplay() == session.exportReplay());
        return;
    }
    SECTION("Incompatible rules") { save.replay.header.contentFingerprint.front() ^= 1; }
    SECTION("Wrong terminal evidence") { save.replay.footer.terminalEvidenceHash.front() ^= 1; }
    SECTION("Wrong decision evidence")
    {
        buyAndDeploy(session);
        save = ChessSessionCheckpoint::capture(session, 2);
        save.replay.decisions.front().evidenceHash.front() ^= 1;
    }
    SECTION("Wrong snapshot state") { ++save.state.money; }
    SECTION("Wrong RNG") { save.random.streams.front().words.front() ^= 1; }
    SECTION("Wrong snapshot hash") { save.snapshotHash.front() ^= 1; }
    ChessReplayTimeline timeline(content, std::move(save));
    while (timeline.verifying()) timeline.advanceVerification();
    CHECK_FALSE(timeline.ready());
    CHECK_FALSE(timeline.error().empty());
}

TEST_CASE("GUI adapter and direct session calls produce identical evidence", "[chess][gui][parity][determinism]")
{
    const auto content = managementContent();
    ChessGameSession guiSession(content, 321);
    ChessGameSession directSession(content, 321);
    ChessGuiSessionAdapter adapter(guiSession);

    const ChessAction lock{.type = ChessActionType::SetShopLocked, .value = true};
    const auto gui = adapter.submitAction(lock);
    const auto direct = directSession.submitAndDrain(lock);

    REQUIRE(gui.accepted);
    REQUIRE(direct.accepted);
    CHECK(gui.evidenceHash == direct.evidenceHash);
}

TEST_CASE("GUI persistence accepts management and the pending backbone opening", "[chess][gui][save]")
{
    CHECK(isChessGuiStateContinuable({.phase = ChessSessionPhase::Management}));
    CHECK_FALSE(isChessGuiStateContinuable({.phase = ChessSessionPhase::BattlePreparation}));
    CHECK_FALSE(isChessGuiStateContinuable({.phase = ChessSessionPhase::BattleResolution}));
    CHECK_FALSE(isChessGuiStateContinuable({.phase = ChessSessionPhase::RewardChoice}));
    CHECK_FALSE(isChessGuiStateContinuable({.phase = ChessSessionPhase::Complete}));
    ChessSessionState opening{.talent = ChessTalentId::Backbone, .phase = ChessSessionPhase::RewardChoice};
    opening.pendingRewards.push_back({.kind = ChessRewardKind::BackboneConversion});
    CHECK(isChessGuiStateContinuable(opening));
    opening.pendingRewards.front().kind = ChessRewardKind::Equipment;
    CHECK_FALSE(isChessGuiStateContinuable(opening));

    const auto content = managementContent();
    ChessGameSession session(content, 321);
    buyAndDeploy(session);
    CHECK(canPersistChessGuiState(session));

    REQUIRE(session.submitAndDrain({ChessActionType::PrepareBattle}).accepted);
    CHECK(session.state().phase == ChessSessionPhase::BattlePreparation);
    CHECK_FALSE(canPersistChessGuiState(session));

    const auto started = session.beginAction({ChessActionType::StartBattle});
    REQUIRE(started.accepted);
    REQUIRE(started.transitionPending);
    CHECK(session.state().phase == ChessSessionPhase::BattleResolution);
    CHECK_FALSE(canPersistChessGuiState(session));
}

TEST_CASE("GUI adapter and JSONL playthrough export identical replays", "[chess][gui][cli][parity][determinism]")
{
    const auto content = configuredMapChoiceContent();
    ChessGameSession guiSession(content, 0x1234);
    ChessGuiSessionAdapter gui(guiSession);
    ChessJsonProtocol jsonl(content);
    const auto created = jsonl.handleLine(
        R"({"id":1,"method":"new","params":{"difficulty":"normal","seed":"0x0000000000001234"}})");
    REQUIRE(created.contains(R"("ok":true)"));
    REQUIRE(jsonl.session());

    int requestId = 2;
    auto submitBoth = [&](const ChessAction& action) {
        const auto guiResult = gui.submitAction(action);
        const auto response = jsonl.handleLine(std::format(
            R"({{"id":{},"method":"act","params":{{"action":{}}}}})", requestId++, serializeChessActionJson(action)));
        CAPTURE(chessActionTypeId(action.type), response);
        REQUIRE(guiResult.accepted);
        if (guiResult.transitionPending)
        {
            REQUIRE(guiSession.state().phase == ChessSessionPhase::BattleResolution);
            while (guiSession.transitionPending()) guiSession.advanceAutomatic(64);
        }
        REQUIRE(response.contains(R"("ok":true)"));
        REQUIRE(response.contains(R"("accepted":true)"));
        REQUIRE(jsonl.session());
        CHECK(jsonl.session()->observe().stateHash == guiSession.observe().stateHash);
        CHECK(jsonl.session()->journal().evidenceHash() == guiSession.journal().evidenceHash());
    };

    buyAndDeploy(guiSession, 3, submitBoth);
    submitBoth({ChessActionType::PrepareBattle});
    REQUIRE(guiSession.state().preparedBattle);
    REQUIRE_FALSE(guiSession.state().preparedBattle->mapCandidates.empty());
    submitBoth(firstMap(guiSession));
    submitBoth({ChessActionType::StartBattle});

    const auto guiReplay = guiSession.exportReplay();
    const auto jsonlReplay = jsonl.session()->exportReplay();
    REQUIRE(guiReplay);
    REQUIRE(jsonlReplay);
    CHECK(serializeChessReplayJsonl(*guiReplay) == serializeChessReplayJsonl(*jsonlReplay));
}

TEST_CASE("Full ban list distinguishes existing bans from unavailable choices", "[chess][gui][preparation]")
{
    auto data = configuredMapChoiceData();
    data.balance.banBaseCount = 1;
    ChessGameSession session(std::make_shared<const ChessGameContent>(std::move(data)), 17);
    auto state = session.state();
    state.seenRoleIds = {10, 20};
    state.bannedRoleIds = {10};
    restoreTestState(session, state);

    const auto menu = chessBanSelection(session);
    CHECK(menu.headerNote.contains("封禁名額已滿"));
    REQUIRE(menu.cards.size() == 2);
    CHECK(menu.cards[0].subtitle.contains("已封禁"));
    CHECK_FALSE(menu.cards[0].actionEnabled);
    CHECK(menu.cards[1].subtitle == "封禁名額已滿");
    CHECK_FALSE(menu.cards[1].actionEnabled);
}

TEST_CASE("Legendary shop keeps the item visible and shows the exact gold shortfall", "[chess][gui][preparation]")
{
    ChessGameSession session(syntheticContent(), 17);
    auto state = session.state();
    state.money = 27;
    restoreTestState(session, state);
    const auto shortfall = chessLegendarySelection(session);
    REQUIRE(shortfall.cards.size() == 1);
    CHECK_FALSE(shortfall.cards.front().actionEnabled);
    CHECK(shortfall.cards.front().actionLabel == "還差 3 金");
    state.money = 30;
    restoreTestState(session, state);
    const auto affordable = chessLegendarySelection(session);
    REQUIRE(affordable.cards.size() == 1);
    CHECK(affordable.cards.front().actionEnabled);
    CHECK(affordable.cards.front().actionLabel == "購買");
}

TEST_CASE("Reward cards submit the displayed option after filtering and sorting", "[chess][gui][reward]")
{
    ChessGameSession session(syntheticContent(), 17);
    auto state = session.state();
    state.phase = ChessSessionPhase::RewardChoice;
    state.money = 3;
    using enum ChessRewardKind;
    state.pendingRewards = {{.kind = Equipment, .options = {
        {"paid", Equipment, 800, 0, 3}, {"hidden", Equipment, 801, 0, 4},
        {"free", Equipment, 801}, {"lower", Equipment, 800}}}};
    restoreTestState(session, state);
    const auto menu = chessRewardMenu(session);
    CHECK(session.state() == state);
    REQUIRE(menu.selection.cards.size() == 3);
    REQUIRE(menu.pending.options.size() == 3);
    CHECK(menu.selection.cards[0].key == "lower");
    CHECK(menu.selection.cards[1].key == "free");
    CHECK(menu.selection.cards[2].key == "paid");
    CHECK(menu.selection.headerNote.contains("還差 1 金"));
    CHECK(menu.selection.cards[2].actionLabel == "支付 3 金");
    for (int i : {0, 1, 2}) CHECK(menu.selection.cards[i].key == menu.pending.options[i].id);
    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = menu.pending.options[2].id}).accepted);
    CHECK(session.state().money == 0);
    REQUIRE(session.state().equipmentInventory.size() == 1);
    CHECK(session.state().equipmentInventory.begin()->second.itemId == 800);
}

TEST_CASE("Back from a talent choice distinguishes keep, defer and leave unchanged", "[chess][gui][reward]")
{
    auto data = configuredMapChoiceData();
    using enum ChessTalentId;
    data.roles.at(30).Cost = 3;
    data.poolRoleIds.push_back(30);
    data.balance.availableTalents = {DivineArms, Backbone, Alliance};
    data.balance.talents[Backbone].targetTier = 3;
    data.balance.talents[Alliance].selectedComboBonus = 1;
    const auto content = std::make_shared<const ChessGameContent>(std::move(data));
    ChessGameSession backbone(content, 1, {.talent = Backbone});
    const auto conversion = chessRewardMenu(backbone);
    CHECK(conversion.alternate == "backbone:keep");
    CHECK(conversion.selection.backConfirmation);
    CHECK_FALSE(std::ranges::contains(conversion.pending.options, -1, &ChessRewardOption::value));
    ChessGameSession alliance(content, 1, {.talent = Alliance});
    const auto first = chessRewardMenu(alliance);
    CHECK(first.alternate == ChessRewardRules::deferSynergy);
    REQUIRE(alliance.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = first.alternate}).accepted);
    const auto reopened = chessRewardMenu(alliance);
    CHECK(reopened.alternate.empty());
    CHECK(reopened.pending.options == first.pending.options);
}

TEST_CASE("Replay can reopen a pending choice and continue without the original deferral", "[chess][gui][replay][reward]")
{
    auto data = configuredMapChoiceData();
    data.balance.availableTalents = {ChessTalentId::Alliance};
    data.balance.talents[ChessTalentId::Alliance].selectedComboBonus = 1;
    const auto content = std::make_shared<const ChessGameContent>(std::move(data));
    ChessGameSession session(content, 91, {.talent = ChessTalentId::Alliance});
    const auto opening = chessRewardMenu(session);
    REQUIRE_FALSE(opening.selection.cards.empty());
    const auto& choice = opening.selection.cards.front();
    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = opening.alternate}).accepted);
    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = choice.key}).accepted);
    ChessReplayTimeline timeline(content, ChessSessionCheckpoint::capture(session, 2));
    while (timeline.verifying()) timeline.advanceVerification();
    INFO(timeline.error());
    REQUIRE(timeline.ready());
    CHECK(timeline.step(1).description.contains(opening.selection.backLabel));
    CHECK(timeline.step(2).description.contains(choice.title));
    auto initial = timeline.restore(0);
    REQUIRE(initial);
    CHECK(initial->state().phase == ChessSessionPhase::RewardChoice);
    CHECK_FALSE(canPersistChessGuiState(*initial));
    REQUIRE(initial->submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = choice.key}).accepted);
    CHECK(initial->state().selectedTalentComboId == session.state().selectedTalentComboId);
    CHECK(initial->journal().decisions().size() == 1);
    CHECK(ChessReplayVerifier::verify(content, *initial->exportReplay()).valid);
    CHECK(timeline.restore(2)->exportReplay() == session.exportReplay());
}

TEST_CASE("Opening a challenge shares the enemy analysis across inspections", "[chess][gui][challenge]")
{
    ChessGameSession session(syntheticContent(), 12);
    const auto before = session.state();
    auto menu = chessChallengeSelection(session);
    REQUIRE(menu.cards.size() == 1);
    auto& card = menu.cards.front();
    CHECK(card.overview.empty());
    card.prepareOverview();
    card.prepareOverview();
    REQUIRE(card.overview.size() == 2);
    REQUIRE(card.comboSource.units.size() == 12);
    REQUIRE(card.overview[0].rows.size() == 13);
    const auto enemy = card.overview[0].rows[1].inspect();
    CHECK(enemy.roleId == 69);
    CHECK(enemy.star == 3);
    CHECK(session.state() == before);
}
