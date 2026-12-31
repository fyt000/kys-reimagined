#include "battle/BattleAttackSystem.h"
#include "battle/BattleHitResolver.h"
#include "battle/BattleRuntimeRandom.h"
#include "battle/BattleRuntimeUnits.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleProjectileEvents.h"
#include "battle/BattleCore.h"
#include "BattleRuntimeRecordTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <initializer_list>
#include <iterator>
#include <span>
#include <tuple>
#include <utility>

using namespace KysChess::Battle;

namespace
{
constexpr double SceneTileWidth = 36.0;
constexpr double SceneHitRadius = SceneTileWidth * 2.0;
constexpr double SceneBounceSpawnDistance = SceneTileWidth * 1.5;
constexpr double SceneProjectileSpeed = SceneTileWidth / 3.0;
constexpr double TestMinimumVectorNorm = 0.0001;
constexpr double TightTrackingHitRadius = SceneTileWidth / 8.0;

BattleRuntimeUnit unit(int id, int team, double x, double y)
{
    BattleRuntimeUnit state;
    state.id = id;
    state.team = team;
    state.motion.position = { static_cast<float>(x), static_cast<float>(y), 0.0f };
    return state;
}

BattleRuntimeUnits runtimeUnits(std::initializer_list<BattleRuntimeUnit> unitList)
{
    return KysChess::Battle::Test::runtimeRecords(unitList);
}

BattleAttackInstance attack(int id, int attackerId, double x, double y)
{
    BattleAttackInstance state{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    state.id = id;
    state.state.attackSourceUnitId = attackerId;
    state.state.totalFrame = 30;
    state.state.position = { static_cast<float>(x), static_cast<float>(y), 0.0f };
    return state;
}

struct TestAttackWorld : BattleAttackState
{
    using BattleAttackState::spawn;
    using BattleAttackState::tick;

    BattleCastLifecycle lifecycle;

    BattleAttackReservation reserve(const BattleAttackPayload& payload, const BattleAttackProvenance& pending)
    {
        const auto cast = lifecycle.beginCast({
            payload.attackSourceUnitId, payload.skillId, pending.cast.ultimate,
            pending.cast.ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal,
        });
        const auto reservation = lifecycle.reserveAttack(cast.provenance.castId, {
            .origin = pending.origin,
            .rootAttack = pending.origin != BattleAttackOriginKind::Bounce,
            .mainHit = pending.mainHit,
            .sharedHitGroupId = pending.sharedHitGroupId,
            .propagation = pending.propagation,
        });
        lifecycle.completeWork(cast.commitBarrier);
        return reservation;
    }

    BattleAttackEvent spawn(BattleAttackSpawnRequest request)
    {
        const auto reservation = reserve(request.initial, request.provenance);
        request.provenance = reservation.provenance;
        request.castWork = reservation.work;
        return BattleAttackState::spawn(std::move(request), lifecycle);
    }

    void addAttack(BattleAttackInstance instance, BattleAttackProvenance pending = {})
    {
        const auto reservation = reserve(instance.state, pending);
        instance.provenance = lifecycle.activateAttack(reservation, battleAttackIdFromRuntimeId(instance.id));
        instance.castWork = reservation.work;
        nextAttackId = std::max(nextAttackId, instance.id + 1);
        active.push_back(std::move(instance));
    }

    std::pmr::vector<BattleAttackEvent> startFrame(const BattleRuntimeUnits& units)
    {
        std::pmr::vector<BattleAttackEvent> events;
        BattleAttackState::tick(units, events);
        return events;
    }

    std::pmr::vector<BattleAttackEvent> settle(int attackId, const BattleRuntimeUnits& units,
        std::span<const KysChess::ProjectileBounceAttackBehavior> paths = {})
    {
        std::pmr::vector<BattleAttackEvent> events;
        auto match = std::ranges::find(active, attackId, &BattleAttackInstance::id);
        REQUIRE(match != active.end());
        settleHit(match - active.begin(), units, lifecycle, events, false, paths);
        return events;
    }

    std::pmr::vector<BattleAttackEvent> tick(const BattleRuntimeUnits& units)
    {
        auto events = startFrame(units);
        for (size_t i = 0; i < events.size(); ++i)
        {
            if (events[i].type == BattleAttackEventType::Hit)
                settleHit(events[i].attackIndex, units, lifecycle, events);
        }
        return events;
    }

    void setAttacks(std::initializer_list<BattleAttackInstance> instances)
    {
        assert(active.empty());
        for (auto instance : instances)
        {
            addAttack(std::move(instance));
        }
    }

    bool hasEvent(std::span<const BattleAttackEvent> events, BattleAttackEventType type, int attackId, int unitId = -1) const
    {
        return std::ranges::any_of(events, [&](const BattleAttackEvent& event)
        {
            return event.type == type && active[event.attackIndex].id == attackId && event.unitId == unitId;
        });
    }
};

BattleAttackSpawnRequest spawnRequest()
{
    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.initial.attackSourceUnitId = 1;
    request.initial.skillId = 101;
    request.initial.operationType = BattleOperationType::RangedProjectile;
    request.initial.visualEffectId = 33;
    request.initial.preferredTargetUnitId = 2;
    request.initial.position = { 10, 20, 0 };
    request.initial.velocity = { 3, 4, 0 };
    request.initial.totalFrame = 30;
    return request;
}

TestAttackWorld attackWorld()
{
    TestAttackWorld world;
    world.hitRadius = SceneHitRadius;
    world.minimumVectorNorm = TestMinimumVectorNorm;
    world.defaultProjectileSpeed = SceneProjectileSpeed;
    return world;
}
}  // namespace

TEST_CASE("Ranged hit visuals use each swept entry point without moving the combat projectile", "[battle][attack]")
{
    auto world = attackWorld();
    world.hitRadius = 5;
    auto units = runtimeUnits({unit(1, 0, -30, 0), unit(2, 1, 3, 0), unit(3, 1, 30, 3), unit(4, 1, 80, -5)});
    auto shot = attack(10, 1, 0, 0);
    shot.state.attackForm = BattleAttackForm::Ranged;
    shot.state.velocity = {100, 0};
    shot.state.through = true;
    world.addAttack(std::move(shot));
    const auto events = world.tick(units);
    BattlePresentationFrame output;
    for (const auto& event : events)
    {
        if (event.type != BattleAttackEventType::Hit) continue;
        appendProjectileEvents(event, world, output);
        CHECK(output.gameplayEvents.back().position.x == 100);
    }
    const auto& contacts = output.visualEvents;
    REQUIRE(contacts.size() == 3);
    CHECK(contacts[0].position.x == 0);
    CHECK(contacts[1].position.x == Catch::Approx(26));
    CHECK(contacts[2].position.x == Catch::Approx(80));
    for (const auto& hit : contacts) CHECK(hit.position.y == 0);
}

TEST_CASE("Qi fronts contact every enemy swept in the fan once", "[battle][attack][wave]")
{
    auto world = attackWorld();
    world.hitRadius = 64;
    world.waveTargetRadius = 4;
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 98, 20), unit(3, 1, 98, -20),
        unit(4, 1, 90, 70), unit(5, 1, 200, 0), unit(6, 1, -100, 0), unit(7, 0, 100, 0)});
    auto wave = attack(10, 1, 0, 0);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Fan;
    wave.state.velocity = {100, 0};
    wave.state.through = true;
    wave.state.totalFrame = 6;
    world.addAttack(std::move(wave));
    const auto first = world.tick(units);
    CHECK(world.hasEvent(first, BattleAttackEventType::Hit, 10, 2));
    CHECK(world.hasEvent(first, BattleAttackEventType::Hit, 10, 3));
    for (const auto& event : first)
    {
        if (event.type != BattleAttackEventType::Hit) continue;
        CHECK((event.position - units.require(event.unitId).motion.position).norm() == Catch::Approx(0));
        BattlePresentationFrame output;
        appendProjectileEvents(event, world, output);
        REQUIRE(output.visualEvents.size() == 1);
        CHECK((output.visualEvents.front().position - event.position).norm() == Catch::Approx(0));
    }
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 4));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 5));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 6));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 7));
    const auto second = world.tick(units);
    CHECK(world.hasEvent(second, BattleAttackEventType::Hit, 10, 5));
    CHECK_FALSE(world.hasEvent(second, BattleAttackEventType::Hit, 10, 2));
    CHECK_FALSE(world.hasEvent(second, BattleAttackEventType::Hit, 10, 3));
    CHECK(world.active.front().contactQueue.empty());
}

