#include "battle/BattleCore.h"
#include "battle/BattleRuntimeState.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleCoreDamage.h"
#include "battle/BattleCoreEffects.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleEffectEventBridge.h"
#include "BattleCoreTestHelpers.h"
#include "ChessBattleEffectParser.h"
#include "ChessBattleEffectTestHelpers.h"
#include "EffectCommandTestHelpers.h"

#include "BattleLogTestHelpers.h"
#include "BattleMovementTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

TEST_CASE("A dodge counters only the attacker without spending a normal action or chaining",
          "[battle][core][dodge][yue-sword]")
{
    auto state = projectileBattle(20, 100);
    for (int id : {0, 1})
    {
        configureActionPlan(state, id).normalSkill.magicPower = 360;
        state.units.require(id).animation.cooldown = 50;
        addTypedAttributeModifier(state, id, BattleAttribute::DodgeCounterPower,
            AttributeOperation::PercentagePointAdd, 50);
    }
    addTypedAttributeModifier(state, 1, BattleAttribute::DodgeChance, AttributeOperation::PercentagePointAdd, 80);
    state.random = BattleRuntimeRandom(3727);
    const auto first = runBattleFrame(state);
    REQUIRE(hasLogText(first, "閃避了來襲攻擊"));
    CHECK(hasLogText(first, "施放探海斬蛟"));
    REQUIRE(state.pending.attacks.size() == 1);
    const auto& counter = state.pending.attacks.front();
    CHECK(counter.provenance.cast.origin == CastOriginKind::DodgeCounter);
    CHECK(counter.initial.attackSourceUnitId == 1);
    CHECK(counter.initial.preferredTargetUnitId == 0);
    CHECK(counter.initial.strengthPct == 50);
    CHECK(counter.initial.skillMagicPower == 360);
    CHECK(state.units.require(1).animation.cooldown == 49);
    SECTION("the cut hits the attacker")
    {
        runBattleFrame(state);
        CHECK(state.units.require(0).vitals.hp < 80);
    }
    SECTION("dodging the cut does not return another counter")
    {
        addTypedAttributeModifier(state, 0, BattleAttribute::DodgeChance, AttributeOperation::PercentagePointAdd, 80);
        state.random = BattleRuntimeRandom(3727);
        const auto second = runBattleFrame(state);
        CHECK(hasLogText(second, "閃避了來襲攻擊"));
        CHECK(state.units.require(0).vitals.hp == 80);
        CHECK(state.pending.attacks.empty());
    }
}

TEST_CASE("Intercepting an enemy projectile refreshes only the sweeping caster's reduction",
          "[battle][core][projectile_sweep]")
{
    auto state = projectileBattle(20, 1000, true);
    auto& sweep = state.attacks.active.front().state;
    sweep.projectileClearRadiusPct = 150;
    sweep.position = {500, 500};
    sweep.velocity = {1, 0};
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 101, .ownerUnitId = 0, .sourceTeam = 0},
        namedRules("[{類型: 攔截敵彈減傷, 減傷百分比: 27, 持續幀數: 4}]"));
    const auto intercept = [&](int id) {
        BattleAttackInstance shot{ordinaryProjectilePayload()};
        shot.id = id;
        shot.state.attackSourceUnitId = 1;
        shot.state.skillId = 102;
        shot.state.totalFrame = 20;
        shot.state.position = state.attacks.active.front().state.position;
        shot.state.velocity = {-1, 0};
        appendTrackedAttack(state, std::move(shot));
    };
    const auto reduction = [&](int id) {
        return effectAdjustedAttribute(state, id, BattleAttribute::DamageReduction, 0);
    };
    runBattleFrame(state);
    CHECK(reduction(0) == 0);
    intercept(11);
    intercept(12);
    runBattleFrame(state);
    CHECK(reduction(0) == 27);
    CHECK(reduction(1) == 0);
    runBattleFrame(state);
    runBattleFrame(state);
    intercept(13);
    runBattleFrame(state);
    CHECK(reduction(0) == 27);
    runBattleFrame(state);
    runBattleFrame(state);
    CHECK(reduction(0) == 27);
    for (int i = 0; i < 3; ++i) runBattleFrame(state);
    CHECK(reduction(0) == 0);
}

TEST_CASE("Melee guard is earned by a damaging primary melee hit", "[battle][melee-guard]")
{
    auto state = projectileBattle(20, 100, true);
    auto& attack = state.attacks.active.front();
    attack.state.delivery = BattleAttackDelivery::Contact;
    attack.state.attackForm = BattleAttackForm::Melee;
    attack.state.operationType = BattleOperationType::Melee;
    attack.state.sharedMeleeSplashCount = 2;
    SECTION("the ultimate grants one guard even with splash and repeated hits")
    {
        attack.state.additionalHitStrengthPcts = {35};
        const auto frame = runBattleFrame(state);
        const auto& guard = state.units.require(0).meleeGuard;
        REQUIRE(guard);
        CHECK(guard->opponentId == 1);
        CHECK(guard->expiresFrameExclusive == state.movement.frame + 1 + state.attacks.tagConfig.melee.guardFrames);
        CHECK(std::ranges::count_if(frame.logEvents, [](const auto& e) {
            return std::ranges::any_of(e.segments, [](const auto& s) { return s.text.starts_with("近戰護身"); });
        }) == 1);
    }
    SECTION("a protected bystander forfeits only its own share of a three-way splash")
    {
        attack.state.primaryTargetUnitId = attack.state.preferredTargetUnitId = 1;
        attack.state.requirePreferredTarget = true;
        state.units.append({runtimeUnitSnapshot(2, 1, 50, {105, 200})});
        state.units.append({runtimeUnitSnapshot(3, 1, 50, {105, 250})});
        state.units.require(2).synergy.escape = true;
        const auto frame = runBattleFrame(state);
        const auto damage = damageLogAmountsFor(frame, 1);
        REQUIRE(damage.size() == 2);
        CHECK(state.units.require(2).vitals.hp == 50);
        CHECK(50 - state.units.require(3).vitals.hp == damage[0] * 2 / 3);
        CHECK(50 - state.units.require(3).vitals.hp > 0);
    }
    SECTION("a larger splash against a wounded target still follows the main strike")
    {
        state.units.require(1).vitals.hp = 30;
        const auto frame = runBattleFrame(state);
        REQUIRE(state.units.require(0).meleeGuard);
        CHECK_FALSE(state.units.require(1).alive);
        const auto damage = std::ranges::find(frame.logEvents, BattleLogEventType::Damage, &BattleLogEvent::type);
        REQUIRE(damage != frame.logEvents.end());
        CHECK(std::ranges::none_of(damage->segments, [](const auto& s) { return s.text.contains("濺射"); }));
    }
    SECTION("reflected skill damage shares the splash budget without earning attack credit")
    {
        state.units.require(1).vitals = {1000, 1000};
        addTypedAttributeModifier(state, 1, BattleAttribute::SkillReflectPercent, AttributeOperation::FlatAdd, 50);
        const auto frame = runBattleFrame(state);
        CHECK(damageLogSourceIdsFor(frame, 0) == std::vector<int>{1});
        CAPTURE(damageLogAmountsFor(frame, 1), damageLogAmountsFor(frame, 0));
        CHECK(damageLogSourceIdsFor(frame, 1) == std::vector<int>{0, 0, 1});
        CHECK(state.units.require(0).meleeGuard.has_value());
        CHECK_FALSE(state.units.require(1).meleeGuard.has_value());
    }
    SECTION("a follow-up is not another guard-granting release")
    {
        attack.provenance.rootAttack = false;
        attack.provenance.origin = BattleAttackOriginKind::CastDerived;
        runBattleFrame(state);
        CHECK_FALSE(state.units.require(0).meleeGuard);
    }
    SECTION("absorbed damage cannot grant guard")
    {
        state.units.require(1).setShield(1000);
        runBattleFrame(state);
        CHECK_FALSE(state.units.require(0).meleeGuard);
    }
    SECTION("a ranged hit at the same distance cannot grant guard")
    {
        attack.state.attackForm = BattleAttackForm::Ranged;
        attack.state.operationType = BattleOperationType::RangedProjectile;
        attack.state.sharedMeleeSplashCount = 0;
        runBattleFrame(state);
        CHECK_FALSE(state.units.require(0).meleeGuard);
    }
}

