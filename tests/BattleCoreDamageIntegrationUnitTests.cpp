#include "battle/BattleCore.h"
#include "battle/BattleRuntimeState.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleCoreDamage.h"
#include "battle/BattleFrameContext.h"
#include "BattleCoreTestHelpers.h"
#include "BattleReportCollector.h"

#include "BattleLogTestHelpers.h"
#include "BattleMovementTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"
#include "ChessGameplayEffect.h"
#include <yaml-cpp/yaml.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{
void checkDefensiveReactionVisual(const BattlePresentationFrame& frame, BattleCommonVfx clip)
{
    const auto effects = visualEventsFor(frame, BattleVisualEventType::RoleEffect, 1);
    const auto effect = std::ranges::find(effects, std::optional{clip}, &BattleVisualEvent::commonVfx);
    REQUIRE(effect != effects.end());
    CHECK(effect->durationFrames == 18);
}

BattleRuntimeState auraBattleState(int teamForUnit1 = 0)
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 1000, {100, 100, 0}),
        runtimeUnitSnapshot(1, teamForUnit1, 1000, {120, 100, 0}),
        runtimeUnitSnapshot(2, 1, 1000, {140, 100, 0}),
    });
    return state;
}

BattleAreaEffect auraRequest(AreaModifier modifier)
{
    auto request = fixedCircleArea(0, 0, {1}, {100, 100, 0}, 0, 60);
    request.fixedPosition.reset();
    request.sourceDeath = AreaSourceDeathPolicy::RemoveImmediately;
    request.modifiers = {modifier};
    return request;
}
}

TEST_CASE("BattleFrameRunner_PersistsIndependentStrengtheningPoolsAcrossAttackAndDefense", "[battle][core][talent][backbone]")
{
    auto state = auraBattleState();
    state.units.require(0).damage.strengthening = {2, 2, 50};
    for (const auto [attacker, defender] : {std::pair{0, 2}, std::pair{2, 0}, std::pair{0, 2},
        std::pair{2, 0}, std::pair{0, 2}, std::pair{2, 0}})
    {
        state.pending.damage.push_back({.request = {
            .attackerUnitId = attacker, .defenderUnitId = defender, .baseDamage = 100,
        }});
    }

    const auto frame = runBattleFrame(state);

    CHECK(state.units.require(0).vitals.hp == 800);
    CHECK(state.units.require(2).vitals.hp == 600);
    CHECK(state.units.require(0).damage.strengthening == (BattleStrengthening{0, 0, 50}));
    CHECK(std::ranges::count_if(frame.logEvents, [](const auto& log)
    {
        return BattleLogTest::textOf(log).contains("中堅強化");
    }) == 4);
    CHECK(std::ranges::any_of(frame.logEvents, [](const auto& log)
    {
        return BattleLogTest::textOf(log).contains("增傷50%（剩餘1次");
    }));
    CHECK(std::ranges::any_of(frame.logEvents, [](const auto& log)
    {
        return BattleLogTest::textOf(log).contains("減傷50%（剩餘0次");
    }));
}

TEST_CASE("BattleFrameRunner_AuraPulsesUseElapsedFramesAndRespectImmunity", "[battle][area][ultimate]")
{
    auto state = auraBattleState();
    auto request = auraRequest({.kind = AreaModifierKind::PeriodicDamage,
        .relation = EffectTeamFilter::Enemy, .amount = {.flat = 45},
        .intervalFrames = 20, .overlap = AreaOverlapPolicy::Add});
    createArea(state, request);
    for (int i = 0; i < 19; ++i) runBattleFrame(state);
    CHECK(state.units.require(2).vitals.hp == 1000);
    runBattleFrame(state);
    const int afterPulse = state.units.require(2).vitals.hp;
    CHECK(afterPulse < 1000);
    CHECK(state.units.require(0).vitals.hp == 1000);
    CHECK(state.units.require(1).vitals.hp == 1000);
    for (int i = 0; i < 19; ++i) runBattleFrame(state);
    CHECK(state.units.require(2).vitals.hp == afterPulse);
    state.units.require(2).invincible = 10;
    runBattleFrame(state);
    CHECK(state.units.require(2).vitals.hp == afterPulse);
    for (int i = 0; i < 20; ++i) runBattleFrame(state);
    CHECK(state.units.require(2).vitals.hp == afterPulse);
    CHECK(state.areas.active.empty());
}

