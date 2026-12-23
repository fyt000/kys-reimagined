#include "battle/BattleHitResolver.h"

#include "BattleLogTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "battle/BattleRuntimeRandom.h"

#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <type_traits>

using namespace KysChess::Battle;

namespace
{

struct Hit : BattleHitResolutionInput
{
    BattleAttackHit attackEvent;
};

Hit hitInput()
{
    Hit input;
    input.attackEvent.payload.attackSourceUnitId = 1;
    input.attackEvent.unitId = 2;
    input.attackEvent.frame = 0;
    input.attackEvent.payload.totalFrame = 10;
    input.attackEvent.payload.position = { 1.0f, 0.0f, 0.0f };
    input.attackEvent.payload.operationType = BattleOperationType::Melee;
    input.attackEvent.payload.delivery = BattleAttackDelivery::Contact;
    input.attackEvent.payload.payloadClass = BattleProjectilePayloadKind::Combat;
    input.attackEvent.payload.reflectionLineage = BattleAttackReflectionLineageKind::Ordinary;
    input.attackEvent.payload.strengthPct = 100;
    input.attackEvent.provenance = {
        .cast = {
            .rootCastId = BattleCastId{ 1 },
            .castId = BattleCastId{ 1 },
            .sourceUnitId = 1,
            .magicId = 101,
        },
        .origin = BattleAttackOriginKind::Initial,
        .attackId = BattleAttackId{ 1 },
        .rootAttack = true,
        .mainHit = true,
    };
    input.attackEvent.payload.skillId = 101;
    input.attackerPosition = { -1, 0 };
    input.defenderFacing = { 1, 0 };
    input.defenderMaxHp = 100;
    input.resolvedBaseDamage = 50;
    return input;
}

BattleHitResolutionResult resolveHit(const Hit& input)
{
    BattleRuntimeRandom random(1u);
    return BattleHitResolver().resolve(input.attackEvent, input, random);
}

const BattlePendingDamageIntent& primaryHit(const BattleHitResolutionResult& result)
{
    REQUIRE_FALSE(result.damage.empty());
    return result.damage.back();
}

BattleRuntimeUnit runtimeUnit(int id, int team, Pointf position)
{
    BattleRuntimeUnit unit;
    unit.id = id;
    unit.team = team;
    unit.alive = true;
    unit.vitals = { 100, 100, 0, 100 };
    unit.motion.position = position;
    return unit;
}

BattleNearbyTrackingProcDescriptor nearbyTrackingProc()
{
    BattleNearbyTrackingProcDescriptor proc;
    proc.chancePct = 100;
    proc.behavior = KysChess::NearbyTrackingAttackBehavior{ 80, 45 };
    return proc;
}

}  // namespace

TEST_CASE("Conduction reduces final damage after flat modifiers and shares the reduction cap",
          "[battle][hit_resolver][conduction]")
{
    for (const int reduction : {0, 25, 50})
    {
        auto input = hitInput();
        input.resolvedBaseDamage = 500;
        input.incoming.afterDefense.push_back({KysChess::DamageModifierOperation::FlatAdd, -100});
        input.attackEvent.bounceDamageReductionPct = reduction;
        auto result = resolveHit(input);
        CHECK(primaryHit(result).request.baseDamage == 400 * (100 - reduction) / 100);
        CHECK(primaryHit(result).request.preResolvedDamageReductionBasisPoints == reduction * 100);
    }
    auto input = hitInput();
    input.resolvedBaseDamage = 400;
    input.incoming.beforeDefense.push_back({KysChess::DamageModifierOperation::Multiply, 30});
    input.attackEvent.bounceDamageReductionPct = 50;
    const auto result = resolveHit(input);
    CHECK(primaryHit(result).request.baseDamage == 80);
    CHECK(primaryHit(result).request.preResolvedDamageReductionBasisPoints == 8000);

    input.attackEvent.payload.skillHurtType = 1;
    CHECK(primaryHit(resolveHit(input)).request.mpDamage == 80);
}

