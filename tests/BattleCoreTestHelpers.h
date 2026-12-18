#ifndef KYS_TESTS_BATTLE_CORE_TEST_HELPERS_H
#define KYS_TESTS_BATTLE_CORE_TEST_HELPERS_H

#include "BattleLogTestHelpers.h"
#include "BattleMovementTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"
#include "ChessBattleEffectTestHelpers.h"
#include "Find.h"
#include "battle/BattleAreaEffectSystem.h"
#include "battle/BattleCore.h"
#include "battle/BattleLogSegments.h"
#include "battle/BattleMovement.h"
#include "battle/BattleRuntimeRules.h"
#include "battle/BattleRuntimeSession.h"
#include "battle/BattleRuntimeUnitRecord.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace KysChess::Battle::Test
{

inline std::vector<EffectRuleRuntimeState> initialStatusBehaviorRuntime(
    const std::shared_ptr<const StatusBehaviorDefinition>& behavior)
{
    std::vector<EffectRuleRuntimeState> result;
    if (!behavior)
    {
        return result;
    }
    result.reserve(behavior->rules.size());
    for (const auto& rule : behavior->rules)
    {
        result.push_back({ .intervalFramesRemaining = rule.intervalFrames });
    }
    return result;
}

inline BattleStatusContribution boundStatusBehaviorContribution(
    BattleStatusKind kind,
    std::shared_ptr<const StatusBehaviorDefinition> behavior,
    int sourceUnitId,
    int sourceId,
    int stacks = 1,
    std::uint64_t appliedSequence = 1,
    int remainingFrames = 120,
    std::uint32_t producerRuleOrder = 0)
{
    assert(behavior);
    const EffectSourceBinding binding{
        .kind = EffectSourceKind::Magic,
        .sourceId = sourceId,
        .ownerUnitId = sourceUnitId,
    };
    const EffectRuleId ruleId{ static_cast<std::uint64_t>(sourceId) };
    auto behaviorRuntime = initialStatusBehaviorRuntime(behavior);
    return {
        .kind = kind,
        .source = {binding, ruleId, producerRuleOrder},
        .behavior = std::move(behavior),
        .behaviorRuntime = std::move(behaviorRuntime),
        .remainingFrames = remainingFrames,
        .maximumFrames = remainingFrames,
        .stacks = stacks,
        .appliedSequence = appliedSequence,
    };
}

inline std::shared_ptr<const StatusBehaviorDefinition> trueQiStatusBehavior(
    int pureDamagePerLayer)
{
    DealDamageAction damage;
    damage.amount.flat = pureDamagePerLayer;
    damage.amount.statusScale = StatusNumberScale::PerContributionLayer;
    damage.kind = BattleDamageKind::Pure;
    EffectRule rule;
    rule.id = EffectRuleId{ 1 };
    rule.event = EffectEvent::HitBeforeDamage;
    rule.observation = EffectObservationScope::StatusHolderEventSource;
    rule.selector.kind = EffectSelectorKind::HitTarget;
    rule.actions.push_back(damage);
    auto behavior = std::make_shared<StatusBehaviorDefinition>();
    behavior->rules.push_back(std::move(rule));
    return behavior;
}

inline std::shared_ptr<const StatusBehaviorDefinition> persistentStatusBehavior(
    std::vector<EffectAction> actions)
{
    EffectRule rule;
    rule.id = EffectRuleId{ 1 };
    rule.event = EffectEvent::StatusPersistent;
    rule.observation = EffectObservationScope::StatusHolderEventSource;
    rule.selector.kind = EffectSelectorKind::StatusHolder;
    rule.actions = std::move(actions);
    auto behavior = std::make_shared<StatusBehaviorDefinition>();
    behavior->rules.push_back(std::move(rule));
    return behavior;
}

inline std::shared_ptr<const StatusBehaviorDefinition> battleSpiritStatusBehavior(
    int skillDamagePercentPerLayer,
    int damageReductionPercentPerLayer)
{
    ModifyDamageAction outgoing;
    outgoing.perspective = DamageModifierPerspective::Outgoing;
    outgoing.stage = DamageModifierStage::BeforeDefense;
    outgoing.channel = DamageChannel::Strike;
    outgoing.amount.flat = skillDamagePercentPerLayer;
    outgoing.amount.statusScale = StatusNumberScale::PerContributionLayer;
    outgoing.operation = DamageModifierOperation::PercentAdd;
    ModifyDamageAction incoming;
    incoming.perspective = DamageModifierPerspective::Incoming;
    incoming.stage = DamageModifierStage::BeforeDefense;
    incoming.channel = DamageChannel::All;
    incoming.amount.flat = -damageReductionPercentPerLayer;
    incoming.amount.statusScale = StatusNumberScale::PerContributionLayer;
    incoming.operation = DamageModifierOperation::PercentAdd;
    return persistentStatusBehavior({ outgoing, incoming });
}

inline std::shared_ptr<const StatusBehaviorDefinition> damageBlockStatusBehavior()
{
    return persistentStatusBehavior({ BlockPositiveDamageAction{ } });
}

inline std::shared_ptr<const StatusBehaviorDefinition> singleHitCapStatusBehavior(int cap)
{
    ModifyDamageAction action;
    action.perspective = DamageModifierPerspective::Incoming;
    action.stage = DamageModifierStage::Final;
    action.channel = DamageChannel::All;
    action.amount.flat = cap;
    action.operation = DamageModifierOperation::CapSingleHitAtValue;
    return persistentStatusBehavior({ action });
}

inline BattleAttackPayload ordinaryProjectilePayload()
{
    return {
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary,
    };
}

inline const BattleVisualEvent* findVisualEvent(const BattlePresentationFrame& frame, BattleVisualEventType type,
    std::optional<int> effectId = {})
{
    const auto it = std::ranges::find_if(frame.visualEvents, [&](const BattleVisualEvent& event)
    {
        return event.type == type && (!effectId || event.effectId == *effectId);
    });
    return it == frame.visualEvents.end() ? nullptr : &*it;
}

inline bool hasVisualEvent(const BattlePresentationFrame& frame, BattleVisualEventType type)
{
    return findVisualEvent(frame, type) != nullptr;
}

inline bool hasLogText(const BattlePresentationFrame& frame, const std::string& text)
{
    return std::ranges::any_of(frame.logEvents, [&](const auto& event) { return BattleLogTest::textOf(event) == text; });
}

inline bool hasHealLogEvent(const BattlePresentationFrame& frame, int targetUnitId)
{
    return std::ranges::any_of(frame.logEvents, [&](const auto& event)
    {
        return event.type == BattleLogEventType::Heal && event.targetUnitId == targetUnitId && event.amount > 0;
    });
}

inline bool hasProjectilePresentationEvent(const BattlePresentationFrame& frame)
{
    return hasVisualEvent(frame, BattleVisualEventType::ProjectileSpawned)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileMoved)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileHit)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileExpired)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileTargetLost)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileCleared)
        || hasVisualEvent(frame, BattleVisualEventType::ProjectileBounced);
}