TEST_CASE("Independent ground fire keeps damaging after caster death until each area expires",
          "[battle][area][fire][regression]")
{
    auto state = auraBattleState(1);
    state.units.require(1).vitals.maxHp = 2249;
    state.units.require(2).vitals.maxHp = 1000;
    auto request = fixedCircleArea(0, 0, {1}, {140, 100, 0}, 0, 45,
        AreaMergePolicy::Independent);
    request.modifiers = {{.kind = AreaModifierKind::PeriodicDamage,
        .relation = EffectTeamFilter::Enemy, .amount = {.flat = 25}, .targetMaxHpPercent = {.flat = 2},
        .intervalFrames = 20, .overlap = AreaOverlapPolicy::Add}};
    createArea(state, request);
    request.expiresFrameExclusive = 25;
    createArea(state, request);
    state.pending.damage.push_back({.request = {
        .attackerUnitId = 2, .defenderUnitId = 0, .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
    runBattleFrame(state);
    CHECK_FALSE(state.units.require(0).alive);
    REQUIRE(state.areas.active.size() == 2);
    for (int i = 1; i < 20; ++i) runBattleFrame(state);
    CHECK(state.units.require(1).vitals.hp == 862);
    CHECK(state.units.require(2).vitals.hp == 910);
    for (int i = 20; i < 40; ++i) runBattleFrame(state);
    CHECK(state.units.require(1).vitals.hp == 793);
    CHECK(state.units.require(2).vitals.hp == 865);
    REQUIRE(state.areas.active.size() == 1);
    CHECK(state.areas.active.front().fixedPosition->x == 140);
    for (int i = 40; i < 60; ++i) runBattleFrame(state);
    CHECK(state.units.require(1).vitals.hp == 793);
    CHECK(state.units.require(2).vitals.hp == 865);
    CHECK(state.areas.active.empty());
}

TEST_CASE("Lethal projectiles launch along the incoming step before tracking steers", "[battle][core][death]")
{
    auto state = projectileBattle(300, 5);
    auto& shot = state.attacks.active.front().state;
    shot.position = {104, 105};
    shot.velocity = {0, -5};
    shot.preferredTargetUnitId = 1;
    shot.track = true;
    bool stationary = false;
    SECTION("ordinary") {}
    SECTION("scripted")
    {
        shot.payloadClass = BattleProjectilePayloadKind::ScriptedDamage;
        shot.scriptedDamage = 50;
    }
    SECTION("stationary projectile falls back to the attacker")
    {
        shot.position = {105, 100};
        shot.velocity = {};
        stationary = true;
    }
    runBattleFrame(state);
    const auto& dead = state.units.require(1);
    REQUIRE_FALSE(dead.alive);
    CHECK(dead.motion.velocity.z > 0);
    if (stationary)
    {
        CHECK(dead.motion.velocity.x > 0);
        CHECK(dead.motion.velocity.y == 0);
    }
    else
    {
        CHECK(dead.motion.velocity.x == 0);
        CHECK(dead.motion.velocity.y < 0);
    }
}

TEST_CASE("A guardian does not inherit a projectile's direction on lethal transfer", "[battle][core][death]")
{
    auto state = auraBattleState();
    createArea(state, auraRequest({.kind = AreaModifierKind::DamageRedirect,
        .relation = EffectTeamFilter::Ally, .percent = 40}));
    state.pending.damage.push_back({.request = {.attackerUnitId = 2, .defenderUnitId = 1,
        .baseDamage = 3000, .modifierPass = DamageModifierPass::None}, .projectileImpactDirection = {0, 5}});
    runBattleFrame(state);
    const auto& guardian = state.units.require(0);
    REQUIRE_FALSE(guardian.alive);
    CHECK(guardian.motion.velocity.x < 0);
    CHECK(guardian.motion.velocity.y == 0);
    CHECK(state.units.require(1).vitals.hp == 1000);
}

TEST_CASE("BattleFrameRunner_GuardianReducesTransferredDamageWithoutRecursion", "[battle][area][ultimate]")
{
    auto state = auraBattleState();
    addTypedAttributeModifier(state, 0, BattleAttribute::DamageReduction,
        AttributeOperation::PercentagePointAdd, 40);
    auto request = auraRequest({.kind = AreaModifierKind::DamageRedirect,
        .relation = EffectTeamFilter::Ally, .percent = 40});
    createArea(state, request);
    request.source.ownerUnitId = 1;
    createArea(state, request);
    BattleDamageRequest damage;
    damage.attackerUnitId = 2;
    damage.defenderUnitId = 1;
    damage.baseDamage = 100;
    damage.modifierPass = DamageModifierPass::None;
    int expectedLoss = 60;
    SECTION("the guardian takes the reduced damage") {}
    SECTION("only the recipient's melee guard applies to transferred damage")
    {
        state.units.require(1).meleeGuard = {3, 45};
        state.units.require(0).meleeGuard = {3, 45};
        expectedLoss = 48;
    }
    SECTION("the guardian takes full transferred damage from its own opponent")
    {
        state.units.require(1).meleeGuard = {3, 45};
        state.units.require(0).meleeGuard = {2, 45};
    }
    state.pending.damage.push_back({.request = damage});
    runBattleFrame(state);
    CHECK(state.units.require(1).vitals.hp == 1000);
    CHECK(state.units.require(0).vitals.hp == 1000 - expectedLoss);
}

TEST_CASE("BattleFrameRunner_GuardianTransferSharesThePercentageReductionCap", "[battle][area][reduction]")
{
    for (const int priorReductionBasisPoints : {0, 5000, 8000})
    {
        for (const int transferReductionPct : {80, 100, 1000000})
        {
            CAPTURE(priorReductionBasisPoints, transferReductionPct);
            auto state = auraBattleState();
            auto area = auraRequest({.kind = AreaModifierKind::DamageRedirect,
                .relation = EffectTeamFilter::Ally, .percent = transferReductionPct});
            createArea(state, area);
            BattleDamageRequest damage;
            damage.attackerUnitId = 2;
            damage.defenderUnitId = 1;
            damage.baseDamage = (10'000 - priorReductionBasisPoints) / 100;
            damage.modifierPass = DamageModifierPass::None;
            damage.preResolvedDamageReductionBasisPoints = priorReductionBasisPoints;
            state.pending.damage.push_back({.request = damage});

            runBattleFrame(state);

            CHECK(state.units.require(1).vitals.hp == 1000);
            CHECK(state.units.require(0).vitals.hp == 980);
        }
    }
}

TEST_CASE("BattleFrameRunner_DamageReductionAttributeAppliesToNormalHitsAndSharesTheCap", "[battle][core][reduction]")
{
    const auto damageWithReduction = [](int attributeReductionPct, int statusReductionPct)
    {
        auto frame = projectileBattle(100, 1000);
        frame.units.require(1).vitals.maxHp = 1000;
        addTypedAttributeModifier(frame, 1, BattleAttribute::DamageReduction,
            AttributeOperation::PercentagePointAdd, attributeReductionPct);
        if (statusReductionPct > 0)
        {
            frame.units.require(1).status.statuses.push_back(boundStatusBehaviorContribution(
                BattleStatusKind::BattleSpirit, battleSpiritStatusBehavior(0, statusReductionPct), 1, 9001));
        }
        runBattleFrame(frame);
        return 1000 - frame.units.require(1).vitals.hp;
    };

    const int ordinaryDamage = damageWithReduction(0, 0);
    const int cappedDamage = damageWithReduction(80, 0);
    CHECK(cappedDamage > 0);
    CHECK(cappedDamage < ordinaryDamage);
    CHECK(damageWithReduction(100, 0) == cappedDamage);
    CHECK(damageWithReduction(50, 50) == cappedDamage);
}

TEST_CASE("BattleFrameRunner_SkillDamageAttributeBoostsNormalAndUltimateWeaponHits", "[battle][core][skill-damage]")
{
    const bool ultimate = GENERATE(false, true);
    CAPTURE(ultimate);
    const auto hitDamage = [ultimate](int attributePct, int statusPct, bool scripted = false)
    {
        auto state = projectileBattle(30, 100, ultimate);
        state.random = BattleRuntimeRandom(42);
        addTypedAttributeModifier(state, 0, BattleAttribute::SkillDamage, AttributeOperation::FlatAdd, attributePct);
        if (statusPct)
        {
            state.units.require(0).status.statuses.push_back(boundStatusBehaviorContribution(
                BattleStatusKind::BattleSpirit, battleSpiritStatusBehavior(statusPct, 0), 0, 9001));
        }
        if (scripted)
        {
            auto& projectile = state.attacks.active.front().state;
            projectile.payloadClass = BattleProjectilePayloadKind::ScriptedDamage;
            projectile.scriptedDamage = 20;
            projectile.scriptedDamageAppliesModifiers = true;
        }
        runBattleFrame(state);
        return 100 - state.units.require(1).vitals.hp;
    };

    const int baseDamage = hitDamage(0, 0);
    const int boostedDamage = hitDamage(100, 0);
    CHECK(baseDamage > 0);
    CHECK(boostedDamage > baseDamage);
    CHECK(boostedDamage == hitDamage(0, 100));
    CHECK(hitDamage(40, 60) == boostedDamage);
    CHECK(hitDamage(100, 0, true) == 20);
}

TEST_CASE("BattleFrameRunner_DirectDamageMultipliesEachLayerAndSharesTheCap", "[battle][core][reduction]")
{
    for (const auto perspective : {DamageModifierPerspective::Outgoing, DamageModifierPerspective::Incoming})
    {
        CAPTURE(perspective);
        auto state = projectileBattle(100, 100);
        state.attacks = attackWorld();
        auto& modifier = state.effectCommands.damageModifiers.emplace_back();
        modifier.sequence = state.effectCommands.nextDamageSequence++;
        modifier.targetUnitId = perspective == DamageModifierPerspective::Outgoing ? 0 : 1;
        modifier.perspective = perspective;
        modifier.channel = DamageChannel::All;
        modifier.operation = DamageModifierOperation::Multiply;
        modifier.amount = 50;
        modifier.stackCount = 3;
        state.pending.damage.push_back({.request = {
            .attackerUnitId = 0,
            .defenderUnitId = 1,
            .baseDamage = 100,
        }});

        runBattleFrame(state);

        CHECK(state.units.require(1).vitals.hp == 80);
    }
}

TEST_CASE("BattleFrameRunner_GuardianPersonalReductionProtectsDirectHits", "[battle][area][ultimate]")
{
    auto state = auraBattleState();
    addTypedAttributeModifier(state, 0, BattleAttribute::DamageReduction,
        AttributeOperation::PercentagePointAdd, 40);
    auto request = auraRequest({.kind = AreaModifierKind::DamageRedirect,
        .relation = EffectTeamFilter::Ally, .percent = 40});
    createArea(state, request);
    BattleDamageRequest damage;
    damage.attackerUnitId = 2;
    damage.defenderUnitId = 0;
    damage.baseDamage = 100;
    damage.damageKind = BattleDamageKind::Pure;
    state.pending.damage.push_back({.request = damage});
    runBattleFrame(state);
    CHECK(state.units.require(0).vitals.hp == 940);
    CHECK(state.units.require(1).vitals.hp == 1000);
}

TEST_CASE("BattleFrameRunner_DispatchesTypedDeathRulesForStatusDamage", "[battle][core][effect][death]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 120, 100, 0 }),
        runtimeUnitSnapshot(2, 1, 100, { 140, 100, 0 }),
    });

    const EffectSourceBinding deathBinding{
        EffectSourceKind::Magic,
        95,
        1,
        1,
    };
    EffectRule ownDeath;
    ownDeath.id = { 1 };
    ownDeath.event = EffectEvent::UnitDied;
    ownDeath.selector.kind = EffectSelectorKind::Self;
    ChangeResourceAction deathShield;
    deathShield.resource = BattleResource::Shield;
    deathShield.kind = ResourceChangeKind::Grant;
    deathShield.amount.flat = 1;
    ownDeath.actions = { { deathShield } };
    state.effectRules.append(deathBinding, ownDeath);

    auto attackOnlyDeath = ownDeath;
    attackOnlyDeath.id = { 2 };
    attackOnlyDeath.conditions = { EffectCheck::AttackDamage };
    state.effectRules.append(deathBinding, attackOnlyDeath);

    const EffectSourceBinding allyBinding{
        EffectSourceKind::Magic,
        95,
        2,
        1,
    };
    auto allyDeath = ownDeath;
    allyDeath.id = { 3 };
    allyDeath.event = EffectEvent::AllyDied;
    state.effectRules.append(allyBinding, allyDeath);

    const EffectSourceBinding statusBinding{
        .kind = EffectSourceKind::Magic,
        .sourceId = 21,
        .ownerUnitId = 0,
        .sourceTeam = 0,
        .runtimeInstanceId = 17,
    };
    EffectRule statusDamageResolved;
    statusDamageResolved.id = { 4 };
    statusDamageResolved.event = EffectEvent::DamageResolved;
    statusDamageResolved.selector.kind = EffectSelectorKind::Self;
    statusDamageResolved.conditions = { IsUltimateCondition{} };
    ChangeResourceAction lineageShield;
    lineageShield.resource = BattleResource::Shield;
    lineageShield.kind = ResourceChangeKind::Grant;
    lineageShield.amount.flat = 7;
    statusDamageResolved.actions = { { lineageShield } };
    state.effectRules.append(statusBinding, statusDamageResolved);

    const BattleAttackProvenance triggeringAttack{
        .cast = {
            .rootCastId = BattleCastId{ 10 },
            .castId = BattleCastId{ 10 },
            .sourceUnitId = 0,
            .magicId = 21,
            .ultimate = true,
        },
        .attackId = BattleAttackId{ 11 },
        .rootAttack = true,
        .mainHit = true,
    };

    state.pending.damage.push_back({
        .request = { .attackerUnitId = 0, .defenderUnitId = 1, .baseDamage = 20,
            .modifierPass = DamageModifierPass::None },
        .effectOrigin = EffectRuleDamageOrigin{
            .binding = statusBinding,
            .actionOrder = 3,
            .statusContribution = EffectStatusContributionContext{
                .holderUnitId = 1, .sourceUnitId = 0, .kind = BattleStatusKind::Poison,
                .quantity = 3, .appliedSequence = 41, .producerRuleId = EffectRuleId{40}},
            .trigger = triggeringAttack,
        },
    });
    runBattleFrame(state);

    CHECK_FALSE(state.units.require(1).alive);
    CHECK(state.effectRules.activationCount(deathBinding, { 1 }) == 1);
    CHECK(state.effectRules.activationCount(deathBinding, { 2 }) == 0);
    CHECK(state.effectRules.activationCount(allyBinding, { 3 }) == 1);
    CHECK(state.effectRules.activationCount(statusBinding, { 4 }) == 1);
    CHECK(state.units.require(0).shield == 7);
}

TEST_CASE("Critical chance and damage bonuses reach the projectile damage number", "[battle][core][critical]")
{
    auto state = projectileBattle(30, 100);
    addTypedAttributeModifier(state, 0, BattleAttribute::CriticalChance, AttributeOperation::PercentagePointAdd, 100);
    addTypedAttributeModifier(state, 0, BattleAttribute::CriticalDamage, AttributeOperation::PercentagePointAdd, 35);
    const auto frame = runBattleFrame(state);
    const auto hits = visualEventsFor(frame, BattleVisualEventType::DamageNumber, 1);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().criticalMultiplier == 185);
}

TEST_CASE("Dodge and block cap at 80 percent after unit and area bonuses", "[battle][core][block][dodge][boundary]")
{
    const auto attribute = GENERATE(BattleAttribute::DodgeChance, BattleAttribute::BlockChance);
    const bool succeeds = GENERATE(true, false);
    const bool dodge = attribute == BattleAttribute::DodgeChance;
    auto state = projectileBattle(30, 100);
    if (dodge) state.random = BattleRuntimeRandom(succeeds ? 3727 : 3378);
    else state.random = BattleRuntimeRandom(succeeds ? 5662 : 7681);
    auto probe = state.random;
    if (!dodge) probe.nextPercent(); // Dodge is rolled before block.
    REQUIRE(probe.nextPercent() == (succeeds ? 79.99 : 80.0));

    addTypedAttributeModifier(state, 1, attribute, AttributeOperation::PercentagePointAdd, std::numeric_limits<int>::max());
    auto area = fixedCircleArea(0, 0, {1}, {105, 100, 0}, 0, 60);
    area.modifiers = {{.kind = AreaModifierKind::Attribute, .relation = EffectTeamFilter::Enemy,
        .attribute = attribute, .amount = {.flat = 50}}};
    createArea(state, area);

    const auto frame = runBattleFrame(state);
    CHECK(hasLogText(frame, dodge ? "閃避了來襲攻擊" : "格擋了本次攻擊") == succeeds);
    CHECK((state.units.require(1).vitals.hp == 100) == succeeds);
    if (succeeds) checkDefensiveReactionVisual(frame, dodge ? BattleCommonVfx::Evade : BattleCommonVfx::Block);
}

TEST_CASE("Guaranteed hits bypass dodge and block, but shields and invincibility still work", "[battle][core][ultimate]")
{
    auto state = projectileBattle(30, 100);
    auto& defender = state.units.require(1);
    addTypedAttributeModifier(state, 0, BattleAttribute::GuaranteedHit, AttributeOperation::Override, 1);
    for (const auto attribute : {BattleAttribute::DodgeChance, BattleAttribute::BlockChance})
        addTypedAttributeModifier(state, 1, attribute, AttributeOperation::PercentagePointAdd, 100);

    SECTION("An unprotected defender takes damage")
    {
        runBattleFrame(state);
        CHECK(defender.vitals.hp < 100);
        return;
    }
    SECTION("Invincibility")
    {
        defender.invincible = 10;
        runBattleFrame(state);
    }
    SECTION("A dual-wield charge is consumed and reported")
    {
        defender.damage.dualWieldBlocksRemaining = 1;
        const auto frame = runBattleFrame(state);
        CHECK(defender.damage.dualWieldBlocksRemaining == 0);
        const auto* event = tryFindBy(frame.gameplayEvents, BattleStatusSemanticId::BlockedByDualWield,
            &BattleGameplayEvent::statusId);
        REQUIRE(event);
        CHECK(event->targetUnitId == 1);
        CHECK(event->text == "互搏抵擋了本次傷害");
        checkDefensiveReactionVisual(frame, BattleCommonVfx::Block);
        CHECK(hasLogText(frame, event->text));
    }
    SECTION("A shield absorbs the damage")
    {
        defender.shield = 1000;
        runBattleFrame(state);
        CHECK(defender.shield < 1000);
    }
    CHECK(defender.vitals.hp == 100);
}

TEST_CASE("Larger hits on a defender resolve first and keep their own presentation", "[battle][core][breakthrough]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 210, 100, 0 }),
        runtimeUnitSnapshot(2, 0, 80, { 120, 100, 0 }),
    });

    using Number = BattleDamagePresentation::Number;
    state.pending.damage.push_back({.request = {0, 1, 3}, .presentation = {
        .number = Number::Normal, .skillName = "先手", .segments = battleLogText("第一段")}});
    state.pending.damage.push_back({.request = {2, 1, 4}, .presentation = {
        .number = Number::Emphasized, .criticalMultiplier = 150, .skillName = "終段", .segments = battleLogText("第二段")}});

    const auto frame = runBattleFrame(state);
    CHECK(damageLogSourceIdsFor(frame, 1) == std::vector<int>{2, 0});
    CHECK(damageLogAmountsFor(frame, 1) == std::vector<int>{4, 3});
    CHECK(state.units.require(1).vitals.hp == 3);
    const auto numbers = frame.visualEvents | std::views::filter([](const auto& event) {
        return event.type == BattleVisualEventType::DamageNumber;
    }) | std::ranges::to<std::vector>();
    REQUIRE(numbers.size() == 2);
    CHECK(numbers.front().amount == 4);
    CHECK(numbers.front().criticalMultiplier == 150);
    CHECK(numbers.front().textSize == 44);
    CHECK(numbers.front().color.r == 47);
    CHECK(numbers.back().textSize == 30);
    const auto logs = damageLogsFor(frame, 1);
    REQUIRE(logs.size() == 2);
    CHECK(logs.front().skillName == "終段");
    CHECK(BattleLogTest::textOf(logs.front()) == "第二段");
}