TEST_CASE("BattleHitResolver applies typed damage modifiers in phase order", "[battle][hit_resolver][damage][unit]")
{
    auto input = hitInput();
    input.resolvedBaseDamage = 100;
    input.outgoing.beforeDefense.push_back({
        KysChess::DamageModifierOperation::PercentAdd,
        20,
    });
    input.incoming.afterDefense.push_back({
        KysChess::DamageModifierOperation::FlatAdd,
        -10,
    });

    const auto result = resolveHit(input);

    CHECK(primaryHit(result).request.baseDamage == 110);
}

TEST_CASE("BattleHitResolver saturates extreme additive damage modifiers",
          "[battle][hit_resolver][damage][unit][boundary]")
{
    SECTION("positive percentage totals saturate instead of narrowing negative")
    {
        auto input = hitInput();
        input.resolvedBaseDamage = 100;
        input.outgoing.beforeDefense = {
            {
                KysChess::DamageModifierOperation::PercentAdd,
                std::numeric_limits<int>::max(),
                std::numeric_limits<int>::max(),
            },
            {
                KysChess::DamageModifierOperation::PercentAdd,
                std::numeric_limits<int>::max(),
                std::numeric_limits<int>::max(),
            },
        };

        const auto result = resolveHit(input);

        CHECK(primaryHit(result).request.baseDamage == std::numeric_limits<int>::max());
    }

    SECTION("negative percentage totals retain the global reduction cap")
    {
        auto input = hitInput();
        input.resolvedBaseDamage = 100;
        input.incoming.beforeDefense = {
            {
                KysChess::DamageModifierOperation::PercentAdd,
                std::numeric_limits<int>::min(),
            },
            {
                KysChess::DamageModifierOperation::PercentAdd,
                std::numeric_limits<int>::min(),
            },
        };

        const auto result = resolveHit(input);

        CHECK(primaryHit(result).request.baseDamage == 20);
    }

    SECTION("flat additions saturate at the battle integer boundary")
    {
        auto input = hitInput();
        input.resolvedBaseDamage = 100;
        input.incoming.afterDefense = {
            {
                KysChess::DamageModifierOperation::FlatAdd,
                std::numeric_limits<int>::max(),
                std::numeric_limits<int>::max(),
            },
        };

        const auto result = resolveHit(input);

        CHECK(primaryHit(result).request.baseDamage == std::numeric_limits<int>::max());
    }
}

TEST_CASE("BattleHitResolver caps stacked multipliers in every damage phase", "[battle][hit_resolver][damage][reduction][unit]")
{
    for (int phase = 0; phase < 6; ++phase)
    {
        CAPTURE(phase);
        auto input = hitInput();
        input.resolvedBaseDamage = 100;
        const std::array phases{
            &input.outgoing.beforeDefense,
            &input.outgoing.afterDefense,
            &input.incoming.beforeDefense,
            &input.incoming.afterDefense,
            &input.outgoing.final,
            &input.incoming.final,
        };
        phases[phase]->push_back({KysChess::DamageModifierOperation::Multiply, 50, 3});

        const auto result = resolveHit(input);

        CHECK(primaryHit(result).request.baseDamage == 20);
        const auto& damage = primaryHit(result);
        CHECK(damage.request.preResolvedDamageReductionBasisPoints == 8000);
    }
}