inline BattlePresentationFrame runBattleFrame(BattleRuntimeState& state)
{
    if (state.castConfig.castFrames.front() == 0)
    {
        state.castConfig.castFrames = { 6, 6, 6 };
        state.castConfig.recoveryFrames = { 4, 4, 5 };
    }
    if (state.castConfig.minimumFacingNorm <= 0.0)
    {
        state.castConfig.minimumFacingNorm = TestMinimumVectorNorm;
    }
    return BattleFrameRunner().runFrame(state);
}

inline void appendTrackedAttack(
    BattleRuntimeState& state,
    BattleAttackInstance attack,
    std::optional<int> syntheticParentRuntimeAttackId = std::nullopt,
    bool ultimate = false)
{
    assert(attack.id >= 0);
    assert(attack.state.attackSourceUnitId >= 0);
    assert(!attack.provenance.valid());
    assert(!attack.castWork.valid());

    const auto cast = state.castLifecycle.beginCast({
        .sourceUnitId = attack.state.attackSourceUnitId,
        .magicId = attack.state.skillId,
        .ultimate = ultimate,
        .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal,
    });
    state.effectIntegration.casts.emplace(
        cast.provenance.castId,
        BattleEffectCastRuntimeContext{
            .originalTargetUnitId = attack.state.preferredTargetUnitId,
        });
    BattleAttackReservation reservation{ };
    if (syntheticParentRuntimeAttackId)
    {
        const auto parent = state.castLifecycle.reserveAttack(
            cast.provenance.castId,
            { .rootAttack = true });
        const auto parentAttackId = battleAttackIdFromRuntimeId(
            *syntheticParentRuntimeAttackId);
        state.castLifecycle.activateAttack(parent, parentAttackId);
        reservation = state.castLifecycle.reserveAttack(
            cast.provenance.castId,
            {
                .parentAttackId = parentAttackId,
                .origin = BattleAttackOriginKind::Bounce,
            });
        state.castLifecycle.completeWork(
            parent.work,
            AttackFinishReason::SpentOnHit);
    }
    else
    {
        reservation = state.castLifecycle.reserveAttack(
            cast.provenance.castId,
            { .rootAttack = true });
    }

    attack.provenance = state.castLifecycle.activateAttack(reservation, battleAttackIdFromRuntimeId(attack.id));
    attack.castWork = reservation.work;
    state.castLifecycle.completeWork(cast.commitBarrier);
    state.attacks.nextAttackId = std::max(state.attacks.nextAttackId, attack.id + 1);
    state.attacks.active.push_back(std::move(attack));
}