TEST_CASE("Melee guard starts after simultaneous hits settle regardless of unit IDs", "[battle][melee-guard]")
{
    for (int fighter : {0, 1})
    {
        auto state = attackSuppressionFrameState();
        const int target = 1 - fighter;
        state.units.require(2).team = state.units.require(target).team;
        BattleAttackInstance strike{BattleAttackPayload(BattleAttackDelivery::Contact,
            BattleProjectilePayloadKind::Combat, BattleAttackReflectionLineageKind::Ordinary)};
        strike.id = 10;
        strike.state.attackSourceUnitId = fighter;
        strike.state.preferredTargetUnitId = target;
        strike.state.skillId = 101;
        strike.state.skillMagicPower = 120;
        strike.state.totalFrame = 1;
        strike.state.operationType = BattleOperationType::Melee;
        strike.state.position = state.units.require(target).motion.position;
        appendTrackedAttack(state, std::move(strike));
        const BattleDamageRequest incoming{.attackerUnitId = 2, .defenderUnitId = fighter,
            .baseDamage = 10, .modifierPass = DamageModifierPass::None};
        const int before = state.units.require(fighter).vitals.hp;
        state.pending.damage.push_back({.request = incoming});
        runBattleFrame(state);
        REQUIRE(state.units.require(fighter).meleeGuard);
        CHECK(state.units.require(fighter).vitals.hp == before - 10);
        state.pending.damage.push_back({.request = incoming});
        runBattleFrame(state);
        CHECK(state.units.require(fighter).vitals.hp == before - 18);
    }
}

TEST_CASE("Melee guard reduces only physical damage from other enemies during its window", "[battle][melee-guard]")
{
    auto state = attackSuppressionFrameState();
    state.units.require(0).meleeGuard = {1, 50};
    state.movement.frame = 48;
    BattleDamageRequest hit{.attackerUnitId = 2, .defenderUnitId = 0, .baseDamage = 50, .modifierPass = DamageModifierPass::None};
    int expected = 50;
    SECTION("other opponent on the final protected frame") { expected = 40; }
    SECTION("skill impact also belongs to physical damage") { hit.damageKind = BattleDamageKind::Skill; expected = 40; }
    SECTION("marked opponent") { hit.attackerUnitId = 1; }
    SECTION("expiry is exclusive") { ++state.movement.frame; }
    SECTION("the guardian taking transferred damage receives its own protection") { hit.redirected = true; expected = 40; }
    SECTION("effects have their own types")
    {
        for (auto kind : {BattleDamageKind::Poison, BattleDamageKind::Bleed, BattleDamageKind::Effect,
                          BattleDamageKind::Pure, BattleDamageKind::Execute})
        {
            DYNAMIC_SECTION("kind " << static_cast<int>(kind)) { hit.damageKind = kind; }
        }
    }
    state.pending.damage.push_back({.request = hit});
    const int before = state.units.require(0).vitals.hp;
    runBattleFrame(state);
    CHECK(before - state.units.require(0).vitals.hp == expected);
}

TEST_CASE("Exposed guarantees one critical per later cast from the caster or an ally",
          "[battle][core][exposed]")
{
    for (int star : {1, 2, 3, 4})
    {
        CAPTURE(star);
        auto state = projectileBattle(20, 10000, true);
        state.units.require(0).star = star;
        state.units.append({runtimeUnitSnapshot(2, 0, 100, {100, 100})});
        state.units.append({runtimeUnitSnapshot(3, 1, 100, {105, 250})});
        state.units.append({runtimeUnitSnapshot(4, 1, 100, {105, 251})});
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 101, .ownerUnitId = 0, .sourceTeam = 0},
            namedRules("[{類型: 命中施加破綻, 半徑單位: 150, 持續幀數: 180}]"));
        auto& status = state.units.require(1).status;
        auto& projectile = state.attacks.active.front().state;
        projectile.additionalHitStrengthPcts = {50};
        const auto shot = projectile;
        const auto hit = [&](int multiplier)
        {
            const auto frame = runBattleFrame(state);
            const auto hits = visualEventsFor(frame, BattleVisualEventType::DamageNumber, 1);
            REQUIRE(hits.size() == 2);
            CHECK(hits.front().criticalMultiplier == multiplier);
            CHECK(hits.back().criticalMultiplier == 0);
        };
        hit(0);
        CHECK_FALSE(state.units.require(2).status.has(BattleStatusKind::Exposed));
        REQUIRE(state.units.require(3).status.has(BattleStatusKind::Exposed));
        CHECK_FALSE(state.units.require(4).status.has(BattleStatusKind::Exposed));
        REQUIRE(status.has(BattleStatusKind::Exposed));
        CHECK(status.find(BattleStatusKind::Exposed)->stacks == star);
        CHECK(status.remainingFrames(BattleStatusKind::Exposed) == 180);
        const auto fire = [&](int source, bool ultimate = false, bool scripted = false)
        {
            BattleAttackInstance strike{shot};
            strike.id = state.attacks.nextAttackId;
            strike.state.attackSourceUnitId = source;
            strike.state.position = state.units.require(1).motion.position;
            if (scripted) strike.state.scriptedDamage = 10;
            appendTrackedAttack(state, std::move(strike), std::nullopt, ultimate);
        };
        fire(2, false, true);
        runBattleFrame(state);
        REQUIRE(status.has(BattleStatusKind::Exposed));
        REQUIRE(status.find(BattleStatusKind::Exposed)->stacks == star);
        fire(0, true);
        hit(150);
        REQUIRE(status.has(BattleStatusKind::Exposed));
        CHECK(status.find(BattleStatusKind::Exposed)->stacks == star);
        CHECK(status.remainingFrames(BattleStatusKind::Exposed) == 180);
        for (int i = 0; i < star; ++i)
        {
            fire(i % 2 == 0 ? 2 : 0);
            hit(150);
        }
        CHECK_FALSE(status.has(BattleStatusKind::Exposed));
        const auto* nearby = state.units.require(3).status.find(BattleStatusKind::Exposed);
        REQUIRE(nearby);
        CHECK(nearby->stacks == star);
        fire(0);
        hit(0);
    }
}

TEST_CASE("A ring's primary bonus cannot carry over to additional hits", "[battle][core][wave][potency]")
{
    const auto resolve = [](int primaryStrength)
    {
        auto state = projectileBattle(40, 1000, true);
        state.attacks.tagConfig.ring.ultimatePrimaryStrengthPct = primaryStrength;
        auto& ring = state.attacks.active.front().state;
        ring.delivery = BattleAttackDelivery::Effect;
        ring.attackForm = BattleAttackForm::Ring;
        ring.travelOrigin = ring.position;
        ring.primaryTargetUnitId = 1;
        ring.through = true;
        ring.additionalHitStrengthPcts = {50};
        return damageLogAmountsFor(runBattleFrame(state), 1);
    };
    const auto base = resolve(100);
    const auto boosted = resolve(160);
    REQUIRE(base.size() == 2);
    REQUIRE(boosted.size() == 2);
    CHECK(boosted.front() > base.front());
    CHECK(boosted.back() == base.back());
}

TEST_CASE("Melody ignores extra hits on an enemy already hit by this cast", "[battle][core][melody]")
{
    auto state = projectileBattle(20, 1000, true);
    auto& caster = state.units.require(0);
    caster.star = 2;
    caster.vitals = {100, 1000};
    state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 101, .ownerUnitId = 0, .sourceTeam = 0},
        namedRules("[{類型: 琴音療傷, 每星治療: 30}]"));
    state.attacks.active.front().state.additionalHitStrengthPcts = {50, 50};
    const auto frame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(frame, 1).size() == 3);
    CHECK(caster.vitals.hp == 160);
}

TEST_CASE("Sword guard refreshes and is spent only on a direct hit", "[battle][core][sword-guard]")
{
    auto state = projectileBattle(20, 100);
    auto& target = state.units.require(1);
    const auto guard = namedRules("[{類型: 御劍護身, 減傷百分比: 40, 持續幀數: 100}]").front();
    const auto protect = [&]
    {
        BattleStatusSystem::apply(target, std::get<ApplyStatusAction>(guard.actions.front()),
            {.binding = {.kind = EffectSourceKind::Magic, .sourceId = 47, .ownerUnitId = 1, .sourceTeam = 1},
             .ruleId = guard.id});
    };
    protect();
    SECTION("the next projectile loses forty percent of its damage")
    {
        runBattleFrame(state);
        CHECK(target.vitals.hp == 100 - 35 * 60 / 100);
        CHECK_FALSE(target.status.has(BattleStatusKind::SwordGuard));
    }
    SECTION("other damage passes through and a refresh restarts the single timer")
    {
        state.attacks.active.front().state.position = {1000, 1000};
        state.pending.damage.push_back({.request = {.attackerUnitId = 0, .defenderUnitId = 1, .baseDamage = 10}});
        for (int i = 0; i < 25; ++i) runBattleFrame(state);
        CHECK(target.vitals.hp == 90);
        CHECK(target.status.remainingFrames(BattleStatusKind::SwordGuard) == 75);
        protect();
        CHECK(target.status.statuses.size() == 1);
        CHECK(target.status.remainingFrames(BattleStatusKind::SwordGuard) == 100);
        for (int i = 0; i < 100; ++i) runBattleFrame(state);
        CHECK_FALSE(target.status.has(BattleStatusKind::SwordGuard));
    }
}

