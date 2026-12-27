#include "ChessPreparationModel.h"
#include "ChessGameContentData.h"
#include "ChessManagementRules.h"
#include "ChessRewardLineupModel.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessGameQueries.h"
#include "ChessMenuFormatting.h"
#include "ChessBattlePlanner.h"
#include "BattleSetupFactory.h"

#include <format>
#include <catch2/catch_test_macros.hpp>

using namespace KysChess;
using namespace KysChess::Test;

namespace
{
ChessGameContentData capacityTestData()
{
    ChessGameContentData data;
    data.balance.initialMoney = 100;
    data.balance.minBattleSize = 4;
    data.balance.maxLevel = 9;
    data.balance.expTable = std::vector<int>(10, 5);
    data.balance.buyExpAmount = 5;
    data.balance.enemyTable = {{{1, 1}}};
    data.balance.talents.emplace(ChessTalentId::DivineArms, ChessTalentDefinition{});
    data.balance.talents.emplace(ChessTalentId::Alliance,
        ChessTalentDefinition{.selectedComboBonus = 1, .reducedThresholdMinimum = 6, .thresholdReduction = 1});
    for (auto& weights : data.balance.shopWeights) weights = {100, 0, 0, 0, 0};
    for (int id = 1; id <= 30; ++id)
    {
        auto& role = data.roles[id];
        role.ID = id;
        role.Name = std::format("容量測試{}", id);
        role.Cost = 1;
        role.MaxHP = 100;
        data.poolRoleIds.push_back(id);
    }
    ComboDef combo;
    combo.id = 0;
    combo.name = "容量測試羈絆";
    combo.memberRoleIds = {1, 2, 3, 4, 5};
    combo.thresholds.push_back({.count = 5, .managementRules = {DeploymentCapacityRule{}}});
    data.combos.push_back(std::move(combo));
    data.items.emplace(500, ChessItemDefinition{.id = 500});
    data.items.emplace(501, ChessItemDefinition{.id = 501});
    data.equipment.push_back({500, 1, 0, {}, {CountsAsComboRule{"容量測試羈絆"}}});
    data.equipment.push_back({501, 2, 0});
    data.balance.challenges.push_back({.name = "容量測試遠征", .enemies = {{1, 1}}});
    addCampaignTestMaps(data);
    return data;
}

ChessSessionState capacityTestState(int count)
{
    ChessSessionState state;
    state.options.talent = state.talent;
    state.level = count > 5 ? 9 : 3;
    state.money = 100;
    for (int id = 1; id <= count; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = id, .deployed = true});
    state.nextChessInstanceId = count + 1;
    ChessManagementRules::maintainFormation(state);
    return state;
}

void restoreRoster(ChessGameSession& session, int deployed, int total)
{
    auto state = session.state();
    for (int id = 1; id <= total; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = 10, .star = 3, .deployed = id <= deployed});
    state.nextChessInstanceId = total + 1;
    ChessManagementRules::maintainFormation(state);
    restoreTestState(session, std::move(state));
}

}

TEST_CASE("Preparation warnings use resolved capacity points and available bench space", "[chess][preparation][capacity]")
{
    auto data = capacityTestData();
    data.combos.front().thresholds.front().count = 6;
    const ChessGameContent content(std::move(data));
    auto state = capacityTestState(3);
    state.talent = ChessTalentId::Alliance;
    state.selectedTalentComboId = 0;
    const auto target = chessCapacityTarget(chessPreparationCombos(state, content));
    REQUIRE(target);
    CHECK(target->name == "容量測試羈絆");
    CHECK(target->id == 0);
    CHECK(target->points == 4);
    CHECK(target->required == 5);
    CHECK(target->missing() == 1);
    state.roster.emplace(4, ChessSessionPiece{.instanceId = 4, .roleId = 4, .deployed = true});
    CHECK_FALSE(chessCapacityTarget(chessPreparationCombos(state, content)));
    CHECK(chessDeploymentAdvice(0, 0, 10).contains("招募"));
    CHECK(chessDeploymentAdvice(0, 1, 10).contains("上陣"));
    CHECK(chessDeploymentAdvice(1, 10, 10).contains("先騰出 1 格候補"));
    CHECK_FALSE(chessDeploymentAdvice(1, 9, 10).contains("騰出"));
    CHECK(chessGoldShortfall(5, 2) == "還差 3 金");
    CHECK(chessGoldShortfall(5, 5).empty());
}

TEST_CASE("Capacity advice prefers the closest threshold over the highest current count", "[chess][preparation][capacity]")
{
    auto data = capacityTestData();
    data.combos.front().thresholds.front().count = 7;
    auto& closer = data.combos.emplace_back(data.combos.front());
    closer.id = 1;
    closer.name = "次要羈絆";
    closer.memberRoleIds = {1, 2, 3, 5};
    closer.thresholds.front().count = 4;
    const ChessGameContent content(std::move(data));
    const auto combos = chessPreparationCombos(capacityTestState(4), content);
    REQUIRE(combos.front().definition->id == 0);
    const auto target = chessCapacityTarget(combos);
    REQUIRE(target);
    CHECK(target->id == 1);
    CHECK(target->missing() == 1);
}

