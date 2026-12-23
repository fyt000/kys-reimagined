#include "battle/BattleCore.h"
#include "battle/BattleRuntimeState.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleAreaEffectSystem.h"
#include "battle/BattleLogSegments.h"
#include "battle/BattleMovement.h"
#include "battle/BattleRuntimeSession.h"
#include "battle/BattleRuntimeRules.h"
#include "battle/BattleRuntimeUnitRecord.h"
#include "ChessCombo.h"
#include "Find.h"
#include "BattleLogTestHelpers.h"
#include "BattleMovementTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "BattleCoreTestHelpers.h"

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

TEST_CASE("BattleFrameRunner_Skirmish_OnlyRepositionsIdleCooldownUnits", "[battle][core][skirmish]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {190, 100}),
    });
    auto& mover = state.units.require(0);
    mover.motion.facing = {1, 0};
    mover.animation.actType = -1;
    mover.reach = 137.5;
    mover.animation.cooldown = 30;
    state.units.require(1).reach = 137.5;
    state.movement.config.tileWidth = 100.0;
    state.movement.config.bodyRadius = SceneTileWidth;
    state.movement.terrain.resize(2);
    bool shouldStep = false;
    SECTION("idle cooldown") { shouldStep = true; }
    SECTION("attack ready") { mover.animation.cooldown = 0; }
    SECTION("active cast")
    {
        mover.animation.operation = BattleOperationType::Melee;
    }
    SECTION("attack disabled") { mover.canAttack = false; }
    SECTION("stunned")
    {
        KysChess::Battle::Test::seedStatusClock(state.units.require(0).status, BattleStatusKind::Stun, 3);
    }
    runBattleFrame(state);
    const auto position = state.units.require(0).motion.position;
    if (shouldStep)
    {
        CHECK(position.x < 100);
        CHECK(position.y != 100);
        CHECK(mover.spriteFacing().x == 1);
        CHECK(mover.spriteFacing().y == 0);
        CHECK(mover.motion.facing.x == 1);
        mover.animation.actType = 0;
        CHECK(mover.spriteFacing().x == 1);
    }
    else
    {
        CHECK(position.x == 100);
        CHECK(position.y == 100);
        CHECK(mover.spriteFacing().x == 1);
    }
}

TEST_CASE("Walking facing ignores corrections and follows sustained turns", "[battle][movement]")
{
    BattleRuntimeUnit mover;
    mover.animation.actType = -1;
    mover.motion.facing = {-1, 0};
    for (int i = 0; i < 8; ++i)
    {
        mover.stride.advance({0, 5}, SceneTileWidth);
        mover.stride.advance({0, -5}, SceneTileWidth);
        CHECK(mover.spriteFacing().x == -1);
    }
    mover.stride.advance({10, 1}, SceneTileWidth);
    CHECK(mover.spriteFacing().x == -1);
    mover.stride.advance({10, 1}, SceneTileWidth);
    CHECK(mover.spriteFacing().x > 0);
    mover.stride.advance({20, -2}, SceneTileWidth);
    CHECK(mover.spriteFacing().y > 0);
    mover.stride.advance({0, -20}, SceneTileWidth);
    CHECK(mover.spriteFacing().y < 0);
    mover.animation.actType = 0;
    CHECK(mover.spriteFacing().x == -1);
}

TEST_CASE("Walking facing bridges brief interruptions but expires on a stop", "[battle][movement]")
{
    BattleStride stride;
    stride.advance({10, 0}, SceneTileWidth);
    stride.pause();
    stride.advance({10, 0}, SceneTileWidth);
    CHECK(stride.direction.x == 0);
    stride.advance({10, 0}, SceneTileWidth);
    for (int frame = 0; frame < 3; ++frame)
    {
        stride.pause();
        CHECK(stride.direction.x > 0);
    }
    stride.advance({5, 0}, SceneTileWidth);
    stride.pause();
    CHECK(stride.direction.x > 0);
    for (int frame = 0; frame < 3; ++frame) stride.pause();
    CHECK(stride.direction.x == 0);
    CHECK(stride.displacement.x == 0);
}

