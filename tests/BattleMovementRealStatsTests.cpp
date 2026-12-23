#include "battle/BattleMovement.h"
#include "battle/BattleMovementPhysics.h"
#include "BattleMovementTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

namespace
{

struct PinnedRoleMovement
{
    int roleId = -1;
    const char* name = "";
    double speed = 4.0;
    double reach = 137.5;
    CombatStyle style = CombatStyle::Melee;
    bool taXue = false;
};

const std::map<int, PinnedRoleMovement>& pinnedRoles()
{
    // Fixed movement profiles keep the cases independent of live balance changes.
    static const std::map<int, PinnedRoleMovement> roles = {
        { 1, { 1, "胡斐", 4.55, 137.5, CombatStyle::Melee, true } },
        { 4, { 4, "閻基", 4.10, 425.0, CombatStyle::Ranged, false } },
        { 5, { 5, "張三豐", 4.00, 137.5, CombatStyle::Melee, false } },
        { 29, { 29, "令狐沖", 4.35, 137.5, CombatStyle::Melee, false } },
        { 72, { 72, "田伯光", 4.30, 137.5, CombatStyle::Melee, false } },
        { 97, { 97, "楊過", 4.25, 137.5, CombatStyle::Melee, false } },
        { 114, { 114, "掃地老僧", 4.15, 137.5, CombatStyle::Melee, false } },
        { 116, { 116, "金輪法王", 4.05, 137.5, CombatStyle::Melee, false } },
        { 118, { 118, "鳩摩智", 4.00, 137.5, CombatStyle::Melee, false } },
        { 589, { 589, "胡一刀", 4.50, 137.5, CombatStyle::Melee, true } },
    };
    return roles;
}

struct PinnedUnitSpec
{
    int roleId = -1;
    int team = 0;
    Pointf position;
};

BattleTerrainGrid terrainRectangle(double minX, double minY, double maxX, double maxY)
{
    BattleTerrainGrid grid;
    for (double x = minX; x <= maxX; x += SceneTileWidth)
    {
        for (double y = minY; y <= maxY; y += SceneTileWidth)
        {
            grid.cells.push_back({ { static_cast<float>(x), static_cast<float>(y), 0 }, true });
        }
    }
    return grid;
}

Pointf isometricGridPosition(int coordCount, int x, int y)
{
    return {
        static_cast<float>((-y + x + coordCount) * SceneTileWidth),
        static_cast<float>((y + x) * SceneTileWidth),
        0.0f,
    };
}

BattleTerrainGrid isometricTerrainGrid(int coordCount)
{
    BattleTerrainGrid grid;
    grid.resize(coordCount);
    for (int x = 0; x < coordCount; ++x)
    {
        for (int y = 0; y < coordCount; ++y)
        {
            grid.setCell(x, y, isometricGridPosition(coordCount, x, y), true);
        }
    }
    return grid;
}

struct AsciiTerrainFixture
{
    BattleTerrainGrid terrain;
    Pointf rescuedPosition;
    std::vector<Pointf> enemyPositions;
    std::vector<Pointf> teammatePositions;
};

AsciiTerrainFixture narrowDefenseTerrain()
{
    const std::vector<std::string> rows = {
        "............##....#..##.#####.",
        "..............................",
        "...###########################",
        "...#########..................",
        "...########...................",
        "...#######....................",
        "#..#####.............T........",
        "#..####...E...................",
        "...####.......................",
        "...##................T........",
        "...##....E....................",
        "#..###........................",
        "#..###...............T........",
        "#..####.....E.................",
        "######........................",
        "#..#.....E...........T........",
        "#..#.................+....#...",
        "#..#..........E......+..#####.",
        "...#.................T.#####X.",
        "...#....E...E........+..#####.",
        "...#...............E.+..#####.",
        "...#...............E.T..#####.",
        "...###.............E.....###..",
        "...###....E...E..E.E......####",
        "...###....................#...",
        "...####...................#...",
        "...####...................##..",
        "...###....................##..",
        "...###....................##..",
        "...###....................###.",
    };

    AsciiTerrainFixture fixture;
    const int coordCount = static_cast<int>(rows.size());
    assert(static_cast<int>(rows.front().size()) == coordCount);
    fixture.terrain.resize(coordCount);
    for (int x = 0; x < coordCount; ++x)
    {
        for (int y = 0; y < coordCount; ++y)
        {
            const char tile = rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)];
            const Pointf position = isometricGridPosition(coordCount, x, y);
            fixture.terrain.setCell(x, y, position, tile != '#');
            if (tile == 'X')
            {
                fixture.rescuedPosition = position;
            }
            else if (tile == 'E')
            {
                fixture.enemyPositions.push_back(position);
            }
            else if (tile == 'T')
            {
                fixture.teammatePositions.push_back(position);
            }
        }
    }
    return fixture;
}