TEST_CASE("deployment capacity uses the resulting lineup and alliance points", "[chess][preparation][capacity]")
{
    const ChessGameContent content(capacityTestData());
    auto state = capacityTestState(4);
    state.roster.emplace(5, ChessSessionPiece{.instanceId = 5, .roleId = 5});
    state.roster.emplace(6, ChessSessionPiece{.instanceId = 6, .roleId = 6});
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 4);
    CHECK(ChessManagementRules::validate(state, content, chessPreparationDeployment(state, 6)) == ChessRuleErrorCode::DeploymentLimitExceeded);
    const auto fifth = chessPreparationDeployment(state, 5);
    REQUIRE(ChessManagementRules::validate(state, content, fifth) == ChessRuleErrorCode::None);
    ChessRunRandom random(1);
    std::vector<ChessSemanticEvent> events;
    ChessManagementRules::apply(state, content, random, fifth, events);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 5);
    CHECK(ChessManagementRules::deploymentReadiness(state, content) == ChessRuleErrorCode::None);
    const auto xp = buildChessBuyExpDeploymentPreview(state, content);
    REQUIRE(xp.next);
    CHECK(xp.current == 5);
    CHECK(*xp.next == 6);
    ChessManagementRules::gainExperience(state, content, 5);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == *xp.next);
    ChessManagementRules::apply(state, content, random, chessPreparationDeployment(state, 5), events);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 5);
    state.talent = ChessTalentId::Alliance;
    state.selectedTalentComboId = 0;
    CHECK(evaluateChessComboProgress(state, content, content.combos()[0]).effectiveCount == 5);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 6);
}

TEST_CASE("preparation drags distinguish occupied cards, open space and shop purchases", "[chess][preparation]")
{
    using enum ChessPreparationDrop::Kind;
    const UiRect lineup{10, 10, 400, 100}, bench{10, 120, 400, 60};
    std::array<ChessPreparationPieceCard, 2> cards{{
        {{.instanceId = 7, .deployed = true}, {10, 10, 150, 100}},
        {{.instanceId = 42}, {10, 120, 80, 60}, true},
    }};
    const auto drop = [&](const ChessSessionPiece* source, UiPoint at, bool canEnlist = false) {
        return chessPreparationTransferAt(source, canEnlist, at, lineup, bench, cards);
    };
    auto& ally = cards[0].piece;
    const auto& reserve = cards[1].piece;
    const auto enlist = drop(&reserve, cards[0].frame.center(), true);
    REQUIRE(enlist);
    CHECK(enlist->kind == Lineup);
    CHECK(enlist->frame == lineup);
    CHECK_FALSE(drop(&reserve, cards[1].frame.center(), true));
    CHECK_FALSE(drop(&reserve, {100, 115}, true));
    const auto up = drop(&reserve, cards[0].frame.center());
    const auto down = drop(&ally, cards[1].frame.center());
    REQUIRE(up);
    REQUIRE(down);
    CHECK(up->kind == Swap);
    CHECK(up->target == ally.instanceId);
    CHECK(up->frame == cards[0].frame);
    CHECK(down->kind == Swap);
    CHECK(down->target == reserve.instanceId);
    CHECK(down->frame == cards[1].frame);
    CHECK(drop(&reserve, lineup.center()).value().kind == Lineup);
    CHECK(drop(&ally, bench.center()).value().kind == Bench);
    CHECK(drop(nullptr, cards[0].frame.center()).value().kind == Lineup);
    CHECK(drop(nullptr, cards[1].frame.center()).value().kind == Bench);
    CHECK_FALSE(drop(&reserve, cards[1].frame.center()));
    CHECK_FALSE(drop(&ally, cards[0].frame.center()));
    CHECK_FALSE(drop(&ally, {100, 115}));

    ally.protagonist.emplace();
    CHECK(drop(&reserve, cards[0].frame.center(), true).value().kind == Lineup);
    CHECK_FALSE(drop(&reserve, cards[0].frame.center()));
    CHECK_FALSE(drop(&ally, cards[1].frame.center()));
    CHECK_FALSE(drop(&ally, bench.center()));
    CHECK(drop(&reserve, lineup.center()).value().kind == Lineup);
}

TEST_CASE("either drag direction swaps two full rows in one decision without shifting other cards", "[chess][preparation][capacity]")
{
    auto data = capacityTestData();
    data.balance.benchSize = 12;
    const auto content = std::make_shared<const ChessGameContent>(std::move(data));
    ChessGameSession session(content, 42);
    restoreRoster(session, 4, 16);
    auto state = session.state();
    state.level = 3;
    std::swap(state.formationSlots[1], state.formationSlots[9]);
    restoreTestState(session, std::move(state));
    REQUIRE(session.observe().maximumDeployment == 4);
    const auto before = session.state();
    const auto decisions = session.journal().decisions().size();
    ChessPreparationRosterOrder order;
    order.reconcile(before);
    // Earlier individual moves can leave the visual order different from formation order.
    std::swap(order.deployed[0], order.deployed[3]);
    std::swap(order.bench[0], order.bench[10]);
    const auto original = order;
    const auto exchange = [&](int source, int target) {
        const auto action = chessPreparationDeployment(session.state(), source, target);
        CHECK(action == chessPreparationDeployment(session.state(), target, source));
        REQUIRE(session.submitAndDrain(action).accepted);
        order.applyFormationOrder(action);
        order.reconcile(session.state());
    };
    exchange(2, 5);
    CHECK(session.journal().decisions().size() == decisions + 1);
    auto slots = before.formationSlots;
    slots[9] = 5;
    CHECK(session.state().formationSlots == slots);
    auto expected = original;
    std::swap(expected.deployed[0], expected.bench[10]);
    CHECK(order.deployed == expected.deployed);
    CHECK(order.bench == expected.bench);
    CHECK(session.observe().deploymentOverflow == 0);

    exchange(2, 5);
    CHECK(session.journal().decisions().size() == decisions + 2);
    CHECK(session.state().formationSlots == before.formationSlots);
    CHECK(session.state().roster == before.roster);
    CHECK(order.deployed == original.deployed);
    CHECK(order.bench == original.bench);
}

