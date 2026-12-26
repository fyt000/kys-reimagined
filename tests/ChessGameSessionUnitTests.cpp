#include "ChessGameSession.h"
#include "ChessGameContentData.h"
#include "ChessAutomaticAdvanceResult.h"
#include "HeadlessBattleRunner.h"
#include "ChessManagementRules.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessProgressionPlan.h"
#include "ChessReplayJson.h"
#include "ChessReplayVerifier.h"
#include "ChessGameQueries.h"
#include "ChessRewardRules.h"
#include "ChessRuntimeConstants.h"
#include "ChessSessionCheckpoint.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <memory>
#include <set>

using namespace KysChess;
using namespace KysChess::Test;

TEST_CASE("mid-battle surrender settles defeat and replays at the same simulation frame",
          "[chess][session][battle][surrender][replay]")
{
    const int surrenderFrame = GENERATE(0, 7);
    const auto preparation = GENERATE(ChessActionType::PrepareBattle, ChessActionType::StartChallenge);
    const auto content = singlePieceChallengeContent();
    ChessGameSession session(content, 31);
    buyAndDeploy(session);
    const auto before = session.state();

    ChessAction prepare;
    prepare.type = preparation;
    if (preparation == ChessActionType::StartChallenge) prepare.challengeName = "單騎遠征";
    REQUIRE(session.submitAndDrain(prepare).accepted);
    const auto prepared = session.state().preparedBattle;
    ChessAction start;
    start.type = ChessActionType::StartBattle;
    REQUIRE(session.beginAction(start).transitionPending);
    if (surrenderFrame > 0)
    {
        const auto advance = session.advanceAutomatic(surrenderFrame);
        REQUIRE(advance.framesAdvanced == surrenderFrame);
        REQUIRE_FALSE(advance.completedAction);
    }

    const auto surrendered = session.surrenderBattle();
    REQUIRE(surrendered.completedAction);
    CHECK(surrendered.completedAction->accepted);
    CHECK(surrendered.framesAdvanced == 0);
    REQUIRE(surrendered.frames.size() == 1);
    CHECK(surrendered.frames.front().frame == surrenderFrame);
    REQUIRE(surrendered.frames.front().gameplayEvents.size() == 1);
    CHECK(surrendered.frames.front().gameplayEvents.front().type == Battle::BattleGameplayEventType::BattleEnded);
    CHECK(surrendered.frames.front().gameplayEvents.front().amount == 1);
    CHECK(session.isStableDecisionBoundary());
    CHECK(session.state().phase == ChessSessionPhase::Management);
    CHECK(session.state().lastBattleOutcome == Battle::BattleOutcome::PlayerDefeat);
    CHECK(session.state().lastBattleEndFrame == surrenderFrame);
    CHECK_FALSE(session.state().preparedBattle);
    CHECK(session.state().money == before.money);
    CHECK(session.state().fight == before.fight);
    CHECK(session.state().roster == before.roster);
    CHECK(session.state().pendingRewards.empty());
    CHECK(session.isPostBattleAutosavePoint(ChessSessionPhase::BattlePreparation));
    CHECK(session.state().completedChallengeNames.empty());
    REQUIRE(session.lastBattleResult());
    CHECK(session.lastBattleResult()->summary.outcome == Battle::BattleOutcome::PlayerDefeat);
    CHECK(session.lastBattleResult()->summary.endFrame == surrenderFrame);
    CHECK(session.lastBattleResult()->finalRuntime.result.ended);

    const auto replay = session.exportReplay();
    REQUIRE(replay);
    CHECK(replay->decisions.back().action.surrenderFrame == surrenderFrame);
    ChessReplayJsonError error;
    const auto parsed = parseChessReplayJsonl(serializeChessReplayJsonl(*replay), error);
    REQUIRE(parsed);
    CHECK(*parsed == *replay);
    const auto verification = ChessReplayVerifier::verify(content, *parsed);
    INFO(verification.message);
    CHECK(verification.valid);
    auto tampered = *parsed;
    tampered.decisions.back().action.surrenderFrame = surrenderFrame + 1;
    CHECK_FALSE(ChessReplayVerifier::verify(content, tampered).valid);

    REQUIRE(session.submitAndDrain(prepare).accepted);
    CHECK(session.state().preparedBattle == prepared);
}

TEST_CASE("scheduled surrender rejects invalid simulation frames before starting the battle",
          "[chess][session][battle][surrender]")
{
    ChessGameSession session(singlePieceChallengeContent(), 31);
    buyAndDeploy(session);
    REQUIRE(session.submitAndDrain({ChessActionType::PrepareBattle}).accepted);
    const auto stateHash = session.observe().stateHash;
    ChessAction start;
    start.type = ChessActionType::StartBattle;
    start.surrenderFrame = GENERATE(-1, kChessBattleFrameLimit);
    CHECK_FALSE(session.beginAction(start).accepted);
    CHECK_FALSE(session.transitionPending());
    CHECK(session.observe().stateHash == stateHash);
}

TEST_CASE("session timeout policy is frozen at 99999 frames", "[chess][session][determinism]")
{
    ChessSessionOptions requested;
    requested.battleFrameLimit = 1;
    ChessGameSession session(managementContent(), 123, requested);

    CHECK(session.state().options.battleFrameLimit == kChessBattleFrameLimit);
    CHECK(session.journal().header().options.battleFrameLimit == kChessBattleFrameLimit);
}