TEST_CASE("Only the first fan sweep covers the launch gap, bounded by the release pose and body radius",
    "[battle][attack][fan-wave]")
{
    auto world = attackWorld();
    world.waveTargetRadius = 4;
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 0, 1), unit(3, 1, 0, -1),
        unit(4, 1, 5, 10), unit(5, 1, 0, 40)});
    auto wave = attack(10, 1, 0, 20);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Fan;
    wave.state.travelOrigin = wave.state.position;
    wave.state.fanLaunchOffset = 20;
    wave.state.velocity = {0, 5};
    wave.state.through = true;
    wave.state.totalFrame = 6;
    world.addAttack(std::move(wave));
    const auto first = world.tick(units);
    CHECK(world.hasEvent(first, BattleAttackEventType::Hit, 10, 2));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 3));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 4));
    units.require(5).motion.position = {0, 15};
    const auto second = world.tick(units);
    CHECK_FALSE(world.hasEvent(second, BattleAttackEventType::Hit, 10, 5));
}

TEST_CASE("Hit potency combines follow-up strength, travel and chain falloff before capping proc odds", "[battle][attack][potency]")
{
    BattleAttackHit hit;
    hit.payload.totalFrame = 20;
    hit.payload.attackForm = BattleAttackForm::Ring;
    hit.travelDecayPct = 80;
    for (const auto [strength, frame, expectedChance] : {
             std::tuple{100, 0, 15.0}, {130, 0, 15.0}, {130, 20, 3.9},
             {100, 20, 3.0}, {20, 20, 0.6}, {0, 10, 0.0}})
    {
        hit.payload.strengthPct = strength;
        hit.frame = frame;
        hit.provenance.hitPotencyBasisPoints = hit.hitPotencyBasisPoints();
        CHECK(hit.provenance.hitProcChancePct(15) == Catch::Approx(expectedChance));
    }
    hit.payload.attackForm = BattleAttackForm::Chain;
    hit.travelDecayPct = 30;
    hit.frame = 10;
    hit.payload.strengthPct = 20;
    hit.bounceDamageReductionPct = 25;
    CHECK(hit.hitPotencyBasisPoints() == 1275);
    hit.provenance.hitPotencyBasisPoints = hit.hitPotencyBasisPoints();
    CHECK(hit.provenance.hitProcChancePct(150) == Catch::Approx(12.75));
    CHECK(hit.provenance.hitProcChancePct(-10) == 0.0);
    hit.payload.strengthPct = 30'000'000;
    hit.bounceDamageReductionPct = 0;
    hit.frame = 1;
    hit.payload.totalFrame = 10;
    hit.provenance.hitPotencyBasisPoints = hit.hitPotencyBasisPoints();
    CHECK(hit.provenance.hitPotencyBasisPoints == 2'910'000'000LL);
    CHECK(hit.provenance.hitProcChancePct(15) == 15.0);
}

TEST_CASE("Radial qi reaches all directions at its advancing front", "[battle][attack][wave]")
{
    auto world = attackWorld();
    world.hitRadius = 64;
    world.waveTargetRadius = 4;
    world.tagConfig.ring.travelDecayPct = 77;
    BattleAttackProvenance pending;
    int step = 80;
    SECTION("normal rings advance at 80% of projectile speed") {}
    SECTION("ultimate rings advance at full projectile speed")
    {
        pending.cast.ultimate = true;
        step = 100;
    }
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, -step, 0), unit(3, 1, 0, step),
        unit(4, 1, 2 * step, 0), unit(5, 1, step, 0), unit(6, 1, 3 * step + 2, 0), unit(7, 1, 3 * step + 5, 0)});
    units.require(5).invincible = 1;
    auto wave = attack(10, 1, 0, 0);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Ring;
    wave.state.totalFrame = 3;
    wave.state.velocity = {static_cast<float>(step), 0};
    wave.state.skillProjectileSpeed = 100;
    wave.state.through = true;
    world.addAttack(std::move(wave), pending);
    const auto first = world.tick(units);
    CHECK(world.hasEvent(first, BattleAttackEventType::Hit, 10, 2));
    CHECK(world.hasEvent(first, BattleAttackEventType::Hit, 10, 3));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 4));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::Hit, 10, 5));
    for (const auto& event : first)
        if (event.type == BattleAttackEventType::Hit)
        {
            const auto& payload = world.active[event.attackIndex].state;
            CHECK(payload.attackForm == BattleAttackForm::Ring);
            CHECK(payload.velocity.norm() == Catch::Approx(step));
            CHECK(payload.derivedProjectileSpeed() == Catch::Approx(100));
        }
    const auto second = world.tick(units);
    CHECK(world.hasEvent(second, BattleAttackEventType::Hit, 10, 4));
    const auto third = world.tick(units);
    CHECK(world.hasEvent(third, BattleAttackEventType::Hit, 10, 6));
    CHECK_FALSE(world.hasEvent(third, BattleAttackEventType::Hit, 10, 7));
    for (const auto& event : third)
        if (event.type == BattleAttackEventType::Hit)
            CHECK(world.contact(event).hitPotencyBasisPoints() == 2300);
}