inline void queueTrackedAttack(
    BattleRuntimeState& state,
    BattleAttackSpawnRequest request)
{
    assert(!request.provenance.cast.valid());
    assert(!request.castWork.valid());
    const auto cast = state.castLifecycle.beginCast({
        .sourceUnitId = request.initial.attackSourceUnitId,
        .magicId = request.initial.skillId,
    });
    const auto reservation = state.castLifecycle.reserveAttack(
        cast.provenance.castId,
        {
            .rootAttack = true,
            .mainProjectile = request.provenance.mainProjectile,
            .sharedHitGroupId = request.provenance.sharedHitGroupId,
        });
    request.provenance = reservation.provenance;
    request.castWork = reservation.work;
    state.effectIntegration.casts.emplace(
        cast.provenance.castId,
        BattleEffectCastRuntimeContext{
            .originalTargetUnitId = request.initial.preferredTargetUnitId,
        });
    state.castLifecycle.completeWork(cast.commitBarrier);
    state.pending.queueAttack(std::move(request));
}

inline BattleAttackSpawnRequest attackSpawnRequest()
{
    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.initial.attackSourceUnitId = 0;
    request.initial.skillId = 101;
    request.initial.operationType = BattleOperationType::RangedProjectile;
    request.initial.visualEffectId = 44;
    request.initial.preferredTargetUnitId = 0;
    request.initial.position = { 100, 120, 0 };
    request.initial.velocity = { 6, 0, 0 };
    request.initial.totalFrame = 30;
    request.initial.track = true;
    request.initial.through = true;
    request.provenance.sharedHitGroupId = 7;
    return request;
}

inline BattleRuntimeState projectileBattle(
    int resolvedBaseDamage,
    int defenderHp,
    bool ultimate = false)
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 80, { 100, 100 }),
        runtimeUnitSnapshot(1, 1, defenderHp, { 105, 100 }),
    });
    BattleAttackInstance projectile{ ordinaryProjectilePayload() };
    projectile.id = 10;
    projectile.state.attackSourceUnitId = 0;
    projectile.state.skillId = 101;
    projectile.state.skillMagicPower = resolvedBaseDamage * 12;
    projectile.state.totalFrame = 30;
    projectile.state.operationType = BattleOperationType::RangedProjectile;
    projectile.state.position = { 100, 100, 0 };
    projectile.state.velocity = { 5, 0, 0 };
    appendTrackedAttack(state, std::move(projectile), std::nullopt, ultimate);

    return state;
}