TEST_CASE("Feigned death excludes the unit from victory checks immediately", "[battle][core][feigned-death]")
{
    const int losingTeam = GENERATE(0, 1);
    enum class Ally { None, Ordinary, FeignsDeath };
    const auto ally = GENERATE(Ally::None, Ally::Ordinary, Ally::FeignsDeath);
    std::vector<BattleRuntimeUnit> units{
        runtimeUnitSnapshot(0, 1 - losingTeam, 100, {100, 100}),
        runtimeUnitSnapshot(1, losingTeam, 100, {200, 100}),
    };
    if (ally != Ally::None) units.push_back(runtimeUnitSnapshot(2, losingTeam, 100, {300, 100}));
    auto state = testBattle(std::move(units));
    auto& defender = state.units.require(1);
    defender.damage.feignedDeath = BattleFeignedDeath{.config = {30, 40, 80, 50}};
    if (ally == Ally::FeignsDeath) state.units.require(2).damage.feignedDeath = defender.damage.feignedDeath;

    queueDamage(state, 0, 1, 1000);
    auto frame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(frame, 1).size() == 1);
    CHECK(gameplayEventsFor(frame, BattleGameplayEventType::UnitDied, 1).empty());
    REQUIRE_FALSE(defender.alive);
    CHECK(defender.vitals.hp == 0);
    CHECK(defender.invincible == 0);
    CHECK(defender.damage.feignedDeath->used);
    CHECK(defender.feignedDeathFrames == 30);
    if (ally != Ally::None)
    {
        REQUIRE_FALSE(state.result.ended);
        CHECK(gameplayEventsFor(frame, BattleGameplayEventType::BattleEnded).empty());
        queueDamage(state, 0, 2, 1000);
        frame = runBattleFrame(state);
        CHECK(defender.feignedDeathFrames == 29);
        CHECK_FALSE(state.units.require(2).alive);
        CHECK(state.units.require(2).feignedDeathFrames == (ally == Ally::FeignsDeath ? 30 : 0));
    }
    CHECK(state.result.ended);
    CHECK(state.result.winningTeam == 1 - losingTeam);
    CHECK(state.result.outcome == (losingTeam == 0 ? BattleOutcome::PlayerDefeat : BattleOutcome::PlayerVictory));
    CHECK(state.result.endedFrame == state.movement.frame);
    const auto ended = gameplayEventsFor(frame, BattleGameplayEventType::BattleEnded);
    REQUIRE(ended.size() == 1);
    CHECK(ended.front().amount == 1 - losingTeam);
}