TEST_CASE("seeded sessions expose identical pure observations", "[chess][session][determinism]")
{
    ChessGameSession first(managementContent(), 12345);
    ChessGameSession second(managementContent(), 12345);

    const auto beforeCounter = first.random().streamState(ChessRngStream::Shop).rawDrawCount;
    const auto firstObservation = first.observe();
    const auto legal = first.legalActions();

    CHECK(firstObservation.shop == second.observe().shop);
    CHECK(firstObservation.stateHash == second.observe().stateHash);
    CHECK_FALSE(legal.empty());
    CHECK(first.random().streamState(ChessRngStream::Shop).rawDrawCount == beforeCounter);
    CHECK(first.journal().decisions().empty());
}

TEST_CASE("accepted management actions journal from sequence one", "[chess][session][journal]")
{
    ChessGameSession session(managementContent(), 7);
    ChessAction lock;
    lock.type = ChessActionType::SetShopLocked;
    lock.value = true;

    const auto result = session.submitAndDrain(lock);

    REQUIRE(result.accepted);
    CHECK(result.replaySequence == 1);
    CHECK(session.observe().shopLocked);
    REQUIRE(session.journal().decisions().size() == 1);
    CHECK(session.journal().decisions()[0].evidenceHash == result.evidenceHash);
    const auto replay = session.exportReplay();
    REQUIRE(replay);
    CHECK(replay->footer.finalStateHash == session.observe().stateHash);
}

TEST_CASE("rejected actions mutate no state RNG or journal", "[chess][session][management]")
{
    ChessGameSession session(managementContent(0), 9);
    ChessAction refresh;
    refresh.type = ChessActionType::RefreshShop;
    const auto before = session.observe();
    const auto beforeCounter = session.random().streamState(ChessRngStream::Shop).rawDrawCount;

    const auto result = session.submitAndDrain(refresh);

    CHECK_FALSE(result.accepted);
    CHECK(result.error == ChessRuleErrorCode::InsufficientGold);
    CHECK(session.observe().stateHash == before.stateHash);
    CHECK(session.random().streamState(ChessRngStream::Shop).rawDrawCount == beforeCounter);
    CHECK(session.journal().decisions().empty());
}

TEST_CASE("legal actions omit unaffordable concrete management actions", "[chess][session][legal]")
{
    ChessGameSession session(managementContent(0), 10);
    const auto legal = session.legalActions();

    CHECK_FALSE(std::ranges::contains(legal, ChessActionType::RefreshShop, &ChessLegalActionDescriptor::type));
    CHECK_FALSE(std::ranges::contains(legal, ChessActionType::BuyShopSlot, &ChessLegalActionDescriptor::type));
    CHECK_FALSE(std::ranges::contains(legal, ChessActionType::BuyExp, &ChessLegalActionDescriptor::type));
    CHECK_FALSE(std::ranges::contains(legal, ChessActionType::RerollEnemySeed, &ChessLegalActionDescriptor::type));
    CHECK(std::ranges::contains(legal, ChessActionType::SetShopLocked, &ChessLegalActionDescriptor::type));
}

TEST_CASE("unjournaled money cheat remains playable but fails explicit verification",
          "[chess][session][cheat][replay]")
{
    const auto content = managementContent(0);
    ChessGameSession session(content, 10);
    ChessAction lock;
    lock.type = ChessActionType::SetShopLocked;
    lock.value = true;
    REQUIRE(session.submitAndDrain(lock).accepted);
    const auto baselineReplay = session.exportReplay();
    REQUIRE(baselineReplay);
    CHECK(ChessReplayVerifier::verify(content, *baselineReplay).valid);
    CHECK_FALSE(std::ranges::contains(
        session.legalActions(),
        ChessActionType::RefreshShop,
        &ChessLegalActionDescriptor::type));
    const auto randomBeforeCheat = session.random().state();
    const auto evidenceBeforeCheat = session.journal().evidenceHash();
    REQUIRE(session.journal().decisions().size() == 1);
    const auto firstRecordEvidence = session.journal().decisions().front().evidenceHash;

    session.grantUnjournaledCheatMoney(100);

    CHECK(session.state().money == 100);
    CHECK(session.random().state() == randomBeforeCheat);
    REQUIRE(session.journal().decisions().size() == 1);
    CHECK(session.journal().evidenceHash() == evidenceBeforeCheat);
    CHECK(session.journal().decisions().front().evidenceHash == firstRecordEvidence);
    CHECK(std::ranges::contains(
        session.legalActions(),
        ChessActionType::RefreshShop,
        &ChessLegalActionDescriptor::type));

    const auto immediateReplay = session.exportReplay();
    REQUIRE(immediateReplay);
    const auto immediateVerification = ChessReplayVerifier::verify(content, *immediateReplay);
    CHECK_FALSE(immediateVerification.valid);
    CHECK(immediateVerification.mismatch == ChessReplayMismatch::Footer);
    CHECK(immediateVerification.sequence == 1);

    ChessAction refresh;
    refresh.type = ChessActionType::RefreshShop;
    const auto refreshResult = session.submitAndDrain(refresh);
    REQUIRE(refreshResult.accepted);
    CHECK(session.state().money == 98);
    const auto continuedReplay = session.exportReplay();
    REQUIRE(continuedReplay);
    const auto continuedVerification = ChessReplayVerifier::verify(content, *continuedReplay);
    CHECK_FALSE(continuedVerification.valid);
    CHECK(continuedVerification.mismatch == ChessReplayMismatch::IllegalAction);
    CHECK(continuedVerification.sequence == 2);
}