TEST_CASE("a swap can unlock capacity while a direct move uses the extra slot", "[chess][preparation][capacity]")
{
    const ChessGameContent content(capacityTestData());
    auto state = capacityTestState(5);
    state.level = 4;
    state.roster.at(5).roleId = 6;
    state.roster.emplace(6, ChessSessionPiece{.instanceId = 6, .roleId = 5});
    REQUIRE(ChessManagementRules::maximumDeployment(state, content) == 5);
    REQUIRE(ChessManagementRules::validate(state, content, chessPreparationDeployment(state, 6)) == ChessRuleErrorCode::None);
    const auto swap = chessPreparationDeployment(state, 5, 6);
    REQUIRE(ChessManagementRules::validate(state, content, swap) == ChessRuleErrorCode::None);
    ChessRunRandom random(42);
    std::vector<ChessSemanticEvent> events;
    ChessManagementRules::apply(state, content, random, swap, events);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 6);
    CHECK(state.formationSlots[4] == 6);
    CHECK_FALSE(state.roster.at(5).deployed);
    CHECK(ChessManagementRules::validate(state, content, chessPreparationDeployment(state, 5)) == ChessRuleErrorCode::None);
}

TEST_CASE("full bench replacement preserves its slot and overflow can be saved and repaired", "[chess][preparation][capacity][save]")
{
    const auto content = std::make_shared<const ChessGameContent>(capacityTestData());
    ChessGameSession session(content, 42);
    auto state = capacityTestState(11);
    for (int id = 20; id < 30; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = id, .star = 3});
    state.nextChessInstanceId = 30;
    std::swap(state.formationSlots[4], state.formationSlots[1]);
    restoreTestState(session, std::move(state));
    ChessPreparationRosterOrder order;
    order.reconcile(session.state());
    const auto beforeSlots = session.state().formationSlots;
    const auto replace = chessPreparationDeployment(session.state(), 20, 5);
    REQUIRE(session.submitAndDrain(replace).accepted);
    order.applyFormationOrder(replace);
    order.reconcile(session.state());
    auto expectedSlots = beforeSlots;
    expectedSlots[1] = 20;
    CHECK(session.state().formationSlots == expectedSlots);
    CHECK(order.deployed[1] == 20);
    CHECK(order.bench.front() == 5);
    const auto reorder = order.reorder(session.state(), 3, 3);
    REQUIRE(reorder);
    CHECK(reorder->chessInstanceIds[1] == 20);
    CHECK(reorder->chessInstanceIds[2] == 4);
    CHECK(reorder->chessInstanceIds[3] == 3);
    CHECK(session.observe().deployedCount == 11);
    CHECK(session.observe().deploymentOverflow == 1);
    CHECK(session.validateAction({ChessActionType::PrepareBattle}) == ChessRuleErrorCode::DeploymentLimitExceeded);
    CHECK(session.validateAction({.type = ChessActionType::StartChallenge, .challengeName = "容量測試遠征"})
        == ChessRuleErrorCode::DeploymentLimitExceeded);
    REQUIRE(roundTripCheckpoint(session, 2).restore(session) == ChessCheckpointError::None);
    CHECK(session.observe().deploymentOverflow == 1);
    const auto repair = chessPreparationDeployment(session.state(), 20, 5);
    REQUIRE(session.submitAndDrain(repair).accepted);
    order.applyFormationOrder(repair);
    order.reconcile(session.state());
    CHECK(order.bench.front() == 20);
    CHECK(session.state().formationSlots == beforeSlots);
    CHECK(session.observe().deploymentOverflow == 0);
    REQUIRE(session.submitAndDrain({ChessActionType::PrepareBattle}).accepted);
    const auto prepared = session.state().preparedBattle;
    REQUIRE(prepared);
    REQUIRE(prepared->chosenMapId >= 0);
    CHECK(std::ranges::count(prepared->units, 0, &PreparedChessBattleUnit::team) == 11);
    CHECK(std::ranges::count(prepared->units, 1, &PreparedChessBattleUnit::team) == 1);
    REQUIRE(roundTripCheckpoint(session, 3).restore(session) == ChessCheckpointError::None);
    CHECK(session.state().preparedBattle == prepared);
    CHECK(session.validateAction({ChessActionType::StartBattle}) == ChessRuleErrorCode::None);
}