TEST_CASE("賭運 can reroll from the first frame and after a lethal save is spent",
    "[battle][core][gambler]")
{
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
        unit(0, 0, {100, 100, 0}), unit(1, 1, {200, 100, 0}),
    }));
    state.attacks = attackWorld();
    for (auto& record : state.units.all())
    {
        record.canAttack = false;
        record.stats.speed = 0;
    }
    auto& owner = state.units.require(1);
    owner.damage.lethalRecovery = BattleLethalRecovery{100, 1, 120};
    ChangeResourceAction grantShield;
    grantShield.resource = BattleResource::Shield;
    grantShield.kind = ResourceChangeKind::Grant;
    grantShield.amount.flat = 10;
    addTestOwnerRule(state, 1, 5400, 5400, EffectEvent::FrameAdvanced, grantShield, 30);

    state.random = BattleRuntimeRandom(1);
    state.random.restore(1);
    runBattleFrame(state);
    CHECK(owner.shield == 10);
    CHECK(state.random.rawDrawCount() == 3);

    state.pending.damage.push_back({.request = {.attackerUnitId = 0, .defenderUnitId = 1,
        .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
    runBattleFrame(state);
    REQUIRE(owner.alive);
    REQUIRE(owner.damage.lethalRecovery->used);
    CHECK(state.talentRandom.rawDrawCount() == 1);
    CHECK(state.random.rawDrawCount() == 5);

    const int shieldBefore = owner.shield;
    state.random.restore(1);
    runBattleFrame(state);
    CHECK(owner.shield == shieldBefore + 10);
    CHECK(state.random.rawDrawCount() == 3);
    CHECK(state.talentRandom.rawDrawCount() == 1);
}

TEST_CASE("Immediate lethal saves precede feigned death and remain spent after revival", "[battle][core][feigned-death][talent]")
{
    const int recoveryChance = GENERATE(0, 100);
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
        unit(0, 0, {100, 100, 0}), unit(1, 1, {200, 100, 0}),
        unit(2, 1, {300, 100, 0}),
    }));
    state.attacks = attackWorld();
    for (auto& record : state.units.all())
    {
        record.canAttack = false;
        record.stats.speed = 0;
        record.animation = {};
    }
    auto& defender = state.units.require(1);
    defender.vitals.hp = 20;
    defender.damage.deathPrevention = true;
    defender.damage.deathPreventionFrames = 30;
    defender.damage.lethalRecovery = BattleLethalRecovery{recoveryChance, 1, 120};
    defender.damage.feignedDeath = BattleFeignedDeath{.config = {100, 40, 80, 50}};
    const auto lethalHit = [&]()
    {
        state.pending.damage.push_back({.request = {.attackerUnitId = 0, .defenderUnitId = 1,
            .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
        return runBattleFrame(state);
    };

    const auto armorSave = lethalHit();
    CHECK(defender.alive);
    CHECK(defender.vitals.hp == 1);
    CHECK(defender.damage.deathPreventionUsed);
    CHECK_FALSE(defender.damage.lethalRecovery->used);
    CHECK_FALSE(defender.damage.feignedDeath->used);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(state.talentRandom.rawDrawCount() == 0);
    CHECK(gameplayEventsFor(armorSave, BattleGameplayEventType::UnitDied, 1).empty());

    defender.invincible = 0;
    auto pending = lethalHit();
    CHECK(defender.damage.lethalRecovery->used);
    CHECK(state.talentRandom.rawDrawCount() == 1);
    CHECK(gameplayEventsFor(pending, BattleGameplayEventType::UnitDied, 1).empty());
    if (recoveryChance == 100)
    {
        CHECK(defender.alive);
        CHECK(defender.vitals.hp == 1);
        CHECK_FALSE(defender.damage.feignedDeath->used);
        CHECK(defender.feignedDeathFrames == 0);
        defender.invincible = 0;
        pending = lethalHit();
    }
    CHECK_FALSE(defender.alive);
    CHECK(defender.damage.feignedDeath->used);
    CHECK(defender.feignedDeathFrames == 100);
    CHECK(state.talentRandom.rawDrawCount() == 1);
    CHECK(gameplayEventsFor(pending, BattleGameplayEventType::UnitDied, 1).empty());
    CHECK_FALSE(state.result.ended);

    for (int i = 0; i < 100; ++i) runBattleFrame(state);
    REQUIRE(defender.alive);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(defender.vitals.hp == 40);
    CHECK(defender.damage.lethalRecovery->used);
    CHECK(state.talentRandom.rawDrawCount() == 1);

    const auto finalDeath = lethalHit();
    CHECK_FALSE(defender.alive);
    CHECK(defender.vitals.hp == 0);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(defender.damage.lethalRecovery->used);
    CHECK(state.talentRandom.rawDrawCount() == 1);
    CHECK(gameplayEventsFor(finalDeath, BattleGameplayEventType::UnitDied, 1).size() == 1);
}

TEST_CASE("Feigned death waits exactly its delay, restores resources, and stuns only enemies within the revival radius",
    "[battle][core][feigned-death]")
{
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
        unit(0, 0, {300, 300, 0}), unit(1, 1, {380, 300, 0}),
        unit(2, 1, {371, 371, 0}), unit(3, 1, {300, 219, 0}),
        unit(4, 0, {310, 310, 0}), unit(5, 1, {300, 230, 0}),
    }));
    state.attacks = attackWorld();
    for (auto& record : state.units.all())
    {
        record.canAttack = false;
        record.stats.speed = 0;
        record.animation = {};
    }
    auto& defender = state.units.require(0);
    defender.vitals = {10, 1000, 3, 100};
    defender.motion.velocity = {5, 8, 2};
    defender.damage.feignedDeath = BattleFeignedDeath{.config = {100, 40, 80, 50},
        .binding = {.kind = EffectSourceKind::Combo, .sourceId = 9001, .ownerUnitId = 0}, .ruleId = {9001}};
    state.units.require(5).status.controlShield = 300;
    state.pending.damage.push_back({.request = {.attackerUnitId = 1, .defenderUnitId = 0,
        .baseDamage = 100, .modifierPass = DamageModifierPass::None}});

    const auto entered = runBattleFrame(state);
    REQUIRE(defender.feignedDeathFrames == 100);
    CHECK_FALSE(defender.alive);
    CHECK_FALSE(defender.animation.acting());
    CHECK(defender.vitals.hp == 0);
    CHECK(defender.motion.velocity.norm() == 0);
    CHECK(gameplayEventsFor(entered, BattleGameplayEventType::UnitDied, 0).empty());
    const auto position = defender.motion.position;
    CHECK(state.units.castTarget(state.units.require(1)) == &state.units.require(4));

    state.pending.damage.push_back({.request = {.attackerUnitId = 1, .defenderUnitId = 0,
        .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
    for (int i = 0; i < 99; ++i) runBattleFrame(state);
    CHECK(defender.feignedDeathFrames == 1);
    CHECK_FALSE(defender.alive);
    CHECK(defender.vitals.hp == 0);
    CHECK(defender.motion.position.x == position.x);
    CHECK(defender.motion.position.y == position.y);
    CHECK(defender.motion.position.z == 0);

    const auto revived = runBattleFrame(state);
    CHECK(defender.alive);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(defender.vitals.hp == 400);
    CHECK(defender.vitals.mp == 100);
    CHECK(defender.invincible == 0);
    REQUIRE(state.units.require(1).status.has(BattleStatusKind::Stun));
    CHECK(state.units.require(1).status.statuses.front().remainingFrames == 50);
    for (int id : {2, 3, 4, 5})
        CHECK_FALSE(state.units.require(id).status.has(BattleStatusKind::Stun));
    CHECK_FALSE(std::ranges::any_of(revived.visualEvents, [](const auto& event) { return event.text == "復甦"; }));

    state.pending.damage.push_back({.request = {.attackerUnitId = 2, .defenderUnitId = 0,
        .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
    const auto finalDeath = runBattleFrame(state);
    CHECK_FALSE(defender.alive);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(gameplayEventsFor(finalDeath, BattleGameplayEventType::UnitDied, 0).size() == 1);
}

TEST_CASE("Feigned death revival refreshes Shendiao and Mizong battle activation limits",
    "[battle][core][feigned-death][activation-limit]")
{
    const auto* emergencyHeal = GENERATE(
        "{類型: 低血緊急回血, 生命門檻百分比: 20, 治療生命百分比: 20}",
        "{類型: 低血緊急回血狂暴, 生命門檻百分比: 20, 治療生命百分比: 20, "
        "暴擊百分比: 100, 攻速加成百分比: 30, 吸血百分比: 100, 持續幀數: 5}");
    const auto rules = namedRules(std::string("[{類型: 成員低血全員增攻, 生命門檻百分比: 50, 攻擊百分比: 23, 持續幀數: 9}, ")
        + emergencyHeal + "]");
    REQUIRE(rules.size() == 2);
    const EffectSourceBinding revivedBinding{
        .kind = EffectSourceKind::Combo, .sourceId = 9001, .ownerUnitId = 0, .sourceTeam = 0};
    auto allyBinding = revivedBinding;
    allyBinding.ownerUnitId = 1;
    auto state = auraBattleState();
    for (auto& record : state.units.all())
    {
        record.canAttack = false;
        record.stats.speed = 0;
        record.animation = {};
    }
    for (int id : {0, 1})
    {
        auto& record = state.units.require(id);
        record.vitals.maxHp = 1000;
        record.vitals.hp = 100;
        record.comboFacts.addMember(9001);
        record.comboFacts.addApplied(9001);
    }
    state.effectRules.append(revivedBinding, rules);
    state.effectRules.append(allyBinding, rules);
    state.units.require(2).vitals.maxHp = 1000;
    auto& defender = state.units.require(0);
    defender.damage.feignedDeath = BattleFeignedDeath{.config = {2, 40, 80, 50}};
    const auto activations = [&](const EffectSourceBinding& binding, int ruleIndex)
    {
        return state.effectRules.activationCount(binding, rules[ruleIndex].id);
    };
    const auto lethalHit = [&]()
    {
        state.pending.damage.push_back({.request = {.attackerUnitId = 2, .defenderUnitId = 0,
            .baseDamage = 10000, .modifierPass = DamageModifierPass::None}});
        return runBattleFrame(state);
    };

    runBattleFrame(state);
    for (const auto& binding : {revivedBinding, allyBinding})
    {
        REQUIRE(activations(binding, 0) == 1);
        REQUIRE(activations(binding, 1) == 1);
        CHECK(state.units.require(binding.ownerUnitId).vitals.hp == 300);
    }
    lethalHit();
    REQUIRE_FALSE(defender.alive);
    REQUIRE(defender.feignedDeathFrames == 2);
    CHECK(activations(revivedBinding, 0) == 1);
    CHECK(activations(revivedBinding, 1) == 1);
    runBattleFrame(state);
    REQUIRE_FALSE(defender.alive);
    CHECK(activations(revivedBinding, 0) == 1);
    CHECK(activations(revivedBinding, 1) == 1);

    runBattleFrame(state);
    REQUIRE(defender.alive);
    CHECK(defender.vitals.hp == 400);
    CHECK(defender.damage.feignedDeath->used);
    CHECK(activations(revivedBinding, 0) == 0);
    CHECK(activations(revivedBinding, 1) == 0);
    CHECK(activations(allyBinding, 0) == 1);
    CHECK(activations(allyBinding, 1) == 1);

    defender.vitals.hp = 100;
    state.units.require(1).vitals.hp = 100;
    runBattleFrame(state);
    CHECK(defender.vitals.hp == 300);
    CHECK(state.units.require(1).vitals.hp == 100);
    CHECK(activations(revivedBinding, 0) == 0);
    CHECK(activations(revivedBinding, 1) == 1);
    while (state.movement.frame <= rules[0].sharedCooldownFrames) runBattleFrame(state);
    CHECK(activations(revivedBinding, 0) == 1);
    CHECK(activations(allyBinding, 0) == 1);
    for (int id : {0, 1})
    {
        CHECK(BattleEffectCommandSystem::queryAttribute(state,
            {.unitId = id, .attribute = BattleAttribute::Attack, .baseValue = 100,
                .frame = state.movement.frame}) == (id == 0 ? 100 : 123));
    }

    const auto finalDeath = lethalHit();
    CHECK_FALSE(defender.alive);
    CHECK(defender.feignedDeathFrames == 0);
    CHECK(gameplayEventsFor(finalDeath, BattleGameplayEventType::UnitDied, 0).size() == 1);
}

TEST_CASE("Simultaneous feigned death revivals stun both teams while their allies survive",
    "[battle][core][feigned-death]")
{
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
        unit(0, 0, {100, 100, 0}), unit(1, 1, {130, 100, 0}),
        unit(2, 0, {700, 700, 0}), unit(3, 1, {800, 700, 0}),
    }));
    state.attacks = attackWorld();
    for (auto& record : state.units.all())
    {
        record.canAttack = false;
        record.stats.speed = 0;
    }
    for (int id : {0, 1})
    {
        auto& record = state.units.require(id);
        record.damage.feignedDeath = BattleFeignedDeath{.config = {2, 40, 80, 50},
            .binding = {.kind = EffectSourceKind::Combo, .sourceId = 9001,
                .ownerUnitId = record.id, .sourceTeam = record.team}, .ruleId = {9001}};
        state.pending.damage.push_back({.request = {.attackerUnitId = 1 - record.id,
            .defenderUnitId = record.id, .baseDamage = 1000, .modifierPass = DamageModifierPass::None}});
    }
    runBattleFrame(state);
    CHECK_FALSE(state.units.require(0).alive);
    CHECK_FALSE(state.units.require(1).alive);
    CHECK_FALSE(state.result.ended);
    runBattleFrame(state);
    CHECK_FALSE(state.result.ended);
    runBattleFrame(state);
    for (int id : {0, 1})
    {
        const auto& record = state.units.require(id);
        CHECK(record.alive);
        CHECK(record.vitals.hp == 40);
        CHECK(record.status.has(BattleStatusKind::Stun));
    }
    CHECK_FALSE(state.result.ended);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_DeathAoeProjectileDamagesOnNextFrame", "[battle][core][breakthrough]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100.0f, 100.0f, 0.0f }),
        runtimeUnitSnapshot(1, 1, 10, { 120.0f, 100.0f, 0.0f }),
        runtimeUnitSnapshot(2, 1, 100, { 700.0f, 700.0f, 0.0f }),
        runtimeUnitSnapshot(3, 0, 100, { 140.0f, 100.0f, 0.0f }),
    });
    queueDamage(state, 0, 1, 20);
    appendDeathBlastRule(
        state.effectRules,
        {
            .kind = EffectSourceKind::Combo,
            .sourceId = 9001,
            .ownerUnitId = 1,
            .sourceTeam = 1,
        },
        50,
        2,
        6);
    state.projectileFollowUps.projectileSpeed = SceneProjectileSpeed;
    state.projectileFollowUps.minimumProjectileFrames = 20;
    state.projectileFollowUps.areaProjectileFramePadding = 15;
    state.projectileFollowUps.areaSpawnDistance = SceneTileWidth;

    auto result = runBattleFrame(state);

    REQUIRE(state.pending.attacks.size() == 2);
    const auto& first = state.pending.attacks[0];
    const auto& second = state.pending.attacks[1];
    CHECK(first.initial.attackSourceUnitId == 1);
    CHECK(first.initial.preferredTargetUnitId == 0);
    CHECK(first.initial.scriptedDamage == 50);
    CHECK_FALSE(first.initial.scriptedDamageAppliesModifiers);
    CHECK_FALSE(first.initial.scriptedDamageTriggersDefenseEffects);
    CHECK(first.initial.scriptedStunFrames == 6);
    CHECK(first.initial.visualEffectId == -1);
    CHECK(first.initial.commonVfx == BattleCommonVfx::DeathBlast);
    CHECK(second.initial.preferredTargetUnitId == 3);
    CHECK(second.initial.commonVfx == BattleCommonVfx::DeathBlast);
    CHECK(std::ranges::any_of(result.visualEvents, [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::RoleEffect && event.fixedWorldPosition
                && event.commonVfx == BattleCommonVfx::DeathBlast;
        }));
    REQUIRE(first.provenance.cast.valid());
    REQUIRE(second.provenance.cast.valid());
    CHECK(first.provenance.cast.castId == second.provenance.cast.castId);
    CHECK(first.provenance.cast.rootCastId == first.provenance.cast.castId);
    CHECK_FALSE(first.provenance.cast.parentCastId);
    CHECK(first.provenance.cast.origin == CastOriginKind::Echo);
    CHECK(first.provenance.cast.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK(first.provenance.attackOrdinal == 0);
    CHECK(second.provenance.attackOrdinal == 1);
    CHECK(first.provenance.rootAttack);
    CHECK_FALSE(second.provenance.rootAttack);
    CHECK_FALSE(first.provenance.mainHit);
    CHECK_FALSE(second.provenance.mainHit);
    CHECK(first.provenance.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK(second.provenance.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK(first.castWork.valid());
    CHECK(second.castWork.valid());
    CHECK(state.castLifecycle.runtime(first.provenance.cast.castId).outstandingWork == 2);
    CHECK(std::none_of(
        result.gameplayEvents.begin(),
        result.gameplayEvents.end(),
        [](const BattleGameplayEvent& event)
        {
            return event.type == BattleGameplayEventType::AttackSpawned
                && event.sourceUnitId == 1
                && event.targetUnitId == 0;
        }));
    CHECK(damageLogsFor(result, 0).empty());

    result = runBattleFrame(state);

    CHECK(std::any_of(
        result.logEvents.begin(),
        result.logEvents.end(),
        [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Damage
                && event.targetUnitId == 0
                && event.skillName == "殉爆" && event.semanticSourceKind == "combo" && event.amount == 50;
        }));
    CHECK(state.units.require(0).vitals.hp == 50);
    CHECK(state.units.require(3).vitals.hp == 50);
    BattleReportCollector collector;
    collector.consumeFrame(result, BattleRuntimeSession(std::move(state)));
    CHECK(std::ranges::any_of(collector.report().events(), [](const BattleReportEvent& event) {
        return event.type == BattleReportEventType::Damage && event.targetId == 0
            && event.skillName == "殉爆" && event.sourceKind == "combo" && event.skillId == -1
            && event.value == 50;
    }));
}

TEST_CASE("BattleFrameRunner_TargetlessDeathAoeCancelsItsEchoRootCast", "[battle][core][lifecycle]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 1, 100, { 700.0f, 700.0f, 0.0f }),
        runtimeUnitSnapshot(1, 1, 10, { 100.0f, 100.0f, 0.0f }),
    });
    queueDamage(state, 0, 1, 20);
    appendDeathBlastRule(
        state.effectRules,
        {
            .kind = EffectSourceKind::Combo,
            .sourceId = 9002,
            .ownerUnitId = 1,
            .sourceTeam = 1,
        },
        50,
        2,
        0);
    state.projectileFollowUps.projectileSpeed = SceneProjectileSpeed;
    state.projectileFollowUps.minimumProjectileFrames = 20;
    state.projectileFollowUps.areaProjectileFramePadding = 15;
    state.projectileFollowUps.areaSpawnDistance = SceneTileWidth;

    runBattleFrame(state);

    CHECK(state.result.ended);
    CHECK(state.pending.attacks.empty());
    const auto& casts = state.castLifecycle.casts();
    const auto cancelled = std::ranges::find_if(
        casts,
        [](const BattleCastRuntime& cast)
        {
            return cast.provenance.origin == CastOriginKind::Echo;
        });
    REQUIRE(cancelled != casts.end());
    CHECK(cancelled->provenance.propagation == CastPropagationPolicy::NoEffectRules);
    CHECK(cancelled->terminalReason == BattleCastTerminalReason::PlannedCastCancelled);
    CHECK_FALSE(cancelled->continuationFrame);
    CHECK_FALSE(cancelled->settledFrame);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_ResolvesHitEventsWithFrameHitInputs", "[battle][core]")
{
    auto state = rangedDuel({105, 100});

    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.skillId = 101;
    projectile.state.skillMagicPower = 840;
    projectile.state.totalFrame = 30;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };
    appendTrackedAttack(state, std::move(projectile));

    auto result = runBattleFrame(state);

    const auto damageLogs = damageLogsFor(result, 1);
    REQUIRE(damageLogs.size() == 1);
    CHECK(damageLogs[0].sourceUnitId == 0);
    CHECK(damageLogs[0].amount > 0);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_ReducesHitDamageInsideSameFrame", "[battle][core][breakthrough]")
{
    auto state = projectileBattle(70, 100);

    auto result = runBattleFrame(state);

    const auto damageLogs = damageLogsFor(result, 1);
    REQUIRE(damageLogs.size() == 1);
    CHECK(damageLogs[0].amount > 0);
    CHECK(state.units.require(1).vitals.hp < 100);
    CHECK(state.pending.damage.empty());
}

TEST_CASE("Returned damage keeps its trigger without reopening the original attack", "[battle][core][absorption]")
{
    auto state = duel();
    BattleAttackProvenance attack{
        .cast = {.rootCastId = BattleCastId{31}, .castId = BattleCastId{31}, .sourceUnitId = 0, .magicId = 97, .ultimate = true},
        .attackId = BattleAttackId{32}, .rootAttack = true, .mainHit = true};
    const bool statusOwned = GENERATE(false, true);
    auto& layer = state.effectCommands.damageAbsorptions.emplace_back();
    layer.source.binding = {EffectSourceKind::Magic, 97, 0, 0};
    layer.source.ruleId = {97};
    layer.source.actionOrder = 7;
    layer.targetUnitId = 0;
    layer.source.trigger = attack;
    layer.expiresFrameExclusive = 10;
    layer.enemyCount = 1;
    layer.accumulatedDamage = 10;
    if (statusOwned)
        layer.source.statusContribution = EffectStatusContributionContext{.kind = BattleStatusKind::TrueQi, .appliedSequence = 41};

    std::array<std::byte, 4096> storage{};
    BattleFrameContext frame(state, {}, storage);
    CoreDetail::settleDamageAbsorptions(state, frame, 10);
    REQUIRE(state.pending.damage.size() == 1);
    const auto& returned = state.pending.damage.front();
    CHECK_FALSE(returned.creditedAttack());
    CHECK_FALSE(returned.delayedCastWork.valid());
    CHECK(returned.request.damageKind == BattleDamageKind::Pure);
    const auto* trigger = effectDamageAttackProvenance(returned.effectOrigin);
    REQUIRE(trigger);
    CHECK(trigger->attackId == attack.attackId);
    const auto& origin = std::get<EffectRuleDamageOrigin>(returned.effectOrigin);
    CHECK(origin.actionOrder == 7);
    CHECK(origin.ruleId == EffectRuleId{97});
    REQUIRE(origin.statusContribution.has_value() == statusOwned);
    if (statusOwned) CHECK(origin.statusContribution->appliedSequence == 41);
}

TEST_CASE("Absorption returns the accumulated damage to one enemy exactly once", "[battle][core][absorption]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(1, 1, 200, {200, 100}),
        runtimeUnitSnapshot(2, 1, 200, {300, 100}),
        runtimeUnitSnapshot(3, 0, 100, {120, 100}),
    });
    state.random = BattleRuntimeRandom(97);
    for (int enemy : {1, 2}) state.units.require(enemy).vitals.maxHp = 200;
    state.effectSourceNames[{EffectSourceKind::Magic, 97}] = "乾坤大挪移";
    CoreDetail::reduceEffectCommand(state, {
        .metadata = {.binding = {EffectSourceKind::Magic, 97, 0, 0}, .ruleId = {97},
            .event = EffectEvent::AttackCommitted, .targetUnitId = 0},
        .value = StartDamageAbsorptionAction{.absorbedPct = 40, .durationFrames = 10, .enemyCount = 1}});
    int expectedReturn{};
    int expectedHp{};
    SECTION("expiry applies damage reduction and shields to the returned damage")
    {
        BattleDamageSystem::apply(state, {1, 0, 100});
        state.movement.frame = 9;
        for (int enemy : {1, 2})
        {
            state.units.require(enemy).setShield(10);
            addTypedAttributeModifier(state, enemy, BattleAttribute::DamageReduction, AttributeOperation::PercentagePointAdd, 25);
        }
        expectedReturn = 40;
        expectedHp = 180;
    }
    SECTION("the lethal strike contributes before settlement on death")
    {
        BattleDamageSystem::apply(state, {1, 0, 50});
        queueDamage(state, 1, 0, 200);
        expectedReturn = 100;
        expectedHp = 100;
    }
    SECTION("no enemy means no random draws or friendly damage")
    {
        state.units.require(1).team = 0;
        state.units.require(2).team = 0;
        state.effectCommands.damageAbsorptions.front().accumulatedDamage = 40;
        state.movement.frame = 9;
        runBattleFrame(state);
        CHECK(state.effectCommands.damageAbsorptions.empty());
        CHECK(state.units.require(0).vitals.hp == 100);
        CHECK(state.random.rawDrawCount() == 0);
        return;
    }

    const auto frame = runBattleFrame(state);
    const auto ended = std::ranges::find(frame.logEvents, BattleStatusSemanticId::DamageAbsorptionEnded, &BattleLogEvent::statusId);
    REQUIRE(ended != frame.logEvents.end());
    CHECK(ended->semanticSourceName == "乾坤大挪移");
    CHECK(ended->amount == expectedReturn);
    CHECK(ended->secondaryAmount == expectedReturn);
    CHECK(ended->frame == state.movement.frame);
    CHECK(state.effectCommands.damageAbsorptions.empty());
    CHECK(state.random.rawDrawCount() == 1);
    const auto hp = [&] { return std::array{state.units.require(1).vitals.hp, state.units.require(2).vitals.hp}; };
    const auto settled = hp();
    CHECK(std::ranges::count(settled, expectedHp) == 1);
    CHECK(std::ranges::count(settled, 200) == 1);
    runBattleFrame(state);
    CHECK(hp() == settled);
}

