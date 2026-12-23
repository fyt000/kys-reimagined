#include "battle/BattleProjectileEvents.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Battle;

TEST_CASE("A bounce shows the old projectile before launching the new one", "[battle][projectile][events]")
{
    BattleAttackState world;
    for (int id : {10, 11})
    {
        auto& attack = world.active.emplace_back(BattleAttackPayload{
            BattleAttackDelivery::Projectile, BattleProjectilePayloadKind::Combat,
            BattleAttackReflectionLineageKind::Ordinary});
        attack.id = id;
        attack.state.attackSourceUnitId = 5;
        attack.state.skillId = 49;
        attack.state.visualEffectId = 7;
    }
    BattlePresentationFrame output{.frame = 7};
    appendProjectileEvents({.type = BattleAttackEventType::Bounce, .unitId = 3, .bounceIndex = 1}, world, output);
    REQUIRE(output.gameplayEvents.size() == 1);
    CHECK(output.gameplayEvents.front().effectId == 11);
    const auto& visuals = output.visualEvents;
    REQUIRE(visuals.size() == 2);
    CHECK(visuals[0].type == BattleVisualEventType::ProjectileBounced);
    CHECK(visuals[0].targetUnitId == 3);
    CHECK(visuals[0].amount == 11);
    CHECK(visuals[0].frame == 7);
    CHECK(visuals[1].type == BattleVisualEventType::ProjectileSpawned);
    CHECK(visuals[1].launch == BattleProjectileLaunch::Bounce);
    CHECK(visuals[1].effectId == 11);
    CHECK(visuals[1].sourceUnitId == 5);
    CHECK(visuals[1].visualEffectId == 7);
    CHECK(visuals[1].skillId == 49);
    CHECK(visuals[1].frame == 7);
}

TEST_CASE("Projectile logs group stops by source before invincibility blocks", "[battle][projectile][events]")
{
    BattleAttackState world;
    auto& shot = world.active.emplace_back(BattleAttackPayload{
        BattleAttackDelivery::Projectile, BattleProjectilePayloadKind::Combat, BattleAttackReflectionLineageKind::Ordinary});
    shot.state.attackSourceUnitId = 9;
    std::pmr::vector<BattleAttackEvent> events{
        {.type = BattleAttackEventType::BlockedByInvincible, .unitId = 3},
        {.type = BattleAttackEventType::TargetLost},
        {.type = BattleAttackEventType::TargetLost},
    };
    std::vector<BattleLogEvent> logs;
    appendProjectileStatusLogEvents(world, events, logs, false);
    REQUIRE(logs.size() == 2);
    CHECK(logs.front().sourceUnitId == 9);
    CHECK(logs.back().sourceUnitId == 3);
}