TEST_CASE("purchase preview and commit share self enabling placement and inherited capacity loss", "[chess][preparation][capacity][shop]")
{
    const ChessGameContent content(capacityTestData());
    auto state = capacityTestState(4);
    state.shop = {{5, 1}};
    const auto preview = queryChessShopSlot(state, content, 0);
    REQUIRE(preview.purchaseError == ChessRuleErrorCode::None);
    REQUIRE(preview.synergies.size() == 1);
    CHECK(preview.synergies[0].afterPurchase == 5);
    std::vector<ChessSemanticEvent> events;
    int id{};
    REQUIRE(ChessManagementRules::resolvePurchase(state, content, 0, events, &id) == ChessRuleErrorCode::None);
    CHECK(state.roster.at(id).deployed);
    CHECK(ChessManagementRules::maximumDeployment(state, content) == 5);

    state = capacityTestState(11);
    state.roster.erase(5);
    state.roster.emplace(12, ChessSessionPiece{.instanceId = 12, .roleId = 12, .deployed = true});
    state.roster.at(6).weaponInstanceId = 1;
    state.equipmentInventory.emplace(1, ChessEquipmentInstance{1, 500, 6});
    state.roster.emplace(13, ChessSessionPiece{.instanceId = 13, .roleId = 6, .weaponInstanceId = 2});
    state.equipmentInventory.emplace(2, ChessEquipmentInstance{2, 501, 13});
    state.nextChessInstanceId = 14;
    state.shop = {{6, 1}};
    ChessManagementRules::maintainFormation(state);
    REQUIRE(ChessManagementRules::maximumDeployment(state, content) == 11);
    events.clear();
    REQUIRE(ChessManagementRules::resolvePurchase(state, content, 0, events, &id) == ChessRuleErrorCode::None);
    CHECK(state.roster.at(id).star == 2);
    CHECK(state.roster.at(id).deployed);
    CHECK(state.roster.at(id).weaponInstanceId == 2);
    CHECK(state.equipmentInventory.at(1).assignedChessInstanceId == -1);
    CHECK(ChessManagementRules::deploymentReadiness(state, content) == ChessRuleErrorCode::DeploymentLimitExceeded);
    for (int n = 20; n < 30; ++n)
        state.roster.emplace(n, ChessSessionPiece{.instanceId = n, .roleId = n, .star = 3});
    state.nextChessInstanceId = 30;
    state.shop = {{30, 1}};
    const auto before = state;
    events.clear();
    CHECK(ChessManagementRules::resolvePurchase(state, content, 0, events) == ChessRuleErrorCode::BenchFull);
    CHECK(state == before);
    CHECK(events.empty());
}

TEST_CASE("directed shop purchases commit only when the resulting piece fits its destination", "[chess][preparation][shop]")
{
    const auto content = std::make_shared<const ChessGameContent>(capacityTestData());
    ChessGameSession session(content, 42);
    auto state = capacityTestState(4);
    state.shop = {{6, 1}, {5, 1}, {5, 1}};
    restoreTestState(session, std::move(state));

    const auto bench = buySlot(1, ChessPurchaseDestination::Bench);
    auto lineup = buySlot(0, ChessPurchaseDestination::Lineup);
    const auto before = session.state();
    CHECK_FALSE(session.submitAndDrain(lineup).accepted);
    CHECK(session.state() == before);

    const auto benchResult = session.submitAndDrain(bench);
    REQUIRE(benchResult.accepted);
    CHECK_FALSE(session.state().roster.at(*chessPreparationPurchaseDestination(session.state(), benchResult)).deployed);
    lineup.shopSlot = 2;
    const auto lineupResult = session.submitAndDrain(lineup);
    REQUIRE(lineupResult.accepted);
    CHECK(session.state().roster.at(*chessPreparationPurchaseDestination(session.state(), lineupResult)).deployed);
    CHECK(session.observe().maximumDeployment == 5);

    const auto replay = roundTripCheckpoint(session, 2).replay;
    REQUIRE(replay.decisions.size() == 2);
    CHECK(replay.decisions[0].action == bench);
    CHECK(replay.decisions[1].action == lineup);
}

TEST_CASE("bench purchases cannot leave a merge on the lineup or overflow the bench", "[chess][preparation][shop]")
{
    auto data = capacityTestData();
    data.balance.benchSize = 1;
    const ChessGameContent content(std::move(data));
    auto state = capacityTestState(4);
    state.roster.at(2).roleId = 1;
    state.roster.emplace(5, ChessSessionPiece{.instanceId = 5, .roleId = 6});
    state.nextChessInstanceId = 6;
    state.shop = {{1, 1}};
    const auto bench = buySlot(0, ChessPurchaseDestination::Bench);
    CHECK(ChessManagementRules::validate(state, content, bench) == ChessRuleErrorCode::BenchFull);

    state.roster.erase(5);
    REQUIRE(ChessManagementRules::validate(state, content, bench) == ChessRuleErrorCode::None);
    ChessRunRandom random(1);
    std::vector<ChessSemanticEvent> events;
    ChessManagementRules::apply(state, content, random, bench, events);
    const auto merged = std::ranges::find(events, ChessSemanticEventType::ChessMerged, &ChessSemanticEvent::type);
    REQUIRE(merged != events.end());
    CHECK(state.roster.at(merged->primaryId).star == 2);
    CHECK_FALSE(state.roster.at(merged->primaryId).deployed);
    CHECK_FALSE(std::ranges::contains(state.formationSlots, merged->primaryId));
}

TEST_CASE("empty campaign rotation rejects preparation without consuming state or random", "[chess][preparation][map]")
{
    auto data = capacityTestData();
    data.battleMaps.erase(17);
    data.battleMaps.at(6).inRotation = false;
    const auto content = std::make_shared<const ChessGameContent>(std::move(data));
    ChessGameSession session(content, 70);
    auto state = capacityTestState(1);
    std::swap(state.formationSlots[0], state.formationSlots[10]);
    restoreTestState(session, std::move(state));
    const auto before = session.state();
    const auto random = session.random().state();
    CHECK(session.submitAndDrain({ChessActionType::PrepareBattle}).error == ChessRuleErrorCode::InvalidMap);
    CHECK(session.state() == before);
    CHECK(session.random().state() == random);
    CHECK(content->battleMapRotation().empty());
    CHECK(BattleSetupFactory::requiredFormationSlots(ChessBattlePlanner::prepareRosterPreview(session.state(), *content), 0) == 11);
}