TEST_CASE("Damage restores MP up to the cap unless recovery is blocked", "[battle][core][breakthrough]")
{
    auto state = projectileBattle(70, 100);
    state.movement.frame = 1;
    auto& defender = state.units.require(1);
    auto& vitals = defender.vitals;
    vitals.mp = 5;
    vitals.maxMp = GENERATE(100, 150);
    const bool blocked = GENERATE(false, true);
    if (blocked) seedStatusClock(defender.status, BattleStatusKind::MpBlocked, 2);
    addTypedAttributeModifier(state, 1, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 50);

    const auto hits = damageLogAmountsFor(runBattleFrame(state), 1);
    REQUIRE(hits.size() == 1);
    const int baseGain = hits.front() * 95 / vitals.maxHp;
    const int gain = blocked ? 0 : baseGain * 3 / 2;
    CHECK(vitals.mp == std::min(vitals.maxMp, 5 + gain));
}

TEST_CASE("Damage restores MP separately for each hit in a frame", "[battle][core][breakthrough]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100 }),
        runtimeUnitSnapshot(1, 1, 100, { 210, 100 }),
        runtimeUnitSnapshot(2, 0, 80, { 120, 100 }),
    });
    state.movement.frame = 1;
    auto& defender = state.units.require(1);
    defender.vitals = { 100, 100, 5, 100 };
    addTypedAttributeModifier(state, 1, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 50);
    queueDamage(state, 0, 1, 20);
    queueDamage(state, 2, 1, 20);

    const auto frame = runBattleFrame(state);

    CHECK(damageLogAmountsFor(frame, 1) == std::vector{ 20, 20 });
    // Each hit restores 19 MP before the bonus, rounded down to 28 separately.
    CHECK(defender.vitals.mp == 61);
}