TEST_CASE("enemy plan reroll charges up to three times the configured price transactionally",
          "[chess][session][reroll][config]")
{
    auto data = configuredMapChoiceData();
    data.balance.enemyRerollBaseCost = 5;
    data.balance.initialMoney = 50;
    ChessGameSession session(std::make_shared<const ChessGameContent>(std::move(data)), 21);
    const ChessAction reroll{ChessActionType::RerollEnemySeed};
    const auto canReroll = [&] {
        return std::ranges::contains(session.legalActions(), reroll.type, &ChessLegalActionDescriptor::type);
    };
    int count{};
    for (const int price : {5, 10, 15, 15})
    {
        CAPTURE(count, price);
        REQUIRE(canReroll());
        CHECK(session.observe().enemyRerollCost == price);
        const int before = session.state().money;
        const auto oldKey = session.random().enemyPlanKey();
        const auto oldIdentity = session.random().enemyPlanIdentity();
        const auto accepted = session.submitAndDrain(reroll);
        REQUIRE(accepted.accepted);
        ++count;
        CHECK(session.state().enemyRerollsThisFight == count);
        CHECK(session.state().money == before - price);
        CHECK(session.random().enemyPlanKey() != oldKey);
        REQUIRE(accepted.events.size() == 1);
        const auto& event = accepted.events.front();
        CHECK(event.type == ChessSemanticEventType::EnemyPlanRerolled);
        CHECK(event.value == price);
        REQUIRE(event.enemyPlanReroll);
        CHECK(event.enemyPlanReroll->cost == price);
        CHECK(event.enemyPlanReroll->previousEnemyPlanKey == oldIdentity);
        CHECK(event.enemyPlanReroll->newEnemyPlanKey == session.random().enemyPlanIdentity());
        CHECK(event.enemyPlanReroll->previousEnemyPlanKey != 0);
    }

    REQUIRE(session.state().money == 5);
    CHECK_FALSE(canReroll());
    const auto before = session.observe().stateHash;
    const auto rejected = session.submitAndDrain(reroll);
    CHECK_FALSE(rejected.accepted);
    CHECK(rejected.error == ChessRuleErrorCode::InsufficientGold);
    CHECK(session.observe().stateHash == before);
    CHECK(session.journal().decisions().size() == 4);
}

TEST_CASE("reloading a checkpoint retains the next enemy reroll price and replays both payments",
          "[chess][session][reroll][checkpoint][replay]")
{
    const auto content = managementContent(9);
    const ChessAction reroll{ChessActionType::RerollEnemySeed};
    ChessGameSession source(content, 21);
    REQUIRE(source.submitAndDrain(reroll).accepted);
    CHECK(source.state().money == 6);

    ChessGameSession restored(content, 101);
    reloadCheckpoint(source, restored, 1);
    REQUIRE(restored.submitAndDrain(reroll).accepted);
    CHECK(restored.state().money == 0);
    const auto replay = restored.exportReplay();
    REQUIRE(replay);
    CHECK(ChessReplayVerifier::verify(content, *replay).valid);
}

TEST_CASE("forced-ban reward choice rejects management actions absent from legal actions",
          "[chess][session][reward][legal]")
{
    const auto content = managementContent();
    ChessGameSession session(content, 22);
    auto checkpoint = ChessSessionCheckpoint::capture(session, 1);
    std::vector<ChessSemanticEvent> setupEvents;
    ChessRewardRules::enqueueForcedBan(checkpoint.state, *content, 1, 1, setupEvents);
    REQUIRE(checkpoint.restore(session) == ChessCheckpointError::None);
    REQUIRE(session.state().phase == ChessSessionPhase::RewardChoice);

    const auto legal = session.legalActions();
    REQUIRE(legal.size() == 2);
    CHECK(legal[0].type == ChessActionType::AddBan);
    CHECK(legal[1].type == ChessActionType::SkipForcedBans);
    CHECK_FALSE(std::ranges::contains(legal, ChessActionType::BuyShopSlot, &ChessLegalActionDescriptor::type));
    const auto before = session.observe().stateHash;

    const auto rejected = session.submitAndDrain(buySlot(0));

    CHECK_FALSE(rejected.accepted);
    CHECK(rejected.error == ChessRuleErrorCode::WrongPhase);
    CHECK(session.observe().stateHash == before);

    ChessAction skip;
    skip.type = ChessActionType::SkipForcedBans;
    REQUIRE(session.submitAndDrain(skip).accepted);
    CHECK(session.state().phase == ChessSessionPhase::Management);
    CHECK_FALSE(session.isPostBattleAutosavePoint(ChessSessionPhase::RewardChoice));
}

TEST_CASE("standalone battles do not create campaign autosave points", "[chess][session][autosave]")
{
    const auto content = configuredMapChoiceContent();
    ChessGameSession campaign(content, 31);
    buyAndDeploy(campaign);
    REQUIRE(campaign.submitAndDrain({ChessActionType::PrepareBattle}).accepted);
    auto prepared = *campaign.state().preparedBattle;
    prepared.kind = PreparedChessBattleKind::Standalone;
    prepared.chosenMapId = content->battleMaps().begin()->first;
    auto standalone = ChessGameSession::createStandaloneBattle(content, 31, std::move(prepared));
    ChessAction start;
    start.type = ChessActionType::StartBattle;
    start.surrenderFrame = 0;
    REQUIRE(standalone->submitAndDrain(start).accepted);
    CHECK(standalone->state().phase == ChessSessionPhase::Management);
    CHECK_FALSE(standalone->isPostBattleAutosavePoint(ChessSessionPhase::BattlePreparation));
}