TEST_CASE("BattleFrameRunner_FacesSustainedApproachesAndMovementDashes", "[battle][movement]")
{
    BattleRuntimeState state;
    auto world = worldWith({ unit(0, 0, { 2160, 1800 }), unit(1, 1, { 2660, 1800 }),
        unit(2, 0, { 2220, 1800 }) }); // Cross the stationary ally on step two.
    world.terrain.resize(BattleCoordCount);
    for (int x = 0; x < BattleCoordCount; ++x)
        for (int y = 0; y < BattleCoordCount; ++y)
            world.terrain.setCell(x, y, { float((x - y + BattleCoordCount) * SceneTileWidth),
                float((x + y) * SceneTileWidth) }, true);
    configureRuntimeMovement(state, std::move(world));
    state.attacks = attackWorld();
    state.units.require(0).stats.speed = 330;
    state.units.require(0).motion.facing = {-1, 0};
    state.units.require(0).animation.actType = -1;
    state.units.require(1).stats.speed = 0;
    state.units.require(2).stats.speed = 0;

    SECTION("Walking toward a distant target turns the sprite without changing aim")
    {
        state.units.require(2).motion.position = {2160, 2100};
        state.units.require(0).motion.movementDashCooldown = 60;
        for (int i = 0; i < 6; ++i) runBattleFrame(state);
        const auto& walker = state.units.require(0);
        CHECK(walker.motion.position.x > 2160);
        CHECK(walker.spriteFacing().x > 0);
        CHECK(walker.motion.facing.x == -1);
    }
    SECTION("Movement dash reserves its landing and advances once per frame")
    {
        state.units.require(0).stride.direction = {0, 1};
        runBattleFrame(state);
        const auto& mover = state.units.require(0);
        const auto& physics = state.units.require(0).motion;
        const auto& reservation = state.units.require(0).movement.reservation;
        REQUIRE(reservation);
        CHECK(reservation->position.x == 2310);
        REQUIRE(mover.motion.position.x == 2160);
        CHECK(mover.spriteFacing().y == 1);
        for (int step = 1; step <= state.movement.config.dashFrames; ++step)
        {
            runBattleFrame(state);
            CHECK(mover.motion.position.x == 2160 + step * 30);
            CHECK(mover.spriteFacing().x > 0);
            CHECK(mover.motion.facing.x == -1);
            CHECK(state.units.require(2).motion.position.x == 2220);
            CHECK(physics.movementDashFrames == state.movement.config.dashFrames - step);
            CHECK(physics.movementDashCooldown == state.movement.config.dashCooldownFrames - step);
        }
    }
}

TEST_CASE("Forced knockback clears the previous stride without turning the sprite", "[battle][core][movement]")
{
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({unit(0, 0, {100, 100}), unit(1, 1, {190, 100})}));
    state.attacks = attackWorld();
    state.movement.config.tileWidth = 100;
    state.movement.terrain.resize(2);
    auto& mover = state.units.require(0);
    mover.motion.facing = {1, 0};
    mover.animation.actType = -1;
    mover.stride.direction = {0, 1};
    mover.motion.velocity = {-5, 0};
    state.units.require(0).motion.knockbackFrames = 2;
    runBattleFrame(state);
    CHECK(mover.motion.position.x < 100);
    CHECK(mover.spriteFacing().x == 1);
    CHECK(mover.spriteFacing().y == 0);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_CommitsMovementBeforeProjectileEvents", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {600, 100}),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.preferredTargetUnitId = 0;
    projectile.state.totalFrame = 30;
    projectile.state.visualEffectId = 33;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.position = { 0, 0, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    CHECK(state.movement.frame == 1);
    REQUIRE(result.logEvents.empty());
    REQUIRE(!result.visualEvents.empty());
    CHECK(result.frame == 1);
    const auto& firstProjectileEvent = result.visualEvents[0];
    CHECK(firstProjectileEvent.type == BattleVisualEventType::ProjectileMoved);
    CHECK(firstProjectileEvent.effectId == 10);
    CHECK(firstProjectileEvent.sourceUnitId == 0);
    CHECK(firstProjectileEvent.targetUnitId == 0);
    CHECK(firstProjectileEvent.durationFrames == 30);
    CHECK(firstProjectileEvent.visualEffectId == 33);
    CHECK(firstProjectileEvent.position.x == 5.0f);
    CHECK(firstProjectileEvent.velocity.x == 5.0f);
    CHECK(firstProjectileEvent.operationKind == toPresentationOperationKind(BattleOperationType::RangedProjectile));
}