TEST_CASE("True Qi inherits its triggering ultimate without counting as another attack",
          "[battle][core][true-qi][origin]")
{
    auto state = projectileBattle(20, 100, true);
    const auto cast = state.attacks.active.front().provenance.cast;
    const EffectSourceBinding producer{
        .kind = EffectSourceKind::Magic, .sourceId = 106, .ownerUnitId = 0, .sourceTeam = 0};
    state.effectRules.append(producer, namedRules(
        "[{類型: 出招疊加純粹傷害, 每次層數: 1, 層數上限: 10, 每層純粹傷害: 9}]"));

    // Gain a layer on a different cast from the one that will trigger it.
    const auto prior = state.castLifecycle.beginCast({
        .sourceUnitId = 0, .magicId = 106, .ultimate = true, .origin = CastOriginKind::Ultimate});
    applyEffects(state, dispatchEffects(state, {.eventOrdinal = 1, .ownerUnitId = 0}, EffectEvent::AttackCommitted,
        CastEventData{prior.provenance, 1}));
    state.effectIntegration.casts.emplace(prior.provenance.castId, BattleEffectCastRuntimeContext{1});
    state.castLifecycle.completeWork(prior.commitBarrier);
    const auto* status = state.units.require(0).status.find(BattleStatusKind::TrueQi);
    REQUIRE(status);
    CHECK(status->source.binding == producer);

    EffectRule shield{
        .id = EffectRuleId{9901},
        .event = EffectEvent::DamageResolved,
        .conditions = {IsUltimateCondition{}},
        .actions = {ChangeResourceAction{.resource = BattleResource::Shield, .amount = {.flat = 7},
            .kind = ResourceChangeKind::Grant}},
    };
    state.effectRules.append(testOwnerRuleBinding(state, 0, 9901), shield);
    shield.id = EffectRuleId{9902};
    shield.conditions.push_back(EffectCheck::AttackDamage);
    state.effectRules.append(testOwnerRuleBinding(state, 0, 9902), shield);

    const auto frame = runBattleFrame(state);
    // Both hits inherit the ultimate. Only the base hit counts as an attack.
    CHECK(state.effectRules.activationCount(testOwnerRuleBinding(state, 0, 9901), EffectRuleId{9901}) == 2);
    CHECK(state.effectRules.activationCount(testOwnerRuleBinding(state, 0, 9902), EffectRuleId{9902}) == 1);
    CHECK(state.units.require(0).shield == 21);
    CHECK(state.castLifecycle.runtime(prior.provenance.castId).aggregate.totalActualHpDamage == 0);
    const auto& aggregate = state.castLifecycle.runtime(cast.castId).aggregate;
    CHECK(aggregate.totalActualHpDamage == 100 - state.units.require(1).vitals.hp);
    CHECK(aggregate.distinctHitUnitIds == std::set<int>{1});
    CHECK(std::ranges::count(damageLogAmountsFor(frame, 1), 9) == 1);
}

TEST_CASE("True Qi and the base hit use the same damage priority", "[battle][core][true-qi][ordering]")
{
    auto state = projectileBattle(20, 100);
    const auto cast = state.attacks.active.front().provenance.cast.castId;
    auto& defender = state.units.require(1);
    int damagePerLayer = 9;
    std::vector<int> expected;
    SECTION("main projectile, status and strike resolve largest first")
    {
        state.effectRules.append(testOwnerRuleBinding(state, 0, 7100), EffectRule{
            .id = EffectRuleId{7100}, .event = EffectEvent::MainHitBeforeDamage,
            .selector = {.kind = EffectSelectorKind::HitTarget},
            .actions = {DealDamageAction{.amount = {.flat = 5}, .kind = BattleDamageKind::Pure}}});
        expected = {35, 27, 5};
    }
    SECTION("the larger base hit grants invincibility")
    {
        defender.damage.hurtInvincFrames = 5;
        expected = {35};
    }
    SECTION("the larger status hit grants invincibility")
    {
        defender.damage.hurtInvincFrames = 5;
        damagePerLayer = 14;
        expected = {42};
    }
    SECTION("a lethal status hit caps credit and skips the strike")
    {
        defender.vitals.hp = 40;
        damagePerLayer = 14;
        expected = {40};
    }
    auto& owner = state.units.require(0);
    owner.status.statuses.push_back(boundStatusBehaviorContribution(
        BattleStatusKind::TrueQi, trueQiStatusBehavior(damagePerLayer), 0, 106, 3, owner.status.nextStatusSequence++));
    const auto before = defender.vitals.hp;
    const auto frame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(frame, 1) == expected);
    const auto& aggregate = state.castLifecycle.runtime(cast).aggregate;
    CHECK(aggregate.totalActualHpDamage == before - defender.vitals.hp);
    CHECK(aggregate.highestActualHpDamage == expected.front());
    if (defender.damage.hurtInvincFrames)
    {
        CHECK(defender.invincible == 5);
        CHECK(std::ranges::any_of(frame.logEvents, [](const auto& log)
        {
            return log.targetUnitId == 1 && log.amount == 5 && BattleLogTest::textOf(log).contains("受傷無敵");
        }));
    }
    if (before == 40)
    {
        CHECK_FALSE(defender.alive);
        CHECK(state.castLifecycle.work().empty());
    }
}

TEST_CASE("Defensive attack speed slow preserves the original cast hit targets",
          "[battle][core][cast-lifecycle][attack-speed][regression]")
{
    auto state = projectileBattle(20, 100);
    EffectRule slowRule{
        .id = EffectRuleId{ 77 },
        .event = EffectEvent::DamageResolved,
        .selector = EffectSelector{ .kind = EffectSelectorKind::SourceUnit },
        .conditions = {
            EffectCheck::OwnerReceivedDamage,
            EffectCheck::AcceptedHit,
            EffectCheck::AttackDamage,
        },
        .chancePct = 100,
        .actions = { ModifyAttributeAction{
            .attribute = BattleAttribute::AttackSpeed,
            .amount = EffectNumber{ .flat = -35 },
            .operation = AttributeOperation::PercentagePointAdd,
            .durationFrames = 120,
            .stack = EffectStackPolicy::KeepStrongest,
            .stackScope = EffectStackScope::SharedSourceAttribute,
        } },
    };
    state.effectRules.append(
        EffectSourceBinding{ .kind = EffectSourceKind::Combo, .sourceId = 9, .ownerUnitId = 1, .sourceTeam = 1 },
        slowRule);
    const auto castId = state.attacks.active.front().provenance.cast.castId;

    const auto result = runBattleFrame(state);

    CHECK(effectAdjustedAttribute(state, 0, BattleAttribute::AttackSpeed, 0) == -35);
    CHECK(state.units.require(0).vitals.hp == 80);
    CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{ 35 });
    const auto& aggregate = state.castLifecycle.runtime(castId).aggregate;
    CHECK(aggregate.distinctHitUnitIds == std::set<int>{ 1 });
    CHECK(aggregate.totalActualHpDamage == 35);
    CHECK(aggregate.highestActualHpDamage == 35);
    REQUIRE(aggregate.attacksByOrdinal.size() == 1);
    CHECK(aggregate.attacksByOrdinal.begin()->second.hitUnitIds == std::set<int>{ 1 });
}