inline BattleRuntimeState attackSuppressionFrameState()
{
    BattleRuntimeState state;
    configureRuntimeMovement(state, worldWith({
                                        unit(0, 0, { 100, 100, 0 }, CombatStyle::Ranged),
                                        unit(1, 1, { 105, 100, 0 }),
                                        unit(2, 1, { 180, 100, 0 }),
                                    }));
    state.attacks = attackWorld();
    return state;
}

inline void addAttackSuppressionStatus(
    BattleRuntimeState& state,
    int unitId,
    BattleStatusKind kind,
    int potency = 0,
    int stacks = 1)
{
    auto& effects = state.units.require(unitId).status;
    auto status = boundStatusBehaviorContribution(kind, catalogStatusBehavior(kind, {.flat = potency}), unitId,
        700 + static_cast<int>(kind), stacks, effects.nextStatusSequence++);
    status.source.binding.sourceTeam = state.units.require(unitId).team;
    effects.statuses.push_back(std::move(status));
}

inline bool hasAttackSuppressionStatus(
    const BattleRuntimeState& state,
    int unitId,
    BattleStatusKind kind)
{
    return state.units.require(unitId).status.has(kind);
}

inline void addAttackContactShieldRule(BattleRuntimeState& state, int amount)
{
    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount.flat = amount;
    EffectRule rule;
    rule.id = EffectRuleId{ 1 };
    rule.event = EffectEvent::HitBeforeDamage;
    rule.selector.kind = EffectSelectorKind::HitTarget;
    rule.actions = { shield };
    state.effectRules.append({
                                 .kind = EffectSourceKind::Combo,
                                 .sourceId = 777,
                                 .ownerUnitId = 0,
                                 .sourceTeam = 0,
                             },
        rule);
}

inline EffectSourceBinding testOwnerRuleBinding(
    const BattleRuntimeState& state,
    int ownerUnitId,
    int sourceId)
{
    return {
        .kind = EffectSourceKind::Combo,
        .sourceId = sourceId,
        .ownerUnitId = ownerUnitId,
        .sourceTeam = state.units.require(ownerUnitId).team,
    };
}

inline void addTestOwnerRule(
    BattleRuntimeState& state,
    int ownerUnitId,
    int sourceId,
    int ruleId,
    EffectEvent event,
    EffectAction action,
    std::optional<int> chancePct = std::nullopt,
    int intervalFrames = 0)
{
    EffectRule rule;
    rule.id = { static_cast<std::uint64_t>(ruleId) };
    rule.event = event;
    rule.selector.kind = EffectSelectorKind::Self;
    rule.chancePct = chancePct;
    rule.intervalFrames = intervalFrames;
    rule.actions = { std::move(action) };
    state.effectRules.append(
        testOwnerRuleBinding(state, ownerUnitId, sourceId),
        rule);
}

inline void addTestCastMobilityRule(
    BattleRuntimeState& state,
    int ownerUnitId,
    CastMobilityPolicy mobility)
{
    CastDeliveryAction action;
    action.mobility = mobility;
    addTestOwnerRule(
        state,
        ownerUnitId,
        9100 + static_cast<int>(mobility),
        1,
        EffectEvent::CastPlanned,
        action);
}

inline void addTestExecuteRule(BattleRuntimeState& state, int ownerUnitId, int thresholdPct)
{
    ModifyDamageAction action;
    action.perspective = DamageModifierPerspective::Outgoing;
    action.stage = DamageModifierStage::Final;
    action.channel = DamageChannel::All;
    action.amount.flat = thresholdPct;
    action.operation = DamageModifierOperation::ExecuteBelowMaxHpPercent;
    addTestOwnerRule(
        state,
        ownerUnitId,
        9150,
        1,
        EffectEvent::HitBeforeDamage,
        action);
}

