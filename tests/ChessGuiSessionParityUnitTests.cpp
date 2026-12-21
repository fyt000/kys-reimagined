#include "ChessGuiSessionAdapter.h"
#include "ChessAutomaticAdvanceResult.h"
#include "ChessGuiSavePolicy.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessJsonProtocol.h"
#include "ChessReplayJson.h"
#include "ChessRewardRules.h"
#include "ChessSelectionData.h"

#include <catch2/catch_test_macros.hpp>

#include <format>
#include <string>

using namespace KysChess;
using namespace KysChess::Test;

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