TEST_CASE("A queued projectile spawns, moves and hits in the same frame", "[battle][core][presentation]")
{
    auto state = rangedDuel({106, 120}, {});
    state.attacks.hitRadius = 10;
    state.attacks.nextAttackId = 50;
    queueTrackedAttack(state, attackSpawnRequest());
    const auto result = runBattleFrame(state);

    CHECK(state.pending.attacks.empty());
    const auto* spawn = findVisualEvent(result, BattleVisualEventType::ProjectileSpawned, 50);
    REQUIRE(spawn);
    CHECK(spawn->position.x == 100);
    CHECK(spawn->position.y == 120);
    CHECK(spawn->velocity.x == 6);
    CHECK(spawn->visualEffectId == 44);
    CHECK(spawn->durationFrames == 30);
    const auto* moved = findVisualEvent(result, BattleVisualEventType::ProjectileMoved, 50);
    REQUIRE(moved);
    CHECK(moved->position.x == 106);
    CHECK(findVisualEvent(result, BattleVisualEventType::ProjectileHit, 50));
    CHECK_FALSE(gameplayEventsFor(result, BattleGameplayEventType::ProjectileHit, 1).empty());
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_ClearsRecoveredActionFrameUnitState", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
    });
    auto& unit = state.units.require(0);
    unit.animation.actFrame = 11;
    unit.animation.actType = 2;
    unit.animation.operation = BattleOperationType::RangedProjectile;
    unit.animation.cooldown = 30;

    runBattleFrame(state);

    const auto& recovered = state.units.require(0);
    CHECK(recovered.animation.actFrame == 12);
    CHECK(recovered.animation.actType == -1);
    CHECK(recovered.animation.operation == BattleOperationType::None);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_DamageDeathPrecedesBattleEndEvent", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 210, 100, 0 }),
    });
    queueDamage(state, 0, 1, 20);

    auto result = runBattleFrame(state);

    const auto damageLogs = damageLogsFor(result, 1);
    REQUIRE(damageLogs.size() == 1);
    CHECK(damageLogs[0].amount > 0);
    CHECK(state.units.require(1).vitals.hp == 0);
    CHECK_FALSE(state.units.require(1).alive);
    CHECK(state.result.ended);
    CHECK(state.result.winningTeam == 0);

    std::vector<BattleGameplayEventType> gameplayTypes;
    for (const auto& event : result.gameplayEvents)
    {
        gameplayTypes.push_back(event.type);
    }
    REQUIRE(gameplayTypes.size() >= 3);
    CHECK(gameplayTypes[gameplayTypes.size() - 3] == BattleGameplayEventType::DamageApplied);
    CHECK(gameplayTypes[gameplayTypes.size() - 2] == BattleGameplayEventType::UnitDied);
    CHECK(gameplayTypes[gameplayTypes.size() - 1] == BattleGameplayEventType::BattleEnded);
}

TEST_CASE("Only an unblocked hit grants and displays on-hit healing", "[battle][core][heal]")
{
    auto state = duel();
    auto& attacker = state.units.require(0);
    auto& defender = state.units.require(1);
    attacker.vitals.hp = 60;
    defender.animation.cooldown = 20;
    defender.animation.cooldownMax = 20;
    defender.animation.operation = BattleOperationType::Melee;
    defender.animation.actType = 1;
    const bool blocked = GENERATE(false, true);
    if (blocked) defender.invincible = 10;

    state.pending.damage.push_back({ .request = {
        .attackerUnitId = 0, .defenderUnitId = 1, .baseDamage = 20,
        .acceptedHit = true, .modifierPass = DamageModifierPass::None, .hpOnHit = 30,
    } });
    const auto result = runBattleFrame(state);

    CHECK(attacker.vitals.hp == (blocked ? 60 : 90));
    CHECK(hasLogText(result, "命中回血") == !blocked);
    CHECK(hasHealLogEvent(result, 0) == !blocked);
    if (blocked) CHECK(defender.animation.cooldown == 19);
}