TEST_CASE("Routed damage keeps causal provenance without inventing attack hits", "[battle][core][routing][regression]")
{
    bool deathReaction{};
    SECTION("retargeted hit effect") {}
    SECTION("defender death explosion") { deathReaction = true; }
    CAPTURE(deathReaction);
    auto state = projectileBattle(20, deathReaction ? 25 : 100);
    DealDamageAction damage;
    damage.amount.flat = 12;
    damage.kind = BattleDamageKind::Pure;
    damage.appliesDamageModifiers = false;
    EffectRule rule;
    rule.id = EffectRuleId{ 9001 };

    rule.event = deathReaction ? EffectEvent::UnitDied : EffectEvent::HitBeforeDamage;
    rule.selector.kind = deathReaction ? EffectSelectorKind::Enemies : EffectSelectorKind::Self;
    rule.actions = { damage };
    state.effectRules.append({
        .kind = EffectSourceKind::Equipment,
        .sourceId = 9001,
        .ownerUnitId = deathReaction ? 1 : 0,
        .sourceTeam = deathReaction ? 1 : 0,
    }, rule);
    const auto castId = state.attacks.active.front().provenance.cast.castId;

    const auto result = runBattleFrame(state);
    CHECK(damageLogAmountsFor(result, 0) == std::vector<int>{ 12 });
    CHECK(state.units.require(0).vitals.hp == 68);
    const auto& aggregate = state.castLifecycle.runtime(castId).aggregate;
    CHECK(aggregate.distinctHitUnitIds == std::set<int>{ 1 });
    CHECK(aggregate.totalActualHpDamage == (deathReaction ? 25 : 35));
    if (deathReaction)
    {
        CHECK(state.castLifecycle.activeCastIds().empty());
        CHECK(state.castLifecycle.work().empty());
    }
}

TEST_CASE("Area effect projectiles borrow only a retained cast owned by their source", "[battle][core][routing][regression]")
{
    for (const int sourceUnitId : { 0, 1 })
    {
        for (const bool retainCast : { false, true })
        {
            CAPTURE(sourceUnitId, retainCast);
            auto state = projectileBattle(20, 100);
            const auto attack = state.attacks.active.front().provenance;
            std::vector<std::byte> memory(256 * 1024);
            BattleFrameContext frame(state, {}, memory);
            EffectCommandMetadata metadata;
            metadata.binding = { .kind = EffectSourceKind::Magic, .sourceId = 9002,
                .ownerUnitId = sourceUnitId, .sourceTeam = sourceUnitId };
            metadata.targetUnitId = 1 - sourceUnitId;
            DealDamageEffectCommand damage;
            damage.amount = 12;
            damage.kind = BattleDamageKind::Pure;
            damage.delivery.areaProjectiles = AreaProjectileDamageDelivery{ .radiusUnits = 100, .maximumTargets = 1 };
            EffectExecutionInputs inputs{ .trigger = attack,
                .retainCastUntilDamageDescendants = retainCast };
            CoreDetail::reduceEffectCommand(state, {metadata, damage, inputs}, &frame);
            REQUIRE(frame.areaProjectiles.size() == 1);
            const auto& followUp = frame.areaProjectiles.front();
            CHECK(followUp.cast.sourceUnitId == sourceUnitId);
            const bool borrowed = sourceUnitId == 0 && retainCast;
            CHECK((followUp.cast.castId == attack.cast.castId) == borrowed);
            CHECK(followUp.sourceAttack.has_value() == borrowed);
            CHECK(followUp.ownsRootCast == !borrowed);
            CHECK(followUp.expansionWork.valid());
        }
    }
}

TEST_CASE("True Qi contributes once for both the initial projectile and its follow-up",
          "[battle][core][true-qi][multi-hit]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {205, 100}),
    });
    auto& owner = state.units.require(0);
    owner.status.statuses.push_back(boundStatusBehaviorContribution(
        BattleStatusKind::TrueQi, trueQiStatusBehavior(9), 0, 106, 3, owner.status.nextStatusSequence++));
    auto aimedAt = [](int target, float x)
    {
        BattleAttackSpawnRequest request{ordinaryProjectilePayload()};
        auto& hit = request.initial;
        hit.attackSourceUnitId = 0;
        hit.skillId = 101;
        hit.skillMagicPower = 240;
        hit.preferredTargetUnitId = target;
        hit.requirePreferredTarget = true;
        hit.totalFrame = 30;
        hit.operationType = BattleOperationType::RangedProjectile;
        hit.position = {x, 100};
        hit.velocity = {5, 0};
        return request;
    };
    const auto root = spawnTrackedAttack(state, aimedAt(1, 100));
    auto followUp = aimedAt(2, 200);
    const auto reservation = state.castLifecycle.reserveAttack(root.castId, {
        .parentAttackId = battleAttackIdFromRuntimeId(root.attackId),
        .origin = BattleAttackOriginKind::FollowUp, .mainHit = false});
    followUp.provenance = reservation.provenance;
    followUp.castWork = reservation.work;
    state.attacks.spawn(std::move(followUp), state.castLifecycle);

    const auto frame = runBattleFrame(state);
    for (int target : {1, 2})
    {
        const auto amounts = damageLogAmountsFor(frame, target);
        REQUIRE(amounts.size() == 2);
        CHECK(amounts.back() == 27);
    }
    CHECK(state.castLifecycle.runtime(root.castId).aggregate.distinctHitUnitIds == std::set<int>{1, 2});
}

TEST_CASE("BattleFrameRunner_PrunesPendingCastWhenCasterDiesDuringDamageLifecycle", "[battle][core][runtime]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 100, {220, 100}, CombatStyle::Ranged),
    });
    state.movement.frame = 1;
    auto& caster = state.units.require(1);
    configureActionPlan(state, 1);
    auto pending = framePendingCastAction();
    pending.targetUnitId = 0;
    setTrackedPendingCast(state, 1, std::move(pending));
    caster.animation.actFrame = 0;

    queueDamage(state, 0, 1, 100);

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    CHECK_FALSE(caster.alive);
    CHECK_FALSE(caster.pendingCast);
    CHECK(caster.animation.operation == BattleOperationType::None);
    CHECK(caster.animation.actType == -1);
    CHECK(caster.animation.cooldown == 0);
    CHECK(caster.animation.cooldownMax == 0);
    CHECK(caster.animation.actFrame == 0);
}

TEST_CASE("A disruption area can make enemy attacks miss", "[battle][core][area]")
{
    auto state = projectileBattle(25, 100);
    auto operation = BattleOperationType::RangedProjectile;
    int areaOwner = 1;
    Pointf center = state.units.require(0).motion.position;
    bool expectedMiss = true;
    bool through = false;

    SECTION("敵方遠程攻擊落空") {}
    SECTION("敵方近戰攻擊落空") { operation = BattleOperationType::Melee; }
    SECTION("落空的貫穿彈道繼續飛行") { through = true; }
    SECTION("友軍不受影響")
    {
        areaOwner = 0;
        expectedMiss = false;
    }
    SECTION("區域外的敵人不受影響")
    {
        center = { 800, 800, 0 };
        expectedMiss = false;
    }
    SECTION("必中攻擊不受影響")
    {
        addTypedAttributeModifier(state, 0, BattleAttribute::GuaranteedHit, AttributeOperation::FlatAdd, 1);
        expectedMiss = false;
    }

    auto& attack = state.attacks.active.front();
    attack.state.operationType = operation;
    attack.state.through = through;
    if (operation == BattleOperationType::Melee)
    {
        attack.state.delivery = BattleAttackDelivery::Contact;
    }
    const auto definition = parsedMagicDefinition(74,
        "[{類型: 命中減速干擾區域, 半徑單位: 36, 持續幀數: 100, 速度百分比: -25, 彈速百分比: -35, 落空機率百分比: 100}]");
    const auto& effect = std::get<CreateAreaAction>(definition.rules.front().actions.front());
    BattleAreaEffect area;
    area.source = { .kind = EffectSourceKind::Magic, .sourceId = 74, .ownerUnitId = areaOwner,
        .sourceTeam = state.units.require(areaOwner).team };
    area.createdFrame = state.movement.frame;
    area.expiresFrameExclusive = area.createdFrame + effect.durationFrames.flat;
    area.radiusUnits = effect.radiusUnits.flat;
    area.fixedPosition = center;
    area.modifiers = effect.modifiers;
    createArea(state, std::move(area));

    const auto frame = runBattleFrame(state);

    CHECK(damageLogsFor(frame).empty() == expectedMiss);
    const auto contactType = expectedMiss
        ? BattleGameplayEventType::AttackMissed
        : BattleGameplayEventType::ProjectileHit;
    CHECK(std::ranges::any_of(frame.gameplayEvents, [&](const BattleGameplayEvent& event)
    {
        return event.type == contactType && event.sourceUnitId == 0 && event.targetUnitId == 1;
    }));
    CHECK(hasVisualEvent(frame, BattleVisualEventType::ProjectileHit) == !expectedMiss);
    CHECK(hasVisualEvent(frame, BattleVisualEventType::ProjectileExpired) == (expectedMiss && !through));
    CHECK(std::ranges::any_of(frame.logEvents, [](const BattleLogEvent& event)
    {
        return event.sourceUnitId == 0 && event.targetUnitId == 1
            && BattleLogTest::textOf(event) == "攻擊落空";
    }) == expectedMiss);
}