inline void addTestIgnoreDefenseRule(BattleRuntimeState& state, int ownerUnitId, int amountPct)
{
    ModifyDamageAction action;
    action.perspective = DamageModifierPerspective::Outgoing;
    action.stage = DamageModifierStage::BeforeDefense;
    action.channel = DamageChannel::All;
    action.amount.flat = amountPct;
    action.operation = DamageModifierOperation::IgnoreDefensePercent;
    addTestOwnerRule(
        state,
        ownerUnitId,
        9160,
        1,
        EffectEvent::HitBeforeDamage,
        action);
}

inline EffectRule hitOutgoingDamageDebuffRule(
    int amountPercent = -45,
    int durationFrames = 70)
{
    auto rules = namedRules(std::format(
        "[{{類型: 命中削弱敵方傷害, 傷害百分比: {}, 持續幀數: {}}}]", amountPercent, durationFrames), 1);
    REQUIRE(rules.size() == 1);
    return rules.front();
}

struct TestEffectRuleHandle
{
    EffectSourceBinding binding;
    EffectRuleId ruleId;
};

inline TestEffectRuleHandle addHitOutgoingDamageDebuffRule(
    BattleRuntimeState& state,
    int ownerUnitId,
    int amountPercent = -45,
    int durationFrames = 70)
{
    const EffectSourceBinding binding{
        .kind = EffectSourceKind::Combo,
        .sourceId = 10'113,
        .ownerUnitId = ownerUnitId,
        .sourceTeam = state.units.require(ownerUnitId).team,
    };
    const auto rule = hitOutgoingDamageDebuffRule(amountPercent, durationFrames);
    state.effectRules.append(binding, rule);
    return { binding, rule.id };
}

inline bool hasHitOutgoingDamageDebuff(
    const BattleRuntimeState& state,
    int ownerUnitId,
    int targetUnitId,
    int amountPercent = -45,
    int durationFrames = 70)
{
    return std::ranges::any_of(
        state.effectCommands.damageModifiers,
        [=](const BattleDamageModifierInstance& modifier)
        {
            return modifier.binding.ownerUnitId == ownerUnitId
                && modifier.targetUnitId == targetUnitId
                && modifier.perspective == DamageModifierPerspective::Outgoing
                && modifier.operation == DamageModifierOperation::PercentAdd
                && modifier.amount == amountPercent
                && modifier.expiresFrameExclusive
                == static_cast<std::int64_t>(modifier.appliedFrame) + durationFrames;
        });
}

inline void addTestPeriodicAutoUltimateRule(
    BattleRuntimeState& state,
    int ownerUnitId,
    int intervalFrames = 1)
{
    const AutoUltimateCastRequest action{.announce = true};
    addTestOwnerRule(
        state,
        ownerUnitId,
        9200,
        1,
        EffectEvent::FrameAdvanced,
        action,
        100,
        intervalFrames);
}

inline BattleAttackSpawnRequest attackSuppressionRequest(int scriptedDamage = 25)
{
    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Projectile,
        scriptedDamage > 0 ? BattleProjectilePayloadKind::ScriptedDamage : BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.initial.attackSourceUnitId = 0;
    request.initial.skillId = 101;
    request.initial.skillMagicPower = 840;
    request.initial.scriptedDamage = scriptedDamage;
    request.initial.totalFrame = 30;
    request.initial.operationType = BattleOperationType::RangedProjectile;
    request.initial.position = { 100, 100, 0 };
    request.initial.velocity = { 5, 0, 0 };
    request.initial.through = true;
    return request;
}

struct TrackedAttackHandle
{
    int attackId = -1;
    BattleCastId castId;
};

struct TrackedAttackCastReservation
{
    BattleCastId castId;
    std::vector<BattleAttackSpawnRequest> requests;
};