TEST_CASE("shop purchases merge deterministically and stale slots reject", "[chess][session][management]")
{
    ChessGameSession session(managementContent(), 11);

    const auto first = session.submitAndDrain(buySlot(0));
    REQUIRE(first.accepted);
    REQUIRE_FALSE(first.events.empty());
    CHECK(session.state().roster.at(1).deployed);
    CHECK(first.events[0].type == ChessSemanticEventType::ChessPurchased);
    CHECK(first.events[0].secondaryId == 10);
    CHECK(first.events[0].value == 1);
    const auto stale = session.submitAndDrain(buySlot(0));
    CHECK_FALSE(stale.accepted);
    CHECK(stale.error == ChessRuleErrorCode::EmptyShopSlot);
    REQUIRE(session.submitAndDrain(buySlot(1)).accepted);
    const auto third = session.submitAndDrain(buySlot(2));

    REQUIRE(third.accepted);
    REQUIRE(third.events.size() == 2);
    CHECK(third.events[0].type == ChessSemanticEventType::ChessPurchased);
    CHECK(third.events[0].secondaryId == 10);
    CHECK(third.events[0].value == 1);
    CHECK(third.events[1].type == ChessSemanticEventType::ChessMerged);
    CHECK(third.events[1].secondaryId == 10);
    CHECK(third.events[1].value == 2);
    REQUIRE(third.events[1].merge);
    CHECK(third.events[1].merge->consumedInstanceIds == std::vector<int>{1, 2, 3});
    CHECK(third.events[1].primaryId == 4);
    CHECK(third.events[1].merge->inheritedFightsWon == 0);
    CHECK(third.events[1].merge->deployed);
    CHECK(third.events[1].merge->transferredEquipmentInstanceIds.empty());
    CHECK_FALSE(third.events[1].merge->recursiveMergeFollowed);
    REQUIRE(session.state().roster.size() == 1);
    CHECK(session.state().roster.begin()->second.star == 2);
    CHECK(session.journal().decisions().size() == 3);
}

TEST_CASE("configured map decision rejects overrides after selection", "[chess][session][map][config]")
{
    ChessGameSession session(configuredMapChoiceContent(), 12);
    prepareMapChoice(session);
    CHECK(session.state().preparedBattle->chosenMapId == -1);
    CHECK(std::ranges::contains(
        session.legalActions(),
        ChessActionType::ChooseMap,
        &ChessLegalActionDescriptor::type));

    auto choose = firstMap(session);
    REQUIRE(session.submitAndDrain(choose).accepted);
    CHECK_FALSE(std::ranges::contains(
        session.legalActions(),
        ChessActionType::ChooseMap,
        &ChessLegalActionDescriptor::type));
    const auto selectedState = session.observe().stateHash;
    choose.mapId = session.state().preparedBattle->mapCandidates.back();

    const auto override = session.submitAndDrain(choose);

    CHECK_FALSE(override.accepted);
    CHECK(override.error == ChessRuleErrorCode::InvalidMap);
    CHECK(session.observe().stateHash == selectedState);
}

TEST_CASE("inactive configured map effect never exposes a choice", "[chess][session][map][config]")
{
    ChessGameSession session(configuredMapChoiceContent(), 14);
    buyAndDeploy(session);
    REQUIRE(session.submitAndDrain({ChessActionType::PrepareBattle}).accepted);
    REQUIRE(session.state().preparedBattle);
    CHECK(std::ranges::contains(
        session.state().preparedBattle->mapCandidates,
        session.state().preparedBattle->chosenMapId));
    CHECK_FALSE(std::ranges::contains(
        session.legalActions(),
        ChessActionType::ChooseMap,
        &ChessLegalActionDescriptor::type));

    auto choose = firstMap(session);
    const auto result = session.submitAndDrain(choose);

    CHECK_FALSE(result.accepted);
    CHECK(result.error == ChessRuleErrorCode::InvalidMap);
}

TEST_CASE("deployment validation is atomic", "[chess][session][management]")
{
    ChessGameSession session(managementContent(), 13);
    REQUIRE(session.submitAndDrain(buySlot(0)).accepted);
    REQUIRE(session.submitAndDrain(buySlot(1)).accepted);
    const auto ids = std::vector<int>{
        session.state().roster.begin()->first,
        std::next(session.state().roster.begin())->first,
    };
    ChessAction deploy;
    deploy.type = ChessActionType::SetDeployment;
    deploy.chessInstanceIds = ids;
    REQUIRE(session.submitAndDrain(deploy).accepted);

    ChessAction invalid = deploy;
    invalid.chessInstanceIds = {ids.front(), 999};
    const auto before = session.observe().stateHash;
    const auto rejected = session.submitAndDrain(invalid);

    CHECK_FALSE(rejected.accepted);
    CHECK(rejected.error == ChessRuleErrorCode::UnknownChessInstance);
    CHECK(session.observe().stateHash == before);
    CHECK(std::ranges::all_of(session.state().roster, [](const auto& entry) { return entry.second.deployed; }));
}