TEST_CASE("Ring ultimates scale only the intended target before travel decay", "[battle][attack][wave][potency]")
{
    auto world = attackWorld();
    world.tagConfig.ring.travelDecayPct = 60;
    world.tagConfig.ring.ultimatePrimaryStrengthPct = 160;
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 50, 0), unit(3, 1, 0, 100), unit(4, 1, -200, 0)});
    auto wave = attack(10, 1, 0, 0);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Ring;
    wave.state.primaryTargetUnitId = 3;
    wave.state.through = true;
    wave.state.velocity = {100, 0};
    wave.state.totalFrame = 2;
    BattleAttackProvenance pending{.cast = {.ultimate = true}};
    std::vector<int> expected{70, 70, 40};
    SECTION("A nearer enemy is hit first") { expected = {70, 112, 40}; }
    SECTION("The selected enemy is at the edge")
    {
        wave.state.primaryTargetUnitId = 4;
        expected = {70, 70, 64};
    }
    SECTION("An immune target does not transfer the bonus")
    {
        units.require(3).invincible = 1;
        expected = {70, 40};
    }
    SECTION("A normal ring has no bonus") { pending.cast.ultimate = false; }
    SECTION("A secondary attack has no bonus") { pending.mainHit = false; }
    SECTION("The configured multiplier respects a cast modifier")
    {
        world.tagConfig.ring.ultimatePrimaryStrengthPct = 150;
        wave.state.strengthPct = 80;
        expected = {56, 84, 32};
    }
    world.addAttack(std::move(wave), pending);
    const BattleHitResolutionInput input{.ignoreFacing = true, .defenderFacing = {1, 0}, .resolvedBaseDamage = 100};
    std::vector<int> damage;
    for (int frame = 0; frame < 2; ++frame)
        for (const auto& event : world.tick(units))
        {
            if (event.type != BattleAttackEventType::Hit) continue;
            auto hit = world.contact(event);
            damage.push_back(input.shapeDamage(hit).toInt());
            hit.provenance.hitPotencyBasisPoints = hit.hitPotencyBasisPoints();
            CHECK(hit.provenance.hitPotencyBasisPoints == damage.back() * 100);
            CHECK(hit.provenance.hitProcChancePct(100) == std::min(100, damage.back()));
            CHECK(hit.payload.strengthPct == world.active.front().state.strengthPct);
        }
    CHECK(damage == expected);
}

TEST_CASE("Each bounce effect starts at the original target alongside the native chain", "[battle][attack][conduction][bounce]")
{
    auto world = attackWorld();
    world.tagConfig.chain.travelDecayPct = 0;
    world.tagConfig.chain.ultimateOpeningStrengthPct = 120;
    auto request = spawnRequest();
    request.initial.attackForm = BattleAttackForm::Chain;
    request.initial.position = {0, 0};
    request.initial.aimChainAt({20, 0});
    request.initial.remainingBounces = 2;
    request.initial.bounceRange = 110;
    request.initial.bounceDamageReductionPerBouncePct = 25;
    request.provenance.cast.ultimate = true;
    request.provenance.sharedHitGroupId = 7;
    world.spawn(std::move(request));
    const auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 20, 0),
        unit(3, 1, 80, 0), unit(4, 1, 150, 0), unit(5, 1, 200, 0)});
    for (int frame = 1; frame < BattleChainTravelFrames; ++frame) world.tick(units);
    REQUIRE(world.hasEvent(world.startFrame(units), BattleAttackEventType::Hit, 0, 2));
    const std::array<KysChess::ProjectileBounceAttackBehavior, 3> paths{{
        {3, 100, 59}, {1, 100, 60}, {2, 100, 70},
    }};
    const auto events = world.settle(0, units, paths);
    CHECK(std::ranges::count(events, BattleAttackEventType::Bounce, &BattleAttackEvent::type) == 3);
    REQUIRE(world.active.size() == 4);
    CHECK(world.active[1].state.bounceRange == 110);
    CHECK(world.active[2].state.bounceRange == 60);
    CHECK(world.active[3].state.bounceRange == 70);
    CHECK(world.active[1].state.remainingBounces == 1);
    CHECK(world.active[2].state.remainingBounces == 0);
    CHECK(world.active[3].state.remainingBounces == 1);
    for (int i = 1; i <= 3; ++i)
    {
        const auto& hop = world.active[i];
        CHECK(hop.provenance.parentAttackId == world.active[0].provenance.attackId);
        CHECK(hop.provenance.sharedHitGroupId == (i == 1 ? 7 : 0));
        CHECK(hop.provenance.mainHit == (i == 1));
        CHECK(hop.state.preferredTargetUnitId == 3);
        CHECK(hop.state.position.x == 20);
        CHECK(hop.hitUnitIds == std::vector{2});
    }

    std::vector<int> power;
    std::vector<bool> mainHits;
    for (int frame = 0; frame < 3 * BattleChainTravelFrames; ++frame)
        for (const auto& event : world.tick(units))
        {
            if (event.type != BattleAttackEventType::Hit) continue;
            const auto hit = world.contact(event);
            power.push_back(static_cast<int>(hit.hitPotencyBasisPoints() / 100));
            mainHits.push_back(hit.provenance.mainHit);
        }
    CHECK(power == std::vector{95, 95, 95, 70, 70});
    CHECK(mainHits == std::vector{true, false, false, true, false});
}

TEST_CASE("Spawns assign sequential IDs and transfer the reserved attack to the live cast", "[battle][attack][lineage]")
{
    auto world = attackWorld();
    world.nextAttackId = 40;
    auto request = spawnRequest();
    request.provenance.cast.ultimate = true;
    request.provenance.sharedHitGroupId = 7;
    const auto event = world.spawn(request);
    REQUIRE(event.type == BattleAttackEventType::AttackSpawned);
    const auto& attack = world.active[event.attackIndex];
    CHECK(attack.id == 40);
    CHECK(event.unitId == 2);
    CHECK(attack.state.visualEffectId == 33);
    CHECK(attack.provenance.attackId == battleAttackIdFromRuntimeId(40));
    CHECK(attack.provenance.cast.ultimate);
    CHECK(attack.provenance.sharedHitGroupId == 7);
    CHECK(world.lifecycle.work().at(attack.castWork.id).kind == CastWorkKind::LiveAttack);
    world.spawn(request);
    CHECK(world.active.back().id == 41);
}