MovementWorld makeWorld(const std::vector<PinnedUnitSpec>& specs,
                           BattleTerrainGrid terrain = {})
{
    MovementWorld world;
    world.config = testConfig();
    world.terrain = std::move(terrain);

    for (size_t i = 0; i < specs.size(); ++i)
    {
        const auto& spec = specs[i];
        auto pinned = pinnedRoles().find(spec.roleId);
        REQUIRE(pinned != pinnedRoles().end());

        BattleMovementUnit unit;
        unit.id = static_cast<int>(i + 1);
        unit.team = spec.team;
        unit.motion.position = spec.position;
        unit.speed = pinned->second.speed;
        unit.reach = pinned->second.reach;
        unit.style = pinned->second.style;
        unit.taXue = pinned->second.taXue;
        world.units.push_back(unit);
    }
    return world;
}

}  // namespace

TEST_CASE("YanJi_AllyBlock_RecoversBeforeStall", "[battle][movement]")
{
    auto world = makeWorld({
        { 4, 0, { 100, 100, 0 } },
        { 72, 0, { 160, 100, 0 } },
        { 116, 1, { 520, 100, 0 } },
    });

    auto run = runMovementPlanForFrames(world, 240);
    auto stats = run.stats.at(1);
    CHECK(stats.consecutiveNoProgressFrames < 45);
    CHECK(stats.consecutiveAllyBlockedFrames < 12);
    CHECK((stats.dashCount > 0 || stats.slotSwitches > 0 || stats.attackReadyFrames > 0));
}

TEST_CASE("BattleMovementPhysicsSystem_SlidesAndTicksDashRuntime", "[battle][movement]")
{
    BattleMovementPhysicsState state;
    state.position = {10, 10, 0};
    state.velocity = {5, 2, 0};
    state.movementDashFrames = 1;
    state.movementDashCooldown = 3;
    BattleMovementState collision;
    collision.config.tileWidth = 1.0;
    collision.config.postDashSpreadFrames = 12;
    collision.terrain.resize(10);
    collision.terrain.setWalkable(8, 4, false);
    collision.terrain.setWalkable(9, 4, false);
    collision.terrain.setWalkable(6, 6, false);
    advanceMovementPhysics(state, collision, 0);

    CHECK(state.position.x == 15.0f);
    CHECK(state.position.y == 10.0f);
    CHECK(state.velocity.x == Catch::Approx(4.9));
    CHECK(state.velocity.y == 0.0f);
    CHECK(state.velocity.z == 0.0f);
    CHECK(state.acceleration.x == Catch::Approx(-0.1));
    CHECK(state.acceleration.y == 0.0f);
    CHECK(state.acceleration.z == -4.0f);
    CHECK(state.movementDashFrames == 0);
    CHECK(state.movementDashSpreadFrames == 12);
    CHECK(state.movementDashCooldown == 2);
}

TEST_CASE("SaoDi_MeleeJitter_DoesNotIdleHundredsOfFrames", "[battle][movement]")
{
    auto world = makeWorld({
        { 114, 0, { 100, 100, 0 } },
        { 5, 0, { 155, 110, 0 } },
        { 116, 1, { 500, 115, 0 } },
        { 118, 1, { 560, 140, 0 } },
    });

    auto run = runMovementPlanForFrames(world, 300);
    auto stats = run.stats.at(1);
    CHECK(stats.consecutiveNoProgressFrames < 60);
    CHECK(stats.directionReversalCount < 30);
    CHECK(stats.slotSwitches < 20);
    CHECK(stats.attackReadyFrames > 0);
}