TEST_CASE("preparation keeps active synergy overflow ahead of incomplete synergies", "[chess][preparation]")
{
    ChessGameContentData data;
    ChessSessionState state;
    for (int id = 1; id <= 3; ++id)
    {
        ChessRoleDefinition role;
        role.ID = id;
        data.roles.emplace(id, role);
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = id, .deployed = true});
    }
    for (int id = 0; id < 12; ++id)
    {
        ComboDef combo;
        combo.id = id;
        combo.memberRoleIds = id == 0 ? std::vector<int>{1, 2, 3} : std::vector<int>{1};
        combo.thresholds.push_back({.count = id == 0 ? 4 : 1});
        combo.isNpcOnly = id == 11;
        data.combos.push_back(std::move(combo));
    }
    const ChessGameContent content(std::move(data));
    const auto combos = chessPreparationCombos(state, content);
    REQUIRE(combos.size() == 11);
    for (int i = 0; i < 10; ++i)
    {
        CHECK(combos[i].definition->id == i + 1);
        CHECK(combos[i].progress.active);
    }
    CHECK(combos.back().definition->id == 0);
    CHECK_FALSE(combos.back().progress.active);
}

TEST_CASE("preparation selection does not follow a removed roster index", "[chess][preparation]")
{
    ChessSessionState state;
    state.roster.emplace(4, ChessSessionPiece{.instanceId = 4, .roleId = 10});
    state.roster.emplace(9, ChessSessionPiece{.instanceId = 9, .roleId = 20});
    ChessPreparationSelection selection{.instanceId = 4};
    state.roster.erase(4);
    selection.reconcile(state);
    CHECK(selection.instanceId == -1);
    CHECK(selection.shopSlot == -1);

    state.shop = {{10, 1}, {20, 2}};
    selection = {.shopSlot = 1, .shopRoleId = 20};
    selection.reconcile(state);
    CHECK(selection.shopSlot == 1);
    state.shop[1] = {30, 3};
    selection.reconcile(state);
    CHECK(selection.shopSlot == -1);
}

TEST_CASE("preparation follows actual recursive merge events and inherited equipment", "[chess][preparation]")
{
    const auto content = configuredMapChoiceContent();
    ChessSessionState state;
    state.money = 100;
    state.shop = {{10, 1}};
    for (int id = 1; id <= 4; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = 10, .star = id <= 2 ? 1 : 2,
            .deployed = id == 1, .weaponInstanceId = id == 1 ? 1 : -1});
    state.equipmentInventory.emplace(1, ChessEquipmentInstance{1, 500, 1});
    state.nextChessInstanceId = 5;
    ChessManagementRules::maintainFormation(state);
    const auto action = buySlot(0);
    REQUIRE(ChessManagementRules::validate(state, *content, action) == ChessRuleErrorCode::None);
    ChessRunRandom random(42);
    ChessActionResult result;
    result.accepted = true;
    ChessManagementRules::apply(state, *content, random, action, result.events);
    const auto destination = chessPreparationPurchaseDestination(state, result);
    REQUIRE(destination);
    REQUIRE(state.roster.size() == 1);
    CHECK(state.roster.at(*destination).star == 3);
    CHECK(state.roster.at(*destination).deployed);
    CHECK(state.roster.at(*destination).weaponInstanceId == 1);
    CHECK(state.equipmentInventory.at(1).assignedChessInstanceId == *destination);
    CHECK(std::ranges::count(result.events, ChessSemanticEventType::ChessMerged, &ChessSemanticEvent::type) == 2);
}

TEST_CASE("purchase places directly on the board with a full bench", "[chess][preparation]")
{
    const auto content = managementContent();
    ChessSessionState state;
    state.money = 100;
    state.shop = {{10, 1}};
    for (int id = 1; id <= content->balance().benchSize; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = 10, .star = 3});
    CHECK(ChessManagementRules::maximumDeployment(state, *content) > 0);
    CHECK(ChessManagementRules::validate(state, *content, buySlot(0)) == ChessRuleErrorCode::None);
    state.nextChessInstanceId = content->balance().benchSize + 1;
    std::vector<ChessSemanticEvent> events;
    int id{};
    REQUIRE(ChessManagementRules::resolvePurchase(state, *content, 0, events, &id) == ChessRuleErrorCode::None);
    CHECK(state.roster.at(id).deployed);
    CHECK(state.roster.size() == content->balance().benchSize + 1);
}

TEST_CASE("preparation rejects movement into a full destination without changing the session", "[chess][preparation][session]")
{
    const auto content = managementContent();
    ChessGameSession session(content, 42);
    const int deployment = ChessManagementRules::maximumDeployment(session.state(), *content);
    const int total = deployment + content->balance().benchSize;
    restoreRoster(session, deployment, total);
    const auto before = session.state();
    const auto journalSize = session.journal().decisions().size();

    const auto rejected = [&](const ChessAction& action, ChessRuleErrorCode expected) {
        const auto result = session.submitAndDrain(action);
        CHECK_FALSE(result.accepted);
        CHECK(result.error == expected);
        CHECK(session.state() == before);
        CHECK(session.journal().decisions().size() == journalSize);
    };
    rejected(chessPreparationDeployment(before, 1), ChessRuleErrorCode::BenchFull);
    rejected(chessPreparationDeployment(before, total), ChessRuleErrorCode::DeploymentLimitExceeded);
    rejected({ChessActionType::SetDeployment}, ChessRuleErrorCode::BenchFull);
}