TEST_CASE("A piercing fire cast places one zone at its first hit", "[battle][core][area]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {160, 100}),
    });
    for (int id : { 1, 2 })
        state.units.require(id).vitals.hp = state.units.require(id).vitals.maxHp = 10000;

    const auto definition = parsedMagicDefinition(66,
        "[{類型: 持續傷害區域, 基礎半徑單位: 72, 每星半徑單位: 0, 基礎持續幀數: 80, 每星持續幀數: 0, "
        "每星傷害: 25, 每星目標生命上限百分比: 0, 間隔幀數: 40}]");
    state.effectRules.append({ .kind = EffectSourceKind::Magic, .sourceId = definition.magicId,
        .ownerUnitId = 0, .sourceTeam = 0 }, definition.rules.front());

    for (int cast = 0; cast < 2; ++cast)
    {
        BattleAttackInstance projectile{ ordinaryProjectilePayload() };
        const int projectileId = 100 + cast;
        projectile.id = projectileId;
        projectile.state.attackSourceUnitId = 0;
        projectile.state.skillId = definition.magicId;
        projectile.state.skillMagicPower = 100;
        projectile.state.operationType = BattleOperationType::RangedProjectile;
        projectile.state.position = { 100, 100, 0 };
        projectile.state.velocity = { 9, 0, 0 };
        projectile.state.totalFrame = 12;
        projectile.state.through = true;
        appendTrackedAttack(state, std::move(projectile), std::nullopt, true);

        std::vector<BattleGameplayEvent> hits;
        for (int frame = 0; frame < 12; ++frame)
        {
            for (const auto& event : runBattleFrame(state).gameplayEvents)
            {
                if (event.type == BattleGameplayEventType::ProjectileHit && event.effectId == projectileId)
                    hits.push_back(event);
            }
        }
        REQUIRE(hits.size() == 2);
        CHECK(hits[0].targetUnitId == 1);
        CHECK(hits[1].targetUnitId == 2);
        REQUIRE(state.areas.active.size() == static_cast<std::size_t>(cast + 1));
        CHECK(state.areas.active.back().fixedPosition->x == hits.front().position.x);
        CHECK(state.areas.active.back().fixedPosition->y == hits.front().position.y);
    }
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_RecordsProjectileTargetLost", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {700, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(2, 1, 100, {700, 120}, CombatStyle::Ranged),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.preferredTargetUnitId = 2;
    projectile.state.requirePreferredTarget = true;
    projectile.state.totalFrame = 30;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    state.units.require(2).alive = false;
    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() >= 2);
    REQUIRE(result.logEvents.size() == 1);
    REQUIRE(result.visualEvents.size() == 2);

    CHECK(std::any_of(
        result.gameplayEvents.begin(),
        result.gameplayEvents.end(),
        [](const BattleGameplayEvent& event)
        {
            return event.type == BattleGameplayEventType::ProjectileTargetLost
                && event.effectId == 10;
        }));
    CHECK(result.gameplayEvents[1].effectId == 10);
    CHECK(result.gameplayEvents[1].targetUnitId == -1);
    CHECK(result.visualEvents[1].type == BattleVisualEventType::ProjectileTargetLost);
    CHECK(result.logEvents[0].type == BattleLogEventType::Status);
    CHECK(result.logEvents[0].sourceUnitId == 0);
    CHECK(result.logEvents[0].targetUnitId == -1);
    CHECK(BattleLogTest::textOf(result.logEvents[0]) == "彈道停止：1枚目標遺失");
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_AggregatesProjectileContactIgnoredByInvincible", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}, CombatStyle::Ranged),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.totalFrame = 30;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };
    projectile.state.operationType = BattleOperationType::RangedProjectile;

    seedRuntimeUnits(state, {
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 100, { 105, 100, 0 }),
});
    state.units.require(1).invincible = 3;
    appendTrackedAttack(state, projectile);
    projectile.id = 11;
    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() == 4);
    CHECK(result.gameplayEvents[1].type == BattleGameplayEventType::StatusApplied);
    CHECK(result.gameplayEvents[1].sourceUnitId == 0);
    CHECK(result.gameplayEvents[1].targetUnitId == 1);
    CHECK(result.gameplayEvents[3].type == BattleGameplayEventType::StatusApplied);
    CHECK(result.gameplayEvents[3].sourceUnitId == 0);
    CHECK(result.gameplayEvents[3].targetUnitId == 1);
    CHECK(damageLogAmountsFor(result).empty());
    CHECK(gameplayEventsFor(result, BattleGameplayEventType::DamageApplied).empty());
    CHECK(state.units.require(1).invincible > 0);
    REQUIRE(result.logEvents.size() == 1);
    CHECK(result.logEvents[0].type == BattleLogEventType::Status);
    CHECK(result.logEvents[0].sourceUnitId == 1);
    CHECK(result.logEvents[0].targetUnitId == -1);
    CHECK(BattleLogTest::textOf(result.logEvents[0]) == "彈道命中無敵：2枚傷害忽略");
    CHECK(result.gameplayEvents[1].type == BattleGameplayEventType::StatusApplied);
    CHECK(result.gameplayEvents[1].text == "彈道命中無敵：傷害忽略");
    CHECK(result.gameplayEvents[3].type == BattleGameplayEventType::StatusApplied);
    CHECK(result.gameplayEvents[3].text == "彈道命中無敵：傷害忽略");
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_ExecutePiercesInvincibility", "[battle][core][execute]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 20, { 105, 100, 0 }),
    });
    state.units.require(1).vitals.maxHp = 100;
    state.units.require(1).invincible = 3;
    DealDamageAction execute;
    execute.amount.base = EffectNumberBase::TargetMaxHp;
    execute.amount.percent = 100;
    execute.kind = BattleDamageKind::Execute;
    EffectRule executeRule;
    executeRule.id = { 1 };
    executeRule.event = EffectEvent::MainHitBeforeDamage;
    executeRule.selector.kind = EffectSelectorKind::HitTarget;
    executeRule.conditions = { TargetHpRatioAtMostCondition{ 50 } };
    executeRule.actions = { execute };
    state.effectRules.append(testOwnerRuleBinding(state, 0, 9150), executeRule);

    auto request = attackSpawnRequest();
    request.initial.preferredTargetUnitId = 1;
    request.initial.requirePreferredTarget = true;
    request.initial.through = false;
    request.initial.skillMagicPower = 240;
    request.initial.position = { 100, 100, 0 };
    request.initial.velocity = { 5, 0, 0 };
    request.provenance.mainHit = true;
    queueTrackedAttack(state, std::move(request));

    auto result = runBattleFrame(state);

    CHECK_FALSE(state.units.require(1).alive);
    CHECK(state.units.require(1).vitals.hp == 0);
    CHECK_FALSE(gameplayEventsFor(result, BattleGameplayEventType::UnitDied, 1).empty());
    CHECK(std::none_of(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return BattleLogTest::textOf(event).contains("彈道命中無敵");
        }));
}