TEST_CASE("one deployed piece can prepare campaign and challenge battles", "[chess][session][battle][challenge]")
{
    const auto content = singlePieceChallengeContent();

    ChessGameSession campaign(content, 31);
    buyAndDeploy(campaign);
    CHECK(std::ranges::contains(
        campaign.legalActions(),
        ChessActionType::PrepareBattle,
        &ChessLegalActionDescriptor::type));
    CHECK(campaign.submitAndDrain({ChessActionType::PrepareBattle}).accepted);

    ChessGameSession expedition(content, 31);
    buyAndDeploy(expedition);
    const auto challengeActions = expedition.legalActions();
    const auto challengeAction = std::ranges::find(
        challengeActions,
        ChessActionType::StartChallenge,
        &ChessLegalActionDescriptor::type);
    REQUIRE(challengeAction != challengeActions.end());
    CHECK(challengeAction->candidateStableIds == std::vector<std::string>{"單騎遠征"});
    ChessAction startChallenge;
    startChallenge.type = ChessActionType::StartChallenge;
    startChallenge.challengeName = "單騎遠征";
    REQUIRE(expedition.submitAndDrain(startChallenge).accepted);

    const auto random = expedition.random().state();
    const auto preview = chessBattleThemeForSession(expedition.state(), *content);
    REQUIRE(preview.biomeTheme != BiomeThemeOverride::None);
    CHECK_FALSE(preview.milestone);
    REQUIRE(roundTripCheckpoint(expedition, 1).restore(expedition) == ChessCheckpointError::None);
    CHECK(chessBattleThemeForSession(expedition.state(), *content).biomeTheme == preview.biomeTheme);
    CHECK(expedition.random().state() == random);

    ChessAction start;
    start.type = ChessActionType::StartBattle;
    REQUIRE(expedition.beginAction(start).transitionPending);
    CHECK(chessBattleThemeForSession(expedition.state(), *content).biomeTheme == preview.biomeTheme);
}

TEST_CASE("post-clear management keeps challenges legal until finish run", "[chess][session][challenge][complete]")
{
    const auto content = singlePieceChallengeContent(0);
    ChessGameSession session(content, 32);
    REQUIRE(session.state().campaignComplete);
    REQUIRE(session.state().phase == ChessSessionPhase::Management);
    buyAndDeploy(session);

    const auto legal = session.legalActions();
    CHECK_FALSE(std::ranges::contains(
        legal,
        ChessActionType::PrepareBattle,
        &ChessLegalActionDescriptor::type));
    const auto challenge = std::ranges::find(
        legal,
        ChessActionType::StartChallenge,
        &ChessLegalActionDescriptor::type);
    REQUIRE(challenge != legal.end());
    CHECK(challenge->candidateStableIds == std::vector<std::string>{"單騎遠征"});
    CHECK(std::ranges::contains(
        legal,
        ChessActionType::FinishRun,
        &ChessLegalActionDescriptor::type));

    ChessAction startChallenge;
    startChallenge.type = ChessActionType::StartChallenge;
    startChallenge.challengeName = "單騎遠征";
    REQUIRE(session.submitAndDrain(startChallenge).accepted);
    CHECK(session.state().phase == ChessSessionPhase::BattlePreparation);

    ChessGameSession finished(content, 32);
    ChessAction finish;
    finish.type = ChessActionType::FinishRun;
    REQUIRE(finished.submitAndDrain(finish).accepted);
    CHECK(finished.state().phase == ChessSessionPhase::Complete);
    CHECK(finished.legalActions().empty());
    const auto rejected = finished.submitAndDrain(startChallenge);
    CHECK_FALSE(rejected.accepted);
    CHECK(rejected.error == ChessRuleErrorCode::WrongPhase);
}

