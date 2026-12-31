#include "BattleMovementTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

TEST_CASE("BattleMovement_MovementConfig_DerivesSharedGeometry", "[battle][core]")
{
    auto config = testConfig();
    CHECK(config.engagementDeadband == 18.0);
    CHECK(config.engagementArriveDistance == 27.0);
    CHECK(config.meleeAttackReach == 108.0);
    CHECK(config.meleeLocalTargetRadius == 171.0);
    CHECK(config.bodyRadius == 54.0);
    CHECK(config.movementDashDistanceMultiplier == 2.0);
}

TEST_CASE("Melee retargeting forgets the old opponent's detour side", "[battle][movement]")
{
    auto world = worldWith({
        unit(1, 0, {100, 100}),
        unit(2, 0, {160, 100}),
        unit(3, 1, {460, 100}),
        unit(4, 1, {260, 100}),
    });
    world.units[0].agent.targetId = 3;
    for (auto& other : world.units)
        if (other.id != 1) other.speed = 0;

    const auto fresh = previewMovement(world).at(1);
    REQUIRE(fresh.agent.targetId == 4);
    REQUIRE(fresh.action == MovementAction::Move);
    REQUIRE(fresh.motion.velocity.y != 0);
    for (int side : {-1, 1})
    {
        world.units[0].agent.detourSide = side;
        world.units[0].agent.detourExpiresFrame = 8;
        const auto tick = previewMovement(world);
        const auto& step = tick.at(1);
        CHECK(step.agent.targetId == 4);
        CHECK(step.motion.position.x == fresh.motion.position.x);
        CHECK(step.motion.position.y == fresh.motion.position.y);
    }
}

TEST_CASE("BattleMovement_Skirmish_OnlyStepsInSingletonTeamFights", "[battle][core][skirmish]")
{
    auto world = worldWith({
        unit(0, 0, { 100, 100, 0 }),
        unit(1, 1, { 190, 100, 0 }),
    });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    bool shouldStep = true;
    SECTION("duel") {}
    SECTION("one against many") { world.units.push_back(unit(2, 1, { 400, 400, 0 })); }
    SECTION("many against one") { world.units.push_back(unit(2, 0, { 400, 400, 0 })); }
    SECTION("full teams")
    {
        world.units.push_back(unit(2, 0, { 400, 400, 0 }));
        world.units.push_back(unit(3, 1, { 500, 400, 0 }));
        shouldStep = false;
    }
    const auto decision = previewMovement(world).at(0);
    CHECK(decision.action == (shouldStep ? MovementAction::Move : MovementAction::AttackReady));
    if (shouldStep)
    {
        CHECK(decision.motion.position.x < world.units[0].motion.position.x);
        CHECK(decision.motion.position.y != world.units[0].motion.position.y);
        CHECK(pointDistance(decision.motion.position, world.units[0].motion.position) <= world.units[0].speed + 0.001);
        CHECK(decision.motion.movementDashFrames == 0);
    }
}

TEST_CASE("BattleMovement_Skirmish_PreservesAttackAndMovementPriorities", "[battle][core][skirmish]")
{
    auto world = worldWith({ unit(0, 0, { 100, 100, 0 }), unit(1, 1, { 190, 100, 0 }) });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    SECTION("attack ready") { world.units[0].canAttack = true; }
    SECTION("busy or incapacitated") { world.units[0].canRepositionDuringCooldown = false; }
    SECTION("stationary") { world.units[0].speed = 0; }
    SECTION("airborne") { world.units[0].motion.position.z = 1; }
    SECTION("taxue") { world.units[0].taXue = true; }
    SECTION("knockback") { world.units[0].motion.knockbackFrames = 3; }
    SECTION("knockback control") { world.units[0].motion.knockbackControlFrames = 3; }
    SECTION("post dash retreat") { world.units[0].motion.postDashRetreatFrames = 3; }
    const auto decision = previewMovement(world).at(0);
    CHECK(decision.action != MovementAction::Move);
    CHECK(decision.motion.position.x == world.units[0].motion.position.x);
    CHECK(decision.motion.position.y == world.units[0].motion.position.y);
}