inline TrackedAttackCastReservation reserveTrackedAttackCast(
    BattleRuntimeState& state,
    std::vector<BattleAttackSpawnRequest>&& requests,
    int originalTargetUnitId = OptionalPreferredTargetUnitId)
{
    assert(!requests.empty());
    const int sourceUnitId = requests.front().initial.attackSourceUnitId;
    const int skillId = requests.front().initial.skillId;
    const auto cast = state.castLifecycle.beginCast({
        .sourceUnitId = sourceUnitId,
        .magicId = skillId,
    });
    for (std::size_t i = 0; i < requests.size(); ++i)
    {
        auto& request = requests[i];
        assert(request.initial.attackSourceUnitId == sourceUnitId);
        assert(request.initial.skillId == skillId);
        const auto reservation = state.castLifecycle.reserveAttack(
            cast.provenance.castId,
            { .rootAttack = i == 0 });
        request.provenance = reservation.provenance;
        request.castWork = reservation.work;
    }
    state.castLifecycle.completeWork(cast.commitBarrier);
    state.effectIntegration.casts.emplace(
        cast.provenance.castId,
        BattleEffectCastRuntimeContext{
            .originalTargetUnitId = originalTargetUnitId,
        });
    return { cast.provenance.castId, std::move(requests) };
}

inline TrackedAttackHandle spawnTrackedAttack(
    BattleRuntimeState& state,
    BattleAttackSpawnRequest request,
    int originalTargetUnitId = OptionalPreferredTargetUnitId)
{
    std::vector<BattleAttackSpawnRequest> requests;
    requests.push_back(std::move(request));
    auto tracked = reserveTrackedAttackCast(
        state,
        std::move(requests),
        originalTargetUnitId);
    const auto spawned = state.attacks.spawn(
        std::move(tracked.requests.front()),
        state.castLifecycle);
    return { state.attacks.active[spawned.attackIndex].id, tracked.castId };
}

inline void advanceUntilAttackContacts(
    BattleRuntimeState& state,
    int attackId,
    std::size_t expectedContactCount)
{
    constexpr int MaximumFrames = 12;
    for (int frame = 0;
        frame < MaximumFrames
        && requireById(state.attacks.active, attackId).hitUnitIds.size()
            < expectedContactCount;
        ++frame)
    {
        runBattleFrame(state);
    }
    REQUIRE(requireById(state.attacks.active, attackId).hitUnitIds.size()
        == expectedContactCount);
}

inline BattleCastConfig frameCastConfig()
{
    BattleCastConfig config;
    config.castFrames = { 25, 20, 25 };
    config.recoveryFrames = { 4, 4, 5 };
    config.castFrameJitterRadius = 1;
    config.minimumCooldownAfterCastPadding = 2;
    config.meleeBaseAttackRateMilli = 400;
    config.nonMeleeBaseAttackRateMilli = 300;
    config.attackRateMilliPerStat = 4;
    config.dashBaseCooldownFrames = 45;
    config.minimumAttackSpeedFactorPct = 50;
    config.maximumAttackSpeedFactorPct = 300;
    config.normalCastMpDelta = 5;
    config.minimumFacingNorm = TestMinimumVectorNorm;
    config.meleeHitTotalFrame = 10;
    config.strengthenedMeleeTotalFrame = 30;
    config.strengthenedMeleeSelectDistanceDivisor = 2.0;
    config.strengthenedMeleeStrengthPct = 200;
    config.dashHitTotalFrame = 30;
    config.strengthenedMeleeOperationCountThreshold = 2;
    return config;
}

inline void configureCasting(BattleRuntimeState& state)
{
    state.castConfig = frameCastConfig();
    state.castGeometry = {
        .meleeAttackEffectOffset = SceneTileWidth * 2.0,
        .projectileSpeed = SceneProjectileSpeed,
        .projectileSpawnOffset = SceneTileWidth * 2.0,
        .projectileBaseTravel = SceneTileWidth * 5.0,
        .projectileTravelPerSelectDistance = SceneTileWidth,
        .dashHitPositionSpacing = 2.0,
        .dashVelocityMagnitude = SceneTileWidth * 2.0 / 5.0,
        .dashHitFrameStep = 3,
    };
    state.attacks.hitRadius = SceneAttackHitRadius;
    state.castConfig.projectileBounceRange = 90;
}

