#include "battle/BattleRescueRepositionSystem.h"
#include "BattleCoreTestHelpers.h"
#include "ChessVfxIds.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{

BattleRescueCellSnapshot rescueCellLocal(int x, int y, bool occupied = false)
{
    return { x, y, true, occupied, occupied ? 99 : -1, { static_cast<float>(x * 10), static_cast<float>(y * 10), 0.0f } };
}

}  // namespace

TEST_CASE("Protection excludes disconnected terrain, clones and dead pullers", "[battle][rescue_reposition]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(10, 1, 20),
        runtimeUnitSnapshot(11, 1, 100),
        runtimeUnitSnapshot(12, 1, 0),
        runtimeUnitSnapshot(13, 1, 100),
    });
    state.units.require(10).grid = { 5, 5 };
    for (int id : { 11, 12, 13 }) state.units.require(id).rescue.forcePullProtectRemaining = 1;
    state.units.require(11).grid = { 2, 2 };
    state.units.require(12).grid = { 7, 7 };
    state.units.require(13).grid = { 7, 7 };
    state.units.require(13).cloneSourceUnitId = 11;
    BattleRescueRepositionSystem reposition({
        rescueCellLocal(2, 2, true), rescueCellLocal(2, 3), rescueCellLocal(3, 2, true),
        rescueCellLocal(5, 5), rescueCellLocal(7, 7), rescueCellLocal(7, 8),
    });
    const auto move = reposition.destination(state.units, 10, BattleRescuePullMode::Protect);
    REQUIRE(move);
    CHECK(move->pullerUnitId == 11);
    CHECK(move->destinationCell.x == 2);
    CHECK(move->destinationCell.y == 3);
}

TEST_CASE("BattleRescueReposition_UpdatesOccupancyAndReachabilityBetweenAttempts", "[battle][rescue_reposition][unit]")
{
    BattleRescueRepositionSystem reposition({
        rescueCellLocal(0, 0),
        { 1, 0, false, false, -1, { 10, 0 } },
        rescueCellLocal(0, 1),
        rescueCellLocal(2, 0),
        rescueCellLocal(2, 1),
    });
    auto state = testBattle({
        runtimeUnitSnapshot(10, 1, 20),
        runtimeUnitSnapshot(11, 0, 20),
        runtimeUnitSnapshot(20, 1, 20),
    });
    state.units.require(11).grid = { 1, 0 };
    auto& other = state.units.require(20);
    other.grid = { 2, 0 };

    const auto adjacent = [&] {
        return reposition.destination(state.units, 10, BattleRescuePullMode::Execute, 11);
    };
    const auto first = adjacent();
    REQUIRE(first);
    CHECK(first->destinationCell.x == 2);
    CHECK(first->destinationCell.y == 1);

    other.grid = { 2, 1 };
    const auto second = adjacent();
    REQUIRE(second);
    CHECK(second->destinationCell.x == 2);
    CHECK(second->destinationCell.y == 0);

    other.cloneSourceUnitId = 10;
    CHECK_FALSE(adjacent());
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_RunsProtectRescueInsideDamageLifecycle", "[battle][core][breakthrough]")
{
    auto state = rescueDamageFrameState(50, 30);

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    CHECK(state.units.require(1).motion.position.x == Catch::Approx(2.0f * SceneTileWidth));
    CHECK(state.units.require(1).motion.position.y == Catch::Approx(3.0f * SceneTileWidth));
    CHECK(hasHealLogEvent(result, 1));
    CHECK(state.units.require(1).vitals.hp == 30);
    CHECK(state.units.require(1).invincible == 10);
    CHECK(state.units.require(2).rescue.forcePullProtectRemaining == 0);
}

TEST_CASE("Protection moves a unit and grants invincibility even when its minimum heal is blocked", "[battle][rescue_reposition][heal]")
{
    auto state = rescueDamageFrameState(3, 2);
    auto& pulled = state.units.require(1);
    pulled.vitals.maxHp = 5;
    int expectedHp = 2;
    SECTION("A positive fraction of a hit point rounds up to one") {}
    SECTION("Cold poison blocks healing, including the minimum")
    {
        ApplyStatusAction poison;
        poison.status = BattleStatusKind::ColdPoison;
        pulled.status.statuses.push_back(boundStatusBehaviorContribution(
            poison.status, catalogStatusBehavior(poison.status), 0, 10));
        expectedHp = 1;
    }

    runBattleFrame(state);
    CHECK(pulled.vitals.hp == expectedHp);
    CHECK(pulled.invincible == 10);
    const auto destination = state.gridTransform.toGrid({ 2 * SceneTileWidth, 3 * SceneTileWidth });
    CHECK(pulled.grid.x == destination.x);
    CHECK(pulled.grid.y == destination.y);
    CHECK(state.units.require(2).rescue.forcePullProtectRemaining == 0);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_RunsExecuteRescueAndQueuesCounterAttackInsideDamageLifecycle", "[battle][core][breakthrough]")
{
    auto state = rescueDamageFrameState(20, 10);
    state.units.require(2).rescue.forcePullProtectRemaining = 0;
    state.units.require(0).rescue.forcePullExecuteRemaining = 2;
    state.units.require(0).grid = { 10, 10 };
    state.units.require(1).grid = { 5, 5 };
    state.rescue.reposition = BattleRescueRepositionSystem({
        rescueCell(9, 10),
        rescueCell(10, 9),
        rescueCell(10, 10),
    });

    auto result = runBattleFrame(state);

    CHECK(state.units.require(1).motion.position.x == Catch::Approx(9.0f * SceneTileWidth));
    CHECK(state.units.require(1).motion.position.y == Catch::Approx(10.0f * SceneTileWidth));
    CHECK(state.units.require(0).rescue.forcePullExecuteRemaining == 1);
    REQUIRE(state.pending.attacks.size() == 1);
    const auto& counter = state.pending.attacks.front();
    CHECK(counter.initial.attackSourceUnitId == 0);
    CHECK(counter.initial.preferredTargetUnitId == 1);
    CHECK(counter.initial.skillId == 1);
    CHECK(counter.initial.visualEffectId == KysChess::VFX_RESCUE_COUNTER);
    REQUIRE(counter.provenance.cast.valid());
    CHECK(counter.provenance.cast.origin == CastOriginKind::RescueCounter);
    CHECK(counter.provenance.cast.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK_FALSE(counter.provenance.cast.ultimate);
    CHECK(counter.provenance.origin == BattleAttackOriginKind::Initial);
    CHECK(counter.provenance.rootAttack);
    CHECK_FALSE(counter.provenance.mainProjectile);
    CHECK(counter.provenance.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK_FALSE(counter.provenance.parentAttackId);
    CHECK(counter.provenance.attackOrdinal == 0);
    CHECK(counter.castWork.valid());
    CHECK(state.castLifecycle.runtime(counter.provenance.cast.castId).outstandingWork == 1);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_DoesNotEmitRescueDeltaWithoutLegalCell", "[battle][core][breakthrough]")
{
    auto state = rescueDamageFrameState(50, 30);
    state.rescue.reposition = BattleRescueRepositionSystem({
        rescueCell(2, 3, false),
        rescueCell(5, 5),
    });

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    CHECK(state.units.require(2).rescue.forcePullProtectRemaining == 1);
    CHECK(state.units.require(1).motion.position.x == Catch::Approx(180.0f));
    CHECK(state.units.require(1).motion.position.y == Catch::Approx(180.0f));
    CHECK(state.units.require(1).vitals.hp == 20);
}