TEST_CASE("BattleHitResolver shares the percentage cap across phases and excludes flat deductions",
          "[battle][hit_resolver][damage][reduction][unit]")
{
    auto input = hitInput();
    input.resolvedBaseDamage = 100;
    int expectedDamage = 20;
    SECTION("percentage and multiplier reductions share one budget")
    {
        input.outgoing.beforeDefense = {{KysChess::DamageModifierOperation::PercentAdd, -50}};
        input.incoming.beforeDefense = {{KysChess::DamageModifierOperation::Multiply, 50}};
        input.incoming.afterDefense = {{KysChess::DamageModifierOperation::PercentAdd, -50}};
        input.outgoing.final = {{KysChess::DamageModifierOperation::Multiply, 50}};
        input.incoming.final = {{KysChess::DamageModifierOperation::PercentAdd, -50}};
    }
    SECTION("a zero multiplier still leaves twenty percent")
    {
        input.incoming.final = {{KysChess::DamageModifierOperation::Multiply, 0}};
    }
    SECTION("flat deduction stays outside the percentage budget")
    {
        input.incoming.beforeDefense = {
            {KysChess::DamageModifierOperation::FlatAdd, -90},
            {KysChess::DamageModifierOperation::PercentAdd, -100},
        };
        expectedDamage = 2;
    }

    const auto result = resolveHit(input);

    CHECK(primaryHit(result).request.baseDamage == expectedDamage);
    const auto& damage = primaryHit(result);
    CHECK(damage.request.preResolvedDamageReductionBasisPoints == 8000);
}

TEST_CASE("BattleHitResolver applies final damage modifiers after random variance", "[battle][hit_resolver][damage][unit]")
{
    auto input = hitInput();
    input.resolvedBaseDamage = 50;
    input.randomDamageVariance = 10;
    input.incoming.final.push_back({
        KysChess::DamageModifierOperation::PercentAdd,
        25,
    });

    const auto result = resolveHit(input);

    CHECK(primaryHit(result).request.baseDamage == 75);
}

TEST_CASE("BattleHitResolver applies the typed single-hit cap", "[battle][hit_resolver][damage][unit]")
{
    auto input = hitInput();
    input.resolvedBaseDamage = 100;
    input.defenderMaxHp = 100;
    input.incoming.final.push_back({
        KysChess::DamageModifierOperation::CapSingleHitAtMaxHpPercent,
        25,
    });

    const auto result = resolveHit(input);

    CHECK(primaryHit(result).request.baseDamage == 25);
}

TEST_CASE("BattleHitResolver widens typed single-hit cap arithmetic",
          "[battle][hit_resolver][damage][unit][boundary]")
{
    auto input = hitInput();
    input.resolvedBaseDamage = 100;
    input.defenderMaxHp = std::numeric_limits<int>::max();
    input.incoming.final.push_back({
        KysChess::DamageModifierOperation::CapSingleHitAtMaxHpPercent,
        100,
    });

    const auto result = resolveHit(input);

    CHECK(primaryHit(result).request.baseDamage == 100);
}

TEST_CASE("BattleHitResolver returns dash stun as an accepted-hit command", "[battle][hit_resolver][unit]")
{
    auto input = hitInput();
    input.attackEvent.payload.operationType = BattleOperationType::Dash;
    input.attackEvent.payload.totalFrame = 20;
    input.resolvedBaseDamage = 90;

    const auto result = resolveHit(input);

    REQUIRE(result.damage.size() == 2);
    const auto& status = result.damage.front().request;
    CHECK(status.attackerUnitId == 1);
    CHECK(status.defenderUnitId == 2);
    CHECK(status.acceptedHit);
    CHECK(status.stunFrames == 5);
}

TEST_CASE("BattleHitResolver emits baseline and configured knockback commands", "[battle][hit_resolver][unit]")
{
    auto input = hitInput();
    input.attackerPosition = input.defenderPosition;
    input.defenderFacing = { -1.0f, 0.0f, 0.0f };
    BattleKnockbackProcDescriptor proc;
    proc.chancePct = 100;
    proc.action.direction = KysChess::ForceMoveDirection::AwayFromSource;
    proc.action.distancePixels = 7;
    proc.action.lockFrames = 4;
    input.knockbackProcs.push_back(proc);

    const auto result = resolveHit(input);

    const auto& knockbacks = result.knockbacks;
    REQUIRE(knockbacks.size() == 2);
    CHECK(knockbacks[0].direction.x == Catch::Approx(-1.0f));
    CHECK(knockbacks[0].distance == Catch::Approx(1.0));
    CHECK(knockbacks[1].distance == Catch::Approx(7.0));
    CHECK(knockbacks[1].lockFrames == 4);
    CHECK_FALSE(knockbacks[0].ignoreUnitCollision);
    CHECK(knockbacks[1].ignoreUnitCollision);
}

