#include "ChessGuiSessionAdapter.h"
#include "ChessAutomaticAdvanceResult.h"
#include "ChessGuiSavePolicy.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessJsonProtocol.h"
#include "ChessPreparationModel.h"
#include "ChessProtagonist.h"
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
    for (int i = 0; i < 2; ++i)
    {
        submitBoth({ChessActionType::RefreshShop});
        for (int slot = 0; slot < 3; ++slot) submitBoth(buySlot(slot));
    }
    submitBoth({.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 10});
    submitBoth({ChessActionType::RefreshShop});
    submitBoth({.type = ChessActionType::SetContinueShopRole, .value = false, .roleId = 10});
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

    state.seenRoleIds.erase(20);
    state.roster.emplace(1, ChessSessionPiece{1, 20, 3});
    state.nextChessInstanceId = 2;
    restoreTestState(session, state);
    const auto completed = chessBanSelection(session);
    REQUIRE(completed.cards.size() == 2);
    CHECK_FALSE(completed.cards[1].actionEnabled);
    CHECK(completed.cards[1].secondaryActionLabel == "繼續刷新");
    REQUIRE(session.submitAndDrain({.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 20}).accepted);
    const auto continued = chessBanSelection(session);
    CHECK(continued.cards[1].secondaryActionLabel == "停止刷新");
    CHECK(continued.cards[1].subtitle == "滿星續刷");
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
    CHECK(menu.selection.layout == ChessSelectionLayout::ItemReward);
    CHECK(menu.selection.cards[0].image.group == "item");
    CHECK(menu.selection.cards[0].image.id == 417);
    CHECK(menu.selection.cards[1].image.id == 419);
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

TEST_CASE("Internal skill rewards show the skill painting while granting the gameplay move", "[chess][gui][reward]")
{
    auto data = configuredMapChoiceData();
    data.magics.at(1).IconID = 416;
    data.magics.emplace(901, ChessMagicDefinition{.ID = 901, .Name = "測試心法", .IconID = 450});
    data.neigong.push_back({.magicId = 901, .itemId = 801, .tier = 1, .name = "測試心法", .iconId = 450});
    data.neigong.push_back({.magicId = 1, .itemId = 800, .tier = 2, .name = "測試內功", .iconId = 416});
    ChessGameSession session(std::make_shared<const ChessGameContent>(std::move(data)), 17);
    const auto unit = buildChessCharacterPresentation(session.content(), session.state(), 10, 1, -1, ChessCharacterContext::RunPool);
    REQUIRE_FALSE(unit.abilities.empty());
    CHECK(unit.abilities.front().imageGroup == "chess-magic-icons");
    CHECK(unit.abilities.front().imageId == 416);
    auto state = session.state();
    state.phase = ChessSessionPhase::RewardChoice;
    state.money = 8;
    using enum ChessRewardKind;
    state.pendingRewards = {{.kind = InternalSkill, .options = {
        {"learn", InternalSkill, 901, 0, 4}, {"free", InternalSkill, 1}}}};
    restoreTestState(session, state);
    const auto menu = chessRewardMenu(session);
    REQUIRE(menu.selection.cards.size() == 2);
    CHECK(menu.selection.layout == ChessSelectionLayout::Neigong);
    CHECK(menu.selection.cards.front().key == "free");
    CHECK(menu.selection.cards.front().subtitle == "免費");
    CHECK(menu.selection.headerNote.contains("持有 8 金"));
    const auto& card = menu.selection.cards.back();
    CHECK(card.subtitle == "4 金");
    CHECK(card.actionLabel == "支付 4 金");
    CHECK(card.image.group == "chess-magic-icons");
    CHECK(card.image.id == 450);
    CHECK(card.key == menu.pending.options.back().id);
    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = menu.pending.options.back().id}).accepted);
    CHECK(session.state().money == 4);
    CHECK(session.state().obtainedNeigongIds.contains(901));
    CHECK_FALSE(session.state().obtainedNeigongIds.contains(1));

    state.pendingRewards.front().options.front().goldCost = 0;
    restoreTestState(session, state);
    const auto free = chessRewardMenu(session);
    CHECK(free.selection.headerNote == "免費習得，全隊生效");
    REQUIRE(free.selection.cards.size() == 2);
    for (const auto& choice : free.selection.cards)
    {
        CHECK(choice.subtitle.empty());
        CHECK(choice.actionLabel == "免費領取");
    }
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