TEST_CASE("Death clears both control timers before corpse physics", "[battle][core][ownership]")
{
    auto state = duel(10);
    queueDamage(state, 0, 1, 20);
    KysChess::Battle::Test::seedStatusClock(state.units.require(1).status, BattleStatusKind::Stun, 5, 8);
    KysChess::Battle::Test::seedStatusClock(state.units.require(1).status, BattleStatusKind::Ice, 5, 8);

    runBattleFrame(state);

    CHECK_FALSE(state.units.require(1).controlled());
}

namespace
{
BattleRuntimeState motionDuel()
{
    auto state = rangedDuel({200, 100});
    state.movement.config.friction = 0;
    state.movement.config.postDashSpreadFrames = 6;
    state.movement.config.tileWidth = 100;
    state.movement.terrain.resize(2);
    return state;
}
}

TEST_CASE("The final dash step moves before spread while a stunned opponent stays put", "[battle][core][movement]")
{
    auto state = motionDuel();
    auto& motion = state.units.require(0).motion;
    motion.velocity = {5, 0, 0};
    motion.movementDashFrames = 1;
    KysChess::Battle::Test::seedStatusClock(state.units.require(1).status, BattleStatusKind::Stun, 2);
    runBattleFrame(state);
    CHECK(motion.position.x == 105);
    CHECK(motion.movementDashFrames == 0);
    CHECK(motion.movementDashSpreadFrames == 6);
    CHECK(state.units.require(1).status.remainingFrames(BattleStatusKind::Stun) == 1);
    CHECK(state.units.require(1).motion.position.x == 200);
}

TEST_CASE("Corpses continue moving under gravity until they come to rest", "[battle][core][movement]")
{
    auto state = motionDuel();
    auto& corpse = state.units.require(1);
    corpse.alive = false;
    SECTION("stationary")
    {
        runBattleFrame(state);
        CHECK(corpse.motion.position.x == 200);
        CHECK(corpse.motion.position.z == 0);
    }
    SECTION("airborne")
    {
        corpse.motion.velocity = {6, 0, 8};
        runBattleFrame(state);
        CHECK(corpse.motion.position.x == 206);
        CHECK(corpse.motion.position.z == 8);
        runBattleFrame(state);
        CHECK(corpse.motion.position.z == 12);
        CHECK(corpse.motion.velocity.z == 0);
    }
}

TEST_CASE("The first lethal hit launches from the frame-start position using actual HP loss", "[battle][core][movement]")
{
    auto state = motionDuel();
    auto& defender = state.units.require(1);
    defender.motion.velocity = {-50, 20, 40};
    defender.vitals.hp = 20;
    int attacker = 0;
    double speed = 20.0 / 3 + 5;
    SECTION("overkill") {}
    SECTION("attackerless damage") { attacker = OptionalDamageAttackerUnitId; }
    SECTION("large hits cap the launch speed")
    {
        defender.vitals.hp = defender.vitals.maxHp = 500;
        speed = 75;
    }
    queueDamage(state, attacker, 1, 1000);
    queueDamage(state, 0, 1, 30);
    const auto frame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(frame, 1).size() == 1);
    CHECK_FALSE(defender.alive);
    CHECK(gameplayEventsFor(frame, BattleGameplayEventType::UnitDied, 1).size() == 1);
    CHECK(defender.motion.velocity.norm() == Catch::Approx(speed));
    CHECK(defender.motion.velocity.x > 0);
    CHECK(defender.motion.velocity.y == 0);
    CHECK(defender.motion.velocity.z > 0);
    CHECK(defender.motion.velocity.z <= 6);
    CHECK(defender.motion.position.x == 200);
    CHECK(defender.motion.position.z == 36);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_DropsDeferredAutoUltimateWhenBattleEndsFirst", "[battle][core][breakthrough]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 180, 100, 0 }),
        runtimeUnitSnapshot(2, 0, 100, { 120, 120, 0 }),
    });

    queueDamage(state, 0, 1, 20);
    configureActionPlan(state, 2);
    addTestPeriodicAutoUltimateRule(state, 2);

    auto result = runBattleFrame(state);

    CHECK(state.result.ended);
    CHECK(state.result.winningTeam == 0);
    CHECK(state.pending.attacks.empty());
    CHECK(std::none_of(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Status
                && event.sourceUnitId == 2
                && BattleLogTest::textOf(event) == "自動絕招·絕招";
        }));
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_BattleEndEventEmitsOnce", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 210, 100, 0 }),
    });
    queueDamage(state, 0, 1, 20);

    auto first = runBattleFrame(state);
    auto second = runBattleFrame(state);

    int firstEndEvents = 0;
    for (const auto& event : first.gameplayEvents)
    {
        if (event.type == BattleGameplayEventType::BattleEnded)
        {
            ++firstEndEvents;
        }
    }
    int secondEndEvents = 0;
    for (const auto& event : second.gameplayEvents)
    {
        if (event.type == BattleGameplayEventType::BattleEnded)
        {
            ++secondEndEvents;
        }
    }

    CHECK(firstEndEvents == 1);
    CHECK(secondEndEvents == 0);
}