TEST_CASE("BattleHitResolver consumes typed critical attributes", "[battle][hit_resolver][typed-attribute]")
{
    auto input = hitInput();
    input.attackerCriticalChancePct = 100;
    input.attackerCriticalMultiplierPct = 185;

    const auto result = resolveHit(input);

    const auto& damage = primaryHit(result);
    CHECK(damage.request.baseDamage == 92);
    CHECK(damage.presentation.number == BattleDamagePresentation::Number::Emphasized);
    CHECK(damage.presentation.criticalMultiplier == 185);
    CHECK(BattleLogTest::joinSegments(damage.presentation.segments) == "暴擊 x1.85");
}

TEST_CASE("BattleHitResolver reports the full reflected-return lineage",
          "[battle][hit_resolver][projectile_reflection][report]")
{
    auto input = hitInput();
    input.attackEvent.payload.reflectionLineage =
        BattleAttackReflectionLineageKind::ReflectedReturn;
    input.attackEvent.provenance.origin = BattleAttackOriginKind::Reflection;
    input.attackEvent.provenance.rootAttack = false;
    input.attackEvent.provenance.mainHit = false;

    SECTION("初始回程")
    {
        const auto result = resolveHit(input);
        const auto& damage = primaryHit(result);
        CHECK(BattleLogTest::joinSegments(damage.presentation.segments) == "彈道回擊");
    }

    SECTION("回程彈射後代保留兩種來源資訊")
    {
        input.attackEvent.provenance.origin = BattleAttackOriginKind::Bounce;
        input.attackEvent.provenance.sharedHitGroupId = 9;

        const auto result = resolveHit(input);
        const auto& damage = primaryHit(result);
        CHECK(BattleLogTest::joinSegments(damage.presentation.segments)
            == "彈道回擊、連鎖彈");
    }
}

TEST_CASE("BattleHitResolver preserves ordinary projectile variant reporting",
          "[battle][hit_resolver][projectile_reflection][report]")
{
    auto input = hitInput();
    input.attackEvent.provenance.rootAttack = false;
    input.attackEvent.provenance.mainHit = false;
    input.attackEvent.provenance.origin = BattleAttackOriginKind::Bounce;

    SECTION("普通彈射後代沿用既有追蹤彈標籤")
    {
        input.attackEvent.payload.track = true;

        const auto result = resolveHit(input);
        const auto& damage = primaryHit(result);
        CHECK(BattleLogTest::joinSegments(damage.presentation.segments) == "追蹤彈");
    }

    SECTION("普通共享命中群組沿用既有連鎖彈標籤")
    {
        input.attackEvent.provenance.sharedHitGroupId = 9;

        const auto result = resolveHit(input);
        const auto& damage = primaryHit(result);
        CHECK(BattleLogTest::joinSegments(damage.presentation.segments) == "連鎖彈");
    }

    SECTION("彈射、額外彈道和同一彈道的追加攻擊分開顯示")
    {
        input.attackEvent.provenance.cast.ultimate = true;
        input.attackEvent.payload.attackForm = BattleAttackForm::Chain;
        input.attackEvent.payload.delivery = BattleAttackDelivery::Projectile;
        input.attackEvent.payload.castSubrequestKind = BattleAttackCastSubrequestKind::SkillHit;
        const auto bounce = resolveHit(input);
        const auto& bounceDamage = primaryHit(bounce);
        CHECK(BattleLogTest::joinSegments(bounceDamage.presentation.segments) == "彈射");

        input.attackEvent.provenance.origin = BattleAttackOriginKind::FollowUp;
        input.attackEvent.payload.attackForm = BattleAttackForm::Ranged;
        input.attackEvent.payload.castSubrequestKind = BattleAttackCastSubrequestKind::ExtraProjectile;
        const auto shot = resolveHit(input);
        CHECK(BattleLogTest::joinSegments(primaryHit(shot).presentation.segments) == "絕招追加彈");

        input.attackEvent.payload.delivery = BattleAttackDelivery::Contact;
        input.attackEvent.payload.castSubrequestKind = BattleAttackCastSubrequestKind::AdditionalHit;
        const auto repeat = resolveHit(input);
        const auto& repeatDamage = primaryHit(repeat);
        CHECK(BattleLogTest::joinSegments(repeatDamage.presentation.segments) == "追加攻擊");
    }
}