TEST_CASE("piece merging preserves wins and the legacy best-equipment owner order", "[chess][management][merge]")
{
    auto makeContent = [] {
        ChessGameContentData data;
        ChessRoleDefinition role;
        role.ID = 10;
        role.Name = "合成棋子";
        role.Cost = 1;
        data.roles.emplace(role.ID, role);
        data.equipment = {
            {100, 1, 0},
            {200, 3, 0},
            {201, 3, 0},
        };
        return ChessGameContent(std::move(data));
    };

    SECTION("higher equipment tier and maximum wins survive")
    {
        auto content = makeContent();
        ChessSessionState state;
        state.nextChessInstanceId = 3;
        state.roster.emplace(1, ChessSessionPiece{1, 10, 1, true, 11, -1, 2});
        state.roster.emplace(2, ChessSessionPiece{2, 10, 1, false, 22, -1, 7});
        state.equipmentInventory.emplace(11, ChessEquipmentInstance{11, 100, 1});
        state.equipmentInventory.emplace(22, ChessEquipmentInstance{22, 200, 2});
        std::vector<ChessSemanticEvent> events;

        ChessManagementRules::grantPiece(state, content, 10, events);

        REQUIRE(state.roster.size() == 1);
        const auto& upgraded = state.roster.begin()->second;
        CHECK(upgraded.star == 2);
        CHECK(upgraded.deployed);
        CHECK(upgraded.fightsWon == 7);
        CHECK(upgraded.weaponInstanceId == 22);
        CHECK(state.equipmentInventory.at(11).assignedChessInstanceId == -1);
        CHECK(state.equipmentInventory.at(22).assignedChessInstanceId == upgraded.instanceId);
        REQUIRE(events.back().merge);
        CHECK(events.back().merge->consumedInstanceIds == std::vector<int>{1, 2, 3});
        CHECK(events.back().merge->inheritedFightsWon == 7);
        CHECK(events.back().merge->deployed);
        CHECK(events.back().merge->transferredEquipmentInstanceIds == std::vector<int>{22});
    }

    SECTION("equal tiers keep the first consumed piece owner")
    {
        auto content = makeContent();
        ChessSessionState state;
        state.nextChessInstanceId = 3;
        state.roster.emplace(1, ChessSessionPiece{1, 10, 1, false, 22});
        state.roster.emplace(2, ChessSessionPiece{2, 10, 1, false, 11});
        state.equipmentInventory.emplace(11, ChessEquipmentInstance{11, 201, 2});
        state.equipmentInventory.emplace(22, ChessEquipmentInstance{22, 200, 1});
        std::vector<ChessSemanticEvent> events;

        ChessManagementRules::grantPiece(state, content, 10, events);

        REQUIRE(state.roster.size() == 1);
        CHECK(state.roster.begin()->second.weaponInstanceId == 22);
    }

    SECTION("recursive merge marks the intermediate result as consumed")
    {
        auto content = makeContent();
        ChessSessionState state;
        state.nextChessInstanceId = 5;
        state.roster.emplace(1, ChessSessionPiece{1, 10, 2});
        state.roster.emplace(2, ChessSessionPiece{2, 10, 2});
        state.roster.emplace(3, ChessSessionPiece{3, 10, 1});
        state.roster.emplace(4, ChessSessionPiece{4, 10, 1});
        std::vector<ChessSemanticEvent> events;

        ChessManagementRules::grantPiece(state, content, 10, events);

        REQUIRE(events.size() == 3);
        REQUIRE(events[1].merge);
        REQUIRE(events[2].merge);
        CHECK(events[1].merge->recursiveMergeFollowed);
        CHECK_FALSE(events[2].merge->recursiveMergeFollowed);
        CHECK(std::ranges::contains(events[2].merge->consumedInstanceIds, events[1].primaryId));
        REQUIRE(state.roster.size() == 1);
        CHECK(state.roster.begin()->second.star == 3);
    }
}

TEST_CASE("shop ranks preserve unaffected slots and redistribute exhausted tiers", "[chess][management][shop]")
{
    ChessGameContentData data;
    data.balance.shopSlotCount = 6;
    data.balance.shopWeights[0] = {19, 24, 25, 25, 7};
    for (int id : {11, 12, 10, 20, 30, 40, 50})
    {
        ChessRoleDefinition role;
        role.ID = id;
        role.Cost = id / 10;
        data.roles.emplace(id, role);
        data.poolRoleIds.push_back(id);
    }
    const ChessGameContent content(std::move(data));
    ChessSessionState baseline, filtered;
    SECTION("one member of a tier") { filtered.bannedRoleIds = {10}; }
    SECTION("all five-cost roles") { filtered.bannedRoleIds = {50}; }
    SECTION("all four-cost roles") { filtered.bannedRoleIds = {40}; }
    SECTION("both top tiers") { filtered.bannedRoleIds = {40, 50}; }
    SECTION("only one role remains") { filtered.bannedRoleIds = {11, 12, 20, 30, 40, 50}; }
    SECTION("no candidates") { filtered.bannedRoleIds = {10, 11, 12, 20, 30, 40, 50}; }

    const auto odds = queryChessShopOdds(filtered, content, 0);
    const auto& weights = content.balance().shopWeights[0];
    int total{};
    for (int tier = 1; tier <= 5; ++tier)
        if (std::ranges::any_of(content.poolRoleIds(), [&](int id) {
                return id / 10 == tier && !filtered.bannedRoleIds.contains(id);
            }))
            total += weights[tier - 1];
    REQUIRE(odds.totalEffectiveWeight == total);
    ChessRunRandom a(1234), b(1234);
    std::array<int, 5> counts{};
    std::array<int, 3> firstTier{};
    constexpr int rolls = 1000;
    for (int roll = 0; roll < rolls; ++roll)
    {
        // Compare the effect of bans with identical purchase histories.
        baseline.shop.clear();
        filtered.shop.clear();
        ChessManagementRules::refreshShop(baseline, content, a);
        ChessManagementRules::refreshShop(filtered, content, b);
        REQUIRE(filtered.shop.size() == (total ? 6 : 0));
        for (std::size_t i = 0; i < filtered.shop.size(); ++i)
        {
            const auto& slot = filtered.shop[i];
            ++counts[slot.tier - 1];
            if (slot.tier == 1) ++firstTier[slot.roleId - 10];
            REQUIRE_FALSE(filtered.bannedRoleIds.contains(slot.roleId));
            if (!filtered.bannedRoleIds.contains(baseline.shop[i].roleId))
                REQUIRE(slot == baseline.shop[i]);
        }
    }
    CHECK(a.state() == b.state());
    CHECK(b.streamState(ChessRngStream::Shop).rawDrawCount == rolls * 12);
    for (int id : odds.tiers.front().availableRoleIds)
        CHECK(std::abs(double(firstTier[id - 10]) / counts[0] - 1.0 / odds.tiers.front().availableRoleIds.size()) < 0.05);
    for (int i = 0; i < 5; ++i)
    {
        const auto& tier = odds.tiers[i];
        CHECK(tier.probability == (tier.availableRoleIds.empty() ? 0.0 : double(weights[i]) / total));
        CHECK(std::abs(double(counts[i]) / (6 * rolls) - tier.probability) < 0.03);
    }
}