TEST_CASE("Combo overview distinguishes replaced, effective and upcoming tiers", "[chess][gui][combo]")
{
    auto data = configuredMapChoiceData();
    data.balance.talents.emplace(ChessTalentId::Alliance, ChessTalentDefinition{
        .selectedComboBonus = 1, .reducedThresholdMinimum = 6, .thresholdReduction = 1});
    data.combos.front().memberRoleIds.push_back(20);
    data.combos.front().thresholds = {
        {2, "初階", {}, {VictoryGoldRule{1}}},
        {4, "中階", {}, {VictoryGoldRule{2}}},
        {6, "高階", {}, {VictoryGoldRule{3}}},
    };
    const ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.talent = ChessTalentId::Alliance;
    state.selectedTalentComboId = 0;
    using Kind = ChessOverviewTier::Kind;
    const auto effects = [&] {
        auto menu = chessComboSelection({&content, &state});
        return std::move(menu.cards.at(0).overview.at(1));
    };
    const auto tiers = [](const ChessOverviewColumn& column) {
        auto rows = column.visibleRows();
        return rows.subspan(std::ranges::find_if(rows, [](const auto& row) { return row.tier.has_value(); }) - rows.begin());
    };
    const auto initial = effects();
    const auto locked = tiers(initial);
    REQUIRE(locked.size() == 3);
    CHECK(locked[0].tier->status == "差 1 點啟動");
    CHECK(locked[1].tier->kind == Kind::Locked);
    CHECK(locked[2].tier->kind == Kind::Locked);
    CHECK(locked[2].tier->effects.at(0).highlightValues);

    state.roster.emplace(1, ChessSessionPiece{.instanceId = 1, .roleId = 10, .star = 3, .deployed = true});
    auto middle = effects();
    const auto active = tiers(middle);
    REQUIRE(active.size() == 3);
    CHECK(active[0].tier->kind == Kind::Current);
    CHECK(active[0].tier->effects.at(0).highlightValues);
    CHECK(active[1].text == "5 點　高階");
    CHECK(active[1].tier->status == "下一階 · 差 1 點");
    CHECK(active[1].tier->effects.at(0).highlightValues);
    CHECK(active[2].tier->kind == Kind::History);
    middle.showReplaced = true;
    const auto expanded = tiers(middle);
    REQUIRE(expanded.size() == 4);
    CHECK(expanded[3].tier->kind == Kind::Replaced);
    CHECK(expanded[3].tier->effects.at(0).text == locked[0].tier->effects.at(0).text);
    CHECK(expanded[3].tier->effects.at(0).tone == PanelTextTone::Inactive);
    CHECK_FALSE(expanded[3].tier->effects.at(0).highlightValues);
    middle.showReplaced = false;
    CHECK(tiers(middle).size() == 3);

    state.roster.emplace(2, ChessSessionPiece{.instanceId = 2, .roleId = 20, .star = 1, .deployed = true});
    auto maximum = effects();
    const auto complete = tiers(maximum);
    REQUIRE(complete.size() == 2);
    CHECK(complete[0].tier->kind == Kind::Current);
    CHECK(complete[1].tier->status == "2 點、4 點");
    maximum.showReplaced = true;
    CHECK(tiers(maximum).size() == 4);
}