TEST_CASE("Bounce chances roll separately only on the original attack's primary hit", "[battle][hit_resolver][bounce]")
{
    auto input = hitInput();
    auto& hit = input.attackEvent;
    hit.payload.primaryTargetUnitId = hit.unitId;
    input.bounceProcs = {{1, 60, 100}, {2, 60, 140}};
    bool eligible = false;
    SECTION("Melee hit") { eligible = true; }
    SECTION("A native chain hop is still a main hit but cannot roll again")
    {
        hit.provenance.rootAttack = false;
        hit.provenance.origin = BattleAttackOriginKind::Bounce;
    }
    SECTION("A collateral hit") { hit.payload.primaryTargetUnitId = 3; }
    SECTION("A secondary hit") { hit.provenance.mainHit = false; }
    SECTION("A free repeat") { hit.provenance.cast.origin = CastOriginKind::FreeRepeat; }
    SECTION("A reflected shot")
    {
        hit.payload.delivery = BattleAttackDelivery::Projectile;
        hit.payload.operationType = BattleOperationType::RangedProjectile;
        input.defenderProjectileReflectChancePct = 100;
    }
    BattleRuntimeRandom random(1u);
    const auto result = BattleHitResolver().resolve(hit, input, random);
    CHECK(random.rawDrawCount() == (eligible ? 2 : 0));
    if (eligible)
    {
        // This seed rolls 58.45 and 61.39. A shared roll would have launched both paths.
        REQUIRE(result.bouncePaths.size() == 1);
        CHECK(result.bouncePaths.front() == input.bounceProcs.front());
    }
    else CHECK(result.bouncePaths.empty());
}

TEST_CASE("Projectile reflection and skill damage return are independent", "[battle][hit_resolver][projectile_reflection]")
{
    auto input = hitInput();
    input.attackEvent.payload.operationType = BattleOperationType::RangedProjectile;
    input.attackEvent.payload.delivery = BattleAttackDelivery::Projectile;
    input.defenderProjectileReflectChancePct = GENERATE(0, 100);
    input.defenderSkillReflectPercent = GENERATE(0, 20);

    const auto result = resolveHit(input);

    CHECK(result.reflected == (input.defenderProjectileReflectChancePct == 100));
    const auto& primary = primaryHit(result);
    CHECK(primary.request.attackerUnitId == 1);
    CHECK(primary.request.defenderUnitId == 2);
    REQUIRE(primary.creditedAttack());
    CHECK(primary.creditedAttack()->attackId == input.attackEvent.provenance.attackId);
    if (input.defenderSkillReflectPercent > 0)
    {
        REQUIRE(result.damage.size() == 2);
        const auto& returned = result.damage.front().request;
        CHECK(returned.attackerUnitId == 2);
        CHECK(returned.defenderUnitId == 1);
        CHECK(returned.baseDamage == 10);
        CHECK_FALSE(returned.triggersDefenseEffects);
    }
    else CHECK(result.damage.size() == 1);
}