TEST_CASE("HuFei_HuYiDao_TaXue_DashAttackStillHappens", "[battle][movement]")
{
    auto world = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 589, 0, { 110, 170, 0 } },
        { 116, 1, { 650, 120, 0 } },
    });

    auto run = runMovementPlanForFrames(world, 260);
    CHECK((run.stats.at(1).dashCount + run.stats.at(2).dashCount) > 0);
    CHECK((run.stats.at(1).attackReadyFrames + run.stats.at(2).attackReadyFrames) > 0);
}

TEST_CASE("TaXue_DashDoesNotForceMaximumDistance", "[battle][movement]")
{
    auto world = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 116, 1, { 260, 100, 0 } },
    });

    world.tick();
    const auto& fighter = world.at(1);
    REQUIRE(fighter.action == MovementAction::Dash);
    CHECK(fighter.motion.velocity.norm() * world.config.dashFrames < world.config.maxDashDistance);
}
TEST_CASE("TaXue_MeleeReleaseStartsOneRetreat", "[battle][movement]")
{
    auto world = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 116, 1, { 220, 100, 0 } },
    });
    world.units[0].retreat = true;

    world.tick();
    const auto& fighter = world.at(1);
    REQUIRE(fighter.action == MovementAction::Dash);
    CHECK(fighter.motion.velocity.x < 0);
    CHECK(std::abs(fighter.motion.velocity.y) > 0.1);
    CHECK(fighter.motion.movementDashCooldown == world.config.dashCooldownFrames);
}

TEST_CASE("TaXue_RangedRetreatRequiresARelease", "[battle][movement]")
{
    auto world = makeWorld({{4, 0, {100, 100}}, {116, 1, {300, 100}}});
    world.units[0].taXue = true;
    world.tick();
    CHECK(world.at(1).action == MovementAction::AttackReady);
    world.units[0].retreat = true;
    world.units[0].retreatWithin = 220;
    world.tick();
    const auto& fighter = world.at(1);
    REQUIRE(fighter.action == MovementAction::Dash);
    CHECK(fighter.motion.velocity.x < 0);
    CHECK(fighter.motion.movementDashCooldown == world.config.dashCooldownFrames);
}
TEST_CASE("MeleeSwarm_DoesNotReserveSameApproachSlot", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 100, 0 } },
        { 29, 0, { 100, 160, 0 } },
        { 589, 0, { 80, 220, 0 } },
        { 1, 0, { 120, 250, 0 } },
        { 116, 1, { 520, 150, 0 } },
    });

    auto run = runMovementPlanForFrames(world, 260);
    for (int id = 1; id <= 4; ++id)
    {
        CHECK(run.stats.at(id).consecutiveAllyBlockedFrames < 15);
        CHECK(run.stats.at(id).consecutiveNoProgressFrames < 70);
    }
}

TEST_CASE("MeleeApproach_ProactivelyDetoursAroundStoppedAllyWithoutRetargeting", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 100, 0 } },
        { 29, 0, { 180, 100, 0 } },
        { 116, 1, { 400, 100, 0 } },
    });
    world.units[0].motion.movementDashCooldown = 999;
    world.units[1].speed = 0.0;
    world.units[2].speed = 0.0;

    auto movement = previewMovement(world);

    CHECK(movement.at(1).agent.targetId == 3);
    CHECK(movement.at(2).agent.targetId == 3);
    CHECK(movement.at(1).action == MovementAction::Move);
    CHECK(movement.at(1).motion.position.x > world.units[0].motion.position.x);
    CHECK(movement.at(1).motion.position.y != Catch::Approx(world.units[0].motion.position.y));
}

TEST_CASE("MeleeApproach_EscapesLocalUnitPocketWithoutRetargeting", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 154, 150, 0 } },
        { 29, 0, { 180, 100, 0 } },
        { 72, 0, { 124, 100, 0 } },
        { 118, 0, { 180, 156, 0 } },
        { 116, 1, { 100, 220, 0 } },
    });
    for (auto& unit : world.units)
    {
        unit.motion.movementDashCooldown = 999;
    }
    for (int i = 2; i <= 4; ++i)
    {
        world.units[i].speed = 0.0;
    }
    const double startingTargetDistance = pointDistance(world.units[1].motion.position, world.units[4].motion.position);

    auto movement = previewMovement(world);
    const auto& decision = movement.at(2);
    const auto localClearance = [&](Pointf position)
    {
        double clearance = std::numeric_limits<double>::max();
        for (const int unitId : { 1, 3, 4 })
        {
            clearance = std::min(clearance, pointDistance(position, movement.at(unitId).motion.position));
        }
        return clearance;
    };
    const double startingClearance = localClearance(world.units[1].motion.position);

    CHECK(decision.agent.targetId == 5);
    CHECK(decision.action == MovementAction::Move);
    CHECK(localClearance(decision.motion.position) > startingClearance + 0.1);
    CHECK(pointDistance(decision.motion.position, world.units[4].motion.position) > startingTargetDistance);

    auto run = runMovementPlanForFrames(world, 12);
    CHECK(run.world.units[1].agent.targetId == 5);
    CHECK(pointDistance(run.world.units[1].motion.position, world.units[1].motion.position) > world.config.engagementDeadband);
}

