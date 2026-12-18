#ifndef KYS_TESTS_BATTLE_RUNTIME_SCENARIO_TEST_HELPERS_H
#define KYS_TESTS_BATTLE_RUNTIME_SCENARIO_TEST_HELPERS_H

#include "battle/BattleCore.h"
#include "battle/BattleRuntimeRules.h"
#include "battle/BattleRuntimeSession.h"
#include "battle/BattleRuntimeUnitRecord.h"
#include "BattleLogTestHelpers.h"
#include "BattlePresentationTestHelpers.h"

#include <utility>
#include <vector>

namespace KysChess::Battle::Test
{

constexpr double ScenarioTileWidth = 36.0;
constexpr int ScenarioCoordCount = 18;
constexpr double ScenarioMinimumVectorNorm = 0.0001;

inline BattleRuntimeRulesConfig scenarioRules()
{
    auto rules = makeHadesBattleRuntimeRules(ScenarioTileWidth, ScenarioCoordCount);
    rules.castConfig.minimumFacingNorm = ScenarioMinimumVectorNorm;
    return rules;
}

inline BattleSetup scenarioSetup()
{
    BattleSetup input;
    input.rules = scenarioRules();
    input.terrain.resize(ScenarioCoordCount);
    return input;
}

inline BattleRuntimeUnit scenarioRuntimeUnit(int id, int team, int hp, Pointf position)
{
    BattleRuntimeUnit unit;
    unit.id = id;
    unit.realRoleId = id;
    unit.name = std::to_string(id);
    unit.team = team;
    unit.alive = hp > 0;
    unit.vitals = { hp, 100, 20, 100 };
    unit.stats = { 30, 5, 0 };
    unit.motion.position = position;
    unit.motion.facing = { 1, 0, 0 };
    return unit;
}

inline BattleSetupUnit scenarioSetupUnit(int id, int team, int hp, Pointf position)
{
    return { scenarioRuntimeUnit(id, team, hp, position) };
}

inline BattleAttackState scenarioAttackState()
{
    BattleAttackState state;
    state.hitRadius = ScenarioTileWidth * 2.0;
    state.minimumVectorNorm = ScenarioMinimumVectorNorm;
    state.defaultProjectileSpeed = ScenarioTileWidth / 3.0;
    return state;
}

inline void seedScenarioRuntimeUnits(BattleRuntimeState& state, std::vector<BattleRuntimeUnit> units)
{
    state.gridTransform = { ScenarioTileWidth, ScenarioCoordCount };
    state.movement.frame = 0;
    state.movement.config = scenarioRules().movementConfig;
    state.attacks = scenarioAttackState();
    state.units = {};

    for (auto& unit : units)
    {
        state.units.append({std::move(unit)});
    }
}

inline BattlePendingDamageIntent scenarioPreResolvedDamage(int attackerUnitId, int defenderUnitId, int damage)
{
    return {
        .request = {.attackerUnitId = attackerUnitId, .defenderUnitId = defenderUnitId,
            .baseDamage = damage, .modifierPass = DamageModifierPass::None},
        .presentation = {.number = BattleDamagePresentation::Number::Normal},
    };
}

}  // namespace KysChess::Battle::Test

#endif // KYS_TESTS_BATTLE_RUNTIME_SCENARIO_TEST_HELPERS_H