TEST_CASE("withdrawal uses a free bench slot and deployment repairs an overflowing bench", "[chess][preparation]")
{
    const auto content = managementContent();
    ChessSessionState state;
    state.roster.emplace(1, ChessSessionPiece{.instanceId = 1, .roleId = 10, .deployed = true});
    CHECK(ChessManagementRules::validate(state, *content, chessPreparationDeployment(state, 1)) == ChessRuleErrorCode::None);
    for (int id = 2; id <= content->balance().benchSize + 2; ++id)
        state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = 10, .star = 3});
    CHECK(ChessManagementRules::validate(state, *content, chessPreparationDeployment(state, 2)) == ChessRuleErrorCode::None);
}

TEST_CASE("preparation moves one piece down and back up when slots are available", "[chess][preparation][session]")
{
    ChessGameSession session(managementContent(), 42);
    restoreRoster(session, 2, 3);
    const auto before = session.state();
    REQUIRE(session.submitAndDrain(chessPreparationDeployment(session.state(), 1)).accepted);
    CHECK_FALSE(session.state().roster.at(1).deployed);
    CHECK(session.state().roster.at(2) == before.roster.at(2));
    CHECK(session.state().roster.at(3) == before.roster.at(3));
    REQUIRE(session.submitAndDrain(chessPreparationDeployment(session.state(), 1)).accepted);
    CHECK(session.state().roster == before.roster);
    CHECK(session.state().money == before.money);
}

TEST_CASE("Only a second activation of the same armed action commits it", "[chess][preparation]")
{
    ChessPreparationConfirmation confirmation;
    CHECK_FALSE(confirmation.confirm("refresh", true));
    CHECK(confirmation.confirm("refresh", true));
    CHECK(confirmation.armedKey.empty());
    CHECK_FALSE(confirmation.confirm("sell:1", true));
    CHECK_FALSE(confirmation.confirm("sell:10", true));
    CHECK(confirmation.confirm("inspect", false));
    CHECK(confirmation.armedKey.empty());
    CHECK_FALSE(confirmation.confirm("sell:10", true));
    confirmation.reset();
    CHECK_FALSE(confirmation.confirm("sell:10", true));
    CHECK(confirmation.confirm("sell:10", true));
}

TEST_CASE("portrait shortcuts dispatch once and survive selection rebuilds", "[chess][preparation]")
{
    UiClickSequence clicks;
    CHECK_FALSE(clicks.release("offer:0:10", 1, 1000000000, false));
    // 單擊重建選取不清除序列；第二擊只派送一次。
    CHECK(clicks.release("offer:0:10", 2, 1100000000, false));
    CHECK_FALSE(clicks.release("offer:0:20", 3, 1200000000, false));
    CHECK_FALSE(clicks.release("piece:4:deployed", 4, 1300000000, false));
    CHECK_FALSE(clicks.release("piece:4:deployed", 1, 2100000000, false));
    CHECK(clicks.release("piece:4:deployed", 2, 2200000000, false));
    CHECK_FALSE(clicks.release("piece:4", 1, 2300000000, false));
    CHECK_FALSE(clicks.release("piece:5", 2, 2400000000, false));
}

TEST_CASE("single click movement consumes rapid repeats even after pieces change slots", "[chess][preparation]")
{
    for (const bool touch : {false, true})
    {
        UiClickSequence clicks;
        CHECK(clicks.release("piece:4", 1, 1000000000, touch, true));
        CHECK_FALSE(clicks.release("piece:4:deployed", 2, 1100000000, touch, true));
        CHECK_FALSE(clicks.release("piece:5", 3, 1200000000, touch, true));
        CHECK(clicks.release("piece:4:deployed", 1, 2000000000, touch, true));
        clicks.reset();
        CHECK_FALSE(clicks.release("offer:0:10", 1, 3000000000, touch));
        CHECK(clicks.release("offer:0:10", 2, 3100000000, touch));
    }
}

TEST_CASE("slow clicks and different portrait identities only inspect", "[chess][preparation]")
{
    UiClickSequence clicks;
    CHECK_FALSE(clicks.release("piece:4", 1, 1000000000, false));
    CHECK_FALSE(clicks.release("piece:4", 1, 1800000000, false));
    CHECK_FALSE(clicks.release("piece:5", 2, 1900000000, false));
    clicks.reset(); // 裝備／價格等獨立控制項與輸入擁有權轉移會打斷序列。
    CHECK_FALSE(clicks.release("piece:5", 2, 2000000000, false));
    clicks.reset();
    CHECK_FALSE(clicks.release("piece:4", 0, 3000000000, true));
    CHECK(clicks.release("piece:4", 0, 3100000000, true));
    CHECK_FALSE(clicks.release("piece:4:deployed", 0, 3200000000, true));
    CHECK_FALSE(clicks.release("piece:5", 0, 3300000000, true));
}

TEST_CASE("ban portraits require two releases on the same character", "[chess][preparation]")
{
    for (const bool touch : {false, true})
    {
        UiClickSequence clicks;
        CHECK_FALSE(clicks.release("role:10", 1, 1000000000, touch));
        CHECK_FALSE(clicks.release("role:11", 2, 1100000000, touch));
        CHECK(clicks.release("role:11", touch ? 0 : 2, 1200000000, touch));
        CHECK_FALSE(clicks.release("role:12", 3, 1300000000, touch));
        clicks.reset(); // 換頁、篩選或取消不能沿用上一個角色的點擊。
        CHECK_FALSE(clicks.release("role:11", 2, 1400000000, touch));
    }
}

