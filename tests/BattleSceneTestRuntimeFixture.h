#ifndef KYS_TESTS_BATTLE_SCENE_TEST_RUNTIME_FIXTURE_H
#define KYS_TESTS_BATTLE_SCENE_TEST_RUNTIME_FIXTURE_H

#include "BattleSceneUnitStore.h"

#include <format>
#include <utility>
#include <vector>

namespace BattleSceneTest
{
inline constexpr int TestBattleCoordCount = 64;

inline KysChess::Battle::BattleSetupUnit makeSetupUnit(
    int id,
    int team,
    int x,
    int y,
    Pointf position,
    int hp = 100)
{
    KysChess::Battle::BattleSetupUnit seed;
    seed.id = id;
    seed.realRoleId = 1000 + id;
    seed.team = team;
    seed.headId = 10 + id;
    seed.fighterId = 20 + id;
    seed.name = std::format("seed{}", id);
    seed.grid = {x, y};
    seed.alive = hp > 0;
    seed.vitals = { hp, 100, 0, 100 };
    seed.motion = {KysChess::Battle::BattleUnitMotion{ position, { 0, 0, 0 }, { 0, 0, 0 }, { 1, 1, 0 } }};
    seed.animation = { 0, 0, 0, -1 };
    seed.cost = 2;
    seed.star = 1;
    return seed;
}

inline KysChess::Battle::BattleSetup makeSessionInput(
    std::vector<KysChess::Battle::BattleSetupUnit> units)
{
    KysChess::Battle::BattleSetup input;
    input.units = std::move(units);
    input.rules.gridTransform = { 100.0, TestBattleCoordCount };
    input.rules.movementConfig.tileWidth = 100.0;
    input.rules.castGeometry.projectileSpawnOffset = 72.0;
    return input;
}

struct StoreFixture
{
    std::vector<KysChess::Battle::BattleSetupUnit> sourceUnits;
    KysChess::Battle::BattleSetup creationInput;
    KysChess::Battle::BattleRuntimeSessionCreationResult creation;
    KysChess::Battle::BattleRuntimeSession session;
    BattleSceneUnitStore store;

    explicit StoreFixture(std::vector<KysChess::Battle::BattleSetupUnit> units)
        : sourceUnits(std::move(units)),
          creationInput(makeSessionInput(sourceUnits)),
          creation(KysChess::Battle::BattleRuntimeSession::createInitialized(creationInput)),
          session(std::move(creation.session))
    {
        store.initialize(session);
    }
};

}  // namespace BattleSceneTest


#endif // KYS_TESTS_BATTLE_SCENE_TEST_RUNTIME_FIXTURE_H