TEST_CASE("Execution uses HP left by earlier damage and cannot kill an already dead target", "[battle][core][execute]")
{
    auto state = projectileBattle(3, 60);
    state.movement.frame = 1;
    addTestExecuteRule(state, 0, 50);
    const bool killedEarlier = GENERATE(false, true);
    queueDamage(state, 0, 1, killedEarlier ? 70 : 25);
    const auto frame = runBattleFrame(state);
    const auto hits = damageLogAmountsFor(frame, 1);
    REQUIRE(hits.size() == (killedEarlier ? 1 : 2));
    if (!killedEarlier)
    {
        CHECK(hits.front() == 25);
        CHECK(hits.back() > 0);
    }
    CHECK_FALSE(state.units.require(1).alive);
    CHECK(gameplayEventsFor(frame, BattleGameplayEventType::UnitDied, 1).size() == 1);
    const auto labels = visualEventsFor(frame, BattleVisualEventType::FloatingText, 1);
    CHECK(std::ranges::contains(labels, "處決！", &BattleVisualEvent::text) == !killedEarlier);
    CHECK(hasLogText(frame, "觸發處決（斬殺線50%）") == !killedEarlier);
}

TEST_CASE("A late reduction can cancel execution without leaving an execution log or floating text",
          "[battle][damage][core][execute]")
{
    auto state = auraBattleState();
    state.pending.damage.push_back({
        .request = {
            .attackerUnitId = 0,
            .defenderUnitId = 2,
            .baseDamage = 600,
            .damageKind = BattleDamageKind::Skill,
            .modifierPass = DamageModifierPass::None,
            .finalDamageReductionPct = 50,
            .executeThresholdPct = 50,
        },
        .presentation = {.number = BattleDamagePresentation::Number::Normal},
        .canTriggerDefenderBlock = true,
    });

    const auto result = runBattleFrame(state);

    CHECK(state.units.require(2).vitals.hp == 700);
    CHECK(damageLogAmountsFor(result, 2) == std::vector<int>{300});
    CHECK(std::ranges::none_of(result.logEvents, [](const auto& event)
    {
        return event.statusId == BattleStatusSemanticId::ExecuteTriggered
            || BattleLogTest::textOf(event).contains("處決");
    }));
    CHECK(std::ranges::none_of(result.visualEvents, [](const auto& event)
    {
        return event.text == "處決！";
    }));
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_TypedExecuteDamageShowsExecutionPresentationAndLogs", "[battle][core][execute]")
{
    auto state = auraBattleState();
    state.movement.frame = 1;
    state.effectSourceNames[{ EffectSourceKind::Magic, 67 }] = "胡家刀法";

    state.units.require(2).vitals = { 40, 100, 0, 0 };
    state.pending.damage.push_back({
        .request = { .attackerUnitId = 0, .defenderUnitId = 2, .baseDamage = 100,
            .damageKind = BattleDamageKind::Execute, .modifierPass = DamageModifierPass::None,
            .executeThresholdPct = 100 },
        .effectOrigin = EffectRuleDamageOrigin{
            .ruleId = EffectRuleId{ 1 },
            .binding = {
                .kind = EffectSourceKind::Magic,
                .sourceId = 67,
                .ownerUnitId = 0,
                .sourceTeam = 0,
            },
        },
    });

    const auto result = runBattleFrame(state);

    CHECK_FALSE(state.units.require(2).alive);
    CHECK(std::ranges::any_of(result.visualEvents, [](const BattleVisualEvent& event)
    {
        return event.type == BattleVisualEventType::FloatingText
            && event.targetUnitId == 2
            && event.text == "處決！"
            && event.textSize == 44;
    }));
    CHECK(std::ranges::any_of(result.logEvents, [](const BattleLogEvent& event)
    {
        return event.type == BattleLogEventType::Status
            && event.sourceUnitId == 0
            && event.targetUnitId == 2
            && event.statusId == BattleStatusSemanticId::ExecuteTriggered
            && BattleLogTest::textOf(event) == "觸發處決";
    }));
    CHECK(std::ranges::any_of(result.logEvents, [](const BattleLogEvent& event)
    {
        return event.type == BattleLogEventType::Damage
            && event.sourceUnitId == 0
            && event.targetUnitId == 2
            && event.skillName == "胡家刀法"
            && BattleLogTest::textOf(event) == "處決";
    }));
}

TEST_CASE("A lethal last hit ends battle and retires the cast before continuation", "[battle][core][lifecycle]")
{
    auto state = projectileBattle(120, 20);
    const auto frame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(frame, 1).size() == 1);
    CHECK_FALSE(state.units.require(1).alive);
    CHECK(state.result.ended);
    CHECK(state.result.winningTeam == 0);
    const auto deaths = gameplayEventsFor(frame, BattleGameplayEventType::UnitDied, 1);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths.front().sourceUnitId == 0);
    const auto endings = gameplayEventsFor(frame, BattleGameplayEventType::BattleEnded);
    REQUIRE(endings.size() == 1);
    CHECK(endings.front().amount == 0);
    CHECK(state.attacks.active.empty());
    CHECK(state.pending.attacks.empty());
    CHECK(state.pending.damage.empty());
    CHECK(state.effectIntegration.casts.empty());
    CHECK(state.effectIntegration.damageContinuations.empty());
    CHECK(state.units.pendingCastCount() == 0);

    const auto& lifecycle = state.castLifecycle;
    CHECK(lifecycle.battleEndedFrame() == state.result.endedFrame);
    CHECK(lifecycle.activeCastIds().empty());
    CHECK(lifecycle.work().empty());
    REQUIRE(lifecycle.casts().size() == 1);
    const auto& retired = lifecycle.casts().front();
    CHECK(retired.terminalReason == BattleCastTerminalReason::BattleEnded);
    CHECK_FALSE(retired.continuationFrame);
    CHECK_FALSE(retired.settledFrame);
    REQUIRE(retired.aggregate.attacksByOrdinal.size() == 1);
    CHECK(retired.aggregate.attacksByOrdinal.begin()->second.finishReason
          == AttackFinishReason::BattleEnded);
    CHECK(state.castLifecycle.drainReadyEvents(state.movement.frame).empty());
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_TransferredAntiComboDeathAoeUsesTypedRuleStore", "[battle][core][ownership]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 120, 100, 0 }),
        runtimeUnitSnapshot(2, 1, 60, { 140, 100, 0 }),
        runtimeUnitSnapshot(3, 1, 100, { 160, 100, 0 }),
    });
    state.projectileFollowUps.projectileSpeed = SceneProjectileSpeed;
    state.projectileFollowUps.minimumProjectileFrames = 20;
    state.projectileFollowUps.areaProjectileFramePadding = 15;
    state.projectileFollowUps.areaSpawnDistance = SceneTileWidth;

    state.antiCombo.ids.insert(33);
    state.units.require(1).comboFacts.addMember(33);
    state.units.require(1).comboFacts.addApplied(33);
    state.units.require(2).comboFacts.addMember(33);
    appendDeathBlastRule(
        state.effectRules,
        {
            .kind = EffectSourceKind::Combo,
            .sourceId = 33,
            .ownerUnitId = 1,
            .sourceTeam = 1,
        },
        50,
        1,
        6);
    queueDamage(state, 0, 1, 20);

    auto result = runBattleFrame(state);

    CHECK(std::ranges::any_of(
        state.effectRules.rules(),
        [](const BoundEffectRule& bound)
        {
            return bound.binding.kind == EffectSourceKind::Combo
                && bound.binding.sourceId == 33
                && bound.binding.ownerUnitId == 2
                && bound.rule().event == EffectEvent::UnitDied
                && std::ranges::any_of(bound.rule().actions, [](const EffectAction& action)
                {
                    const auto* damage = std::get_if<DealDamageAction>(&action);
                    return damage && damage->areaProjectiles.has_value();
                });
        }));
    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks[0].initial.attackSourceUnitId == 1);
    CHECK(state.pending.attacks[0].initial.preferredTargetUnitId == 0);
    CHECK(state.pending.attacks[0].initial.scriptedDamage == 50);
    CHECK_FALSE(state.pending.attacks[0].initial.scriptedDamageAppliesModifiers);
    CHECK_FALSE(state.pending.attacks[0].initial.scriptedDamageTriggersDefenseEffects);
    CHECK(state.pending.attacks[0].initial.scriptedStunFrames == 6);

    queueDamage(state, 0, 2, 60);
    result = runBattleFrame(state);

    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks[0].initial.attackSourceUnitId == 2);
    CHECK(state.pending.attacks[0].initial.preferredTargetUnitId == 0);
    CHECK(state.pending.attacks[0].initial.scriptedDamage == 50);
    CHECK(state.pending.attacks[0].initial.scriptedStunFrames == 6);
}