TEST_CASE("BattleMovement_Skirmish_BlockedRetreatHoldsInsteadOfDashing", "[battle][core][skirmish]")
{
    auto world = worldWith({ unit(0, 0, { 100, 100, 0 }), unit(1, 1, { 190, 100, 0 }) });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    SECTION("walls")
    {
        world.terrain.cells = {
            { { 100, 100, 0 }, true },
            { { 96, 96, 0 }, false },
            { { 100, 95, 0 }, false },
            { { 100, 105, 0 }, false },
            { { 190, 100, 0 }, true },
        };
    }
    SECTION("units")
    {
        for (int index = 0; index < 8; ++index)
        {
            world.units.push_back(unit(index + 2, 1,
                Pointf{ 100, 100, 0 } + rotateBattlePoint({ 55, 0, 0 }, BattlePi * index / 4.0)));
            world.units.back().speed = 0;
        }
    }
    const auto decision = previewMovement(world).at(0);
    CHECK(decision.action == MovementAction::AttackReady);
    CHECK(decision.motion.position.x == 100);
    CHECK(decision.motion.position.y == 100);
}

TEST_CASE("BattleMovement_Skirmish_ProducesBoundedPursuitWithPauses", "[battle][core][skirmish]")
{
    auto world = worldWith({ unit(0, 0, { 100, 100, 0 }), unit(1, 1, { 190, 100, 0 }) });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    int retreatFrames = 0;
    int pursuitFrames = 0;
    int holdFrames = 0;
    for (int frame = 0; frame < 216; ++frame)
    {
        world.tick();
        const auto& step = world.at(0);
        if (step.action == MovementAction::Move) ++retreatFrames;
        if (step.action == MovementAction::AttackReady) ++holdFrames;
        if (world.at(1).action == MovementAction::Move) ++pursuitFrames;
        CHECK(step.action != MovementAction::Dash);
        CHECK(battleDistance2d(world.units[0].motion.position, world.units[1].motion.position)
            <= world.config.meleeAttackReach + world.config.tileWidth);
    }
    CHECK(retreatFrames > 0);
    CHECK(pursuitFrames > 0);
    CHECK(holdFrames > retreatFrames * 3);
    world.units[0].canAttack = true;
    world.units[1].motion.position = world.units[0].motion.position + Pointf{ 90, 0, 0 };
    CHECK(previewMovement(world).at(0).action == MovementAction::AttackReady);
}

TEST_CASE("BattleMovement_Skirmish_RangedHoldsEveryOtherWindow", "[battle][core][skirmish]")
{
    auto world = worldWith({
        unit(0, 0, { 200, 200, 0 }, CombatStyle::Ranged),
        unit(1, 1, { 410, 200, 0 }),
    });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    for (int frame : {0, 9, 10, 56, 65, 111, 112, 121, 122, 144, 168, 177, 224})
    {
        world.frame = frame;
        const auto step = previewMovement(world).at(0);
        CHECK(step.action == (frame % 112 < 10 ? MovementAction::Move : MovementAction::AttackReady));
    }
    world.units[0] = unit(0, 0, { 320, 200, 0 });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    world.frame = 72;
    CHECK(previewMovement(world).at(0).action == MovementAction::Move);
}

TEST_CASE("BattleMovement_Skirmish_RangedStepStaysWithinAttackRange", "[battle][core][skirmish]")
{
    auto world = worldWith({
        unit(0, 0, { 100, 100, 0 }, CombatStyle::Ranged),
        unit(1, 1, { 490, 100, 0 }),
    });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    world.units[1].speed = 0;
    auto run = runMovementPlanForFrames(world, 216);
    CHECK(run.world.units[0].motion.position.y != world.units[0].motion.position.y);
    CHECK(battleDistance2d(run.world.units[0].motion.position, run.world.units[1].motion.position) <= world.units[0].reach);
    CHECK(run.stats.at(0).dashCount == 0);
    CHECK(run.stats.at(0).attackReadyFrames > 150);
}

TEST_CASE("BattleMovement_PlannedDash_UsesSpeedScaledDistanceForNormalUnits", "[battle][core]")
{
    auto world = worldWith({
        unit(1, 0, { 100, 100, 0 }),
        unit(2, 1, { 600, 100, 0 }),
    });

    auto result = previewMovement(world);
    auto decision = result.at(1);
    CHECK(decision.action == MovementAction::Dash);
    CHECK(decision.motion.velocity.norm() * world.config.dashFrames == Catch::Approx(50.0));
    CHECK(decision.motion.movementDashFrames == world.config.dashFrames);
    CHECK(decision.motion.movementDashCooldown == world.config.dashCooldownFrames);
}