TEST_CASE("BattleFrameRunner_RemovesExpiredAndDeadSourceAreasAtLifecycleBoundaries", "[battle][area][core]")
{
    auto state = rangedDuel({105, 100});

    auto expiring = fixedCircleArea(0, 0, { 1 }, { 100, 100, 0 }, 0, 1);
    createArea(state, std::move(expiring));
    runBattleFrame(state);
    CHECK(state.areas.active.empty());

    auto removeOnDeath = fixedCircleArea(1, 1, { 2 }, { 105, 100, 0 }, 1, 100);
    removeOnDeath.fixedPosition.reset();
    removeOnDeath.sourceDeath = AreaSourceDeathPolicy::RemoveImmediately;
    createArea(state, std::move(removeOnDeath));
    const auto persistent = createArea(state, fixedCircleArea(1, 1, { 3 }, { 105, 100, 0 }, 1, 100));

    BattleAttackInstance projectile{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::ScriptedDamage,
        BattleAttackReflectionLineageKind::Ordinary) };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.preferredTargetUnitId = 1;
    projectile.state.scriptedDamage = 200;
    projectile.state.totalFrame = 30;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.position = { 105, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };
    appendTrackedAttack(state, std::move(projectile));

    runBattleFrame(state);

    CHECK_FALSE(state.units.require(1).alive);
    REQUIRE(state.areas.active.size() == 1);
    CHECK(state.areas.active[0].id == persistent);
}

TEST_CASE("lethal recovery commits an immediate ultimate without spending or filling MP", "[battle][talent][recovery]")
{
    int recoveredMp{};
    for (bool hasUltimate : {false, true})
    {
        auto state = testBattle({
            runtimeUnitSnapshot(0, 0, 100, {100, 100, 0}),
            runtimeUnitSnapshot(1, 1, 100, {180, 100, 0}),
        });
        auto& target = state.units.require(0);
        target.vitals = { 10, 100, 23, 100 };
        target.damage.lethalRecovery = BattleLethalRecovery{100, 1, 120};
        queueDamage(state, 1, 0, 20);
        if (hasUltimate) configureActionPlan(state);
        const auto result = runBattleFrame(state);
        CHECK(state.units.require(0).alive);
        CHECK(state.units.require(0).vitals.hp == 1);
        CHECK(state.units.require(0).damage.lethalRecovery->used);
        CHECK(state.talentRandom.rawDrawCount() == 1);
        // Receiving damage can grant normal hit MP; compare against the same recovery without a cast.
        const int currentMp = state.units.require(0).vitals.mp;
        CHECK(currentMp < 100);
        if (hasUltimate) CHECK(currentMp == recoveredMp);
        else recoveredMp = currentMp;
        CHECK(std::ranges::any_of(result.logEvents, [&](const auto& log) {
            return log.statusId == (hasUltimate ? BattleStatusSemanticId::RecoveryUltimateCommitted
                : BattleStatusSemanticId::RecoveryUltimateSkipped);
        }));
        if (hasUltimate)
        {
            CHECK_FALSE(state.pending.attacks.empty());
            CHECK(std::ranges::any_of(result.gameplayEvents, [](const auto& event) {
                return event.type == BattleGameplayEventType::CastStarted && event.sourceUnitId == 0;
            }));
        }
    }
}