TEST_CASE("內勁高手 reflection retries only with the reflector's luck and an eligible projectile",
    "[battle][hit_resolver][gambler]")
{
    auto input = hitInput();
    input.attackEvent.payload.operationType = BattleOperationType::RangedProjectile;
    input.attackEvent.payload.delivery = BattleAttackDelivery::Projectile;
    input.defenderProjectileReflectChancePct = 30;
    input.attackerLuck = 100;
    BattleRuntimeRandom rng(1);
    rng.restore(1);
    CHECK_FALSE(BattleHitResolver().resolve(input.attackEvent, input, rng).reflected);
    CHECK(rng.rawDrawCount() == 2);

    input.attackerLuck = 0;
    input.defenderLuck = 100;
    rng.restore(1);
    const auto reflected = BattleHitResolver().resolve(input.attackEvent, input, rng).reflected;
    REQUIRE(reflected);
    CHECK(rng.rawDrawCount() == 3);

    input.attackEvent.payload.reflectionLineage = BattleAttackReflectionLineageKind::ReflectedReturn;
    rng.restore(1);
    CHECK_FALSE(BattleHitResolver().resolve(input.attackEvent, input, rng).reflected);
    CHECK(rng.rawDrawCount() == 1);
}

TEST_CASE("Nearby tracking targets the impact first and cannot retrigger itself", "[battle][hit_resolver][projectile]")
{
    auto units = KysChess::Battle::Test::runtimeRecords({
        runtimeUnit(1, 0, { 0, 0 }),
        runtimeUnit(2, 1, { 80, 0 }),
        runtimeUnit(3, 1, { 40, 0 }),
    });
    auto input = hitInput();
    auto& event = input.attackEvent;
    event.payload.attackForm = BattleAttackForm::Ring;
    event.payload.skillProjectileSpeed = 4.0;
    input.nearbyTrackingProcs.push_back(nearbyTrackingProc());
    const auto result = resolveHit(input);
    REQUIRE(result.tracking.size() == 1);
    const auto& tracked = result.tracking.front();

    const auto attacks = nearbyProjectiles(event, tracked.behavior, {}, units);
    REQUIRE(attacks.size() == 2);
    CHECK(attacks[0].initial.preferredTargetUnitId == 2);
    CHECK(attacks[1].initial.preferredTargetUnitId == 3);
    CHECK(attacks[0].initial.suppressNearbyTrackingProjectileProc);
    CHECK(attacks[0].initial.strengthPct == 45);
    CHECK(attacks[0].initial.velocity.norm() == Catch::Approx(4.0));
    units.require(2).alive = false;
    const auto survivors = nearbyProjectiles(event, tracked.behavior, {}, units);
    REQUIRE(survivors.size() == 1);
    CHECK(survivors.front().initial.preferredTargetUnitId == 3);
    event.payload = attacks[0].initial;
    CHECK(resolveHit(input).tracking.empty());
}

TEST_CASE("Area projectiles respect minimum travel time and keep the tracked target outside the area",
          "[battle][hit_resolver][projectile]")
{
    auto units = KysChess::Battle::Test::runtimeRecords({
        runtimeUnit(0, 0, { 0.0f, 0.0f, 0.0f }),
        runtimeUnit(1, 1, { 40.0f, 0.0f, 0.0f }),
        runtimeUnit(2, 1, { 300.0f, 0.0f, 0.0f }),
    });
    units.require(2).grid = {9, 9};
    units.require(0).grid = { 0, 0 };
    units.require(1).grid = { 1, 0 };

    BattleAreaProjectileFollowUp followUp;
    followUp.cast = {
        .rootCastId = BattleCastId{ 1 },
        .castId = BattleCastId{ 1 },
        .sourceUnitId = 0,
        .magicId = 101,
    };
    followUp.expansionWork = {
        .id = BattleCastWorkId{ 1 },
        .castId = BattleCastId{ 1 },
    };
    followUp.areaSize = 1;
    followUp.trackedTargetUnitId = 1;
    followUp.maxTargets = 1;
    followUp.projectile.scriptedDamage = 20;

    BattleProjectileFollowUpContext context;
    context.projectileSpeed = 10.0;
    context.minimumProjectileFrames = 37;
    context.areaProjectileFramePadding = 0;
    context.areaSpawnDistance = 0.0;

    const auto projectiles = areaProjectiles(followUp, context, units);
    REQUIRE(projectiles.size() == 1);
    CHECK(projectiles.front().initial.totalFrame == 37);
    CHECK(projectiles.front().initial.skillId == 101);

    followUp.trackedTargetUnitId = 2;
    const auto withTracked = areaProjectiles(followUp, context, units);
    REQUIRE(withTracked.size() == 2);
    CHECK(withTracked.front().initial.preferredTargetUnitId == 1);
    CHECK(withTracked.back().initial.preferredTargetUnitId == 2);
}

