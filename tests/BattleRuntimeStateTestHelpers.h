#ifndef KYS_TESTS_BATTLE_RUNTIME_STATE_TEST_HELPERS_H
#define KYS_TESTS_BATTLE_RUNTIME_STATE_TEST_HELPERS_H

#include "BattleMovementTestHelpers.h"
#include "battle/BattleAreaEffectSystem.h"
#include "battle/BattleAttackSystem.h"
#include "battle/BattleDamageQueue.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleRuntimeUnitRecord.h"
#include "battle/BattleRuntimeState.h"

#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace KysChess::Battle::Test
{

constexpr double SceneAttackHitRadius = SceneTileWidth * 2.0;
constexpr double SceneBounceSpawnDistance = SceneTileWidth * 1.5;
constexpr double SceneProjectileSpeed = SceneTileWidth / 3.0;

inline BattleAttackState attackWorld()
{
    BattleAttackState world;
    world.hitRadius = SceneAttackHitRadius;
    world.minimumVectorNorm = TestMinimumVectorNorm;
    world.defaultProjectileSpeed = SceneProjectileSpeed;
    return world;
}

inline BattleRuntimeUnit runtimeUnitSnapshot(int id, int team, int hp, Pointf position = {},
    CombatStyle style = CombatStyle::Melee)
{
    BattleRuntimeUnit unit;
    unit.id = id;
    unit.team = team;
    unit.alive = hp > 0;
    unit.style = style;
    unit.vitals = { hp, 100, 20, 50 };
    unit.stats = { 30, 5, 20 };
    unit.animation = { 10, 60, 0, 0 };
    unit.physicalPower = 3;
    unit.motion.position = position;
    unit.motion.facing = { 1, 0, 0 };
    return unit;
}

inline void seedRuntimeUnits(BattleRuntimeState& state, std::vector<BattleRuntimeUnit> units)
{
    state.units = {};

    for (auto& unit : units)
    {
        state.units.append({std::move(unit)});
    }
}

inline void configureRuntimeMovement(BattleRuntimeState& state, MovementWorld world)
{
    state.movement = std::move(static_cast<BattleMovementState&>(world));
    if (state.gridTransform.tileWidth <= 0.0) state.gridTransform = {SceneTileWidth, BattleCoordCount};
    state.units = {};
    for (const auto& unit : world.units)
    {
        auto runtime = runtimeUnitSnapshot(unit.id, unit.team, 100, unit.motion.position, unit.style);
        runtime.motion.velocity = unit.motion.velocity;
        runtime.grid = state.gridTransform.toGrid(runtime.motion.position);
        BattleRuntimeUnitRecord record{std::move(runtime)};
        record.movement = unit.agent;
        state.units.append(std::move(record));
    }
}

inline BattleRuntimeState testBattle(std::vector<BattleRuntimeUnit> units)
{
    BattleRuntimeState state;
    state.gridTransform = { SceneTileWidth, BattleCoordCount };
    state.movement.config = testConfig();
    state.attacks = attackWorld();
    for (auto& unit : units)
    {
        unit.grid = state.gridTransform.toGrid(unit.motion.position);
    }
    seedRuntimeUnits(state, std::move(units));
    return state;
}

inline BattleRuntimeState duel(int defenderHp = 100)
{
    return testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100 }),
        runtimeUnitSnapshot(1, 1, defenderHp, { 120, 100 }),
    });
}

inline BattleRuntimeState rangedDuel(Pointf target = {220, 100}, Pointf caster = {100, 100})
{
    return testBattle({
        runtimeUnitSnapshot(0, 0, 100, caster, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, target),
    });
}

inline void seedStatusClock(BattleStatusEffectState& effects, BattleStatusKind kind,
    int frames, int maximum = 0, int sourceId = -1)
{
    auto* clock = effects.find(kind);
    if (!clock)
    {
        clock = &effects.statuses.emplace_back();
        clock->kind = kind;
        clock->appliedSequence = effects.nextStatusSequence++;
        if (isNegativeBattleStatus(kind)) clock->negativeEffectSequence = effects.nextNegativeEffectSequence++;
    }
    clock->source.binding.ownerUnitId = sourceId;
    clock->remainingFrames = frames;
    clock->maximumFrames = std::max({frames, maximum, clock->maximumFrames});
}

inline void queueDamage(BattleRuntimeState& state, int attacker, int defender, int damage)
{
    state.pending.damage.push_back({ .request = {
        .attackerUnitId = attacker,
        .defenderUnitId = defender,
        .baseDamage = damage,
    } });
}

inline void addTypedAttributeModifier(
    BattleRuntimeState& state,
    int unitId,
    BattleAttribute attribute,
    AttributeOperation operation,
    int amount)
{
    auto& modifier = state.effectCommands.attributeModifiers.emplace_back();
    modifier.sequence = state.effectCommands.nextAttributeSequence++;
    modifier.targetUnitId = unitId;
    modifier.attribute = attribute;
    modifier.operation = operation;
    modifier.amount = amount;
    modifier.appliedFrame = state.movement.frame;
}

inline Pointf areaGridWorldPosition(const BattleGridTransform& transform, int x, int y)
{
    return {
        static_cast<float>((-y + x + transform.coordCount) * transform.tileWidth),
        static_cast<float>((y + x) * transform.tileWidth),
        0.0f,
    };
}

inline BattleAreaEffect fixedCircleArea(int ownerUnitId, int sourceTeam, EffectRuleId ruleId,
    Pointf center, int currentFrame, int durationFrames, AreaMergePolicy merge = AreaMergePolicy::RefreshSameSource)
{
    return {
        .source = {EffectSourceKind::Magic, 1000 + ownerUnitId, ownerUnitId, sourceTeam},
        .ruleId = ruleId,
        .geometry = {.radiusTiles = 6},
        .fixedPosition = center,
        .createdFrame = currentFrame,
        .expiresFrameExclusive = currentFrame + durationFrames,
        .merge = merge,
        .modifiers = {{.relation = EffectTeamFilter::Enemy, .attribute = BattleAttribute::Speed, .amount = {.flat = -25}}},
    };
}

}  // namespace KysChess::Battle::Test

#endif // KYS_TESTS_BATTLE_RUNTIME_STATE_TEST_HELPERS_H
