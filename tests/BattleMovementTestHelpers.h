#ifndef KYS_TESTS_BATTLE_MOVEMENT_TEST_HELPERS_H
#define KYS_TESTS_BATTLE_MOVEMENT_TEST_HELPERS_H

#include "battle/BattleGeometry.h"
#include "battle/BattleMath.h"
#include "battle/BattleMovement.h"
#include "Find.h"

#include <map>
#include <utility>
#include <vector>

namespace KysChess::Battle::Test
{

constexpr double SceneTileWidth = 36.0;
constexpr double MaxEffectiveBattleReach = 480.0;
constexpr double TestMinimumVectorNorm = 0.0001;
constexpr int BattleCoordCount = 64;

inline BattleMovementConfig testConfig()
{
    return makeBattleMovementConfig(SceneTileWidth, MaxEffectiveBattleReach, SceneTileWidth * 2, SceneTileWidth * 2);
}

inline BattleMovementUnit unit(int id, int team, Pointf position, CombatStyle style = CombatStyle::Melee)
{
    BattleMovementUnit state;
    state.id = id;
    state.team = team;
    state.motion.position = position;
    state.speed = 5.0;
    state.reach = style == CombatStyle::Ranged ? 400.0 : 137.5;
    state.style = style;
    return state;
}

struct MovementWorld : BattleMovementState
{
    std::vector<BattleMovementUnit> units;

    void tick() { planMovement(*this, units); }
    const BattleMovementUnit& at(int id) const { return requireById(units, id); }
};

inline MovementWorld worldWith(std::vector<BattleMovementUnit> units)
{
    MovementWorld world;
    world.config = testConfig();
    world.units = std::move(units);
    return world;
}

inline MovementWorld previewMovement(MovementWorld world)
{
    world.tick();
    return world;
}

struct MovementStats
{
    int consecutiveAllyBlockedFrames{};
    int consecutiveWallBlockedFrames{};
    int consecutiveNoProgressFrames{};
    int totalAllyBlockedFrames{};
    int slotSwitches{};
    int dashCount{};
    int attackReadyFrames{};
    int directionReversalCount{};
    int directionSharpTurnCount{};

    void observe(const BattleMovementUnit& before, const BattleMovementUnit& after, const BattleMovementConfig& config)
    {
        if (after.blockReason == MoveBlockReason::Ally || after.blockReason == MoveBlockReason::Reservation)
        {
            ++consecutiveAllyBlockedFrames;
            ++totalAllyBlockedFrames;
        }
        else consecutiveAllyBlockedFrames = 0;
        if (after.blockReason == MoveBlockReason::Wall) ++consecutiveWallBlockedFrames;
        else consecutiveWallBlockedFrames = 0;
        if (after.action == MovementAction::Hold
            && pointDistance(after.motion.position, before.motion.position) < config.engagementDeadband / 4.0)
            ++consecutiveNoProgressFrames;
        else consecutiveNoProgressFrames = 0;
        if (after.agent.assignedSlot != before.agent.assignedSlot) ++slotSwitches;
        if (after.action == MovementAction::Dash && after.motion.movementDashFrames == config.dashFrames) ++dashCount;
        if (after.action == MovementAction::AttackReady) ++attackReadyFrames;
        if (after.motion.velocity.norm() <= 0.01 || before.motion.velocity.norm() <= 0.01) return;
        const auto previous = normalizedTo(before.motion.velocity, 1.0, 0.01);
        const auto current = normalizedTo(after.motion.velocity, 1.0, 0.01);
        const double dot = previous.x * current.x + previous.y * current.y;
        if (dot < 0.5) ++directionSharpTurnCount;
        if (dot < -0.5) ++directionReversalCount;
    }
};

struct MovementRunResult
{
    MovementWorld world;
    std::map<int, MovementStats> stats;
};

inline MovementRunResult runMovementPlanForFrames(MovementWorld world, int frames)
{
    MovementRunResult run;
    std::vector<BattleMovementUnit> before;
    for (int frame = 0; frame < frames; ++frame)
    {
        before = world.units;
        world.tick();
        for (std::size_t i = 0; i < world.units.size(); ++i)
        {
            const auto& fighter = world.units[i];
            run.stats[fighter.id].observe(before[i], fighter, world.config);
        }
    }
    run.world = std::move(world);
    return run;
}

}  // namespace KysChess::Battle::Test

#endif // KYS_TESTS_BATTLE_MOVEMENT_TEST_HELPERS_H