TEST_CASE("Afterimages deal MP damage without granting MP recovery", "[battle][hit_resolver]")
{
    auto input = hitInput();
    input.attackEvent.payload.skillHurtType = 1;
    const bool echo = GENERATE(false, true);
    if (echo) input.attackEvent.provenance.origin = BattleAttackOriginKind::Echo;

    const auto result = resolveHit(input);
    const auto& request = primaryHit(result).request;
    CHECK(request.baseDamage == 0);
    CHECK(request.mpDamage == 50);
    CHECK(request.mpOnHit == (echo ? 0 : 40));
}

TEST_CASE("BattleHitResolver keeps scripted status and damage payloads", "[battle][hit_resolver][scripted]")
{
    auto input = hitInput();
    input.attackEvent.payload.scriptedDamage = 24;
    input.attackEvent.payload.scriptedDamageAppliesModifiers = true;
    input.attackEvent.payload.scriptedDamageTriggersDefenseEffects = true;
    input.attackEvent.payload.scriptedStunFrames = 7;
    input.attackEvent.payload.scriptedBleedStacks = 2;
    input.attackEvent.payload.scriptedBleedProducer = BattleStatusSource{
        {
            .kind = KysChess::EffectSourceKind::Combo,
            .sourceId = 31,
            .ownerUnitId = input.attackEvent.payload.attackSourceUnitId,
        },
        KysChess::EffectRuleId{ 31 },
        2};
    input.attackEvent.payload.operationType = BattleOperationType::RangedProjectile;
    input.attackEvent.payload.delivery = BattleAttackDelivery::Projectile;
    input.attackEvent.payload.payloadClass = BattleProjectilePayloadKind::ScriptedControl;
    input.defenderProjectileReflectChancePct = 100;

    const auto result = resolveHit(input);
    REQUIRE(result.damage.size() == 2);
    const auto& status = result.damage.front();
    CHECK(status.request.acceptedHit);
    CHECK(status.request.stunFrames == 7);
    CHECK(status.request.bleedStacks == 2);
    CHECK(status.request.bleedMaxStacks == 2);
    CHECK_FALSE(status.creditedAttack());
    CHECK(std::holds_alternative<BattleAttackProvenance>(status.effectOrigin));
    const auto& damage = result.damage.back().request;
    CHECK(damage.baseDamage == 24);
    CHECK(damage.modifierPass == KysChess::DamageModifierPass::Full);
    CHECK(damage.triggersDefenseEffects);
    CHECK_FALSE(result.reflected);
}

TEST_CASE("Only ordinary ranged combat projectiles can reflect", "[battle][projectile_reflection]")
{
    auto hit = hitInput();
    auto& payload = hit.attackEvent.payload;
    payload.operationType = BattleOperationType::RangedProjectile;
    payload.delivery = BattleAttackDelivery::Projectile;
    CHECK(payload.canReflect());
    SECTION("a return stays ineligible after bouncing")
    {
        hit.attackEvent.provenance.origin = BattleAttackOriginKind::Bounce;
        payload.reflectionLineage = BattleAttackReflectionLineageKind::ReflectedReturn;
    }
    SECTION("melee splash") { payload.operationType = BattleOperationType::Melee; }
    SECTION("contact") { payload.delivery = BattleAttackDelivery::Contact; }
    SECTION("scripted payload")
    {
        payload.payloadClass = GENERATE(BattleProjectilePayloadKind::ScriptedDamage, BattleProjectilePayloadKind::ScriptedControl);
    }
    CHECK_FALSE(payload.canReflect());
}