TEST_CASE("touch preview consumes long presses but preserves quick actions", "[chess][preparation]")
{
    UiLongPress preview;
    CHECK_FALSE(preview.visible(1000));
    CHECK_FALSE(preview.release(1000));
    preview.start("buy:0", 1000);
    CHECK_FALSE(preview.visible(1349));
    CHECK_FALSE(preview.release(1349));
    preview.start("equipment", 2000);
    CHECK(preview.visible(2350));
    CHECK(preview.release(2350));
    CHECK_FALSE(preview.visible(2400));
    preview.start("refresh", 3000);
    // 沒有繪製說明的影格也不能讓長按誤觸付費操作。
    CHECK(preview.release(4000));
    preview.start("save", 5000);
    preview.reset();
    CHECK_FALSE(preview.visible(6000));
}

TEST_CASE("sliding away cancels touch preview and activation even on reentry", "[chess][preparation]")
{
    UiLongPress preview;
    preview.start("load", 1000);
    preview.move("load");
    CHECK(preview.visible(1350));
    preview.move("");
    CHECK_FALSE(preview.visible(1400));
    preview.move("load");
    CHECK_FALSE(preview.visible(1450));
    CHECK(preview.release(1450));
    preview.start("load", 2000);
    preview.move("save");
    CHECK(preview.release(2010));
    preview.start("save", 3000);
    CHECK_FALSE(preview.release(3100));
}

TEST_CASE("compact formation includes pieces moved beyond the visible capacity", "[chess][preparation]")
{
    ChessSessionState state;
    state.formationSlots.assign(kChessFormationSlotCount, -1);
    state.formationSlots[0] = 4;
    state.formationSlots[8] = 9;
    state.formationSlots[9] = 12;
    for (int id : {4, 9, 12}) state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .deployed = true});
    ChessPreparationRosterOrder order;
    order.reconcile(state);
    CHECK(order.deployed == std::vector<int>{4, 9, 12});
    CHECK(state.formationSlots[8] == 9);
    CHECK(state.formationSlots[9] == 12);
}

TEST_CASE("moving pieces append to the destination without reordering existing pieces", "[chess][preparation]")
{
    ChessSessionState state;
    for (int id : {1, 2, 3, 4}) state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .deployed = id <= 2});
    ChessManagementRules::maintainFormation(state);
    ChessPreparationRosterOrder order;
    order.reconcile(state);
    CHECK(order.deployed == std::vector<int>{1, 2});
    CHECK(order.bench == std::vector<int>{3, 4});
    state.roster.at(1).deployed = false;
    ChessManagementRules::maintainFormation(state);
    order.reconcile(state);
    CHECK(order.deployed == std::vector<int>{2});
    CHECK(order.bench == std::vector<int>{3, 4, 1});
    state.roster.at(3).deployed = true;
    ChessManagementRules::maintainFormation(state);
    order.reconcile(state);
    CHECK(order.deployed == std::vector<int>{2, 3}); // 戰場空格填回前方，不影響整備的抵達順序。
    CHECK(order.bench == std::vector<int>{4, 1});
    order.reconcile(state); // 選取／檢視器重建不會重排。
    CHECK(order.deployed == std::vector<int>{2, 3});
    CHECK(order.bench == std::vector<int>{4, 1});
    state.roster.erase(4);
    state.roster.emplace(5, ChessSessionPiece{.instanceId = 5});
    order.reconcile(state);
    CHECK(order.bench == std::vector<int>{1, 5});
}

TEST_CASE("lineup reordering keeps formation gaps and moves the dragged piece to the target index", "[chess][preparation]")
{
    auto state = capacityTestState(4);
    std::swap(state.formationSlots[2], state.formationSlots[6]);
    const auto before = state.formationSlots;
    ChessPreparationRosterOrder order;
    order.reconcile(state);
    CHECK_FALSE(order.reorder(state, 1, 0));
    const auto action = order.reorder(state, 1, 2);
    REQUIRE(action);
    CHECK(action->type == ChessActionType::SetFormation);
    auto expected = before;
    expected[0] = 2;
    expected[1] = 4;
    expected[3] = 1;
    CHECK(action->chessInstanceIds == expected);
    CHECK(ChessManagementRules::formationIsValid(state, action->chessInstanceIds));

    const auto last = order.reorder(state, 4, 5);
    REQUIRE(last);
    CHECK(last->chessInstanceIds[3] == 3);
    CHECK(last->chessInstanceIds[6] == 4);
}

TEST_CASE("preparation card motion settles quickly without overshooting", "[chess][preparation]")
{
    ChessPreparationCardMotion motion{{28, 168, 166, 70}, {372, 384, 78, 60}, 1000};
    const auto start = motion.frame(1000);
    CHECK(start == UiRect{28, 168, 166, 70});
    const auto middle = motion.frame(1110);
    CHECK(middle.x > start.x);
    CHECK(middle.x < 372);
    CHECK(middle.y > start.y);
    CHECK(middle.y < 384);
    CHECK(motion.active(1219));
    CHECK_FALSE(motion.active(1220));
    CHECK(motion.frame(2000) == UiRect{372, 384, 78, 60});
}