TEST_CASE("BattleAttackSystem_SpawnAllowsDerivedProjectileAttackerToDifferFromCastOwner",
          "[battle][attack][unit][attack_source]")
{
    auto world = attackWorld();
    BattleCastLifecycle lifecycle;
    const auto cast = lifecycle.beginCast({
        .sourceUnitId = 1,
        .magicId = 62,
        .ultimate = false,
        .origin = CastOriginKind::Normal,
    });
    const auto reservation = lifecycle.reserveAttack(cast.provenance.castId, {
        .origin = BattleAttackOriginKind::CastDerived,
        .rootAttack = false,
    });
    auto request = spawnRequest();
    request.initial.attackSourceUnitId = 7;
    request.provenance = reservation.provenance;
    request.castWork = reservation.work;

    const auto event = world.spawn(std::move(request), lifecycle);

    const auto& spawned = world.active[event.attackIndex];
    CHECK(spawned.state.attackSourceUnitId == 7);
    CHECK(spawned.provenance.cast.sourceUnitId == 1);
    CHECK(event.unitId == 2);
}

TEST_CASE("BattleAttackSystem_HitEventKeepsPreferredTargetSeparateFromContact", "[battle][attack][unit][preferred_target]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 40, 0), unit(9, 1, 200, 0) });
    units.require(9).alive = false;
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.preferredTargetUnitId = 9;
    world.addAttack(std::move(projectile));

    const auto events = world.tick(units);
    const auto hit = std::ranges::find_if(events, [](const BattleAttackEvent& event)
    {
        return event.type == BattleAttackEventType::Hit;
    });

    REQUIRE(hit != events.end());
    CHECK(hit->unitId == 2);
    CHECK(world.active[hit->attackIndex].state.preferredTargetUnitId == 9);
}

TEST_CASE("BattleAttackSystem_InvincibleContactEmitsNonDamagingBlockOnce", "[battle][attack][unit]")
{
    auto world = attackWorld();
    world.hitRadius = SceneHitRadius;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 40, 0) });
    units.require(2).invincible = 1;
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.velocity = { 10, 0, 0 };
    world.addAttack(std::move(projectile));

    auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::BlockedByInvincible, 10, 2));
    CHECK(!world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));

    auto repeated = world.tick(units);

    CHECK(!world.hasEvent(repeated, BattleAttackEventType::BlockedByInvincible, 10, 2));
    CHECK(!world.hasEvent(repeated, BattleAttackEventType::Hit, 10, 2));

    units.require(2).invincible = 0;
    auto vulnerable = world.tick(units);

    CHECK(world.hasEvent(vulnerable, BattleAttackEventType::Hit, 10, 2));
}

TEST_CASE("Contact waits for the melee volume or travelling projectile to reach the target", "[battle][attack]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, SceneHitRadius + 13, 0)});
    auto strike = attack(10, 1, 0, 0);
    SECTION("melee") { strike.state.operationType = BattleOperationType::Melee; }
    SECTION("projectile")
    {
        strike.state.operationType = BattleOperationType::RangedProjectile;
        strike.state.velocity = {12, 0, 0};
    }
    world.addAttack(std::move(strike));
    CHECK_FALSE(world.hasEvent(world.tick(units), BattleAttackEventType::Hit, 10, 2));
    if (world.active.front().state.operationType == BattleOperationType::Melee)
        world.active.front().state.position = {20, 0, 0};
    CHECK(world.hasEvent(world.tick(units), BattleAttackEventType::Hit, 10, 2));
}

TEST_CASE("BattleAttackSystem_OngoingProjectileCanHitAfterSourceDies", "[battle][attack][unit]")
{
    auto world = attackWorld();
    world.hitRadius = 10.0;
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 50, 0),
    });
    units.require(1).alive = false;
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.velocity = { 100, 0, 0 };
    world.addAttack(std::move(projectile));

    auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
}

TEST_CASE("BattleAttackSystem_FastPreferredProjectileCanHitCloseTargetBehindSpawnOffset", "[battle][attack][unit]")
{
    auto world = attackWorld();
    world.hitRadius = 10.0;
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 40, 0),
    });
    auto projectile = attack(10, 1, 72, 0);
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.velocity = { 60, 0, 0 };
    world.addAttack(std::move(projectile));

    auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
}

TEST_CASE("Only piercing shots reach later targets and each contact happens once", "[battle][attack][pierce]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 30, 0), unit(3, 1, 120, 0)});
    auto projectile = attack(10, 1, 0, 0);
    bool piercing{};
    SECTION("ordinary shot") {}
    SECTION("piercing shot") { piercing = true; }
    projectile.state.through = piercing;
    world.addAttack(std::move(projectile));
    CHECK(world.hasEvent(world.tick(units), BattleAttackEventType::Hit, 10, 2));
    world.active.front().state.velocity = {90, 0, 0};
    const auto second = world.tick(units);
    CHECK_FALSE(world.hasEvent(second, BattleAttackEventType::Hit, 10, 2));
    CHECK(world.hasEvent(second, BattleAttackEventType::Hit, 10, 3) == piercing);
}

TEST_CASE("BattleAttackSystem_SharedHitGroupPreventsDuplicateHitsAcrossProjectiles", "[battle][attack][unit]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 30, 0) });
    auto first = attack(10, 1, 0, 0);
    first.state.through = true;
    auto second = attack(11, 1, 0, 0);
    second.state.through = true;
    world.addAttack(std::move(first), { .sharedHitGroupId = 7 });
    world.addAttack(std::move(second), { .sharedHitGroupId = 7 });

    auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    CHECK(!world.hasEvent(events, BattleAttackEventType::Hit, 11, 2));
    REQUIRE(world.sharedHitGroupTargets[7].size() == 1);
    CHECK(world.sharedHitGroupTargets[7][0] == 2);
}

TEST_CASE("BattleAttackSystem_RequiredPreferredTargetExpiresWhenTargetInvalid", "[battle][attack][unit]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 30, 0) });
    units.require(2).alive = false;
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.requirePreferredTarget = true;
    projectile.state.totalFrame = 20;
    world.addAttack(std::move(projectile));

    auto events = world.tick(units);

    CHECK(world.active[0].finishReason);
    CHECK(world.active[0].frame == 15);
    CHECK(world.hasEvent(events, BattleAttackEventType::TargetLost, 10));
}

TEST_CASE("BattleAttackSystem_TrackingPreservesSpeedWhileTurningTowardTarget", "[battle][attack][unit]")
{
    auto world = attackWorld();
    world.hitRadius = TightTrackingHitRadius;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 100, 100) });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.track = true;
    projectile.state.velocity = { 10, 0, 0 };
    world.addAttack(std::move(projectile));

    world.tick(units);

    CHECK(world.active[0].state.velocity.y > 0.0f);
    CHECK(world.active[0].state.velocity.x > 0.0f);
}