TEST_CASE("BattleMovement_PlannedDash_CrossesUnitsButNeedsClearLandingAndTerrain", "[battle][core]")
{
    auto world = worldWith({
        unit(1, 0, { 100, 100, 0 }),
        unit(2, 0, { 160, 100, 0 }),
        unit(3, 1, { 600, 100, 0 }),
    });
    world.units[1].speed = 0.0;

    auto occupied = previewMovement(world);
    CHECK(occupied.at(1).action == MovementAction::Move);
    world.units[0].speed = 12.0;
    auto openResult = previewMovement(world);
    CHECK(openResult.at(1).action == MovementAction::Dash);

    auto blockedWorld = world;
    blockedWorld.terrain.cells = {
        { { 100, 100, 0 }, true },
        { { 125, 100, 0 }, false },
        { { 150, 100, 0 }, false },
        { { 180, 100, 0 }, true },
    };

    auto blockedResult = previewMovement(blockedWorld);
    CHECK(blockedResult.at(1).action != MovementAction::Dash);
}

TEST_CASE("Ta Xue separates overlapping allies during recovery without closing the gap", "[battle][movement]")
{
    auto world = worldWith({unit(1, 0, {100, 100}), unit(2, 0, {100, 100}), unit(3, 1, {190, 100})});
    for (int i : {0, 1})
    {
        auto& fighter = world.units[i];
        fighter.taXue = fighter.closeSlide = true;
        fighter.canAttack = false;
        fighter.canRepositionDuringCooldown = true;
    }
    world.units[2].immobilized = true;
    SECTION("in reach") {}
    SECTION("waiting within one slide of reach") { world.units[2].motion.position.x = 300; }
    SECTION("ready fighters strike in place")
    {
        world.units[0].canAttack = true;
        world.units[0].canRepositionDuringCooldown = false;
        const auto step = previewMovement(world).at(1);
        CHECK(step.action == MovementAction::AttackReady);
        CHECK(step.motion.position.x == 100);
        CHECK(step.motion.position.y == 100);
        return;
    }
    const auto tick = previewMovement(world);
    CHECK(pointDistance(tick.at(1).motion.position, tick.at(2).motion.position) > 0);
    for (int id : {1, 2})
    {
        const auto& fighter = tick.at(id);
        CHECK(fighter.action != MovementAction::Dash);
        CHECK(pointDistance(fighter.motion.position, tick.at(3).motion.position)
            >= pointDistance(world.at(id).motion.position, world.at(3).motion.position));
    }
}

TEST_CASE("Ranged Ta Xue slides around an in-range target only after release", "[battle][movement][taxue]")
{
    auto world = worldWith({unit(1, 0, {100, 100}, CombatStyle::Ranged), unit(2, 1, {500, 100})});
    auto& shooter = world.units.front();
    auto& target = world.units.back();
    target.immobilized = true;
    shooter.taXue = true;
    shooter.canAttack = false;
    shooter.retreat = true;
    shooter.retreatWithin = shooter.reach * 0.65;
    SECTION("at maximum range") {}
    SECTION("outside the retreat threshold") { target.motion.position.x = 370; }
    SECTION("at the threshold the shooter still retreats")
    {
        target.motion.position.x = 360;
        world.tick();
        REQUIRE(shooter.action == MovementAction::Dash);
        CHECK(shooter.motion.velocity.x < 0);
        return;
    }
    SECTION("no release")
    {
        shooter.retreat = false;
        world.tick();
        CHECK(shooter.action == MovementAction::Hold);
        return;
    }
    SECTION("dash cooldown")
    {
        shooter.motion.movementDashCooldown = 3;
        world.tick();
        CHECK(shooter.action == MovementAction::Hold);
        return;
    }
    SECTION("terrain blocks the preferred side")
    {
        const float side = previewMovement(world).at(1).motion.velocity.y;
        REQUIRE(side != 0);
        const float sign = side > 0 ? 1.f : -1.f;
        world.terrain.cells = {
            {{100, 100}, true}, {{100, 100 + sign * 36}, false},
            {{120, 100 - sign * 72}, true}, {{150, 100 - sign * 144}, true},
        };
        world.tick();
        REQUIRE(shooter.action == MovementAction::Dash);
        CHECK(shooter.motion.velocity.y * side < 0);
        return;
    }
    world.tick();
    REQUIRE(shooter.action == MovementAction::Dash);
    CHECK(std::abs(shooter.motion.velocity.y) > std::abs(shooter.motion.velocity.x));
    const auto landing = shooter.motion.position + shooter.motion.velocity * world.config.dashFrames;
    CHECK(pointDistance(landing, target.motion.position) <= shooter.reach);
    CHECK(pointDistance(landing, target.motion.position) > shooter.retreatWithin);
}