TEST_CASE("MeleeApproach_PocketEscapeDoesNotWiggleBetweenTwoAllies", "[battle][movement]")
{
    auto world = makeWorld({
        { 29, 0, { 180, 100, 0 } },
        { 97, 0, { 154, 150, 0 } },
        { 72, 0, { 206, 150, 0 } },
        { 116, 1, { 180, 240, 0 } },
    });
    for (auto& unit : world.units)
    {
        unit.motion.movementDashCooldown = 999;
    }
    for (int i = 1; i <= 3; ++i)
    {
        world.units[i].speed = 0.0;
    }

    auto run = runMovementPlanForFrames(world, 80);

    CHECK(run.world.units[0].agent.targetId == 4);
    CHECK(run.stats.at(1).directionReversalCount <= 1);
    CHECK(run.stats.at(1).attackReadyFrames > 0);
    CHECK(pointDistance(run.world.units[0].motion.position, world.units[0].motion.position) > world.config.engagementDeadband);
}

TEST_CASE("MeleeSwarm_ApproachSeparatesBeforeContact", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 80, 0 } },
        { 29, 0, { 100, 120, 0 } },
        { 72, 0, { 55, 100, 0 } },
        { 116, 1, { 360, 100, 0 } },
    });
    for (auto& unit : world.units)
    {
        unit.motion.movementDashCooldown = 999;
    }
    world.units[3].speed = 0.0;

    auto run = runMovementPlanForFrames(world, 35);

    const auto& top = run.world.units[0];
    const auto& bottom = run.world.units[1];
    CHECK(pointDistance(top.motion.position, bottom.motion.position) >= world.config.bodyRadius);
    CHECK(run.stats.at(1).totalAllyBlockedFrames == 0);
    CHECK(run.stats.at(2).totalAllyBlockedFrames == 0);
}

TEST_CASE("MeleeOverlap_SeparatesBeforeAttackReady", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 100, 0 } },
        { 29, 0, { 110, 100, 0 } },
        { 116, 1, { 190, 100, 0 } },
    });
    world.units[2].speed = 0.0;

    auto tick = previewMovement(world);

    CHECK(tick.at(1).action == MovementAction::Move);
    CHECK(tick.at(1).motion.position.x < 100.0f);
    CHECK(tick.at(1).motion.position.x != Catch::Approx(world.units[0].motion.position.x));
}

TEST_CASE("MeleeMovement_UsesCastMeleeReachBeforeHolding", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 100, 0 } },
        { 116, 1, { 220, 100, 0 } },
    });
    world.units[1].speed = 0.0;
    REQUIRE(world.config.meleeAttackReach < 120.0);
    REQUIRE(world.units[0].reach > 120.0);

    auto tick = previewMovement(world);

    CHECK(tick.at(1).action == MovementAction::Move);
    CHECK(tick.at(1).motion.position.x > world.units[0].motion.position.x);
}

TEST_CASE("MeleeDetour_CommitsAroundAllyPairInsteadOfOscillating", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 100, 100, 0 } },
        { 29, 0, { 152, 82, 0 } },
        { 72, 0, { 152, 118, 0 } },
        { 116, 1, { 320, 100, 0 } },
    });
    world.units[0].motion.movementDashCooldown = 999;
    world.units[1].speed = 0.0;
    world.units[2].speed = 0.0;
    world.units[3].speed = 0.0;

    auto run = runMovementPlanForFrames(world, 30);
    const auto& chaser = run.world.units[0];

    CHECK(std::abs(chaser.motion.position.y - 100.0f) > world.config.engagementDeadband);
    CHECK(run.stats.at(1).directionReversalCount < 4);
    CHECK(run.stats.at(1).directionSharpTurnCount < 4);
    CHECK(run.stats.at(1).consecutiveNoProgressFrames < 10);
}