TEST_CASE("BattleAttackSystem_TrackingProjectileStopsSteeringAfterFirstThroughHit", "[battle][attack][unit]")
{
    auto world = attackWorld();
    world.hitRadius = TightTrackingHitRadius;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 100, 100) });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.track = true;
    projectile.state.through = true;
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.velocity = { 10, 0, 0 };
    projectile.hitUnitIds.push_back(2);
    world.addAttack(std::move(projectile));

    world.tick(units);

    CHECK(world.active[0].state.velocity.x == Catch::Approx(10.0f));
    CHECK(world.active[0].state.velocity.y == Catch::Approx(0.0f));
}

TEST_CASE("Expanding rings intercept moving enemy shots only at the wavefront",
    "[battle][attack][projectile_sweep][yue]")
{
    auto world = attackWorld();
    const auto units = runtimeUnits({unit(1, 0, 500, 0), unit(2, 1, 600, 0)});
    auto ring = attack(10, 1, 50, 0);
    ring.state.delivery = BattleAttackDelivery::Effect;
    ring.state.attackForm = BattleAttackForm::Ring;
    ring.state.travelOrigin = {};
    ring.state.velocity = {20, 0};
    ring.state.projectileClearRadiusPct = 100;
    world.addAttack(std::move(ring));
    auto crossing = attack(11, 2, 0, -120);
    crossing.state.velocity = {0, 240};
    world.addAttack(std::move(crossing));
    world.addAttack(attack(12, 2, 0, 40));
    world.addAttack(attack(13, 2, 0, 71));
    world.addAttack(attack(14, 1, 0, 60));
    auto contact = attack(15, 2, 0, 60);
    contact.state.delivery = BattleAttackDelivery::Contact;
    world.addAttack(std::move(contact));
    auto escaping = attack(16, 2, 0, 60);
    escaping.state.velocity = {0, 30};
    world.addAttack(std::move(escaping));
    const auto frame = world.tick(units);
    CHECK(world.hasEvent(frame, BattleAttackEventType::ProjectileCleared, 11));
    REQUIRE(world.active[1].ringIntercept);
    CHECK(world.active[1].ringIntercept->y == Catch::Approx(-120.0 + 240.0 * 70 / 260));
    for (int id = 12; id <= 16; ++id)
        CHECK_FALSE(world.hasEvent(frame, BattleAttackEventType::ProjectileCleared, id));
}

TEST_CASE("BattleAttackSystem_ProjectileSweepClearsEveryEnemyBeforeContact",
          "[battle][attack][unit][projectile_sweep]")
{
    auto world = attackWorld();
    world.hitRadius = 10;
    const auto units = runtimeUnits({ unit(1, 0, 50, 0), unit(2, 1, 75, 0) });
    auto sweep = attack(10, 1, 0, 0);
    sweep.state.velocity = { 100, 0, 0 };
    sweep.state.through = true;
    sweep.state.projectileClearRadiusPct = 150;
    world.addAttack(std::move(sweep));

    for (int id = 11; id <= 14; ++id)
    {
        auto target = attack(id, 2, 20 * (id - 10), 0);
        if (id == 12)
        {
            target.state.position = { 50, -100, 0 };
            target.state.velocity = { 0, 200, 0 };
        }
        if (id == 13) target.state.payloadClass = BattleProjectilePayloadKind::ScriptedControl;
        if (id == 14) target.state.payloadClass = BattleProjectilePayloadKind::ScriptedDamage;
        BattleAttackProvenance pending;
        pending.cast.ultimate = id == 12;
        world.addAttack(std::move(target), pending);
    }
    auto friendly = attack(15, 1, 50, 0);
    world.addAttack(std::move(friendly));
    auto outside = attack(16, 2, 50, 16);
    world.addAttack(std::move(outside));
    auto contact = attack(17, 2, 50, 0);
    contact.state.delivery = BattleAttackDelivery::Contact;
    world.addAttack(std::move(contact));
    auto effect = attack(18, 2, 50, 0);
    effect.state.delivery = BattleAttackDelivery::Effect;
    world.addAttack(std::move(effect));

    const auto events = world.tick(units);
    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    CHECK_FALSE(world.active.front().finishReason);
    for (int id = 11; id <= 14; ++id)
    {
        CHECK_FALSE(world.hasEvent(events, BattleAttackEventType::Hit, id, 1));
        CHECK(world.hasEvent(events, BattleAttackEventType::ProjectileCleared, id));
        const auto& cleared = world.active[id - 10];
        CHECK(cleared.finishReason == AttackFinishReason::ProjectileCleared);
        CHECK(cleared.contactQueue.empty());
        const auto clearEvent = std::ranges::find_if(events, [&](const auto& event)
            { return event.type == BattleAttackEventType::ProjectileCleared && world.active[event.attackIndex].id == id; });
        REQUIRE(clearEvent != events.end());
        BattlePresentationFrame output;
        appendProjectileEvents(*clearEvent, world, output);
        REQUIRE(output.visualEvents.size() == 1);
        CHECK(output.visualEvents.front().type == BattleVisualEventType::ProjectileCleared);
    }
    CHECK_FALSE(world.active[5].finishReason);
    CHECK_FALSE(world.active[6].finishReason);
    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 17, 1));
    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 18, 1));
    world.completeFinished(world.lifecycle);
    for (int i = 1; i <= 4; ++i)
    {
        CHECK(world.active[i].finishReason == AttackFinishReason::ProjectileCleared);
        CHECK_FALSE(world.active[i].castWork.valid());
    }
    world.eraseFinished();
    CHECK(std::ranges::none_of(world.active, [](const auto& value)
    {
        return value.id >= 11 && value.id <= 14;
    }));
}

TEST_CASE("BattleAttackSystem_ProjectileSweepRadiusAndContinuedTravel",
          "[battle][attack][unit][projectile_sweep]")
{
    int radiusPct = 100;
    SECTION("same hit radius") {}
    SECTION("larger hit radius") { radiusPct = 150; }
    auto world = attackWorld();
    world.hitRadius = 10;
    const auto units = runtimeUnits({ unit(1, 0, -500, 0), unit(2, 1, 500, 0) });
    auto sweep = attack(10, 1, 0, 0);
    sweep.state.velocity = { 100, 0, 0 };
    sweep.state.projectileClearRadiusPct = radiusPct;
    world.addAttack(std::move(sweep));
    world.addAttack(attack(11, 2, 50, radiusPct / 10.0));
    world.addAttack(attack(12, 2, 50, radiusPct / 10.0 + 1));
    world.addAttack(attack(13, 2, 175, 0));
    const auto first = world.tick(units);
    CHECK(world.hasEvent(first, BattleAttackEventType::ProjectileCleared, 11));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::ProjectileCleared, 12));
    CHECK_FALSE(world.hasEvent(first, BattleAttackEventType::ProjectileCleared, 13));
    world.completeFinished(world.lifecycle);
    world.eraseFinished();
    const auto second = world.tick(units);
    CHECK(world.hasEvent(second, BattleAttackEventType::ProjectileCleared, 13));
    CHECK_FALSE(world.active.front().finishReason);
}