inline BattleActionPlanSeed& configureActionPlan(BattleRuntimeState& state, int unitId = 0)
{
    configureCasting(state);
    state.castConfig.castFrames = { 6, 6, 6 };
    state.movement.config = testConfig();
    state.movement.config.meleeAttackReach = 137.5;
    state.movement.config.meleeLocalTargetRadius = 375.0 - state.movement.config.meleeAttackReach;
    auto& plan = state.units.require(unitId).actionPlan.emplace();
    plan.normalSkill = { .id = 301, .name = "框架招式", .magicType = 1, .visualEffectId = 77 };
    plan.ultimateSkill = { .id = 401, .name = "絕招", .soundId = 55, .magicType = 1, .visualEffectId = 88,
        .form = BattleAttackForm::Ranged };
    return plan;
}

inline BattlePendingCastAction framePendingCastAction()
{
    BattlePendingCastAction pending;
    pending.targetUnitId = 1;
    pending.castFrame = 6;
    pending.skillPlan = { .id = 101, .name = "框架招式", .magicType = 1, .visualEffectId = 77,
        .form = BattleAttackForm::Ranged };
    return pending;
}

inline void setTrackedPendingCast(
    BattleRuntimeState& state,
    int unitId,
    BattlePendingCastAction pending = framePendingCastAction(),
    bool ultimate = false)
{
    assert(!pending.effectCast.provenance.valid());
    const int magicId = pending.skillPlan.id;
    pending.effectCast = state.castLifecycle.beginCast({
        .sourceUnitId = unitId,
        .magicId = magicId,
        .ultimate = ultimate,
        .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal,
        .propagation = CastPropagationPolicy::SourceRules,
    });
    auto& caster = state.units.require(unitId);
    caster.animation = {.cooldown = 10, .actFrame = pending.castFrame,
        .actType = pending.skillPlan.magicType, .operation = pending.skillPlan.operation()};
    caster.setPendingCast(std::move(pending));
}

inline BattleRescueCellSnapshot rescueCell(int x, int y, bool walkable = true, bool occupied = false)
{
    return {
        x,
        y,
        walkable,
        occupied,
        occupied ? 99 : -1,
        { static_cast<float>(x * SceneTileWidth), static_cast<float>(y * SceneTileWidth), 0.0f },
    };
}

inline BattleRuntimeState rescueDamageFrameState(int defenderHp, int damage)
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 100, 100, 0 }),
        runtimeUnitSnapshot(1, 1, defenderHp, { 180, 180, 0 }),
        runtimeUnitSnapshot(2, 1, 100, { 72, 72, 0 }),
    });
    state.pending.damage.push_back({ .request = { .attackerUnitId = 0, .defenderUnitId = 1,
        .baseDamage = damage, .modifierPass = DamageModifierPass::None } });
    state.units.require(0).grid = { 10, 10 };
    state.units.require(1).grid = { 5, 5 };
    state.units.require(2).grid = { 3, 2 };
    state.rescue.reposition = BattleRescueRepositionSystem({
        rescueCell(2, 2, true, true),
        rescueCell(2, 3),
        rescueCell(3, 2),
        rescueCell(5, 5),
    });
    state.units.require(0).rescue = { 0, 0 };
    state.units.require(1).rescue = { 0, 0 };
    state.units.require(2).rescue = { 1, 0 };
    state.rescue.executeUnattendedRadius = SceneTileWidth * 3.0;
    state.rescue.counterAttack = makeHadesBattleRuntimeRules(SceneTileWidth, 64).rescueCounterAttack;
    return state;
}

}    // namespace KysChess::Battle::Test

#endif // KYS_TESTS_BATTLE_CORE_TEST_HELPERS_H