TEST_CASE("MeleeCooperation_FrontlinerYieldsNextFrameWhenNotAttackReady", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 210, 100, 0 } },
        { 29, 0, { 155, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[0].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    world.units[2].speed = 0.0;

    world.tick();
    world.tick();

    const auto& frontliner = world.at(1);
    CHECK(frontliner.action == MovementAction::Move);
    CHECK(std::abs(frontliner.motion.position.y - 100.0f) > 0.1f);
}

TEST_CASE("MeleeCooperation_FrontlinerYieldsWhenOutsideCastReach", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 185, 100, 0 } },
        { 29, 0, { 130, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[2].speed = 0.0;
    REQUIRE(world.config.meleeAttackReach < 115.0);
    REQUIRE(world.units[0].reach >= 115.0);
    world.units[0].agent.yieldRequest = BattleMovementYieldRequest{2, world.units[1].motion.position, world.frame + 3};

    auto tick = previewMovement(world);

    const auto& frontliner = tick.at(1);
    CHECK(frontliner.action == MovementAction::Move);
    CHECK(std::abs(frontliner.motion.position.y - 100.0f) > 0.1f);
}

TEST_CASE("MeleeCooperation_FrontlinerKeepsYieldLaneOpenBriefly", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 185, 100, 0 } },
        { 29, 0, { 130, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[2].speed = 0.0;
    REQUIRE(world.config.meleeAttackReach < 115.0);
    world.units[0].agent.yieldRequest = BattleMovementYieldRequest{2, world.units[1].motion.position, world.frame + 4};

    world.tick();
    CHECK(world.at(1).action == MovementAction::Move);
    const float offsetAfterYield = std::abs(world.units[0].motion.position.y - 100.0f);
    REQUIRE(offsetAfterYield > 0.1f);

    world.tick();
    const float offsetAfterFollowup = std::abs(world.units[0].motion.position.y - 100.0f);

    CHECK(offsetAfterFollowup >= offsetAfterYield);
}

TEST_CASE("MeleeCooperation_RearApproachAsksFrontlinerBeforeHardBlock", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 185, 100, 0 } },
        { 29, 0, { 130, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[2].speed = 0.0;
    REQUIRE(world.config.meleeAttackReach < 115.0);

    world.tick();
    CHECK(world.at(2).action == MovementAction::Move);
    REQUIRE(world.at(1).agent.yieldRequest);

    world.tick();
    const auto& frontliner = world.at(1);
    CHECK(frontliner.action == MovementAction::Move);
    CHECK(std::abs(frontliner.motion.position.y - 100.0f) > 0.1f);
}

TEST_CASE("MeleeCooperation_FrontlinerKeepsAttackReadyWhenAbleToAttack", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 210, 100, 0 } },
        { 29, 0, { 155, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[2].speed = 0.0;

    world.tick();
    world.tick();
    CHECK(world.at(1).action == MovementAction::AttackReady);
}

TEST_CASE("MeleeCooperation_FrontlineSoftSpreadOpensStableGap", "[battle][movement]")
{
    auto world = makeWorld({
        { 97, 0, { 210, 72, 0 } },
        { 29, 0, { 210, 128, 0 } },
        { 116, 1, { 300, 100, 0 } },
    });
    world.units[0].canAttack = false;
    world.units[1].canAttack = false;
    world.units[0].canRepositionDuringCooldown = true;
    world.units[1].canRepositionDuringCooldown = true;
    world.units[2].speed = 0.0;

    const double startingGap = pointDistance(world.units[0].motion.position, world.units[1].motion.position);
    REQUIRE(startingGap > world.config.bodyRadius);
    REQUIRE(startingGap < world.config.bodyRadius + world.config.engagementDeadband);

    auto first = previewMovement(world);

    CHECK(first.at(1).action == MovementAction::Move);
    CHECK(first.at(2).action == MovementAction::Move);
    CHECK(first.at(1).motion.position.y < world.units[0].motion.position.y);
    CHECK(first.at(2).motion.position.y > world.units[1].motion.position.y);

    auto run = runMovementPlanForFrames(world, 24);
    const double settledGap = pointDistance(run.world.units[0].motion.position, run.world.units[1].motion.position);
    CHECK(settledGap >= world.config.bodyRadius + world.config.engagementDeadband * 0.75);
    CHECK(run.stats.at(1).directionSharpTurnCount <= 1);
    CHECK(run.stats.at(2).directionSharpTurnCount <= 1);

    auto settled = previewMovement(run.world);
    CHECK(settled.at(1).action == MovementAction::AttackReady);
    CHECK(settled.at(2).action == MovementAction::AttackReady);
}

TEST_CASE("BattleMovement_MeleeKeepsApproachAcrossNearTiesUntilAnEnemyIsInReach", "[battle][movement]")
{
    auto world = worldWith({
        unit(0, 0, { 100, 100 }), unit(1, 1, { 260, 100 }), unit(2, 1, { 100, 265 }),
    });
    world.units[0].agent.targetId = 2;
    world.units[1].speed = world.units[2].speed = 0;
    CHECK(previewMovement(world).at(0).agent.targetId == 2);
    world.units[1].motion.position.x = 205;
    world.units[2].motion.position.y = 212;
    const auto decision = previewMovement(world).at(0);
    CHECK(decision.agent.targetId == 1);
    CHECK(decision.action == MovementAction::AttackReady);
}

TEST_CASE("BattleMovement_CooldownOpensSpaceInProjectionWithoutLeavingReach", "[battle][movement]")
{
    auto world = worldWith({
        unit(0, 0, { 100, 100 }), unit(1, 0, { 100, 172 }),
        unit(2, 1, { 190, 100 }), unit(3, 1, { 190, 172 }),
    });
    for (auto& fighter : world.units)
    {
        fighter.canAttack = false;
        fighter.canRepositionDuringCooldown = true;
    }
    for (int frame = 0; frame < 30; ++frame)
    {
        world.tick();
        for (const auto& fighter : world.units)
        {
            const auto& target = world.units[fighter.agent.targetId];
            CHECK(pointDistance(fighter.motion.position, target.motion.position) <= world.config.meleeAttackReach);
        }
    }
    for (const auto& fighter : world.units)
    {
        for (const auto& other : world.units)
        {
            if (fighter.id >= other.id) continue;
            auto gap = fighter.motion.position - other.motion.position;
            gap.y *= 0.5f;
            CHECK(gap.norm() >= world.config.bodyRadius);
        }
    }
}

TEST_CASE("BattleMovement_TwoRanksEngageAndSettleWithReadableSpacing", "[battle][movement]")
{
    auto world = worldWith({});
    for (int i = 0; i < 12; ++i)
    {
        const bool enemy = i >= 6;
        const float depth = float((i % 6) / 3 * 72);
        auto fighter = unit(i, enemy ? 1 : 0, { enemy ? 500 + depth : 160 - depth, float(248 + i % 3 * 72) });
        fighter.reach = world.config.meleeAttackReach;
        fighter.speed = 4;
        world.units.push_back(fighter);
    }
    std::array<bool, 12> reached{};
    int crowdedPairs = 0;
    for (int frame = 1; frame <= 200; ++frame)
    {
        world.tick();
        for (auto& fighter : world.units)
        {
            if (fighter.action == MovementAction::AttackReady)
                reached[fighter.id] = true;
            fighter.canRepositionDuringCooldown = reached[fighter.id] && frame % 60 >= 40;
            fighter.canAttack = !fighter.canRepositionDuringCooldown;
            if (frame <= 160) continue;
            for (const auto& other : world.units)
            {
                if (fighter.id >= other.id) continue;
                auto gap = fighter.motion.position - other.motion.position;
                gap.y *= 0.5f;
                if (gap.norm() < world.config.bodyRadius) ++crowdedPairs;
            }
        }
    }
    CHECK(std::ranges::all_of(reached, [](bool ready) { return ready; }));
    CHECK(crowdedPairs <= 40); // At most one close pair per frame on average.
}

TEST_CASE("Movement avoids recent reservations but drops expired ones and can yield in a corridor", "[battle][movement]")
{
    auto world = makeWorld({{97, 0, {100, 100}}, {29, 0, {700, 700}}, {116, 1, {300, 100}}});
    world.frame = 10;
    world.config.reservationHorizonFrames = 3;
    world.units[0].motion.movementDashCooldown = 999;
    world.units[1].agent.reservation = BattleMovementReservation{{154, 100}, 7};

    SECTION("avoid the reservation through its final frame")
    {
        world.tick();
        CHECK(world.at(1).motion.position.y != 100.0f);
        CHECK(pointDistance(world.at(1).motion.position, {154, 100}) >= world.config.bodyRadius);
    }
    SECTION("use the direct route after expiry")
    {
        ++world.frame;
        world.tick();
        CHECK(world.at(1).motion.position.y == 100.0f);
        CHECK(world.at(1).motion.position.x == 104.25f);
    }
    SECTION("an older reservation can give way when there is no detour")
    {
        world.terrain.cells = {
            {{100, 100}, true}, {{100, 99}, false}, {{100, 101}, false}, {{300, 100}, true},
        };
        world.tick();
        CHECK(world.at(1).motion.position.y == 100.0f);
        CHECK(world.at(1).motion.position.x == 104.25f);
    }

    CHECK(world.at(1).action == MovementAction::Move);
    REQUIRE(world.at(1).agent.reservation);
    CHECK(world.at(1).agent.reservation->frame == world.frame - 1);
}
TEST_CASE("TaXue_UnstableIgnoresReservationsAndUnitBodiesButRespectsTerrain", "[battle][movement]")
{
    auto world = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 116, 1, { 104.55f, 100, 0 } },
    });
    world.config.reservationHorizonFrames = 3;
    world.units[0].motion.movementDashFrames = 2;
    world.units[0].motion.velocity = { 4.55f, 0, 0 };
    world.units[1].agent.reservation = BattleMovementReservation{{104.55f, 100}, 0};

    auto tick = previewMovement(world);

    CHECK(tick.at(1).motion.position.x == Catch::Approx(104.55f));
    CHECK_FALSE(tick.at(1).agent.reservation);

    auto blocked = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 116, 1, { 104.55f, 100, 0 } },
    }, BattleTerrainGrid{ 0, {
        { { 100, 100, 0 }, true },
        { { 104.55f, 100, 0 }, false },
    } });
    blocked.units[0].motion.movementDashFrames = 2;
    blocked.units[0].motion.velocity = { 4.55f, 0, 0 };

    auto blockedTick = previewMovement(blocked);

    CHECK(blockedTick.at(1).motion.position.x == Catch::Approx(100.0f));
}