TEST_CASE("BattleAttackSystem_OpposingProjectileSweepsClearEachOther",
          "[battle][attack][unit][projectile_sweep]")
{
    auto world = attackWorld();
    const auto units = runtimeUnits({ unit(1, 0, -500, 0), unit(2, 1, 500, 0) });
    for (int id = 1; id <= 2; ++id)
    {
        auto sweep = attack(id, id, 0, 0);
        sweep.state.projectileClearRadiusPct = 100;
        world.addAttack(std::move(sweep));
    }
    const auto events = world.tick(units);
    CHECK(world.hasEvent(events, BattleAttackEventType::ProjectileCleared, 1));
    CHECK(world.hasEvent(events, BattleAttackEventType::ProjectileCleared, 2));
    world.completeFinished(world.lifecycle);
    world.eraseFinished();
    CHECK(world.active.empty());
}

TEST_CASE("A bounce opens work on the same cast only after settlement", "[battle][attack][lineage]")
{
    auto world = attackWorld();
    world.nextAttackId = 20;
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 20, 0), unit(3, 1, 80, 0), unit(4, 1, 130, 0)});
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.velocity = {10, 0, 0};
    projectile.state.remainingBounces = 2;
    projectile.state.bounceRange = 120;
    world.addAttack(std::move(projectile));
    auto events = world.startFrame(units);
    REQUIRE(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    REQUIRE(world.active.size() == 1);
    CHECK(world.active.front().contactQueue.back() == 2);
    CHECK_FALSE(world.active.front().finishReason);
    CHECK_FALSE(world.hasEvent(events, BattleAttackEventType::Bounce, 10, 3));

    events = world.settle(10, units);
    REQUIRE(world.hasEvent(events, BattleAttackEventType::Bounce, 10, 3));
    REQUIRE(world.active.size() == 2);
    const auto& source = world.active.front();
    const auto& bounce = world.active.back();
    CHECK(source.finishReason);
    CHECK(source.contactQueue.empty());
    CHECK(source.state.remainingBounces == 0);
    CHECK(bounce.id == 20);
    CHECK(bounce.state.preferredTargetUnitId == 3);
    CHECK(bounce.state.requirePreferredTarget);
    CHECK(bounce.state.totalFrame == BattleChainTravelFrames);
    CHECK(bounce.state.remainingBounces == 1);
    CHECK(bounce.state.totalBounceFalloffPct == 25);
    CHECK(bounce.state.position.x == Catch::Approx(20.0f));
    CHECK(bounce.state.velocity.x > 0.0f);
    CHECK(bounce.provenance.parentAttackId == source.provenance.attackId);
    CHECK(bounce.provenance.cast.castId == source.provenance.cast.castId);
    CHECK(bounce.provenance.propagation == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(world.lifecycle.work().at(bounce.castWork.id).kind == CastWorkKind::LiveAttack);
    CHECK(world.lifecycle.runtime(source.provenance.cast.castId).outstandingWork == 2);
    CHECK(world.active[events.front().bounceIndex].id == bounce.id);
}

TEST_CASE("Chain damage and hit potency fall by a fixed amount from the opening strength", "[battle][attack][conduction]")
{
    auto world = attackWorld();
    world.tagConfig.chain.travelDecayPct = 0;
    bool ultimate = false;
    std::vector<int> expected{100, 75, 50, 25};
    SECTION("Ordinary opening") {}
    SECTION("Ultimate opening")
    {
        ultimate = true;
        world.tagConfig.chain.ultimateOpeningStrengthPct = 120;
        expected = {120, 95, 70, 45};
    }
    SECTION("A jump can still be stronger than an ordinary hit")
    {
        ultimate = true;
        world.tagConfig.chain.ultimateOpeningStrengthPct = 140;
        expected = {140, 115, 90, 65};
    }
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 20, 0),
        unit(3, 1, 80, 0), unit(4, 1, 140, 0), unit(5, 1, 200, 0), unit(6, 1, 260, 0)});
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.attackForm = BattleAttackForm::Chain;
    projectile.state.bounceDamageReductionPerBouncePct = 25;
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.aimChainAt({20, 0});
    projectile.state.remainingBounces = 3;
    projectile.state.bounceRange = 70;
    world.addAttack(std::move(projectile), {.cast = {.ultimate = ultimate}});
    BattleRuntimeRandom random(1u);
    const BattleHitResolutionInput input{
        .ignoreFacing = true, .attackerPosition = {-1, 0}, .defenderFacing = {1, 0},
        .defenderMaxHp = 1000, .resolvedBaseDamage = 100,
    };
    std::vector<int> damage;
    for (int frame = 1; frame <= 5 * BattleChainTravelFrames; ++frame)
        for (const auto& event : world.tick(units))
            if (event.type == BattleAttackEventType::Hit)
            {
                CHECK(frame == (int(damage.size()) + 1) * BattleChainTravelFrames);
                auto hit = world.contact(event);
                const auto result = BattleHitResolver().resolve(hit, input, random);
                REQUIRE_FALSE(result.damage.empty());
                damage.push_back(result.damage.back().request.baseDamage);
                CHECK(hit.hitPotencyBasisPoints() == damage.back() * 100);
                CHECK(hit.provenance.mainHit);
            }
    CHECK(damage == expected);
}