TEST_CASE("BattleFrameRunner_AdvanceFrame_AntiComboTransferPrefersHigherCostThenHigherStarDuplicate",
          "[battle][core][ownership][anti]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 120, 100, 0 }),
        runtimeUnitSnapshot(2, 1, 80, { 140, 100, 0 }),
        runtimeUnitSnapshot(3, 1, 80, { 160, 100, 0 }),
        runtimeUnitSnapshot(4, 1, 80, { 180, 100, 0 }),
    });
    state.antiCombo.ids.insert(23);
    state.units.require(1).cost = 5;
    state.units.require(1).star = 3;
    state.units.require(2).cost = 5;
    state.units.require(2).star = 1;
    state.units.require(3).cost = 5;
    state.units.require(3).star = 2;
    state.units.require(4).cost = 2;
    state.units.require(4).star = 3;
    for (int id : {1, 2, 3, 4}) state.units.require(id).comboFacts.addMember(23);
    state.units.require(1).comboFacts.addApplied(23);
    queueDamage(state, 0, 1, 20);

    runBattleFrame(state);

    CHECK_FALSE(state.units.require(2).comboFacts.hasApplied(23));
    CHECK(state.units.require(3).comboFacts.hasApplied(23));
    CHECK_FALSE(state.units.require(4).comboFacts.hasApplied(23));
}

TEST_CASE("BattleFrameRunner_SummonedCloneDoesNotTransferAntiComboOwnership", "[battle][core][ownership][clone]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, 10, { 120, 100, 0 }),
        runtimeUnitSnapshot(2, 1, 100, { 140, 100, 0 }),
    });

    state.antiCombo.ids.insert(33);
    auto& clone = state.units.require(1);
    clone.cloneSourceUnitId = 9;
    clone.comboFacts.addApplied(33);
    state.units.require(2).comboFacts.addMember(33);
    queueDamage(state, 0, 1, 20);

    runBattleFrame(state);

    CHECK_FALSE(state.units.require(2).comboFacts.hasApplied(33));
}