TEST_CASE("shop avoids skipped roles within each tier without shifting tier rolls", "[chess][management][shop]")
{
    ChessGameContentData data;
    data.balance.shopSlotCount = 6;
    data.balance.shopWeights[0] = {20, 20, 20, 20, 20};
    for (int id : {10, 11, 20, 21, 30, 31, 40, 41, 50, 51})
    {
        ChessRoleDefinition role;
        role.ID = id;
        role.Cost = id / 10;
        data.roles.emplace(id, role);
        data.poolRoleIds.push_back(id);
    }
    const ChessGameContent content(std::move(data));
    ChessSessionState skipped, bought;
    skipped.shop = {{10, 1}, {20, 2}, {30, 3}, {40, 4}, {50, 5}, {-1, 1}};
    const auto odds = queryChessShopOdds(skipped, content, 0);
    for (int tier = 1; tier <= 4; ++tier)
        CHECK(odds.tiers[tier - 1].availableRoleIds == std::vector<int>{tier * 10 + 1});
    CHECK(odds.tiers[4].availableRoleIds == std::vector<int>{50, 51});

    ChessRunRandom a(71), b(71);
    for (int roll = 0; roll < 100; ++roll)
    {
        const auto previous = skipped.shop;
        bought.shop.clear();
        ChessManagementRules::refreshShop(skipped, content, a);
        ChessManagementRules::refreshShop(bought, content, b);
        REQUIRE(skipped.shop.size() == 6);
        REQUIRE(bought.shop.size() == 6);
        for (int i = 0; i < 6; ++i)
        {
            const auto& slot = skipped.shop[i];
            REQUIRE(slot.tier == bought.shop[i].tier);
            const auto offered = [&](int id) {
                return std::ranges::contains(previous, id, &ChessSessionShopSlot::roleId);
            };
            const int first = slot.tier * 10;
            if (slot.tier == 5 || offered(first) == offered(first + 1))
                CHECK(slot == bought.shop[i]);
            else
                CHECK_FALSE(offered(slot.roleId));
        }
    }
    CHECK(a.state() == b.state());
}

TEST_CASE("repeat fallback retains only eligible roles and respects unbought duplicates", "[chess][shop]")
{
    auto data = configuredMapChoiceData();
    data.poolRoleIds.push_back(30);
    const ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.shop = {{10, 1}, {10, 1}, {30, 1}};
    const auto candidates = [&] { return ChessManagementRules::shopCandidatesForTier(state, content, 1); };
    CHECK(candidates() == std::vector<int>{10, 30});
    state.shop[2].roleId = -1;
    state.shop[0].roleId = -1;
    CHECK(candidates() == std::vector<int>{30});
    state.bannedRoleIds.insert(30);
    CHECK(candidates() == std::vector<int>{10});
    state.bannedRoleIds.clear();
    state.roster.emplace(1, ChessSessionPiece{1, 30, 3});
    CHECK(candidates() == std::vector<int>{10});
    state.continuedShopRoleIds.insert(30);
    CHECK(candidates() == std::vector<int>{30});
    state.shop[1].roleId = -1;
    CHECK(candidates() == std::vector<int>{10, 30});
}

TEST_CASE("shop repeats its sole eligible role but never falls back to an excluded or zero-weight tier", "[chess][shop]")
{
    const ChessGameContent content(configuredMapChoiceData());
    ChessSessionState state;
    ChessRunRandom random(17);
    ChessManagementRules::initializeShop(state, content, random);
    const auto initial = state.shop;
    REQUIRE(initial.size() == 3);
    ChessManagementRules::refreshShop(state, content, random);
    CHECK(state.shop == initial);
    state.roster.emplace(1, ChessSessionPiece{1, 10, 3});
    const auto odds = queryChessShopOdds(state, content, 0);
    CHECK(odds.totalEffectiveWeight == 0);
    CHECK(odds.tiers[1].availableRoleIds == std::vector<int>{20});
    CHECK(odds.tiers[1].probability == 0.0);
    ChessManagementRules::refreshShop(state, content, random);
    CHECK(state.shop.empty());
    CHECK(random.streamState(ChessRngStream::Shop).rawDrawCount == 18);
    std::vector<ChessSemanticEvent> events;
    ChessManagementRules::apply(state, content, random,
        {.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 10}, events);
    ChessManagementRules::refreshShop(state, content, random);
    CHECK(state.shop == initial);
}

TEST_CASE("legendary shop disabled state and exact tier are config driven", "[chess][management][equipment][config]")
{
    ChessGameContentData data;
    data.balance.legendaryShop.unlockFight = 0;
    data.balance.legendaryShop.price = 4;
    data.equipment = {{400, 4, 0}, {500, 5, 0}};
    ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.money = 10;
    ChessAction buy;
    buy.type = ChessActionType::BuyLegendaryEquipment;
    buy.itemId = 400;
    CHECK(ChessManagementRules::validate(state, content, buy) == ChessRuleErrorCode::LegendaryShopLocked);

    auto enabledData = ChessGameContentData{};
    enabledData.balance.legendaryShop.unlockFight = 1;
    enabledData.balance.legendaryShop.price = 4;
    enabledData.equipment = {{400, 4, 0}, {500, 5, 0}};
    ChessGameContent enabled(std::move(enabledData));
    state.fight = 1;
    buy.itemId = 500;
    CHECK(ChessManagementRules::validate(state, enabled, buy) == ChessRuleErrorCode::InvalidEquipment);
    buy.itemId = 400;
    CHECK(ChessManagementRules::validate(state, enabled, buy) == ChessRuleErrorCode::None);
}