TEST_CASE("Protagonist UI selections, character presentation, challenge overview, and replay stay aligned with backend rules",
          "[chess][gui][protagonist][replay][challenge]")
{
    auto data = configuredMapChoiceData();
    data.difficulty = Difficulty::Hard;
    data.balance.minBattleSize = 4;
    data.balance.availableTalents = {ChessTalentId::DivineArms, ChessTalentId::Protagonist};
    data.balance.talents.emplace(ChessTalentId::Protagonist, ChessTalentDefinition{
        .description = "測試入局", .protagonistRoleId = 95, .disciplines = {17, 18, 19, 20}, .soloComboId = 91});
    data.balance.challenges.push_back({ChessProtagonist::challenge, "五絕測試", {{20, 1}},
        {{BalanceConfig::ChallengeRewardType::Gold, 30}}});
    auto hero = data.roles.at(10);
    hero.ID = data.balance.protagonist().protagonistRoleId;
    hero.Cost = 2;
    hero.Name = "小蝦米";
    hero.MaxMP = 100;
    for (int id = 2; id <= 4; ++id)
    {
        auto magic = data.magics.at(1);
        magic.ID = id;
        magic.Name = std::format("測試招{}", id);
        data.magics.emplace(id, magic);
    }
    Test::Detail::appendEffectDefinition(data, 2, "[{類型: 命中依勝場加傷, 每勝傷害: 7}]");
    for (int i = 0; i < ROLE_MAGIC_COUNT; i += 2)
    {
        hero.MagicID[i] = 1;
        hero.MagicPower[i] = 395;
        hero.MagicID[i + 1] = 2;
        hero.MagicPower[i + 1] = 800;
        data.roles.at(10).MagicID[i] = 3;
        data.roles.at(10).MagicPower[i] = 500;
        data.roles.at(10).MagicID[i + 1] = 4;
        data.roles.at(10).MagicPower[i + 1] = 950;
    }
    data.roles.emplace(hero.ID, hero);
    data.combos.clear();
    for (int id : data.balance.protagonist().disciplines)
        data.combos.push_back({.id = id, .name = std::format("本門{}", id), .memberRoleIds = {10, 20},
            .thresholds = {{2, "二階"}}});
    data.combos.push_back({.id = 5, .name = "獨門關係", .memberRoleIds = {10, 30}, .thresholds = {{2, "二階"}}});
    data.combos.push_back({.id = 6, .name = "江湖同道", .memberRoleIds = {10, 20}, .thresholds = {{2, "二階"}}});
    const auto content = std::make_shared<const ChessGameContent>(std::move(data));

    ChessGameSession session(content, 77, {.talent = ChessTalentId::Protagonist});
    CHECK(chessTalentNeedsAttention(session.state(), *content));
    CHECK(chessProtagonistHasDisciplineChoice(session.state()));
    CHECK_FALSE(chessProtagonistHasLessonChoice(session.state(), *content));

    const auto before = session.state();
    const auto opening = buildChessCharacterPresentation(*content, before, hero.ID, 1, 1, ChessCharacterContext::Owned);
    CHECK(opening.abilities.at(1).previewEffects);
    CHECK(opening.abilities.at(1).details.at(1).text.contains("每次主擊 0 點"));

    // Use the same synergy catalogue as Alliance without queuing an opening reward.
    const auto discipline = chessRewardMenu(session);
    CHECK(session.state() == before);
    CHECK(discipline.pending.kind == ChessRewardKind::Synergy);
    CHECK(discipline.alternate.empty());
    CHECK(discipline.selection.layout == ChessSelectionLayout::Catalogue);
    REQUIRE(discipline.selection.lineup);
    CHECK(discipline.selection.lineup->defaultDrawerTab == 1);
    REQUIRE(discipline.selection.cards.size() == content->balance().protagonist().disciplines.size());
    REQUIRE(discipline.pending.options.size() == discipline.selection.cards.size());
    for (std::size_t i = 0; i < discipline.selection.cards.size(); ++i)
    {
        const auto& card = discipline.selection.cards[i];
        CHECK(card.comboId == content->balance().protagonist().disciplines[i]);
        CHECK(card.key == std::format("discipline:{}", card.comboId));
        CHECK(card.key == discipline.pending.options[i].id);
        CHECK(card.comboSource.state == &session.state());
        CHECK(card.badge == "0/2");
        REQUIRE(card.facts.size() == 2);
        CHECK(card.facts.front().first == "選定後");
        CHECK(card.facts.front().second == "1 / 2");
        CHECK(card.memberHeads.size() == 2);
    }
    // Deferring until a teacher is available must not mix lessons into the four disciplines.
    ChessGameSession deferred(content, 77, {.talent = ChessTalentId::Protagonist});
    auto lineup = before;
    lineup.roster.emplace(2, ChessSessionPiece{.instanceId = 2, .roleId = 10, .star = 2, .deployed = true});
    lineup.nextChessInstanceId = 3;
    ChessManagementRules::maintainFormation(lineup);
    restoreTestState(deferred, lineup);
    REQUIRE(chessProtagonistHasLessonChoice(deferred.state(), *content));
    const auto reopened = chessRewardMenu(deferred);
    CHECK(reopened.pending.options == discipline.pending.options);
    CHECK(reopened.selection.cards.at(3).badge == "1/2");
    CHECK(reopened.selection.cards.at(3).facts.at(0).second == "2 / 2");
    CHECK(chessProtagonistHasDisciplineChoice(deferred.state()));
    REQUIRE(deferred.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = reopened.pending.options.at(3).id}).accepted);
    CHECK(chessProtagonistPiece(deferred.state())->protagonist->disciplineId == 20);

    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = discipline.pending.options[0].id}).accepted);
    CHECK(session.state().selectedTalentComboId == -1);
    CHECK(chessProtagonistPiece(session.state())->protagonist->disciplineId == 17);
    CHECK_FALSE(chessProtagonistHasDisciplineChoice(session.state()));
    CHECK_FALSE(chessTalentNeedsAttention(session.state(), *content));

    // Add a benched 2-star teacher with 0 wins to test apprenticeship menus and pending bond presentation.
    auto state = session.state();
    state.roster.at(1).fightsWon = 2;
    state.roster.emplace(2, ChessSessionPiece{.instanceId = 2, .roleId = 10, .star = 2, .deployed = false, .fightsWon = 0});
    state.nextChessInstanceId = 3;
    restoreTestState(session, state);
    CHECK(chessTalentNeedsAttention(session.state(), *content));
    CHECK(chessProtagonistHasLessonChoice(session.state(), *content, 2));

    const auto choices = chessProtagonistChoices(session.state(), *content);
    const auto normalMenu = chessProtagonistLessonSelection(session, choices, false, 2);
    REQUIRE(normalMenu.cards.size() == 1);
    const auto fact = [](const ChessSelection& menu, std::string_view label) {
        const auto found = std::ranges::find(menu.headerFacts, label, &ChessLabeledValue::label);
        REQUIRE(found != menu.headerFacts.end());
        return found->value;
    };
    CHECK(fact(normalMenu, "保留絕招") == "測試招2");
    CHECK(fact(normalMenu, "沿用自身威力") == "395");
    CHECK(fact(normalMenu, "普攻規則") == "無武功特效");
    const auto zeroWins = chessProtagonistLessonSelection(deferred, chessProtagonistChoices(deferred.state(), *content), true);
    CHECK(fact(zeroWins, "失去勝場加傷") == "每勝追加 7 點");
    const auto& teacher = normalMenu.cards.front();
    CHECK(normalMenu.layout == ChessSelectionLayout::Catalogue);
    REQUIRE(teacher.character);
    CHECK(teacher.subtitle == "測試招3");
    CHECK(teacher.optionNote == "小蝦米二星起計入");
    REQUIRE(teacher.options.size() == 2);
    CHECK(teacher.options[0].label == "獨門關係");
    CHECK(teacher.options[1].label == "江湖同道");
    CHECK(choices.at(teacher.choiceId).id == "learn:normal:2:5");
    CHECK(choices.at(teacher.options[1].choiceId).id == "learn:normal:2:6");
    // Project from the selected card's lineup so nested synergy details see the same choice.
    for (const auto& option : teacher.options)
    {
        auto projected = *teacher.comboSource.state;
        const auto preview = option.project(projected);
        CHECK(preview.roleId == hero.ID);
        CHECK(preview.abilities.at(0).id == 3);
        CHECK(preview.abilities.at(1).id == 2);
        CHECK(preview.abilities.at(1).value == "800");
        const auto& retained = preview.abilities.at(1);
        CHECK(retained.previewEffects);
        CHECK(retained.details.at(0).text.contains("2 勝"));
        CHECK(retained.details.at(1).text.contains("每次主擊 14 點"));
        CHECK(retained.details.at(1).tone == PanelTextTone::Effect);
        CHECK(preview.abilities.at(0).value == "395");
        CHECK(preview.abilities.at(0).details.empty());
        CHECK(preview.abilities.at(0).tooltip.contains("無武功特效"));
        CHECK(chessProtagonistPiece(projected)->protagonist->normal.comboId == option.key);
        CHECK(std::ranges::contains(preview.synergies, option.key, &ChessCharacterEntry::id));
        CHECK(session.state() == state);
    }
    const auto ultimateMenu = chessProtagonistLessonSelection(session, choices, true);
    REQUIRE(ultimateMenu.cards.size() == 1);
    CHECK(fact(ultimateMenu, "替換絕招") == "測試招2");
    CHECK(fact(ultimateMenu, "沿用自身威力") == "800");
    CHECK(fact(ultimateMenu, "失去勝場加傷") == "每次主擊 14 點");
    CHECK(ultimateMenu.cards[0].optionNote == "小蝦米三星起計入");
    CHECK(ultimateMenu.cards[0].key == teacher.key);
    CHECK(ultimateMenu.cards[0].subtitle == "測試招4");
    CHECK(choices.at(ultimateMenu.cards[0].options.at(1).choiceId).id == "learn:ultimate:2:6");
    auto projected = session.state();
    const auto preview = ultimateMenu.cards[0].options.at(1).project(projected);
    CHECK(preview.abilities.at(0).id == 1);
    CHECK(preview.abilities.at(1).id == 4);
    CHECK_FALSE(preview.abilities.at(1).previewEffects);
    CHECK(preview.abilities.at(1).value == "800");
    CHECK(chessProtagonistPiece(projected)->protagonist->ultimate.comboId == 6);
    CHECK(session.state() == state);
    const auto recordedMenu = chessRecordedLessonSelection(session, "learn:ultimate:2:6");
    REQUIRE(recordedMenu.cards.size() == 1);
    CHECK(recordedMenu.cards[0].key == "learn:ultimate:2:6");
    CHECK(recordedMenu.cards[0].subtitle == "測試招4（江湖同道）");

    // A shortcut from a second teacher must still select that teacher when their only bond was taken.
    ChessGameSession shortcut(content, 77, {.talent = ChessTalentId::Protagonist});
    auto other = state;
    other.roster.emplace(3, ChessSessionPiece{.instanceId = 3, .roleId = 20, .star = 2});
    other.nextChessInstanceId = 4;
    restoreTestState(shortcut, other);
    REQUIRE(shortcut.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = "learn:normal:2:6"}).accepted);
    const auto secondChoices = chessProtagonistChoices(shortcut.state(), *content);
    const auto shortcutMenu = chessProtagonistLessonSelection(shortcut, secondChoices, true, 3);
    REQUIRE(shortcutMenu.cards.size() == 2);
    const auto& focused = shortcutMenu.cards.at(shortcutMenu.initialItem);
    REQUIRE(focused.character);
    CHECK(focused.character->roleId == 20);
    REQUIRE(focused.options.size() == 1);
    CHECK(focused.options.front().label == "無新羈絆");
    CHECK(secondChoices.at(focused.choiceId).id == "learn:ultimate:3");

    // Record canonical lesson choice and verify replay timeline + character presentation.
    ChessGameSession replayable(content, 77, {.talent = ChessTalentId::Protagonist});
    REQUIRE(replayable.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = "discipline:17"}).accepted);
    ChessReplayTimeline timeline(content, ChessSessionCheckpoint::capture(replayable, 2));
    while (timeline.verifying()) timeline.advanceVerification();
    INFO(timeline.error());
    REQUIRE(timeline.ready());
    CHECK(timeline.step(1).description.contains("本門17"));

    REQUIRE(session.submitAndDrain({.type = ChessActionType::ChooseReward, .rewardId = "learn:normal:2:5"}).accepted);
    const auto* heroPiece = chessProtagonistPiece(session.state());
    REQUIRE(heroPiece);
    const auto heroPresentation = buildChessCharacterPresentation(
        *content, session.state(), heroPiece->roleId, heroPiece->star, heroPiece->instanceId, ChessCharacterContext::Owned);
    CHECK(heroPresentation.context == "必出戰，不可出售");
    REQUIRE(heroPresentation.growthSummary);
    CHECK(heroPresentation.growthSummary->doubleGrowth);
    REQUIRE(heroPresentation.abilities.size() == 2);
    CHECK(heroPresentation.abilities[0].id == 3);
    CHECK(heroPresentation.abilities[0].value == "395"); // Keeps protagonist's own power.
    const auto pendingCombo = std::ranges::find(heroPresentation.synergies, 5, &ChessCharacterEntry::id);
    REQUIRE(pendingCombo != heroPresentation.synergies.end());
    CHECK_FALSE(pendingCombo->active);
    CHECK(pendingCombo->value == "2★生效");
    const auto remaining = chessProtagonistChoices(session.state(), *content);
    const auto afterLesson = chessProtagonistLessonSelection(session, remaining, true);
    CHECK(fact(afterLesson, "保留普攻") == "測試招3");
    REQUIRE(afterLesson.cards.size() == 1);
    REQUIRE(afterLesson.cards[0].options.size() == 1);
    CHECK(afterLesson.cards[0].options[0].label == "江湖同道");

    // Combo overview reflects both active discipline and pending learned membership for protagonist.
    const auto combosMenu = chessComboSelection({content.get(), &session.state()});
    const auto discCard = std::ranges::find(combosMenu.cards, "combo:17", &ChessSelectionItem::key);
    REQUIRE(discCard != combosMenu.cards.end());
    CHECK(std::ranges::any_of(discCard->overview[0].rows, [](const auto& r) { return r.text.contains("小蝦米") && r.text.contains("本門"); }));
    const auto learnedCard = std::ranges::find(combosMenu.cards, "combo:5", &ChessSelectionItem::key);
    REQUIRE(learnedCard != combosMenu.cards.end());
    CHECK(std::ranges::any_of(learnedCard->overview[0].rows, [](const auto& r) { return r.text.contains("小蝦米") && r.text.contains("2★生效"); }));

    // Challenge overview replaces regular rewards for 五絕論劍 and reflects retryable / ready states.
    state = session.state();
    state.fight = 3;
    state.roster.at(heroPiece->instanceId).star = 2;
    state.roster.at(2).deployed = true;
    state.roster.emplace(3, ChessSessionPiece{.instanceId = 3, .roleId = 20, .star = 1, .deployed = true});
    state.nextChessInstanceId = 4;
    state.completedChallengeNames.insert(ChessProtagonist::challenge);
    ChessManagementRules::maintainFormation(state);
    restoreTestState(session, state);
    auto challengeMenu = chessChallengeSelection(session);
    const auto trial = std::ranges::find(challengeMenu.cards, ChessProtagonist::challenge, &ChessSelectionItem::key);
    REQUIRE(trial != challengeMenu.cards.end());
    CHECK(trial->badge == "可重挑");
    CHECK(trial->actionLabel.contains("突破三星"));
    trial->prepareOverview();
    REQUIRE(trial->overview.size() == 2);
    const auto& rewards = trial->overview[1].rows;
    CHECK(rewards.front().text == "突破獎勵");
    CHECK(std::ranges::any_of(rewards, [](const auto& r) { return r.text.contains("本門17同門出戰 2/2"); }));
    CHECK(rewards.back().detail.text == content->role(10)->Name + "、" + content->role(20)->Name);
    CHECK(rewards.back().detail.pieces.size() == 2);

    state.roster.at(3).roleId = 10;
    restoreTestState(session, state);
    auto retryMenu = chessChallengeSelection(session);
    const auto retry = std::ranges::find(retryMenu.cards, ChessProtagonist::challenge, &ChessSelectionItem::key);
    REQUIRE(retry != retryMenu.cards.end());
    CHECK(retry->actionLabel == "重挑");
    retry->prepareOverview();
    const auto& missing = retry->overview.at(1).rows;
    CHECK(std::ranges::any_of(missing, [](const auto& r) { return r.text.contains("1/2"); }));
    CHECK(std::ranges::any_of(missing, [&](const auto& r) { return r.detail.text == content->role(10)->Name; }));
}