TEST_CASE("TaXue_ActiveDashCannotSkipAcrossTerrainWall", "[battle][movement]")
{
    auto world = makeWorld({
        { 1, 0, { 100, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
    }, BattleTerrainGrid{ 0, {
        { { 100, 100, 0 }, true },
        { { 150, 100, 0 }, false },
        { { 200, 100, 0 }, true },
    } });
    world.units[0].motion.movementDashFrames = 2;
    world.units[0].motion.velocity = { 100.0f, 0.0f, 0.0f };

    auto tick = previewMovement(world);

    CHECK(tick.at(1).motion.position.x == Catch::Approx(100.0f));
    CHECK(tick.at(1).motion.velocity.norm() == Catch::Approx(0.0f));
    CHECK(tick.at(1).motion.movementDashFrames == 0);
    CHECK(tick.at(1).action != MovementAction::Dash);
}

TEST_CASE("Physics requires enough height to cross a terrain wall", "[battle][movement]")
{
    BattleMovementState collision;
    collision.config.tileWidth = 1.0;
    collision.config.gravity = 0;
    collision.config.friction = 0;
    collision.terrain.resize(10);

    const auto advance = [&](float height, float speed)
    {
        BattleMovementPhysicsState state;
        state.position = {10, 10, height};
        state.velocity = {speed, 0, 0};
        advanceMovementPhysics(state, collision, 1);
        return state.position.x;
    };
    CHECK(advance(0, 5) == 15);
    collision.terrain.setWalkable(8, 3, false);
    CHECK(advance(0, 5) == 10);
    collision.terrain.resize(10);
    collision.terrain.setWalkable(7, 3, false);
    CHECK(advance(2, 6) == 10);
    CHECK(advance(3, 6) == 16);
}

TEST_CASE("RangedRetarget_HoldsWhenAlreadyCanShoot", "[battle][movement]")
{
    auto world = makeWorld({
        { 4, 0, { 100, 100, 0 } },
        { 72, 0, { 160, 100, 0 } },
        { 116, 1, { 300, 100, 0 } },
        { 118, 1, { 340, 120, 0 } },
    });
    world.units.erase(world.units.begin() + 2);

    auto run = runMovementPlanForFrames(world, 120);
    CHECK(run.stats.at(1).attackReadyFrames > 40);
    CHECK(run.stats.at(1).consecutiveAllyBlockedFrames < 8);
    CHECK(run.stats.at(1).totalAllyBlockedFrames < 12);
}

TEST_CASE("CorneredRanged_NoWallBumpLoop", "[battle][movement]")
{
    auto world = makeWorld({
        { 4, 0, { 90, 90, 0 } },
        { 116, 1, { 280, 120, 0 } },
    }, terrainRectangle(80, 80, 700, 700));

    auto run = runMovementPlanForFrames(world, 160);
    CHECK(run.stats.at(1).consecutiveWallBlockedFrames < 10);
    CHECK(run.stats.at(1).attackReadyFrames > 30);
}

TEST_CASE("Melee pursuit can pass a blocker on either side of an isometric wall", "[battle][movement][terrain]")
{
    constexpr int size = 14;
    for (int side : {-1, 1})
    {
        CAPTURE(side);
        auto grid = isometricTerrainGrid(size);
        const int gap = 6 + 4 * side;
        for (int y = 0; y < size; ++y)
            grid.cell(6, y).walkable = y == gap;
        const auto start = isometricGridPosition(size, 5, 6);
        const auto blocker = start + Pointf{-39.0f, 39.0f} * side;
        auto world = makeWorld({
            {116, 0, start},
            {97, 0, blocker},
            {4, 1, isometricGridPosition(size, 10, 6)},
        }, std::move(grid));
        world.units[0].motion.movementDashCooldown = 999;
        world.units[1].speed = 0;
        world.units[2].speed = 0;
        const auto run = runMovementPlanForFrames(world, 240);
        const auto end = battleIsometricGridPosition(run.world.units[0].motion.position, size, SceneTileWidth);
        CHECK(end.x > 6);
        CHECK(run.stats.at(1).attackReadyFrames > 0);
        CHECK(run.stats.at(1).directionReversalCount < 10);
    }
}

TEST_CASE("NarrowDefenseRescuePocket_RoutesAlongObstacle", "[battle][movement]")
{
    auto fixture = narrowDefenseTerrain();
    std::vector<PinnedUnitSpec> specs;
    specs.push_back({ 116, 0, fixture.rescuedPosition });
    for (const auto& position : fixture.teammatePositions)
    {
        specs.push_back({ 97, 0, position });
    }
    for (const auto& position : fixture.enemyPositions)
    {
        specs.push_back({ 4, 1, position });
    }

    auto world = makeWorld(specs, std::move(fixture.terrain));
    world.units[0].motion.movementDashCooldown = 999;
    world.units[0].reach = 60.0;
    for (std::size_t i = 1; i < world.units.size(); ++i)
    {
        world.units[i].speed = 0.0;
    }

    auto run = runMovementPlanForFrames(world, 360);
    const auto& rescued = run.world.units[0];

    const int size = run.world.terrain.coordCount;
    const auto start = battleIsometricGridPosition(fixture.rescuedPosition, size, SceneTileWidth);
    const auto end = battleIsometricGridPosition(rescued.motion.position, size, SceneTileWidth);
    CHECK(end.x < start.x - 2);
    CHECK(end.y > start.y);
    CHECK(run.stats.at(1).attackReadyFrames > 0);
    CHECK(run.stats.at(1).consecutiveWallBlockedFrames < 30);
    CHECK(run.stats.at(1).consecutiveAllyBlockedFrames < 30);
    CHECK(run.stats.at(1).consecutiveNoProgressFrames < 70);
}

TEST_CASE("Both ranged and melee fighters can attack through walls", "[battle][movement][terrain]")
{
    auto grid = isometricTerrainGrid(12);
    grid.setWalkable(5, 4, false);
    for (const int role : {4, 116})
    {
        CAPTURE(role);
        auto world = makeWorld({
            {role, 0, isometricGridPosition(12, 4, 4)},
            {116, 1, isometricGridPosition(12, 6, 4)},
        }, grid);
        world.tick();
        CHECK(world.at(1).action == MovementAction::AttackReady);
    }
}