TEST_CASE("Only the intended target starts independent bounce paths on a piercing attack", "[battle][core][bounce]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {160, 100}),
        runtimeUnitSnapshot(2, 1, 100, {220, 100}),
        runtimeUnitSnapshot(3, 1, 100, {290, 100}),
    });
    state.attacks.hitRadius = 2;
    const auto definition = parsedMagicDefinition(101, R"(
        - {類型: 攻擊機率彈射, 追加命中次數: 1, 機率百分比: 100, 半徑單位: 65}
        - {類型: 攻擊機率彈射, 追加命中次數: 2, 機率百分比: 100, 半徑單位: 150}
        - {類型: 攻擊機率彈射, 追加命中次數: 3, 機率百分比: 0, 半徑單位: 300}
    )");
    int sourceId = 9100;
    for (const auto& rule : definition.rules)
        state.effectRules.append(testOwnerRuleBinding(state, 0, sourceId++), rule);

    auto request = attackSpawnRequest();
    request.initial.position = {100, 100};
    request.initial.velocity = {65, 0};
    request.initial.primaryTargetUnitId = 2;
    request.initial.preferredTargetUnitId = OptionalPreferredTargetUnitId;
    request.initial.track = false;
    request.initial.additionalHitStrengthPcts = {35};
    bool launchesPaths = false;
    SECTION("Two effects can both bounce back to the earlier bystander") { launchesPaths = true; }
    SECTION("An extra shot cannot start a path") { request.provenance.mainHit = false; }
    SECTION("An invincible main target cannot start a path") { state.units.require(2).invincible = 10; }
    queueTrackedAttack(state, std::move(request));

    runBattleFrame(state);
    REQUIRE(state.attacks.active.size() == 1);
    CHECK(state.attacks.active.front().hitUnitIds == std::vector{1});
    runBattleFrame(state);
    REQUIRE(state.attacks.active.size() == (launchesPaths ? 3 : 1));
    if (launchesPaths)
    {
        for (int i : {1, 2})
        {
            const auto& path = state.attacks.active[i];
            CHECK(path.state.position.x == 220);
            CHECK(path.state.preferredTargetUnitId == 1);
            CHECK(path.hitUnitIds == std::vector{2});
            CHECK(path.state.remainingBounces == i - 1);
            CHECK(path.state.bounceRange == (i == 1 ? 65 : 150));
            CHECK_FALSE(path.provenance.mainHit);
            CHECK(path.state.additionalHitStrengthPcts.empty());
        }
    }
    runBattleFrame(state);
    CHECK(std::ranges::contains(state.attacks.active.front().hitUnitIds, 3));
    CHECK(state.attacks.active.size() == (launchesPaths ? 3 : 1));
}

TEST_CASE("Bounces contact invincible targets only when their hit can execute", "[battle][core][execute]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {160, 100}),
        runtimeUnitSnapshot(3, 1, 100, {215, 100}),
    });
    auto& protectedTarget = state.units.require(2);
    protectedTarget.vitals.hp = protectedTarget.vitals.maxHp / 5;
    protectedTarget.invincible = 30;

    DealDamageAction execute;
    execute.amount.base = EffectNumberBase::TargetMaxHp;
    execute.amount.percent = 100;
    execute.kind = BattleDamageKind::Execute;
    EffectRule rule;
    rule.id = { 1 };
    rule.event = EffectEvent::MainHitBeforeDamage;
    rule.selector.kind = EffectSelectorKind::HitTarget;
    rule.conditions = { TargetHpRatioAtMostCondition{ 50 } };
    rule.actions = { execute };

    auto request = attackSpawnRequest();
    request.initial.preferredTargetUnitId = 1;
    request.initial.requirePreferredTarget = true;
    request.initial.through = false;
    request.initial.skillMagicPower = 240;
    request.initial.position = { 100, 100, 0 };
    request.initial.velocity = { 5, 0, 0 };
    request.provenance.mainHit = true;

    bool expectContact{};
    SECTION("A main-hit execute cannot open a bonus bounce") {}
    SECTION("An explicit main-hit condition cannot open a bonus bounce")
    {
        rule.event = EffectEvent::HitBeforeDamage;
        rule.conditions.push_back(EffectCheck::MainHit);
    }
    SECTION("An ordinary on-hit execute can open a bonus bounce")
    {
        rule.event = EffectEvent::HitBeforeDamage;
        expectContact = true;
    }
    SECTION("A built-in bounce from the main hit can still execute")
    {
        request.initial.remainingBounces = 2;
        request.initial.bounceRange = 80;
        expectContact = true;
    }

    state.effectRules.append(testOwnerRuleBinding(state, 0, 9150), std::move(rule));
    request.initial.primaryTargetUnitId = 1;
    if (!request.initial.remainingBounces)
        state.effectRules.append(testOwnerRuleBinding(state, 0, 9151), EffectRule{
            .id = {2}, .event = EffectEvent::MainHitBeforeDamage,
            .actions = {ModifyAttackAction{{.runtimeBehavior = ProjectileBounceAttackBehavior{2, 100, 80}}}},
        });
    queueTrackedAttack(state, std::move(request));

    std::vector<int> targets;
    for (int frame = 0; frame <= 2 * BattleChainTravelFrames; ++frame)
    {
        for (const auto& event : runBattleFrame(state).gameplayEvents)
        {
            if (event.type == BattleGameplayEventType::ProjectileHit && event.sourceUnitId == 0)
                targets.push_back(event.targetUnitId);
        }
    }
    const std::vector<int> expectedTargets = expectContact ? std::vector{ 1, 2, 3 } : std::vector{ 1 };
    CHECK(targets == expectedTargets);
    CHECK(state.units.require(2).alive == !expectContact);
}

TEST_CASE("BattleFrameRunner_PrunesFinishedRuntimeAttacksAfterFrame", "[battle][core][runtime]")
{
    auto state = rangedDuel();
    BattleAttackInstance attack{ ordinaryProjectilePayload() };
    attack.id = 77;
    attack.frame = 0;
    attack.state.attackSourceUnitId = 0;
    attack.state.preferredTargetUnitId = 0;
    attack.state.operationType = BattleOperationType::RangedProjectile;
    attack.state.position = { 100, 100, 0 };
    attack.state.velocity = { 0, 0, 0 };
    attack.state.totalFrame = 1;
    appendTrackedAttack(state, std::move(attack));

    auto result = runBattleFrame(state);

    REQUIRE(hasProjectilePresentationEvent(result));
    CHECK(std::any_of(
        result.visualEvents.begin(),
        result.visualEvents.end(),
        [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::ProjectileExpired && event.effectId == 77;
        }));
    CHECK(state.attacks.active.empty());
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_RecordsProjectileGameplayEventsSeparatelyFromPresentation", "[battle][core]")
{
    auto state = rangedDuel({105, 100});

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.totalFrame = 30;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    BattleAttackInstance expiringProjectile{ ordinaryProjectilePayload() };
    expiringProjectile.id = 20;
    expiringProjectile.state.attackSourceUnitId = 0;
    expiringProjectile.state.totalFrame = 1;
    expiringProjectile.state.position = { 300, 100, 0 };
    expiringProjectile.state.velocity = { 5, 0, 0 };

    appendTrackedAttack(state, std::move(projectile));
    appendTrackedAttack(state, std::move(expiringProjectile));

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() == 4);
    REQUIRE(result.logEvents.empty());
    REQUIRE(result.visualEvents.size() == 4);

    CHECK(result.gameplayEvents[0].type == BattleGameplayEventType::ProjectileMoved);
    CHECK(result.gameplayEvents[0].effectId == 10);
    CHECK(result.gameplayEvents[0].sourceUnitId == 0);
    CHECK(result.gameplayEvents[0].position.x == 105.0f);
    CHECK(result.visualEvents[0].type == BattleVisualEventType::ProjectileMoved);

    CHECK(result.gameplayEvents[1].type == BattleGameplayEventType::ProjectileHit);
    CHECK(result.gameplayEvents[1].effectId == 10);
    CHECK(result.gameplayEvents[1].sourceUnitId == 0);
    CHECK(result.gameplayEvents[1].targetUnitId == 1);
    CHECK(result.visualEvents[1].type == BattleVisualEventType::ProjectileHit);

    CHECK(result.gameplayEvents[2].type == BattleGameplayEventType::ProjectileMoved);
    CHECK(result.gameplayEvents[2].effectId == 20);
    CHECK(result.visualEvents[2].type == BattleVisualEventType::ProjectileMoved);

    CHECK(result.gameplayEvents[3].type == BattleGameplayEventType::ProjectileExpired);
    CHECK(result.gameplayEvents[3].effectId == 20);
    CHECK(result.visualEvents[3].type == BattleVisualEventType::ProjectileExpired);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_QueuesHitGeneratedProjectilesForNextFrame", "[battle][core][ownership]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {140, 100}),
    });
    ModifyAttackAction nearbyTracking;
    nearbyTracking.runtimeBehavior = NearbyTrackingAttackBehavior{
        .radiusUnits = 80,
        .damagePct = 45,
    };
    addTestOwnerRule(
        state,
        0,
        9500,
        1,
        EffectEvent::MainHitBeforeDamage,
        nearbyTracking);

    BattlePresentationFrame result;
    double expectedTrackingSpeed = 5;
    SECTION("a projectile without a skill launch speed passes on its contact speed")
    {
        BattleAttackInstance projectile{ ordinaryProjectilePayload() };
        projectile.id = 10;
        projectile.state.attackSourceUnitId = 0;
        projectile.state.skillId = 101;
        projectile.state.skillMagicPower = 480;
        projectile.state.totalFrame = 30;
        projectile.state.operationType = BattleOperationType::RangedProjectile;
        projectile.state.visualEffectId = 44;
        projectile.state.position = { 100, 100, 0 };
        projectile.state.velocity = { 5, 0, 0 };
        appendTrackedAttack(state, std::move(projectile));
        result = runBattleFrame(state);
    }
    SECTION("a normal ring reports its actual endpoint and launches tracking shots at skill speed")
    {
        configureCasting(state);
        state.castGeometry.projectileSpeed = 10;
        state.attacks.tagConfig.ring.normalRadiusUnits = 82;
        BattleCastInput input{state, state.units.require(0), state.units.require(1),
            {.id = 301, .magicType = 1, .visualEffectId = 77, .magicPower = 480, .form = BattleAttackForm::Ring}};
        auto attacks = input.release(input.skill.operation());
        REQUIRE(attacks.size() == 1);
        queueTrackedAttack(state, std::move(attacks.front()));
        state.attacks.waveTargetRadius = 4;
        result = runBattleFrame(state);
        const auto moved = std::ranges::find(result.visualEvents, BattleVisualEventType::ProjectileMoved,
            &BattleVisualEvent::type);
        REQUIRE(moved != result.visualEvents.end());
        CHECK(moved->velocity.x == Catch::Approx(10.25));
        CHECK(moved->position.x == Catch::Approx(110.25));
        CHECK(moved->travelTarget.x == Catch::Approx(182));
        expectedTrackingSpeed = 10;
    }

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    REQUIRE(state.pending.attacks.size() == 2);
    for (const auto& request : state.pending.attacks)
        CHECK(request.initial.velocity.norm() == Catch::Approx(expectedTrackingSpeed));
    CHECK(state.pending.attacks[0].initial.attackSourceUnitId == 0);
    CHECK(state.pending.attacks[0].initial.preferredTargetUnitId == 1);
    CHECK(state.pending.attacks[0].initial.suppressNearbyTrackingProjectileProc);
    CHECK(state.pending.attacks[1].initial.attackSourceUnitId == 0);
    CHECK(state.pending.attacks[1].initial.preferredTargetUnitId == 2);
    CHECK(state.pending.attacks[1].initial.suppressNearbyTrackingProjectileProc);
}