TEST_CASE("reward lineup model summarizes formation order, equipment names, and active synergies", "[chess][reward][ui]")
{
    auto data = capacityTestData();
    data.combos.push_back({
        .id = 10,
        .name = "劍法",
        .memberRoleIds = { 1, 2, 3 },
        .thresholds = { { .count = 2, .name = "二劍" }, { .count = 3, .name = "三劍" } },
    });
    data.items.emplace(100, ChessItemDefinition{ .id = 100, .name = "玄鐵劍" });
    data.items.emplace(101, ChessItemDefinition{ .id = 101, .name = "軟蝟甲" });
    data.equipment.push_back({ .itemId = 100, .tier = 2, .equipType = 0 });
    data.equipment.push_back({ .itemId = 101, .tier = 2, .equipType = 1 });
    const ChessGameContent content(std::move(data));

    ChessSessionState state;
    state.level = 4;
    state.nextChessInstanceId = 10;
    state.roster[1] = { .instanceId = 1, .roleId = 1, .star = 1, .deployed = true, .weaponInstanceId = 1 };
    state.roster[2] = { .instanceId = 2, .roleId = 1, .star = 1, .deployed = false };
    state.roster[3] = { .instanceId = 3, .roleId = 2, .star = 2, .deployed = true, .armorInstanceId = 2 };
    state.formationSlots[1] = 3;
    state.formationSlots[4] = 1;
    state.equipmentInventory[1] = { .instanceId = 1, .itemId = 100, .assignedChessInstanceId = 1 };
    state.equipmentInventory[2] = { .instanceId = 2, .itemId = 101, .assignedChessInstanceId = 3 };
    state.equipmentInventory[3] = { .instanceId = 3, .itemId = 101, .assignedChessInstanceId = -1 };

    const auto lineup = buildChessRewardLineupContext(state, content);
    REQUIRE(lineup.deployed.size() == 2);
    CHECK(lineup.deployed[0].instanceId == 3);
    CHECK(lineup.deployed[1].instanceId == 1);
    CHECK(lineup.deployed[1].weaponName == "玄鐵劍");
    CHECK(lineup.deployed[0].armorName == "軟蝟甲");
    CHECK(lineup.deployed[1].weaponItemId == 100);
    CHECK(lineup.deployed[1].armorItemId == -1);
    CHECK(lineup.deployed[0].armorItemId == 101);
    REQUIRE(lineup.bench.size() == 1);
    CHECK(lineup.bench[0].instanceId == 2);
    CHECK(lineup.bench[0].equipmentNames().empty());
    CHECK(lineup.deployed[1].equipmentNames() == "玄鐵劍");
    REQUIRE_FALSE(lineup.synergies.empty());
    CHECK(lineup.synergies[0].comboId == 10);
    CHECK(lineup.synergies[0].active);
    CHECK(lineup.synergies[0].count == "2/3");
    CHECK(lineup.synergies[0].memberRoleIds == std::vector<int>{1, 2});
}

TEST_CASE("equip with target -1 unequips gear back to the bag", "[chess][equipment][management]")
{
    auto data = capacityTestData();
    data.items.emplace(502, ChessItemDefinition{ .id = 502, .name = "軟蝟甲" });
    data.equipment.push_back({ .itemId = 502, .tier = 2, .equipType = 1 });
    const ChessGameContent content(std::move(data));

    ChessSessionState state;
    state.roster[1] = { .instanceId = 1, .roleId = 1, .star = 1, .deployed = true, .weaponInstanceId = 1, .armorInstanceId = 2 };
    state.equipmentInventory[1] = { .instanceId = 1, .itemId = 500, .assignedChessInstanceId = 1 };
    state.equipmentInventory[2] = { .instanceId = 2, .itemId = 502, .assignedChessInstanceId = 1 };
    state.nextChessInstanceId = 2;
    state.nextEquipmentInstanceId = 3;
    ChessManagementRules::maintainFormation(state);
    ChessRunRandom random(7);

    const ChessAction unequipWeapon{ .type = ChessActionType::Equip, .targetChessInstanceId = -1, .equipmentInstanceId = 1 };
    REQUIRE(ChessManagementRules::validate(state, content, unequipWeapon) == ChessRuleErrorCode::None);
    std::vector<ChessSemanticEvent> events;
    ChessManagementRules::apply(state, content, random, unequipWeapon, events);
    CHECK(state.roster.at(1).weaponInstanceId == -1);
    CHECK(state.equipmentInventory.at(1).assignedChessInstanceId == -1);
    CHECK(state.roster.at(1).armorInstanceId == 2);
    REQUIRE(events.size() == 1);
    CHECK(events[0].type == ChessSemanticEventType::EquipmentAssigned);
    CHECK(events[0].primaryId == 1);
    CHECK(events[0].secondaryId == -1);

    // Repeating on an already unassigned item is a valid no-op.
    events.clear();
    REQUIRE(ChessManagementRules::validate(state, content, unequipWeapon) == ChessRuleErrorCode::None);
    ChessManagementRules::apply(state, content, random, unequipWeapon, events);
    CHECK(state.equipmentInventory.at(1).assignedChessInstanceId == -1);

    const ChessAction unequipArmor{ .type = ChessActionType::Equip, .targetChessInstanceId = -1, .equipmentInstanceId = 2 };
    REQUIRE(ChessManagementRules::validate(state, content, unequipArmor) == ChessRuleErrorCode::None);
    ChessManagementRules::apply(state, content, random, unequipArmor, events);
    CHECK(state.roster.at(1).armorInstanceId == -1);
    CHECK(state.equipmentInventory.at(2).assignedChessInstanceId == -1);

    const ChessAction missingItem{ .type = ChessActionType::Equip, .targetChessInstanceId = -1, .equipmentInstanceId = 99 };
    CHECK(ChessManagementRules::validate(state, content, missingItem) == ChessRuleErrorCode::UnknownEquipmentInstance);
}