TEST_CASE("Poison conversion shares a rolling healing budget across victims and obeys healing rules",
          "[battle][damage][lore-equipment]")
{
    auto state = auraBattleState();
    state.units.require(0).vitals = {500, 1000, 20, 50};
    for (int id : {1, 2}) state.units.require(id).vitals = {1000, 1000, 20, 50};
    state.units.require(0).poisonConversion = BattlePoisonConversion{
        .config = {25, 30, 2},
        .binding = {.kind = EffectSourceKind::Equipment, .sourceId = 243, .ownerUnitId = 0, .sourceTeam = 0}};
    const auto poison = [&](int target, int damage = 100, int source = 0)
    {
        BattleDamageRequest request;
        request.attackerUnitId = source;
        request.defenderUnitId = target;
        request.baseDamage = damage;
        request.damageKind = BattleDamageKind::Poison;
        request.modifierPass = DamageModifierPass::None;
        request.triggersDefenseEffects = false;
        state.pending.damage.push_back({.request = request});
        const int before = state.units.require(0).vitals.hp;
        const auto frame = runBattleFrame(state);
        const int healed = state.units.require(0).vitals.hp - before;
        const auto count = std::ranges::count_if(frame.logEvents, [](const auto& log)
        {
            return log.skillName == "化毒養身";
        });
        CHECK(count == (healed > 0 ? 1 : 0));
        if (healed > 0)
        {
            const auto log = std::ranges::find(frame.logEvents, "化毒養身", &BattleLogEvent::skillName);
            REQUIRE(log != frame.logEvents.end());
            CHECK(log->type == BattleLogEventType::Heal);
            CHECK(log->sourceUnitId == 0);
            CHECK(log->targetUnitId == 0);
            CHECK(log->amount == healed);
            CHECK(log->previousAmount == before);
            CHECK(log->newAmount == before + healed);
            CHECK(BattleLogTest::textOf(*log).contains(std::format("回復{}，中毒傷害", healed)));
        }
    };
    SECTION("共用上限與滑動窗口")
    {
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 520);
        CHECK(state.units.require(1).vitals.hp == 920);
        poison(2);
        CHECK(state.units.require(0).vitals.hp == 520);
        CHECK(state.units.require(2).vitals.hp == 900);
        for (int i = 0; i < 28; ++i) runBattleFrame(state);
        poison(2);
        CHECK(state.units.require(0).vitals.hp == 540);
        CHECK(state.units.require(2).vitals.hp == 820);
    }
    SECTION("滿血保留完整毒傷")
    {
        state.units.require(0).vitals.hp = 1000;
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 1000);
        CHECK(state.units.require(1).vitals.hp == 900);
    }
    SECTION("只轉化缺失生命")
    {
        state.units.require(0).vitals.hp = 993;
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 1000);
        CHECK(state.units.require(1).vitals.hp == 907);
    }
    SECTION("護盾吸收不產生治療")
    {
        state.units.require(1).shield = 100;
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 500);
        CHECK(state.units.require(1).vitals.hp == 1000);
        CHECK(state.units.require(1).shield == 0);
    }
    SECTION("過量擊殺傷害不產生額外治療")
    {
        state.units.require(1).vitals.hp = 20;
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 505);
        CHECK(state.units.require(1).vitals.hp == 5);
        CHECK(state.units.require(1).alive);
    }
    SECTION("其他來源的毒不治療持杖者")
    {
        poison(2, 100, 1);
        CHECK(state.units.require(0).vitals.hp == 500);
    }
    SECTION("來源陣亡不復活")
    {
        state.units.require(0).vitals.hp = 0;
        state.units.require(0).alive = false;
        poison(1);
        CHECK(state.units.require(0).vitals.hp == 0);
        CHECK(state.units.require(1).vitals.hp == 900);
    }
    SECTION("禁療與減療走標準治療流程")
    {
        const auto kind = GENERATE(BattleStatusKind::ColdPoison, BattleStatusKind::WitheredBone);
        BattleStatusSystem::apply(state.units.require(0),
            {.status = kind, .durationFrames = 30, .behavior = catalogStatusBehavior(kind)},
            {.binding = {.ownerUnitId = 1}, .ruleId = EffectRuleId{100}});
        poison(1);
        const int healed = kind == BattleStatusKind::ColdPoison ? 0 : 6;
        CHECK(state.units.require(0).vitals.hp == 500 + healed);
        CHECK(state.units.require(1).vitals.hp == 900 + healed);
    }
}

TEST_CASE("Revolving guard affects direct attacks but not poison and regenerates configurable charges",
          "[battle][damage][lore-equipment]")
{
    BattleGuardCharges charges{{2, 5, 30, 6, 2}, 0, 0};
    charges.advanceTo(5);
    CHECK(charges.charges == 0);
    charges.advanceTo(6);
    CHECK(charges.charges == 2);
    charges.advanceTo(18);
    CHECK(charges.charges == 5);
    --charges.charges;
    charges.advanceTo(18);
    CHECK(charges.charges == 4);
    const auto damage = [](bool guarded)
    {
        auto frame = projectileBattle(100, 1000);
        frame.units.require(1).vitals.maxHp = 1000;
        if (guarded) frame.units.require(1).guardCharges = BattleGuardCharges{{5, 5, 30, 60, 1}, 5, 0};
        const auto result = runBattleFrame(frame);
        if (guarded)
        {
            CHECK(frame.units.require(1).guardCharges->charges == 4);
            const auto log = std::ranges::find(result.logEvents, "輪轉護身", &BattleLogEvent::skillName);
            REQUIRE(log != result.logEvents.end());
            CHECK(log->amount > 0);
            CHECK(BattleLogTest::textOf(*log).contains("消耗1層"));
            CHECK(BattleLogTest::textOf(*log).contains("剩餘4/5層"));
        }
        return 1000 - frame.units.require(1).vitals.hp;
    };
    CHECK(damage(true) < damage(false));
    auto state = auraBattleState();
    state.units.require(2).vitals = {1000, 1000, 20, 50};
    state.units.require(2).guardCharges = BattleGuardCharges{{5, 5, 30, 60, 1}, 5, 0};
    BattleDamageRequest request;
    request.attackerUnitId = 0;
    request.defenderUnitId = 2;
    request.baseDamage = 100;
    request.damageKind = BattleDamageKind::Poison;
    request.modifierPass = DamageModifierPass::None;
    request.triggersDefenseEffects = false;
    state.pending.damage.push_back({.request = request});
    runBattleFrame(state);
    CHECK(state.units.require(2).vitals.hp == 900);
    CHECK(state.units.require(2).guardCharges->charges == 5);
}

TEST_CASE("Guard recovery is logged on its frame with actual gains and stays quiet at the cap",
          "[battle][damage][lore-equipment][logging]")
{
    auto state = auraBattleState();
    state.units.require(0).guardCharges = BattleGuardCharges{{0, 3, 30, 3, 2}, 0, 0};
    for (int frameNumber = 1; frameNumber <= 9; ++frameNumber)
    {
        const auto frame = runBattleFrame(state);
        const auto count = std::ranges::count_if(frame.logEvents, [](const auto& log)
        {
            return log.skillName == "輪轉護身";
        });
        CHECK(count == (frameNumber == 3 || frameNumber == 6 ? 1 : 0));
        if (count == 1)
        {
            const auto log = std::ranges::find(frame.logEvents, "輪轉護身", &BattleLogEvent::skillName);
            CHECK(log->frame == frameNumber);
            CHECK(log->amount == (frameNumber == 3 ? 2 : 1));
            CHECK(log->previousAmount == (frameNumber == 3 ? 0 : 2));
            CHECK(log->newAmount == (frameNumber == 3 ? 2 : 3));
            CHECK(BattleLogTest::textOf(*log).contains("回復"));
        }
    }
}

TEST_CASE("Melody shield logs its name and actual replenishment without full-shield spam",
          "[battle][effect][lore-equipment][logging]")
{
    auto state = auraBattleState();
    state.units.require(1).vitals.hp = 100;
    state.units.require(1).vitals.maxHp = 1000;
    state.units.require(1).shield = 50;
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 清音護心, 出招次數: 1, 生命護盾百分比: 12}]"),
        effects, rules, nextId, "測試"));
    // 此處只測日誌結算；自主出招觸發由事件橋接測試覆蓋。
    auto rule = rules.front();
    rule.event = EffectEvent::FrameAdvanced;
    rule.naturalCastsOnly = false;
    rule.intervalFrames = 1;
    state.effectRules.append({.kind = EffectSourceKind::Equipment, .sourceId = 777,
        .ownerUnitId = 0, .sourceTeam = 0}, rule);
    const auto checkShield = [&](int expectedGain, int before, int after)
    {
        const auto frame = runBattleFrame(state);
        const auto count = std::ranges::count_if(frame.logEvents, [](const auto& log)
        {
            return log.skillName == "清音護心";
        });
        CHECK(count == (expectedGain > 0 ? 1 : 0));
        if (expectedGain > 0)
        {
            const auto log = std::ranges::find(frame.logEvents, "清音護心", &BattleLogEvent::skillName);
            REQUIRE(log != frame.logEvents.end());
            CHECK(log->sourceUnitId == 0);
            CHECK(log->targetUnitId == 1);
            CHECK(log->amount == expectedGain);
            CHECK(log->previousAmount == before);
            CHECK(log->newAmount == after);
            CHECK(BattleLogTest::textOf(*log).contains("清音護心：護盾+"));
        }
    };
    checkShield(120, 50, 170);
    checkShield(0, 170, 170);
    state.units.require(1).setShield(100);
    checkShield(70, 100, 170);
}

TEST_CASE("Death prevention saves a unit once, even after invincibility expires", "[battle][core][breakthrough]")
{
    auto state = duel(20);
    auto& defender = state.units.require(1);
    defender.damage.deathPrevention = true;
    defender.damage.deathPreventionFrames = 30;

    queueDamage(state, 0, 1, 99);
    const auto first = runBattleFrame(state);
    CHECK(damageLogAmountsFor(first, 1).size() == 1);
    CHECK(gameplayEventsFor(first, BattleGameplayEventType::UnitDied, 1).empty());
    REQUIRE(defender.alive);
    CHECK(defender.vitals.hp == 1);
    CHECK(defender.invincible == 30);
    CHECK(defender.damage.deathPreventionUsed);

    for (int frame = 0; frame < 30; ++frame) runBattleFrame(state);
    REQUIRE(defender.invincible == 0);
    queueDamage(state, 0, 1, 99);
    const auto second = runBattleFrame(state);
    CHECK_FALSE(defender.alive);
    CHECK(gameplayEventsFor(second, BattleGameplayEventType::UnitDied, 1).size() == 1);
}