TEST_CASE("Main hits apply stun", "[battle][core][breakthrough]")
{
    auto state = projectileBattle(70, 100);

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    CHECK(state.units.require(1).status.remainingFrames(BattleStatusKind::Stun) == 5);
    CHECK(state.units.require(1).status.find(BattleStatusKind::Stun)->maximumFrames == 5);
}

TEST_CASE("Overlapping normal hits refresh stun while ultimate hits add duration", "[battle][core][stun]")
{
    for (bool ultimate : {false, true})
    {
        CAPTURE(ultimate);
        auto state = projectileBattle(20, 1000, ultimate);
        BattleAttackInstance second{state.attacks.active.front().state};
        second.id = 11;
        appendTrackedAttack(state, std::move(second), std::nullopt, ultimate);

        const auto frame = runBattleFrame(state);
        REQUIRE(damageLogAmountsFor(frame, 1).size() == 2);
        CHECK(state.units.require(1).status.remainingFrames(BattleStatusKind::Stun) == (ultimate ? 20 : 5));
        CHECK(std::ranges::count(frame.logEvents, BattleStatusSemanticId::Stun, &BattleLogEvent::statusId)
            == (ultimate ? 2 : 1));
    }
}

TEST_CASE("Secondary hits do not apply the main hit's stun", "[battle][core][breakthrough]")
{
    auto state = projectileBattle(70, 100);
    state.attacks.active.front().provenance.mainHit = false;

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1).size() == 1);
    CHECK_FALSE(state.units.require(1).controlled());
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_LabelsChainedProjectileTargetLost", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {700, 100}, CombatStyle::Ranged),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.preferredTargetUnitId = 1;
    projectile.state.requirePreferredTarget = true;
    projectile.state.totalFrame = 30;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    state.units.require(1).alive = false;
    appendTrackedAttack(state, std::move(projectile), 9);

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() >= 2);
    CHECK(std::any_of(
        result.gameplayEvents.begin(),
        result.gameplayEvents.end(),
        [](const BattleGameplayEvent& event)
        {
            return event.type == BattleGameplayEventType::ProjectileTargetLost
                && event.effectId == 10;
        }));
    CHECK(std::any_of(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return BattleLogTest::textOf(event) == "連鎖彈道停止：1枚原目標失效";
        }));
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_CoalescesSameFrameChainedProjectileStopLogs", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {700, 100}, CombatStyle::Ranged),
    });

    BattleAttackInstance first{ ordinaryProjectilePayload() };
    first.id = 10;
    first.state.attackSourceUnitId = 0;
    first.state.preferredTargetUnitId = 1;
    first.state.requirePreferredTarget = true;
    first.state.totalFrame = 30;
    first.state.position = { 100, 100, 0 };
    first.state.velocity = { 5, 0, 0 };

    BattleAttackInstance second = first;
    second.id = 11;

    state.units.require(1).alive = false;
    appendTrackedAttack(state, std::move(first), 8);
    appendTrackedAttack(state, std::move(second), 9);

    auto result = runBattleFrame(state);

    const int targetLostCount = static_cast<int>(std::count_if(
        result.visualEvents.begin(),
        result.visualEvents.end(),
        [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::ProjectileTargetLost;
        }));
    CHECK(targetLostCount == 2);
    const int stopLogCount = static_cast<int>(std::count_if(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return BattleLogTest::textOf(event) == "連鎖彈道停止：2枚原目標失效";
        }));
    CHECK(stopLogCount == 1);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_RecordsBounceAsAttackSpawnedGameplay", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {180, 100}),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.skillId = 101;
    projectile.state.skillMagicPower = 840;
    projectile.state.preferredTargetUnitId = 1;
    projectile.state.totalFrame = 30;
    projectile.state.visualEffectId = 44;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.remainingBounces = 1;
    projectile.state.bounceRange = 500;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    state.attacks.nextAttackId = 30;
    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() >= 3);
    const auto* bounce = findVisualEvent(result, BattleVisualEventType::ProjectileBounced, 10);
    REQUIRE(bounce);
    const auto gameplaySpawn = std::find_if(
        result.gameplayEvents.begin(),
        result.gameplayEvents.end(),
        [](const BattleGameplayEvent& event)
        {
            return event.type == BattleGameplayEventType::AttackSpawned
                && event.effectId == 30;
        });
    REQUIRE(gameplaySpawn != result.gameplayEvents.end());
    CHECK(gameplaySpawn->sourceUnitId == 0);
    CHECK(gameplaySpawn->targetUnitId == 2);
    CHECK(bounce->effectId == 10);
    CHECK(bounce->amount == 30);
    const auto visualSpawn = std::find_if(
        result.visualEvents.begin(),
        result.visualEvents.end(),
        [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::ProjectileSpawned
                && event.effectId == 30;
        });
    REQUIRE(visualSpawn != result.visualEvents.end());
    const auto& spawnEvent = *visualSpawn;
    CHECK(spawnEvent.type == BattleVisualEventType::ProjectileSpawned);
    CHECK(spawnEvent.effectId == 30);
    CHECK(spawnEvent.sourceUnitId == 0);
    CHECK(spawnEvent.targetUnitId == 2);
    CHECK(spawnEvent.durationFrames == BattleChainTravelFrames);
    CHECK(spawnEvent.attackForm == BattleAttackForm::Chain);
    CHECK(spawnEvent.visualEffectId == 44);
    CHECK(spawnEvent.position.x != 0.0f);
    CHECK(spawnEvent.velocity.x > 0.0f);
    CHECK(spawnEvent.operationKind == toPresentationOperationKind(BattleOperationType::RangedProjectile));

    const int hp = state.units.require(2).vitals.hp;
    for (int age = 1; age <= BattleChainTravelFrames; ++age)
    {
        CAPTURE(age);
        const auto hop = runBattleFrame(state);
        const bool arrived = age == BattleChainTravelFrames;
        CHECK((findVisualEvent(hop, BattleVisualEventType::ProjectileHit, 30) != nullptr) == arrived);
        CHECK((state.units.require(2).vitals.hp < hp) == arrived);
        CHECK(std::ranges::any_of(hop.visualEvents, [](const BattleVisualEvent& event) {
            return event.type == BattleVisualEventType::DamageNumber && event.targetUnitId == 2;
        }) == arrived);
    }
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_LogsBounceChainTerminalReasons", "[battle][core]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}, CombatStyle::Ranged),
        runtimeUnitSnapshot(1, 1, 100, {105, 100}),
        runtimeUnitSnapshot(2, 1, 100, {400, 100}),
    });

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.skillId = 101;
    projectile.state.skillMagicPower = 840;
    projectile.state.preferredTargetUnitId = 1;
    projectile.state.totalFrame = 30;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.remainingBounces = 2;
    projectile.state.bounceRange = 90;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };

    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    REQUIRE(result.gameplayEvents.size() >= 3);
    CHECK(std::any_of(
        result.gameplayEvents.begin(),
        result.gameplayEvents.end(),
        [](const BattleGameplayEvent& event)
        {
            return event.type == BattleGameplayEventType::ProjectileExpired
                && event.effectId == 10;
        }));
    const auto damageLog = std::find_if(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Damage
                && event.sourceUnitId == 0
                && event.targetUnitId == 1;
        });
    const auto terminalLog = std::find_if(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return event.sourceUnitId == 0
                && event.targetUnitId == -1
                && BattleLogTest::textOf(event) == "連鎖彈道停止：1枚搜尋範圍內無可連鎖目標";
        });
    REQUIRE(damageLog != result.logEvents.end());
    REQUIRE(terminalLog != result.logEvents.end());
    CHECK(damageLog < terminalLog);
}

