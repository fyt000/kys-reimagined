#include "BattleCoreAttacks.h"
#include "BattleRuntimeState.h"
#include "BattleCoreActions.h"
#include "BattleCoreDamage.h"
#include "BattleSynergies.h"
#include "../ChessSynergyRules.h"
#include "BattleCoreEffects.h"

#include "BattleMath.h"
#include "BattleLimits.h"
#include "../ChessBattleTerms.h"
#include "../Find.h"
#include "BattleAreaEffectSystem.h"
#include "BattleEffectAttackCastSystem.h"
#include "BattleEffectCommandSystem.h"
#include "BattleEffectEventBridge.h"
#include "BattleFrameContext.h"
#include "BattleLogSegments.h"
#include "BattleProjectileEvents.h"
#include "BattleRuntimeEffects.h"
#include "BattleStatusSystem.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <memory_resource>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

namespace
{

void collectMainHitProcs(BattleHitResolutionInput& input, const BattleEffectRuleStore& store,
    const EffectEventContext& event, const BattleAttackProvenance& hit)
{
    store.visitCastTraits(event, [&](const EffectRule& rule)
    {
        const auto& action = rule.actions.front();
        const double chance = hit.hitProcChancePct(rule.chancePct);
        const int luck = event.scope.owner->luckChancePct;
        if (const auto* movement = std::get_if<ForceMoveAction>(&action))
            input.knockbackProcs.push_back({chance, luck, *movement});
        else
        {
            const auto& behavior = std::get<ModifyAttackAction>(action).runtimeBehavior;
            if (const auto* path = std::get_if<ProjectileBounceAttackBehavior>(&behavior))
                input.bounceProcs.push_back(*path);
            else
                input.nearbyTrackingProcs.push_back({chance, luck, std::get<NearbyTrackingAttackBehavior>(behavior)});
        }
    });
}

BattleLogEvent dodgeStatusEvent(int defenderUnitId, int attackerUnitId)
{
    BattleLogEvent event;
    event.type = BattleLogEventType::Status;
    event.sourceUnitId = defenderUnitId;
    event.targetUnitId = attackerUnitId;
    event.perspective = BattleLogPerspective::SourceOnly;
    event.segments = battleLogText("閃避了來襲攻擊", BattleLogTextTone::SkillName);
    return event;
}

std::optional<BattleAttackPotencySnapshot> prepareHitResolution(
    BattleRuntimeState& state, const BattleAttackHit& event, int ignoreDefensePct,
    BattleHitResolutionInput& input)
{
    const auto& payload = event.payload;
    const auto& attacker = state.units.require(payload.attackSourceUnitId);
    const auto& defender = state.units.require(event.unitId);
    input.attackerPosition = attacker.motion.position;
    input.defenderPosition = defender.motion.position;
    input.defenderFacing = defender.motion.facing;
    input.ignoreFacing = defender.synergy.protectorTier == 4;
    if (defender.synergy.upperVolumeActive(state.movement.frame) && isStrikeDamage(payload.damageKind)
        && event.provenance.cast.origin != CastOriginKind::Reflection)
        input.volumeReductionPct = SynergyRules::nineYin(defender.synergy.yinTier).reductionPct;
    input.defenderMaxHp = defender.vitals.maxHp;
    input.attackerLuck = attacker.damage.luckChancePct();
    input.defenderLuck = defender.damage.luckChancePct();
    input.attackerCriticalChancePct = effectAndAreaAdjustedRateAttribute(
        state, attacker.id, BattleAttribute::CriticalChance, 0);
    input.attackerCriticalMultiplierPct = effectAndAreaAdjustedRateAttribute(
        state, attacker.id, BattleAttribute::CriticalDamage, 150);
    input.defenderProjectileReflectChancePct = effectAdjustedAttribute(
        state, defender.id, BattleAttribute::ProjectileReflectChance, 0, attacker.id);
    input.defenderSkillReflectPercent = effectAdjustedAttribute(
        state, defender.id, BattleAttribute::SkillReflectPercent, 0, attacker.id);
    input.randomDamageVariance = state.random.symmetricInt(10);

    auto potency = payload.potencySnapshot;
    if (payload.skillId >= 0)
    {
        if (!potency)
            potency.emplace(effectAdjustedAttribute(state, attacker.id, BattleAttribute::Attack,
                attacker.stats.attack), payload.skillMagicPower);
        const bool reflected = payload.reflectionLineage == BattleAttackReflectionLineageKind::ReflectedReturn;
        input.attackerActProperty = !reflected && payload.skillAttackerActProperty
            ? *payload.skillAttackerActProperty
            : attacker.proficiency(payload.skillMagicType);
        input.defenderActProperty = defender.proficiency(payload.skillMagicType);
    }
    if (potency)
    {
        const BattleFixed defence = effectAdjustedAttribute(
            state, defender.id, BattleAttribute::Defence, defender.stats.defence);
        input.resolvedBaseDamage = potency->damageAgainst(
            defence.scaled(100 - ignoreDefensePct, 100), state.random.symmetricInt(10));
    }
    return potency;
}

bool tryResolveAreaMiss(
    BattleRuntimeState& state,
    const BattleAttackHit& event,
    std::vector<BattleLogEvent>& logEvents)
{
    const int missChancePct = areaAttributeDelta(state, event.payload.attackSourceUnitId, BattleAttribute::MissChance);
    if (!state.random.chance(missChancePct))
    {
        return false;
    }
    CoreDetail::appendStatusEventLog(logEvents, event.payload.attackSourceUnitId, event.unitId, "攻擊落空");
    return true;
}

bool tryResolveDodgeHit(
    BattleRuntimeState& state,
    const BattleAttackHit& event,
    std::vector<BattleLogEvent>& logEvents,
    std::vector<BattleVisualEvent>& visualEvents)
{
    const double roll = state.random.nextPercent();
    const int dodgeChancePct = std::clamp(
        battleSaturatedAdd(effectAdjustedAttribute(
            state,
            event.unitId,
            BattleAttribute::DodgeChance,
            0,
            event.payload.attackSourceUnitId),
            areaAttributeDelta(state, event.unitId, BattleAttribute::DodgeChance)),
        0,
        kBattleDodgeChanceCapPct);
    auto& defender = state.units.require(event.unitId);
    if (!state.random.defensiveChance(dodgeChancePct, defender.damage.luckChancePct(), roll))
    {
        return false;
    }

    const int criticalAfterDodge = effectAdjustedAttribute(
        state,
        event.unitId,
        BattleAttribute::CriticalAfterDodge,
        0,
        event.payload.attackSourceUnitId);
    if (criticalAfterDodge > 0)
    {
        const auto applied = BattleStatusSystem::apply(defender,
            {.status = BattleStatusKind::NextAttackCritical, .stack = EffectStackPolicy::Refresh},
            {.binding = {.ownerUnitId = event.unitId}});
        assert(applied.applied);
    }

    logEvents.push_back(dodgeStatusEvent(event.unitId, event.payload.attackSourceUnitId));
    visualEvents.push_back(CoreDetail::roleEffectEvent(event.unitId, BattleCommonVfx::Evade, CoreDetail::CoreBlockAndEvadeEffectFrames));
    return true;
}

bool consumeCriticalCharge(BattleRuntimeState& state, BattleFrameContext& frame, int unitId, BattleStatusKind kind)
{
    const auto consumed = BattleStatusSystem::consume(state.units.require(unitId), kind);
    if (!consumed) return false;
    CoreDetail::appendStatusConsumptionLog(state, frame.output.logEvents, *consumed, state.movement.frame);
    return true;
}

void applyAttackSpawnAttackerDualWieldBlockGain(
    BattleRuntimeState& state,
    const BattleAttackSpawnRequest& request,
    std::vector<BattleLogEvent>& logEvents)
{
    if (request.attackerDualWieldBlockGainChancePct <= 0)
    {
        return;
    }
    assert(request.initial.attackSourceUnitId >= 0);
    assert(!request.initial.skillName.empty());
    assert(request.attackerDualWieldBlockGainChancePct <= 100);

    auto& attacker = state.units.require(request.initial.attackSourceUnitId);
    if (!attacker.alive)
    {
        return;
    }
    assert(attacker.damage.dualWieldBlocksRemaining >= 0);
    assert(attacker.damage.dualWieldBlocksRemaining <= DualWieldBlockMaxStacks);
    if (attacker.damage.dualWieldBlocksRemaining == DualWieldBlockMaxStacks)
    {
        return;
    }
    if (!state.random.combatChance(
            request.attackerDualWieldBlockGainChancePct, attacker.damage.luckChancePct()))
    {
        return;
    }

    attacker.damage.dualWieldBlocksRemaining += 1;
    CoreDetail::appendStatusEventLog(
        logEvents,
        attacker.id,
        attacker.id,
        std::format("{}·互搏抵擋+1", request.initial.skillName));
}

void applyAreaAttackSpawnModifiers(
    BattleRuntimeState& state,
    BattleAttackSpawnRequest& request)
{
    if (request.initial.operationType != BattleOperationType::RangedProjectile
        || request.initial.attackForm != BattleAttackForm::Ranged)
    {
        return;
    }

    const auto modifiers = areaAttackSpawnModifiers(state, request.initial.attackSourceUnitId);
    if (modifiers.tracking)
    {
        request.initial.track = *modifiers.tracking;
    }
    if (modifiers.speedPct)
    {
        const int scalePct = 100 + *modifiers.speedPct;
        assert(scalePct > 0);
        const float speedScale = static_cast<float>(scalePct) / 100.0f;
        request.initial.velocity *= speedScale;
        if (request.initial.skillProjectileSpeed)
            *request.initial.skillProjectileSpeed *= speedScale;
        request.initial.totalFrame = std::max(
            1,
            (request.initial.totalFrame * 100 + scalePct - 1) / scalePct);
    }
}

bool preventContact(BattleRuntimeState& state, BattleFrameContext& frame, const BattleAttackHit& event)
{
    const auto& attack = event.provenance;
    const bool suppressed = state.castLifecycle.runtime(attack.cast.castId).contactsSuppressed;
    const auto consume = [&](int holderId, ContactGuardKind guard)
    {
        auto& holder = state.units.require(holderId);
        BattleStatusContribution* selected{};
        for (auto& status : holder.status.statuses)
        {
            if (!status.behavior) continue;
            const auto* protection = status.behavior->contactGuard();
            if (!protection || protection->kind != guard) continue;
            // A team parry belongs to the protected unit, even against a reflected
            // or effect-free projectile and even when another ally granted it.
            if (status.kind != BattleStatusKind::BladeParry)
            {
                const auto& source = status.source.binding;
                if (attack.cast.origin == CastOriginKind::Reflection && source.kind == EffectSourceKind::Magic) continue;
                if (attack.propagation == CastPropagationPolicy::NoEffectRules && source.ownerUnitId != event.unitId) continue;
            }
            if (!selected || statusBehaviorExecutionOrderKey(status, 0, 0) < statusBehaviorExecutionOrderKey(*selected, 0, 0))
                selected = &status;
        }
        // Every eligible contact observes blindness in the replay, but sibling
        // projectiles and bounces never spend a second charge for this cast.
        if (selected) ++selected->behaviorRuntime.front().activationCount;
        if (suppressed) return true;
        if (!selected) return false;

        const int restoreMp = selected->behavior->contactGuard()->restoreMp;
        const auto spent = BattleStatusSystem::consume(holder, selected->kind, selected->appliedSequence);
        assert(spent);
        CoreDetail::StatusConsumptionLogOverride log;
        if (guard == ContactGuardKind::OutgoingCast)
        {
            state.castLifecycle.suppressContacts(attack.cast.castId);
            if (isYueSwordEffect(state, spent->binding))
                frame.output.visualEvents.push_back({.type = BattleVisualEventType::LeafMiss,
                    .sourceUnitId = spent->binding.ownerUnitId, .targetUnitId = holderId,
                    .durationFrames = 12, .position = holder.motion.position});
            log = {.sourceUnitId = holderId, .targetUnitId = event.unitId};
        }
        CoreDetail::appendStatusConsumptionLog(state, frame.output.logEvents, *spent, state.movement.frame, log);
        if (restoreMp > 0)
        {
            frame.output.visualEvents.push_back({.type = BattleVisualEventType::BladeParry,
                .sourceUnitId = spent->binding.ownerUnitId, .targetUnitId = holderId,
                .durationFrames = 13, .position = holder.motion.position, .velocity = event.projectileImpactDirection});
            CoreDetail::reduceEffectCommand(state, {
                .metadata = {.binding = spent->binding, .event = EffectEvent::HitBeforeDamage,
                    .targetUnitId = holderId, .eventSourceUnitId = attack.cast.sourceUnitId},
                .value = ChangeResourceEffectCommand{.resource = BattleResource::Mp, .amount = restoreMp},
                .execution = {.frame = state.movement.frame, .trigger = attack}}, &frame);
        }
        return true;
    };

    // Blindness spends one charge on the entire cast and preserves the target's dodge.
    return consume(attack.cast.sourceUnitId, ContactGuardKind::OutgoingCast)
        || consume(event.unitId, ContactGuardKind::IncomingHit);
}

int collectHitDamageModifiers(
    const BattleRuntimeState& state,
    BattleFrameContext& frame,
    const BattleAttackHit& event,
    std::span<const CoreDetail::BattleHitEffectModifier> effects,
    BattleHitResolutionInput& input)
{
    const auto channel = battleDamageChannel(event.payload.damageKind);
    const auto add = [&](const auto& modifier, int stacks)
    {
        auto& stages = modifier.perspective == DamageModifierPerspective::Outgoing ? input.outgoing : input.incoming;
        stages.add(modifier.stage, {modifier.operation, modifier.amount, stacks});
    };
    for (const auto& [metadata, modifier] : effects)
    {
        if (!matchesDamageChannel(modifier.channel, channel)) continue;
        add(modifier, 1);
        CoreDetail::appendHitDamageModifierLog(state, frame.output.logEvents, metadata, modifier, state.movement.frame);
    }
    for (const auto& modifier : state.effectCommands.damageModifiers)
    {
        if (modifier.appliesTo(event.payload.attackSourceUnitId, event.unitId, channel, state.movement.frame))
            add(modifier, modifier.stackCount);
    }

    if (event.payload.skillId >= 0)
    {
        const auto attackerStatus = BattleStatusSystem::persistentModifiers(
            state.units.require(event.payload.attackSourceUnitId).status);
        const int skillDamagePct = battleSaturatedAdd(
            effectAdjustedAttribute(state, event.payload.attackSourceUnitId, BattleAttribute::SkillDamage, 0, event.unitId),
            attackerStatus.skillDamagePct);
        if (skillDamagePct != 0)
        {
            input.outgoing.beforeDefense.push_back({
                DamageModifierOperation::PercentAdd,
                skillDamagePct,
            });
        }
    }

    const auto defenderStatus = BattleStatusSystem::persistentModifiers(
        state.units.require(event.unitId).status);
    const int damageReductionPct = battleSaturatedAdd(
        effectAdjustedAttribute(state, event.unitId, BattleAttribute::DamageReduction,
            0, event.payload.attackSourceUnitId),
        defenderStatus.damageReductionPct);
    if (damageReductionPct > 0)
    {
        input.incoming.beforeDefense.push_back({
            DamageModifierOperation::PercentAdd,
            -damageReductionPct,
        });
    }
    if (defenderStatus.damageTakenPct != 0)
    {
        input.incoming.final.push_back({
            DamageModifierOperation::PercentAdd,
            defenderStatus.damageTakenPct,
        });
    }

    int ignoreDefense{};
    for (const auto& modifier : input.outgoing.beforeDefense)
    {
        if (modifier.operation == DamageModifierOperation::IgnoreDefensePercent)
            ignoreDefense = battleSaturatedAdd(ignoreDefense, battleSaturatedMultiply(modifier.amount, modifier.stackCount));
    }
    return std::clamp(ignoreDefense, 0, 100);
}

BattleEffectOwnedEvent attackEffectEvent(BattleRuntimeState& state, EffectEvent trigger,
    const BattleAttackProvenance& attack, const BattleAttackPayload& payload, int targetId, bool firstHitOnEnemy = false, bool local = false)
{
    const auto& casts = state.effectIntegration.casts;
    const auto cast = casts.find(attack.cast.castId);
    AttackEventData data{
        .provenance = attack,
        .originalTargetUnitId = cast == casts.end() ? targetId : cast->second.originalTargetUnitId,
        .position = payload.position,
        .damageKind = payload.damageKind,
        .firstHitOnEnemy = firstHitOnEnemy,
    };
    if (trigger != EffectEvent::AttackSpawned) data.targetUnitId = targetId;
    auto header = CoreDetail::nextEffectEventHeader(state, payload.attackSourceUnitId);
    const std::array pair{std::min(payload.attackSourceUnitId, targetId), std::max(payload.attackSourceUnitId, targetId)};
    if (local) header.participants = pair;
    return BattleEffectOwnedEvent(state, header, trigger, std::move(data));
}

void applyAttackSpawnedEffects(BattleRuntimeState& state, BattleFrameContext& frame)
{
    auto& live = state.attacks.active.back();
    const auto& attack = live.provenance;
    const auto owned = attackEffectEvent(state, EffectEvent::AttackSpawned, attack,
        live.state, live.state.preferredTargetUnitId);
    const auto execute = BattleEffectSystem().executeContactForAttack(state.effectRules, owned.context());
    live.state.executeContact.mainHit |= execute.mainHit;
    live.state.executeContact.secondaryHit |= execute.secondaryHit;
    auto dispatched = dispatchEffects(state, owned);
    if (dispatched.empty()) return;

    const auto& source = attack.cast;
    const auto& casts = state.effectIntegration.casts;
    const auto cast = casts.find(source.castId);
    if (cast != casts.end())
    {
        auto& caster = state.units.require(source.sourceUnitId);
        if (const auto* target = state.units.castTarget(caster, cast->second.originalTargetUnitId))
        {
            const BattleCastInput input{state, caster, *target, cast->second.skill, source.ultimate};
            BattleFrameVector<BattleAttackSpawnRequest> requests(&frame.memory);
            const auto& original = cast->second.originalOpeningAttack;
            requests.emplace_back(attack.rootAttack && original ? *original : live.state).provenance = attack;
            BattleEffectAttackCastSystem::applyAttackCommands(input, requests, dispatched, attack.attackId);
            for (auto& request : requests)
            {
                // An additive pattern retains the live attack alongside its children.
                if (request.provenance.attackId.valid()) continue;
                if (!request.provenance.parentAttackId) request.provenance.parentAttackId = attack.attackId;
                request.provenance.rootAttack = false;
                CoreDetail::reserveEffectAttack(state.castLifecycle, source, request);
                frame.spawns.push_back(std::move(request));
            }
        }
    }
    CoreDetail::reduceEffectCommandBatches(state, frame, dispatched);
}

void queueReflectedReturnProjectile(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    const BattleAttackHit& incoming,
    const std::optional<BattleAttackPotencySnapshot>& potency,
    BattleAttackSpawnRequest request)
{
    assert(incoming.provenance.valid());
    auto& payload = request.initial;
    payload.attackSourceUnitId = incoming.unitId;
    payload.primaryTargetUnitId = payload.preferredTargetUnitId = incoming.payload.attackSourceUnitId;
    payload.position = incoming.payload.position;
    payload.reflectionLineage = BattleAttackReflectionLineageKind::ReflectedReturn;
    if (payload.payloadClass == BattleProjectilePayloadKind::Combat)
    {
        assert(potency);
        payload.potencySnapshot = potency;
    }
    else payload.potencySnapshot.reset();

    double speed = payload.velocity.norm();
    if (speed <= state.attacks.minimumVectorNorm)
    {
        speed = state.attacks.defaultProjectileSpeed;
    }
    const auto& target = state.units.require(incoming.payload.attackSourceUnitId);
    payload.velocity = normalizedTo(
        target.motion.position - payload.position,
        speed,
        state.attacks.minimumVectorNorm);
    if (payload.velocity.norm() <= state.attacks.minimumVectorNorm)
    {
        payload.velocity = { static_cast<float>(speed), 0.0f, 0.0f };
    }

    const auto child = state.castLifecycle.beginCast({
        .sourceUnitId = incoming.unitId,
        .magicId = -1,
        .ultimate = false,
        .origin = CastOriginKind::Reflection,
        .propagation = CastPropagationPolicy::SourceHitRulesOnly,
        .parentCastId = incoming.provenance.cast.castId,
    });
    request.reserve(state.castLifecycle, child.provenance.castId, {
        .parentAttackId = incoming.provenance.attackId,
        .origin = BattleAttackOriginKind::Reflection,
        .mainHit = false,
    });
    state.castLifecycle.completeWork(child.commitBarrier);

    frame.commands.emplace_back(std::move(request));
}

// Additional melee splash shares a single resolved single-target damage budget; integer remainders are distributed by unit ID.
// Defense and crits are applied once to the budget so total damage does not scale with target count in range.
void appendSharedMeleeSplash(BattleRuntimeState& state, BattleFrameContext& frame, const BattleAttackHit& event,
    BattleHitResolutionResult& result)
{
    const auto& source = state.units.require(event.payload.attackSourceUnitId);
    const auto center = state.units.require(event.unitId).motion.position;
    const auto splashRadius = state.attacks.tagConfig.melee.splashRadius;
    BattleFrameVector<int> targets(&frame.memory);
    for (const auto& record : state.units.live())
    {
        if (record.team != source.team && record.invincible <= 0
            && battlePointSegmentWithinRadius(record.motion.position, center, center, splashRadius))
            targets.push_back(record.id);
    }
    if (targets.empty()) return;
    std::ranges::sort(targets);
    for (int& target : targets)
    {
        if (CoreDetail::avoidsCollateral(state, frame, event, target)) target = -1;
        else state.castLifecycle.recordHit(event.provenance, target);
    }
    const auto share = [&](int damage, size_t index) {
        const int budget = damage * event.payload.sharedMeleeSplashCount;
        return budget / static_cast<int>(targets.size())
            + (index < static_cast<size_t>(budget % targets.size()) ? 1 : 0);
    };
    const auto originalCount = result.damage.size();
    const auto splashPotency = event.provenance.hitPotencyBasisPoints
        * event.payload.sharedMeleeSplashCount / static_cast<std::int64_t>(targets.size());
    for (size_t original = 0; original < originalCount; ++original)
    {
        if (result.damage[original].request.acceptedHit) continue;
        for (size_t i = 0; i < targets.size(); ++i)
        {
            if (targets[i] < 0) continue;
            auto splash = result.damage[original];
            auto& request = splash.request;
            request.baseDamage = share(request.baseDamage, i);
            request.mpDamage = share(request.mpDamage, i);
            if (request.baseDamage <= 0 && request.mpDamage <= 0) continue;
            request.defenderUnitId = targets[i];
            request.mpOnHit = share(request.mpOnHit, i);
            request.executeThresholdPct = 0;
            request.stunFrames = 0;
            request.grantsMeleeGuardOnHpDamage = false;
            // Reflected skill damage also shares the budget, but has no attack credit.
            if (auto* attack = std::get_if<BattleAttackProvenance>(&splash.effectOrigin))
            {
                attack->mainHit = false;
                attack->hitPotencyBasisPoints = splashPotency;
            }
            if (request.baseDamage > 0)
                splash.presentation.segments = battleLogText("近戰分攤濺射", BattleLogTextTone::SkillName);
            result.damage.push_back(std::move(splash));
        }
    }
}

BattleHitResolutionResult resolveAcceptedHit(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAttackHit& event, const BattleEffectOwnedEvent& hitEvent, bool firstHitOnEnemy,
    BattleHitResolutionInput input, std::optional<BattleAttackPotencySnapshot>& potency)
{
    const int attackerId = event.payload.attackSourceUnitId;
    // Spend existing charges before the main hit can apply a fresh mark.
    const bool personalCritical = event.payload.scriptedDamage <= 0
        && consumeCriticalCharge(state, frame, attackerId, BattleStatusKind::NextAttackCritical);
    const bool exposedCritical = firstHitOnEnemy
        && consumeCriticalCharge(state, frame, event.unitId, BattleStatusKind::Exposed);
    if (!frame.contacts) state.castLifecycle.recordHit(event.provenance, event.unitId);

    BattleFrameVector<CoreDetail::BattleHitEffectModifier> hitModifiers(&frame.memory);
    const auto reduceDispatched = [&](EffectCommands dispatched)
    {
        CoreDetail::reduceEffectCommandBatches(
            state, frame, dispatched, &hitModifiers);
    };

    if (event.provenance.mainHit)
    {
        const auto owned = attackEffectEvent(state, EffectEvent::MainHitBeforeDamage,
            event.provenance, event.payload, event.unitId, firstHitOnEnemy, frame.contacts != nullptr);
        collectMainHitProcs(input, state.effectRules, owned.context(), event.provenance);
        reduceDispatched(dispatchEffects(state, owned));
    }
    reduceDispatched(dispatchEffects(state, hitEvent));

    const int ignoreDefensePct = collectHitDamageModifiers(state, frame, event, hitModifiers, input);
    if (!frame.contacts) potency = prepareHitResolution(state, event, ignoreDefensePct, input);
    input.forceCritical = input.forceCritical || personalCritical || exposedCritical;
    return BattleHitResolver().resolve(event, input, state.random);
}

enum class TypedHitResult
{
    NoFollowUp,
    AllowFollowUp,
    AreaMiss,
};

TypedHitResult resolveTypedHitEvent(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    BattleAttackHit& event,
    std::optional<std::size_t> attackIndex)
{
    assert(event.provenance.valid());
    event.provenance.hitPotencyBasisPoints = event.hitPotencyBasisPoints();
    const int attackerId = event.payload.attackSourceUnitId;
    const bool firstHitOnEnemy = !event.payload.isScriptedImpact()
        && state.units.require(attackerId).team != state.units.require(event.unitId).team
        && !state.castLifecycle.runtime(event.provenance.cast.castId).aggregate.distinctHitUnitIds.contains(event.unitId);
    const auto hitEvent = attackEffectEvent(state, EffectEvent::HitBeforeDamage,
        event.provenance, event.payload, event.unitId, firstHitOnEnemy);
    const auto settle = [&](bool reflected = false, std::span<const ProjectileBounceAttackBehavior> paths = {})
        -> std::optional<BattleAttackSpawnRequest>
    {
        if (!attackIndex) return {};
        return state.attacks.settleHit(*attackIndex, state.units, state.castLifecycle, frame.attackEvents, reflected, paths);
    };
    if (CoreDetail::avoidsCollateral(state, frame, event, event.unitId) || preventContact(state, frame, event))
    {
        settle();
        return TypedHitResult::NoFollowUp;
    }
    const bool canMiss = event.payload.scriptedDamage <= 0
        && effectAdjustedAttribute(state, event.payload.attackSourceUnitId, BattleAttribute::GuaranteedHit, 0, event.unitId) <= 0;
    const bool areaMiss = canMiss && tryResolveAreaMiss(state, event, frame.output.logEvents);
    if (areaMiss || (canMiss && tryResolveDodgeHit(state, event, frame.output.logEvents, frame.output.visualEvents)))
    {
        if (!areaMiss && event.provenance.cast.origin != CastOriginKind::DodgeCounter)
        {
            const int power = effectAdjustedAttribute(state, event.unitId, BattleAttribute::DodgeCounterPower, 0, attackerId);
            if (power > 0) CoreDetail::queueDodgeCounter(state, frame, event, power);
        }
        settle();
        return areaMiss ? TypedHitResult::AreaMiss : TypedHitResult::NoFollowUp;
    }
    auto contact = CoreDetail::qualifyContact(state, frame, event);
    std::optional<BattleAttackPotencySnapshot> potency;
    auto result = resolveAcceptedHit(state, frame, event, hitEvent, firstHitOnEnemy, {}, potency);
    if (auto reflected = settle(result.reflected, result.bouncePaths))
        queueReflectedReturnProjectile(state, frame, event, potency, std::move(*reflected));
    if (!result.reflected && event.payload.sharedMeleeSplashCount > 0)
        appendSharedMeleeSplash(state, frame, event, result);
    if (contact)
    {
        // Even a fully mitigated hit must settle its qualified contact in damage order.
        auto direct = std::ranges::find_if(result.damage, [&](const auto& intent)
        {
            return intent.canTriggerDefenderBlock && intent.request.defenderUnitId == event.unitId;
        });
        if (direct == result.damage.end())
        {
            auto& marker = result.damage.emplace_back();
            marker.request.attackerUnitId = event.payload.attackSourceUnitId;
            marker.request.defenderUnitId = event.unitId;
            marker.contactOnly = true;
            marker.contactEffects = std::move(contact);
        }
        else direct->contactEffects = std::move(contact);
    }
    for (const auto& proc : result.tracking)
    {
        auto attacks = nearbyProjectiles(event, proc.behavior, state.projectileFollowUps, state.units, &frame.memory);
        for (auto& attack : attacks)
        {
            const auto& source = event.provenance;
            attack.reserve(state.castLifecycle, source.cast.castId, BattleAttackReservationRequest::followUp(source));
            frame.commands.emplace_back(std::move(attack));
        }
    }
    for (auto& knockback : result.knockbacks) frame.commands.emplace_back(std::move(knockback));
    for (auto& hit : result.damage) frame.commands.emplace_back(std::move(hit));
    frame.output.logEvents.append_range(std::move(result.logEvents) | std::views::as_rvalue);
    return result.reflected ? TypedHitResult::NoFollowUp : TypedHitResult::AllowFollowUp;
}

}  // namespace