TEST_CASE("experience purchase and selling use configured economy", "[chess][session][management]")
{
    ChessGameSession session(managementContent(), 15);
    REQUIRE(session.submitAndDrain(buySlot(0)).accepted);
    const int pieceId = session.state().roster.begin()->first;

    ChessAction buyExp;
    buyExp.type = ChessActionType::BuyExp;
    REQUIRE(session.submitAndDrain(buyExp).accepted);
    CHECK(session.state().level == 1);
    CHECK(session.state().experience == 1);

    ChessAction sell;
    sell.type = ChessActionType::SellChess;
    sell.chessInstanceId = pieceId;
    REQUIRE(session.submitAndDrain(sell).accepted);
    CHECK(session.state().roster.empty());
    CHECK(session.state().money == 95);
}

TEST_CASE("shop continuation affects only the selected completed role", "[chess][management][shop][ban-three-star]")
{
    auto data = configuredMapChoiceData();
    data.poolRoleIds.push_back(30);
    data.balance.banBaseCount = 1;
    const ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.seenRoleIds.insert(10);
    state.roster.emplace(1, ChessSessionPiece{1, 10, 3});
    state.roster.emplace(2, ChessSessionPiece{2, 20, 4});
    state.roster.emplace(3, ChessSessionPiece{3, 10, 3});
    state.roster.emplace(4, ChessSessionPiece{4, 30, 2});
    ChessRunRandom random(7);
    std::vector<ChessSemanticEvent> events;
    const auto apply = [&](ChessAction action) {
        ChessManagementRules::apply(state, content, random, action, events);
    };
    const auto candidates = [&] { return ChessManagementRules::shopCandidatesForTier(state, content, 1); };
    const ChessAction allow{.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 10};
    CHECK(candidates() == std::vector<int>{30});
    CHECK(ChessManagementRules::validate(state, content,
        {.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 30}) == ChessRuleErrorCode::ShopContinuationUnavailable);
    apply(allow);
    CHECK(candidates() == std::vector<int>{10, 30});
    CHECK(ChessManagementRules::shopCandidatesForTier(state, content, 2).empty());
    apply({.type = ChessActionType::SetContinueShopRole, .value = true, .roleId = 20});
    CHECK(ChessManagementRules::shopCandidatesForTier(state, content, 2) == std::vector<int>{20});
    apply({.type = ChessActionType::SetContinueShopRole, .value = false, .roleId = 20});
    CHECK(state.bannedRoleIds.empty());
    apply({.type = ChessActionType::SellChess, .chessInstanceId = 1});
    CHECK(state.continuedShopRoleIds.contains(10));
    SECTION("selling last completed copy clears the exception")
    {
        apply({.type = ChessActionType::SellChess, .chessInstanceId = 3});
        CHECK(state.continuedShopRoleIds.empty());
        CHECK(candidates() == std::vector<int>{10, 30});
    }
    SECTION("permanent ban overrides continuation")
    {
        apply({.type = ChessActionType::AddBan, .roleId = 10});
        CHECK(state.continuedShopRoleIds.empty());
        CHECK(ChessManagementRules::validate(state, content, allow) == ChessRuleErrorCode::RoleAlreadyBanned);
        CHECK(candidates() == std::vector<int>{30});
    }
}

TEST_CASE("shop continuation is RNG neutral and survives replay and checkpoint", "[chess][session][shop][ban-three-star]")
{
    const auto content = managementContent();
    ChessGameSession session(content, 42);
    for (int i = 0; i < 9; ++i)
    {
        if (i == 5) REQUIRE(session.submitAndDrain({ChessActionType::RefreshShop}).accepted);
        REQUIRE(session.submitAndDrain({.type = ChessActionType::BuyShopSlot, .shopSlot = i % 5}).accepted);
    }
    const auto before = session.random().state();
    const auto offers = session.state().shop;
    for (bool enabled : {true, false, true})
    {
        REQUIRE(session.submitAndDrain({.type = ChessActionType::SetContinueShopRole, .value = enabled, .roleId = 10}).accepted);
        CHECK(session.state().continuedShopRoleIds.contains(10) == enabled);
        CHECK(session.state().shop == offers);
        CHECK(session.random().state() == before);
    }
    const auto exported = session.exportReplay();
    REQUIRE(exported);
    ChessReplayJsonError error;
    const auto parsed = parseChessReplayJsonl(serializeChessReplayJsonl(*exported), error);
    REQUIRE(parsed);
    CHECK(*parsed == *exported);
    CHECK(ChessReplayVerifier::audit(content, *parsed).verification.valid);
    const auto saved = ChessSessionCheckpoint::capture(session, 1).serializeJson();
    ChessCheckpointError loadError{};
    const auto loaded = ChessSessionCheckpoint::parseJson(saved, loadError);
    REQUIRE(loaded);
    ChessGameSession restored(content, 1);
    REQUIRE(loaded->restore(restored) == ChessCheckpointError::None);
    CHECK(restored.state().continuedShopRoleIds.contains(10));
    REQUIRE(restored.submitAndDrain({ChessActionType::RefreshShop}).accepted);
    REQUIRE(restored.state().shop.size() == 5);
    CHECK(restored.state().shop[4].roleId == 10);
    auto invalid = *loaded;
    invalid.state.bannedRoleIds.insert(10);
    CHECK(invalid.restore(restored) == ChessCheckpointError::UnrepresentableSnapshot);
}