TEST_CASE("Seven star combat projectiles respect defence dodge and block", "[battle][core][seven-star]")
{
    const auto damageAgainst = [](int defence, std::optional<BattleAttribute> immunity, int magicPower = 300)
    {
        auto state = projectileBattle(0, 10000);
        state.random = BattleRuntimeRandom(1);
        auto& attack = state.attacks.active.front();
        attack.state.skillId = -1;
        attack.state.skillMagicPower = 0;
        attack.state.potencySnapshot = BattleAttackPotencySnapshot{400, magicPower};
        attack.state.damageKind = BattleDamageKind::Physical;
        attack.state.suppressNearbyTrackingProjectileProc = true;
        attack.provenance.propagation = CastPropagationPolicy::NoEffectRules;
        attack.provenance.mainHit = false;
        state.units.require(1).stats.defence = defence;
        if (immunity)
            addTypedAttributeModifier(state, 1, *immunity, AttributeOperation::FlatAdd, 100);
        runBattleFrame(state);
        return 10000 - state.units.require(1).vitals.hp;
    };
    const int unarmoured = damageAgainst(0, {});
    const int armoured = damageAgainst(800, {});
    CHECK(unarmoured > 0);
    CHECK(unarmoured < 400);
    CHECK(armoured > 0);
    CHECK(armoured < unarmoured);
    CHECK(damageAgainst(0, {}, 0) < unarmoured);
    CHECK(damageAgainst(0, BattleAttribute::DodgeChance) == 0);
    CHECK(damageAgainst(0, BattleAttribute::BlockChance) == 0);
}

TEST_CASE("Chance-based poison uses each ranged contact hit and each chain jump's own potency",
          "[battle][core][poison][potency]")
{
    auto state = attackSuppressionFrameState();
    const auto rule = namedRules(
        "[{類型: 機率命中施毒, 機率百分比: 100, 中毒次數: 3, 生命傷害百分比: 7}]").front();
    const auto binding = testOwnerRuleBinding(state, 0, 777);
    state.effectRules.append(binding, rule);
    for (int id : {1, 2})
        state.units.require(id).vitals.hp = state.units.require(id).vitals.maxHp = 10000;

    BattleAttackInstance projectile{ordinaryProjectilePayload()};
    projectile.id = 10;
    auto& hit = projectile.state;
    hit.attackSourceUnitId = 0;
    hit.skillId = 101;
    hit.skillMagicPower = 900;
    hit.preferredTargetUnitId = 1;
    hit.operationType = BattleOperationType::RangedProjectile;
    hit.position = {100, 100, 0};
    hit.velocity = {5, 0, 0};
    hit.totalFrame = 30;
    bool expectBounce{};
    SECTION("only the strong ranged follow-up applies poison")
    {
        hit.strengthPct = 0;
        hit.additionalHitStrengthPcts = {200, 0};
    }
    SECTION("the opening chain hit poisons and its fully decayed bounce still hits")
    {
        hit.attackForm = BattleAttackForm::Chain;
        hit.aimChainAt(state.units.require(1).motion.position);
        hit.strengthPct = 200;
        hit.remainingBounces = 1;
        hit.bounceRange = 100;
        hit.bounceDamageReductionPerBouncePct = 100;
        expectBounce = true;
    }
    appendTrackedAttack(state, std::move(projectile));
    bool secondTargetDamaged{};
    for (int frame = 0; frame < 2 * BattleChainTravelFrames; ++frame)
    {
        const auto result = runBattleFrame(state);
        secondTargetDamaged |= !damageLogAmountsFor(result, 2).empty();
    }
    CHECK(secondTargetDamaged == expectBounce);
    CHECK(state.effectRules.activationCount(binding, rule.id) == 1);
    CHECK(state.units.require(1).status.has(BattleStatusKind::Poison));
    CHECK_FALSE(state.units.require(2).status.has(BattleStatusKind::Poison));
}

TEST_CASE("Conduction settles each bounce and its additional hits with final damage decay",
          "[battle][core][conduction]")
{
    const auto damageByTarget = [](int step, bool scripted, int reduction)
    {
        BattleRuntimeState state;
        configureRuntimeMovement(state, worldWith({
            unit(0, 0, {100, 100, 0}, CombatStyle::Ranged),
            unit(1, 1, {105, 100, 0}), unit(2, 1, {180, 100, 0}), unit(3, 1, {255, 100, 0}),
        }));
        state.attacks = attackWorld();
        for (int id = 1; id <= 3; ++id)
        {
            state.units.require(id).vitals.hp = 10000;
            state.units.require(id).vitals.maxHp = 10000;
            if (reduction > 0)
                addTypedAttributeModifier(state, id, BattleAttribute::DamageReduction,
                    AttributeOperation::FlatAdd, reduction);
        }
        BattleAttackInstance projectile{ordinaryProjectilePayload()};
        projectile.id = 10;
        projectile.state.attackSourceUnitId = 0;
        projectile.state.skillId = 101;
        projectile.state.skillMagicPower = 900;
        projectile.state.preferredTargetUnitId = 1;
        projectile.state.totalFrame = 30;
        projectile.state.operationType = BattleOperationType::RangedProjectile;
        projectile.state.remainingBounces = 2;
        projectile.state.bounceRange = 100;
        projectile.state.bounceDamageReductionPerBouncePct = step;
        projectile.state.additionalHitStrengthPcts = {100};
        projectile.state.position = {100, 100, 0};
        projectile.state.velocity = {5, 0, 0};
        if (scripted)
        {
            projectile.state.payloadClass = BattleProjectilePayloadKind::ScriptedDamage;
            projectile.state.scriptedDamage = 400;
            projectile.state.scriptedDamageAppliesModifiers = true;
        }
        appendTrackedAttack(state, std::move(projectile));
        std::array<int, 3> damage{};
        for (int frame = 0; frame <= 2 * BattleChainTravelFrames; ++frame)
        {
            const auto result = runBattleFrame(state);
            for (const auto& log : result.logEvents)
                if (log.type == BattleLogEventType::Damage && log.sourceUnitId == 0
                    && log.targetUnitId >= 1 && log.targetUnitId <= 3)
                    damage[log.targetUnitId - 1] += log.amount;
        }
        return damage;
    };
    for (bool scripted : {false, true})
    {
        const auto original = damageByTarget(0, scripted, 0);
        const auto decayed = damageByTarget(25, scripted, 0);
        for (int hop = 0; hop < 3; ++hop)
        {
            CAPTURE(scripted, hop);
            REQUIRE(original[hop] > 0);
            CHECK(decayed[hop] == Catch::Approx(original[hop] * (100 - hop * 25) / 100.0).margin(2));
        }
    }
    const auto scripted = damageByTarget(25, true, 0);
    CHECK(scripted == std::array<int, 3>{800, 600, 400});
    const auto defended = damageByTarget(25, true, 70);
    CHECK(defended == std::array<int, 3>{240, 180, 160});
}