TEST_CASE("BattleMovement_TaXue_AllowsLongDash", "[battle][core]")
{
    auto chaser = unit(1, 0, { 100, 100, 0 });
    chaser.taXue = true;
    auto world = worldWith({
        chaser,
        unit(2, 1, { 600, 100, 0 }),
    });

    auto result = previewMovement(world);
    auto decision = result.at(1);
    CHECK(decision.action == MovementAction::Dash);
    CHECK(decision.motion.velocity.norm() * world.config.dashFrames == Catch::Approx(world.config.maxDashDistance));
}

TEST_CASE("BattleMovement_RangedHold_DoesNotBackIntoOccupiedRingWhenInRange", "[battle][core]")
{
    auto ranged = unit(1, 0, { 100, 100, 0 }, CombatStyle::Ranged);
    ranged.canAttack = false;
    auto world = worldWith({
        ranged,
        unit(2, 0, { 45, 100, 0 }),
        unit(3, 1, { 300, 100, 0 }),
    });

    auto result = previewMovement(world);
    auto decision = result.at(1);
    CHECK(decision.action == MovementAction::AttackReady);
    CHECK(world.units[0].motion.position.x == 100.0f);
    CHECK(decision.motion.velocity.norm() == 0.0f);
}

TEST_CASE("BattleMovement_MeleeOutsideReach_MovesInsteadOfReportingReady", "[battle][core]")
{
    auto world = worldWith({
        unit(1, 0, { 100, 100, 0 }),
        unit(2, 1, { 260, 100, 0 }),
    });

    auto result = previewMovement(world);
    CHECK(result.at(1).action == MovementAction::Move);
}

TEST_CASE("Ranged pursuit steps sideways past an ally or reports the ally in a tight passage", "[battle][movement]")
{
    auto world = worldWith({
        unit(1, 0, {100, 100}, CombatStyle::Ranged),
        unit(2, 0, {154, 100}),
        unit(3, 1, {540, 100}),
    });
    world.units[0].motion.movementDashCooldown = 50;
    world.units[1].motion.knockbackControlFrames = 1;
    world.units[2].speed = 0;

    SECTION("there is room to flank")
    {
        const auto result = previewMovement(world);
        const auto& step = result.at(1);
        REQUIRE(step.action == MovementAction::Move);
        CHECK(std::abs(step.motion.velocity.y) > 4.9f);
        REQUIRE(result.at(2).agent.yieldRequest);
        CHECK(result.at(2).agent.yieldRequest->requesterUnitId == 1);
    }
    SECTION("the last sidestep hits a wall")
    {
        world.terrain.cells = {
            {{100, 100}, true}, {{100, 94}, false}, {{100, 106}, false},
            {{130, 100}, true}, {{160, 100}, true},
        };
        const auto result = previewMovement(world);
        const auto& step = result.at(1);
        CHECK(step.action == MovementAction::Hold);
        CHECK(step.blockReason == MoveBlockReason::Ally);
        CHECK(step.agent.slotSwitchCooldownRemaining > 0);
    }
}

TEST_CASE("BattleMovement_SlotSwitchCooldown_BoundsRepeatedReplans", "[battle][core]")
{
    auto world = worldWith({
        unit(1, 0, { 100, 100, 0 }),
        unit(2, 0, { 125, 100, 0 }),
        unit(3, 1, { 500, 100, 0 }),
    });
    world.units[0].motion.movementDashCooldown = 999;
    world.units[0].speed = 0.0;

    auto firstRun = runMovementPlanForFrames(world, 1);
    const auto reason = firstRun.world.at(1).blockReason;
    CHECK((reason == MoveBlockReason::Ally || reason == MoveBlockReason::Reservation));
    CHECK(firstRun.world.units[0].agent.slotSwitchCooldownRemaining > 0);
    const int slotAfterFirst = firstRun.world.units[0].agent.assignedSlot;

    auto secondRun = runMovementPlanForFrames(firstRun.world, 1);
    CHECK(secondRun.world.units[0].agent.assignedSlot == slotAfterFirst);
    CHECK(secondRun.world.units[0].agent.slotSwitchCooldownRemaining < firstRun.world.units[0].agent.slotSwitchCooldownRemaining);
}