TEST_CASE("Reflection returns the moving projectile and suppresses pending hits and bounces", "[battle][attack][projectile_reflection]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 20, 0), unit(3, 1, 30, 0)});
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.through = true;
    projectile.state.remainingBounces = 3;
    projectile.state.bounceRange = 140;
    projectile.state.strengthPct = 175;
    projectile.spiral = BattleSpiralMotion{.center = {10, 0, 0}, .radius = 1, .radiusGrowth = 0.5f};
    world.addAttack(std::move(projectile));
    auto events = world.startFrame(units);
    REQUIRE(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    events.clear();
    const auto reflected = world.settleHit(0, units, world.lifecycle, events, true);
    REQUIRE(reflected);
    CHECK(events.empty());
    REQUIRE(world.active.size() == 1);
    CHECK(world.active.front().finishReason == AttackFinishReason::ReflectedAtHit);
    CHECK(reflected->initial.remainingBounces == 3);
    CHECK(reflected->initial.strengthPct == 175);
    REQUIRE(reflected->spiral);
    CHECK(reflected->spiral->radius == Catch::Approx(1.5f));
}

TEST_CASE("BattleAttackSystem_BounceLastHitReportsChainEnded", "[battle][attack][unit]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 20, 0) });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.bounceRange = 120;
    world.addAttack(std::move(projectile), {
        .origin = BattleAttackOriginKind::Bounce,
    });

    auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    CHECK(world.hasEvent(events, BattleAttackEventType::ChainEnded, 10, 2));
}

TEST_CASE("A failed bounce consumes the projectile and reports no next target", "[battle][attack][bounce]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({unit(1, 0, 0, 0), unit(2, 1, 20, 0), unit(3, 1, 80, 0)});
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.remainingBounces = 2;
    projectile.state.bounceRange = 120;
    SECTION("out of range") { projectile.state.bounceRange = 50; }
    SECTION("already hit") { projectile.hitUnitIds = {3}; }
    world.addAttack(std::move(projectile));
    auto events = world.tick(units);
    REQUIRE(world.active.size() == 1);
    CHECK(world.active.front().finishReason);
    CHECK(world.active.front().state.remainingBounces == 0);
    CHECK(world.hasEvent(events, BattleAttackEventType::ChainNoTargetInRange, 10, 2));
}

TEST_CASE("BattleAttackSystem_BounceCannotTriggerWithoutHitEvent", "[battle][attack][unit]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, SceneHitRadius + 1.0, 0),
        unit(3, 1, SceneHitRadius + SceneBounceSpawnDistance, 0),
    });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.remainingBounces = 1;
    projectile.state.bounceRange = static_cast<int>(SceneTileWidth * 4);
    world.addAttack(std::move(projectile));

    auto events = world.tick(units);

    CHECK(!world.hasEvent(events, BattleAttackEventType::Hit, 10, 2));
    CHECK(!world.hasEvent(events, BattleAttackEventType::Bounce, 10, 3));
    REQUIRE(world.active.size() == 1);
    CHECK(world.active[0].state.remainingBounces == 1);
    CHECK_FALSE(world.active[0].finishReason);
}

TEST_CASE("BattleAttackSystem_FinishedAttackCompletesItsLiveWorkAtTheFinishBoundary",
          "[battle][attack][lineage]")
{
    auto world = attackWorld();
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.totalFrame = 1;
    world.addAttack(std::move(projectile));
    const auto castId = world.active.front().provenance.cast.castId;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 500, 0) });

    const auto events = world.tick(units);

    CHECK(world.hasEvent(events, BattleAttackEventType::Expired, 10));
    REQUIRE(world.active.front().finishReason);
    CHECK(*world.active.front().finishReason == AttackFinishReason::Expired);
    CHECK(world.active.front().castWork.valid());
    CHECK(world.lifecycle.runtime(castId).outstandingWork == 1);

    world.completeFinished(world.lifecycle);

    CHECK_FALSE(world.active.front().castWork.valid());
    CHECK(world.lifecycle.runtime(castId).outstandingWork == 0);
    const auto& aggregate = world.lifecycle.runtime(castId).aggregate;
    REQUIRE(aggregate.attacksByOrdinal.at(0).finishReason);
    CHECK(*aggregate.attacksByOrdinal.at(0).finishReason == AttackFinishReason::Expired);

    world.eraseFinished();
    CHECK(world.active.empty());
}

TEST_CASE("BattleAttackSystem_BattleEndClearsAlreadyFinishedPresentationAttackWithoutCompletingTwice",
          "[battle][attack][lineage]")
{
    auto world = attackWorld();
    auto finished = attack(10, 1, 0, 0);
    finished.state.totalFrame = 1;
    world.addAttack(std::move(finished));
    const auto finishedCastId = world.active.front().provenance.cast.castId;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 500, 0) });
    world.tick(units);
    world.completeFinished(world.lifecycle);
    REQUIRE(world.active.front().finishReason);
    CHECK_FALSE(world.active.front().castWork.valid());

    auto live = attack(11, 1, 0, 0);
    world.addAttack(std::move(live), {.sharedHitGroupId = 7});
    const auto liveCastId = world.active.back().provenance.cast.castId;

    world.cancelAllForBattleEnd(world.lifecycle);

    CHECK(world.active.empty());
    CHECK(world.sharedHitGroupTargets.empty());
    CHECK(world.lifecycle.work().empty());
    CHECK(*world.lifecycle.runtime(finishedCastId)
               .aggregate.attacksByOrdinal.at(0).finishReason
        == AttackFinishReason::Expired);
    CHECK(*world.lifecycle.runtime(liveCastId)
               .aggregate.attacksByOrdinal.at(0).finishReason
        == AttackFinishReason::BattleEnded);
}

TEST_CASE("BattleAttackSystem_NonThroughWaveFollowUpStopsAfterOneSameFrameContact", "[battle][attack][unit][wave]")
{
    auto world = attackWorld();
    world.waveTargetRadius = 15.0;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 20, 0), unit(3, 1, 24, 0) });
    auto wave = attack(10, 1, 0, 0);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Ring;
    wave.state.through = false;
    wave.state.velocity = { 40.0f, 0.0f, 0.0f };
    wave.state.totalFrame = 10;
    wave.state.travelOrigin = { 0.0f, 0.0f, 0.0f };
    world.addAttack(std::move(wave));

    const auto firstEvents = world.startFrame(units);
    REQUIRE(world.hasEvent(firstEvents, BattleAttackEventType::Hit, 10, 2));
    REQUIRE_FALSE(world.hasEvent(firstEvents, BattleAttackEventType::Hit, 10, 3));

    const auto settle = world.settle(10, units);
    CHECK(world.active[0].finishReason);
    CHECK(world.active[0].contactQueue.empty());
    CHECK_FALSE(world.hasEvent(settle, BattleAttackEventType::Hit, 10, 3));
}