namespace CoreDetail
{

void resolveLocalContact(BattleRuntimeState& state, BattleFrameContext& frame, BattleAttackHit& event,
    BattleHitResolutionInput input, bool firstHitOnEnemy)
{
    assert(frame.contacts && event.provenance.valid());
    event.provenance.hitPotencyBasisPoints = event.hitPotencyBasisPoints();
    const auto hit = attackEffectEvent(state, EffectEvent::HitBeforeDamage, event.provenance,
        event.payload, event.unitId, firstHitOnEnemy, true);
    std::optional<BattleAttackPotencySnapshot> unused;
    auto result = resolveAcceptedHit(state, frame, event, hit, firstHitOnEnemy, std::move(input), unused);
    assert(result.tracking.empty() && result.bouncePaths.empty() && !result.reflected);
    for (auto& damage : result.damage) state.pending.damage.push_back(std::move(damage));
}

void advanceAttacksAndResolveHits(
    BattleRuntimeState& state,
    BattleFrameContext& frame)
{
    auto& attackEvents = frame.attackEvents;
    auto& logEvents = frame.output.logEvents;

    // Zero-delay descendants append to the same queue. Spawning a child can
    // reallocate it, so no reference to a request survives the dispatch.
    for (std::size_t i = 0; i < frame.spawns.size(); ++i)
    {
        auto& request = frame.spawns[i];
        assert(request.reserved() && request.spawnDelayFrames >= 0);
        if (request.spawnDelayFrames > 0)
        {
            --request.spawnDelayFrames;
            state.pending.queueAttack(std::move(request));
            continue;
        }
        if (const int id = request.initial.primaryTargetUnitId; id >= 0 && state.units.require(id).synergy.escape)
            appendStatusEventLog(logEvents, request.initial.attackSourceUnitId, id, "主目標");
        applyAreaAttackSpawnModifiers(state, request);
        applyAttackSpawnAttackerDualWieldBlockGain(state, request, logEvents);
        attackEvents.push_back(state.attacks.spawn(std::move(request), state.castLifecycle));
        applyAttackSpawnedEffects(state, frame);
    }
    frame.spawns.clear();
    state.attacks.tick(state.units, attackEvents);
    // Resolve successful sweeps before any projectile contacts in this frame.
    for (const auto& sweep : state.attacks.active)
    {
        if (!sweep.interceptedProjectile) continue;
        const auto owned = attackEffectEvent(state, EffectEvent::ProjectileIntercepted,
            sweep.provenance, sweep.state, -1);
        auto dispatched = dispatchEffects(state, owned);
        reduceEffectCommandBatches(state, frame, dispatched);
    }
    for (std::size_t i = 0; i < attackEvents.size(); ++i)
    {
        if (attackEvents[i].type != BattleAttackEventType::Hit) continue;
        auto hit = state.attacks.contact(attackEvents[i]);
        const auto hitResult = resolveTypedHitEvent(state, frame, hit, attackEvents[i].attackIndex);
        if (hitResult == TypedHitResult::AreaMiss) attackEvents[i].type = BattleAttackEventType::Missed;
        if (hitResult != TypedHitResult::AllowFollowUp || hit.payload.additionalHitStrengthPcts.empty()) continue;

        // Only the first hit consumes projectile contact. Extras share its attack credit.
        auto strengths = std::move(hit.payload.additionalHitStrengthPcts);
        hit.payload.sharedMeleeSplashCount = 0;
        hit.provenance.mainHit = false;
        hit.targetStrengthPct = 100;
        hit.provenance.propagation = derivedAttackPropagation(hit.provenance.propagation);
        hit.payload.delivery = BattleAttackDelivery::Contact;
        hit.payload.castSubrequestKind = BattleAttackCastSubrequestKind::AdditionalHit;
        for (int strengthPct : strengths)
        {
            hit.payload.strengthPct = strengthPct;
            resolveTypedHitEvent(state, frame, hit, std::nullopt);
        }
    }
    appendProjectileStatusLogEvents(state.attacks, attackEvents, logEvents, false);
    reduceFrameCommands(state, frame, state.pending.attacks);
}

}  // namespace CoreDetail

}  // namespace KysChess::Battle