TEST_CASE("BattleAttackSystem_RingWaveSpawnsBounceAndKeepsSweeping", "[battle][attack][unit][wave][bounce]")
{
    auto world = attackWorld();
    world.waveTargetRadius = 15.0;
    auto units = runtimeUnits({ unit(1, 0, 0, 0), unit(2, 1, 20, 0), unit(3, 1, 100, 0), unit(4, 1, 65, 0) });
    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Effect,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.initial.attackSourceUnitId = 1;
    request.initial.operationType = BattleOperationType::RangedProjectile;
    request.initial.attackForm = BattleAttackForm::Ring;
    request.initial.through = true;
    request.initial.position = { 0.0f, 0.0f, 0.0f };
    request.initial.velocity = { 40.0f, 0.0f, 0.0f };
    request.initial.totalFrame = 10;
    request.initial.bounceDamageReductionPerBouncePct = 25;
    const std::array paths{KysChess::ProjectileBounceAttackBehavior{2, 100, 120}};

    auto wave = BattleAttackInstance{ std::move(request.initial) };
    wave.id = 10;
    wave.state.travelOrigin = { 0.0f, 0.0f, 0.0f };
    world.addAttack(std::move(wave));

    const auto tick1 = world.startFrame(units);
    REQUIRE(world.hasEvent(tick1, BattleAttackEventType::Hit, 10, 2));
    const auto settle1 = world.settle(10, units, paths);
    CHECK(world.hasEvent(settle1, BattleAttackEventType::Bounce, 10, 4));
    REQUIRE(world.active.size() == 2);
    CHECK_FALSE(world.active[0].finishReason);
    CHECK(world.active[0].state.remainingBounces == 0);
    CHECK(world.active[1].state.delivery == BattleAttackDelivery::Projectile);
    CHECK(world.active[1].state.attackForm == BattleAttackForm::Chain);
    CHECK(world.active[1].state.totalBounceFalloffPct == 25);

    const auto tick2 = world.tick(units);
    CHECK(world.hasEvent(tick2, BattleAttackEventType::Hit, 10, 4));
}

TEST_CASE("BattleAttackSystem_PiercingProjectileHitsOverlappingEnemies", "[battle][attack][unit][pierce]")
{
    auto world = attackWorld();
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 20, 0),
        unit(3, 1, 20, 0),
    });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.attackForm = BattleAttackForm::Ranged;
    projectile.state.through = true;
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.requirePreferredTarget = false;
    projectile.state.velocity = { 40.0f, 0.0f, 0.0f };
    projectile.state.totalFrame = 10;
    world.addAttack(std::move(projectile));

    const auto tickEvents = world.startFrame(units);
    REQUIRE(world.hasEvent(tickEvents, BattleAttackEventType::Hit, 10, 2));

    const auto settleFirst = world.settle(10, units);
    REQUIRE(world.hasEvent(settleFirst, BattleAttackEventType::Hit, 10, 3));

    const auto settleSecond = world.settle(10, units);
    CHECK(settleSecond.empty());
    CHECK_FALSE(world.active[0].finishReason);
    CHECK(world.active[0].hitUnitIds == std::vector<int>{ 2, 3 });
}

TEST_CASE("BattleAttackSystem_PiercingChainUltimateKeepsOpeningHitMultiplier", "[battle][attack][unit][pierce][conduction]")
{
    auto world = attackWorld();
    world.tagConfig.chain.ultimateOpeningStrengthPct = 130;
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 20, 0),
        unit(3, 1, 25, 0),
    });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.attackForm = BattleAttackForm::Chain;
    projectile.state.through = true;
    projectile.state.primaryTargetUnitId = 3; // The opening multiplier follows contact order for chains.
    projectile.state.requirePreferredTarget = false;
    projectile.state.strengthPct = 100;
    projectile.state.velocity = { 40.0f, 0.0f, 0.0f };
    projectile.state.totalFrame = 10;
    world.addAttack(std::move(projectile), { .cast = { .ultimate = true }, .mainHit = true });

    const auto tickEvents = world.startFrame(units);
    const auto firstHit = std::ranges::find_if(tickEvents, [](const auto& event) {
        return event.type == BattleAttackEventType::Hit && event.unitId == 2;
    });
    REQUIRE(firstHit != tickEvents.end());
    CHECK(world.contact(*firstHit).payload.strengthPct == 130);

    const auto settleFirst = world.settle(10, units);
    const auto secondHit = std::ranges::find_if(settleFirst, [](const auto& event) {
        return event.type == BattleAttackEventType::Hit && event.unitId == 3;
    });
    REQUIRE(secondHit != settleFirst.end());
    CHECK(world.contact(*secondHit).payload.strengthPct == 100);
}

TEST_CASE("BattleAttackSystem_WaveOrdersSimultaneousContactsByDistanceBeforeUnitId", "[battle][attack][unit][wave][bounce]")
{
    auto world = attackWorld();
    world.waveTargetRadius = 15.0;
    // Lower-ID unit 2 is farther from the wave origin than higher-ID unit 3.
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 35, 0),
        unit(3, 1, 15, 0),
    });
    auto wave = attack(10, 1, 0, 0);
    wave.state.delivery = BattleAttackDelivery::Effect;
    wave.state.attackForm = BattleAttackForm::Ring;
    wave.state.through = true;
    wave.state.velocity = { 40.0f, 0.0f, 0.0f };
    wave.state.totalFrame = 10;
    wave.state.travelOrigin = { 0.0f, 0.0f, 0.0f };
    const std::array paths{KysChess::ProjectileBounceAttackBehavior{1, 100, 120}};
    world.addAttack(std::move(wave));

    const auto tickEvents = world.startFrame(units);
    REQUIRE(world.hasEvent(tickEvents, BattleAttackEventType::Hit, 10, 3));
    CHECK_FALSE(world.hasEvent(tickEvents, BattleAttackEventType::Hit, 10, 2));

    const auto settle = world.settle(10, units, paths);
    CHECK(world.hasEvent(settle, BattleAttackEventType::Bounce, 10, 2));
    CHECK(world.hasEvent(settle, BattleAttackEventType::Hit, 10, 2));
    REQUIRE(world.active.size() == 2);
    CHECK(world.active[1].state.position.x == Catch::Approx(15.0f));
    CHECK(world.active[1].state.preferredTargetUnitId == 2);
}

TEST_CASE("BattleAttackSystem_NonThroughProjectileWithoutPreferredTargetHitsCloserEnemyAlongSegment", "[battle][attack][unit]")
{
    auto world = attackWorld();
    // Moving from x=0 to x=40: enemy 3 at x=10 is closer to start than enemy 2 at x=35 (which is closer to end).
    auto units = runtimeUnits({
        unit(1, 0, 0, 0),
        unit(2, 1, 35, 0),
        unit(3, 1, 10, 0),
    });
    auto projectile = attack(10, 1, 0, 0);
    projectile.state.attackForm = BattleAttackForm::Ranged;
    projectile.state.through = false;
    projectile.state.preferredTargetUnitId = OptionalPreferredTargetUnitId;
    projectile.state.requirePreferredTarget = false;
    projectile.state.velocity = { 40.0f, 0.0f, 0.0f };
    projectile.state.totalFrame = 10;
    world.addAttack(std::move(projectile));

    const auto tickEvents = world.startFrame(units);
    REQUIRE(world.hasEvent(tickEvents, BattleAttackEventType::Hit, 10, 3));
    CHECK_FALSE(world.hasEvent(tickEvents, BattleAttackEventType::Hit, 10, 2));

    const auto settle = world.settle(10, units);
    CHECK(settle.empty());
    CHECK(world.active[0].finishReason);
    CHECK(world.active[0].hitUnitIds == std::vector<int>{ 3 });
}
