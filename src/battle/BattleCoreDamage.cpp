#include "BattleCoreDamage.h"
#include "BattleRuntimeState.h"
#include "BattleCoreActions.h"
#include "BattleCoreAntiCombo.h"
#include "BattleCoreEffects.h"
#include "BattleCoreLogFormatting.h"
#include "BattleSynergies.h"
#include "../ChessSynergyRules.h"
#include "../ChessBattleEffectSemantics.h"
#include "../ChessVfxIds.h"
#include "BattleAreaEffectSystem.h"
#include "BattleEffectEventBridge.h"
#include "BattleFrameContext.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattleMovementPhysics.h"
#include "BattleProjectileEvents.h"
#include "BattlePresentationVisuals.h"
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
#include <queue>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

namespace
{

struct AreaProjectilePresentation
{
    int visualEffectId = -1;
    std::optional<BattleCommonVfx> commonVfx;
    std::string_view reason;
};

void applyDefeatMotion(
    BattleRuntimeState& state, const BattleDamageResult& damage,
    const BattleFrameContext& frame, Pointf projectileImpactDirection)
{
    auto& record = state.units.require(damage.defenderId);
    if (damage.feignedDeathFrames > 0)
    {
        record.motion.position.z = 0;
        record.motion.velocity = {};
        record.motion.acceleration = {};
        record.motion.clearImpulses();
        record.animation = {};
    }
    else
    {
        const auto& start = frame.initialMotion(record.id);
        projectileImpactDirection.z = 0;
        if (projectileImpactDirection.norm() <= 0.01f
            && damage.attackerId != OptionalDamageAttackerUnitId && damage.attackerId != damage.defenderId)
        {
            const auto& attacker = state.units.require(damage.attackerId);
            projectileImpactDirection = start.position - frame.initialMotion(attacker.id).position;
        }
        record.motion = {start};
        record.motion.position.z += DeathKickImpactHeight;
        record.motion.velocity = deathKickVelocity(projectileImpactDirection, damage.finalHpDamage);
        record.motion.acceleration = { 0, 0, state.movement.config.gravity };
    }
    std::erase_if(record.status.statuses, [](const auto& status) { return isControlBattleStatus(status.kind); });
    record.meleeGuard.reset();
}

BattlePresentationColor damageNumberColor(BattleDamagePresentation::Number style, BattleDamageKind kind, bool ally)
{
    using Number = BattleDamagePresentation::Number;
    if (style == Number::StatusTick)
    {
        assert(isDamageOverTime(kind));
        if (kind == BattleDamageKind::Poison) return {0, 200, 0, 255};
        return {190, 120, 60, 255};
    }
    if (style == Number::Emphasized)
        return ally ? BattlePresentationColor{255, 45, 85, 255} : BattlePresentationColor{47, 128, 255, 255};
    return ally ? BattlePresentationColor{255, 90, 79, 255} : BattlePresentationColor{102, 207, 255, 255};
}

AreaProjectilePresentation areaProjectilePresentation(AreaProjectileVisual visual)
{
    switch (visual)
    {
    case AreaProjectileVisual::DeathBlast:
        return { .commonVfx = BattleCommonVfx::DeathBlast, .reason = "殉爆" };
    case AreaProjectileVisual::ShieldBlast:
        return { .visualEffectId = KysChess::VFX_SHIELD_BLAST, .reason = "護盾爆炸" };
    }
    assert(false);
    return {};
}

std::string areaProjectileLogText(
    const DealDamageEffectCommand& damage,
    std::string_view reason,
    int stunFrames)
{
    if (damage.delivery.displayedSourceMaxHpPercent)
    {
        const int percent = *damage.delivery.displayedSourceMaxHpPercent;
        return stunFrames > 0
            ? std::format("{}{}%（{}）", reason, percent, BattleTerms::formatBattleSeconds(stunFrames))
            : std::format("{}{}%", reason, percent);
    }
    return stunFrames > 0
        ? std::format("{}（{}傷害，{}）", reason, damage.amount, BattleTerms::formatBattleSeconds(stunFrames))
        : std::format("{}（{}傷害）", reason, damage.amount);
}

void queueAreaProjectiles(
    BattleRuntimeState& state, BattleFrameContext& frame, const EffectCommand& command,
    const DealDamageEffectCommand& damage)
{
    if (damage.amount <= 0) return;
    const auto& source = command.metadata.binding;
    const auto& context = command.execution;
    const auto& delivery = *damage.delivery.areaProjectiles;
    const auto presentation = areaProjectilePresentation(delivery.visual);
    auto& followUp = frame.areaProjectiles.emplace_back();
    if (const auto* cast = triggeringCast(context.trigger);
        cast && context.retainCastUntilDamageDescendants && cast->sourceUnitId == source.ownerUnitId)
    {
        assert(cast->valid());
        followUp.cast = *cast;
        if (const auto* attack = std::get_if<BattleAttackProvenance>(&context.trigger))
            followUp.sourceAttack = *attack;
        followUp.expansionWork = state.castLifecycle.reserveDelayedEffectCommand(cast->castId);
    }
    else
    {
        const auto root = state.castLifecycle.beginCast({
            .sourceUnitId = source.ownerUnitId,
            .magicId = -1,
            .ultimate = false,
            .origin = CastOriginKind::Echo,
            .propagation = CastPropagationPolicy::NoEffectRules,
        });
        followUp.cast = root.provenance;
        followUp.expansionWork = root.commitBarrier;
        followUp.ownsRootCast = true;
    }
    followUp.radiusUnits = delivery.radiusUnits;
    if (delivery.trackEventSource) followUp.trackedTargetUnitId = command.metadata.eventSourceUnitId;
    followUp.maxTargets = delivery.maximumTargets;
    followUp.logText = areaProjectileLogText(damage, presentation.reason, delivery.stunFrames);

    auto& projectile = followUp.projectile;
    if (delivery.stunFrames > 0) projectile.payloadClass = BattleProjectilePayloadKind::ScriptedControl;
    projectile.visualEffectId = presentation.visualEffectId;
    projectile.commonVfx = presentation.commonVfx;
    projectile.skillName = presentation.reason;
    projectile.damageKind = damage.kind;
    projectile.scriptedDamage = damage.amount;
    projectile.scriptedDamageSource = source;
    projectile.scriptedStunFrames = delivery.stunFrames;
    assert(damage.modifierPass != DamageModifierPass::DefenderStatuses);
    projectile.scriptedDamageAppliesModifiers = damage.modifierPass == DamageModifierPass::Full;
    projectile.scriptedDamageTriggersDefenseEffects = damage.triggersHurtInvincibility;
}

void collectDirectDamageModifiers(
    const BattleRuntimeState& state,
    const BattleDamageRequest& request,
    BattleDamageModifiers& result)
{
    if (request.baseDamage == 0 || request.modifierPass != DamageModifierPass::Full) return;
    const int attacker = request.attackerUnitId;
    const int defender = request.defenderUnitId;
    if (attacker != OptionalDamageAttackerUnitId && request.damageKind == BattleDamageKind::Skill)
        result.skillDamagePct = effectAdjustedAttribute(state, attacker, BattleAttribute::SkillDamage, 0, defender);
    result.damageReductionPct = effectAdjustedAttribute(state, defender, BattleAttribute::DamageReduction, 0, attacker);

    // Preserve stage and application order for multipliers and saturated sums.
    const auto channel = battleDamageChannel(request.damageKind);
    for (auto stage : {DamageModifierStage::BeforeDefense, DamageModifierStage::AfterDefense, DamageModifierStage::Final})
    {
        for (const auto& modifier : state.effectCommands.damageModifiers)
        {
            if (modifier.stage != stage || !modifier.appliesTo(attacker, defender, channel, state.movement.frame))
                continue;
            const bool outgoing = modifier.perspective == DamageModifierPerspective::Outgoing;
            const int amount = battleSaturatedMultiply(modifier.amount, modifier.stackCount);
            switch (modifier.operation)
            {
            case DamageModifierOperation::FlatAdd:
                if (outgoing)
                    result.flatDamageIncrease = battleSaturatedAdd(result.flatDamageIncrease, amount);
                else
                    result.flatDamageReduction = battleSaturatedInt(std::int64_t{result.flatDamageReduction} - amount);
                break;
            case DamageModifierOperation::PercentAdd:
                if (outgoing)
                    result.skillDamagePct = battleSaturatedAdd(result.skillDamagePct, amount);
                else if (amount < 0)
                    result.damageReductionPct = battleSaturatedInt(std::int64_t{result.damageReductionPct} - amount);
                else
                    result.damageTakenIncreasePct = battleSaturatedAdd(result.damageTakenIncreasePct, amount);
                break;
            case DamageModifierOperation::Multiply:
            {
                auto& multipliers = outgoing ? result.outgoingMultipliers : result.incomingMultipliers;
                multipliers.push_back({modifier.amount, modifier.stackCount});
                break;
            }
            case DamageModifierOperation::CapSingleHitAtMaxHpPercent:
                assert(!outgoing);
                if (!result.maxHitPctMaxHp || result.maxHitPctMaxHp > amount) result.maxHitPctMaxHp = amount;
                break;
            case DamageModifierOperation::CapSingleHitAtValue: // Handled by the defender's status.
            case DamageModifierOperation::IgnoreDefensePercent:
            case DamageModifierOperation::ExecuteBelowMaxHpPercent:
                break;
            }
        }
    }
}

BattleDamageModifiers damageModifiers(BattleRuntimeState& state, const BattleDamageRequest& request)
{
    BattleDamageModifiers modifiers;
    auto& defender = state.units.require(request.defenderUnitId);
    collectDirectDamageModifiers(state, request, modifiers);
    defender.status.controlResistancePct = effectAdjustedAttribute(
        state, defender.id, BattleAttribute::ControlResistance, 0, request.attackerUnitId);
    if (request.attackerUnitId != OptionalDamageAttackerUnitId)
    {
        const auto& attacker = state.units.require(request.attackerUnitId);
        const auto& guard = defender.meleeGuard;
        if (guard && attacker.team != defender.team && guard->opponentId != attacker.id
            && state.movement.frame < guard->expiresFrameExclusive)
            modifiers.meleeGuardReductionPct = state.attacks.tagConfig.melee.guardReductionPct;
    }
    if (!request.redirected)
        modifiers.liveOutgoingDamagePctDelta = areaOutgoingDamagePctDelta(state, request.attackerUnitId, request.damageKind);
    return modifiers;
}

void appendFrameDamageOutputEvents(
    const BattleRuntimeState& state, BattleFrameContext& frame,
    BattleDamagePresentation& presentation, const BattleDamageResult& transaction,
    const EffectDamageOrigin& origin)
{
    if (transaction.finalHpDamage <= 0) return;
    using Number = BattleDamagePresentation::Number;
    if (transaction.executed)
    {
        auto& text = frame.output.visualEvents.emplace_back();
        text.type = BattleVisualEventType::FloatingText;
        text.targetUnitId = transaction.defenderId;
        text.text = "處決！";
        text.color = {255, 136, 48, 255};
        text.textSize = 44;
        if (!presentation.segments.empty())
            presentation.segments.push_back({"、", BattleLogTextTone::SkillName});
        presentation.segments.push_back({"處決", BattleLogTextTone::SkillName});
    }
    else if (presentation.number != Number::Hidden)
    {
        auto& number = frame.output.visualEvents.emplace_back();
        number.type = BattleVisualEventType::DamageNumber;
        number.targetUnitId = transaction.defenderId;
        number.amount = transaction.finalHpDamage;
        number.criticalMultiplier = presentation.criticalMultiplier;
        number.color = damageNumberColor(presentation.number, transaction.damageKind,
            state.units.require(transaction.defenderId).team == 0);
        number.textSize = presentation.number == Number::Emphasized ? 44 : 30;
    }

    BattleLogEvent damageLog;
    const auto setSource = [&](const EffectSourceBinding& binding)
    {
        damageLog = CoreDetail::makeEffectLogEvent(state, binding, transaction.defenderId, state.movement.frame);
        damageLog.skillName = damageLog.semanticSourceName;
        if (binding.kind == EffectSourceKind::Magic && !isDamageOverTime(transaction.damageKind))
            damageLog.skillId = binding.sourceId;
    };
    if (presentation.damageSource)
        setSource(*presentation.damageSource);
    else if (const auto* rule = std::get_if<EffectRuleDamageOrigin>(&origin))
        setSource(rule->binding);
    damageLog.type = BattleLogEventType::Damage;
    damageLog.damageKind = transaction.damageKind;
    damageLog.sourceUnitId = transaction.attackerId;
    damageLog.targetUnitId = transaction.defenderId;
    damageLog.amount = transaction.finalHpDamage;
    if (!presentation.skillName.empty()) damageLog.skillName = presentation.skillName;
    if (presentation.skillId >= 0) damageLog.skillId = presentation.skillId;
    damageLog.resourceId = BattleResourceSemanticId::HitPoints;
    damageLog.segments = std::move(presentation.segments);
    frame.output.logEvents.push_back(std::move(damageLog));
}

void appendDamageEvents(
    BattleRuntimeState& state, BattleFrameContext& frame, const BattleDamageResult& damage,
    int skillId, int executeThresholdPct)
{
    const int source = damage.attackerId;
    const int target = damage.defenderId;
    using Status = BattleStatusSemanticId;
    using Resource = BattleResourceSemanticId;
    using Event = BattleGameplayEventType;
    const auto status = [&](Status id, int value = 0, std::string text = "狀態")
    {
        frame.output.gameplayEvents.push_back({
            .type = Event::StatusApplied, .sourceUnitId = source, .targetUnitId = target,
            .amount = value, .text = std::move(text), .statusId = id,
        });
    };
    const auto loss = [&](Resource id, int amount)
    {
        if (amount > 0)
            frame.output.gameplayEvents.push_back({
                .type = Event::DamageApplied, .sourceUnitId = source, .targetUnitId = target,
                .amount = amount, .skillId = skillId, .resourceId = id,
            });
    };
    const auto resource = [&](Resource id, int recipient, int amount)
    {
        if (amount > 0)
            frame.output.gameplayEvents.push_back({
                .type = Event::ResourceChanged, .sourceUnitId = source, .targetUnitId = recipient,
                .amount = amount, .resourceId = id,
            });
    };

    if (damage.executed) status(Status::ExecuteTriggered, executeThresholdPct);
    loss(Resource::Shield, damage.shieldAbsorbed);
    if (damage.block == BattleDamageBlock::Invincible) status(Status::BlockedByInvincible);
    if (damage.block == BattleDamageBlock::DualWield)
        status(Status::BlockedByDualWield, 0, "互搏抵擋了本次傷害");
    if (damage.block == BattleDamageBlock::Status || damage.cappedAt > 0)
        status(Status::None, damage.cappedAt, {});
    loss(Resource::HitPoints, damage.finalHpDamage);
    if (damage.deathPreventionFrames > 0) status(Status::DeathPrevented, damage.deathPreventionFrames);
    if (damage.feignedDeathFrames > 0) status(Status::FeignedDeathStarted, damage.feignedDeathFrames);
    loss(Resource::MagicPoints, damage.finalMpDamage);

    resource(Resource::HitPoints, source, damage.hpRestored);
    resource(Resource::MagicPoints, source, damage.mpRestored);
    resource(Resource::MagicPoints, target, damage.mpDrained);
    const auto applied = [&](Status id, const char* name, int amount)
    {
        if (amount <= 0) return;
        status(id, amount, std::format("{}（{}）", name, amount));
        BattleLogEvent log;
        log.type = BattleLogEventType::Status;
        log.sourceUnitId = source;
        log.targetUnitId = target;
        log.amount = amount;
        log.statusId = id;
        log.segments = id == Status::Bleed
            ? logStatusRange<BattleLogTextTone::Negative>(name, amount, damage.bleedLimit, "層")
            : logStatusFrames<BattleLogTextTone::Negative>(name, amount);
        frame.output.logEvents.push_back(std::move(log));
    };
    applied(Status::Bleed, "流血", damage.bleedStacks);
    applied(Status::Stun, "眩暈", damage.stunFrames);

    if (damage.block == BattleDamageBlock::DualWield)
    {
        frame.output.visualEvents.push_back(CoreDetail::roleEffectEvent(
            target, BattleCommonVfx::Block, CoreDetail::CoreBlockAndEvadeEffectFrames));
        BattleLogEvent log;
        log.type = BattleLogEventType::Status;
        log.sourceUnitId = target;
        log.targetUnitId = source;
        log.perspective = BattleLogPerspective::SourceOnly;
        log.statusId = Status::BlockedByDualWield;
        log.segments = battleLogText("互搏抵擋了本次傷害", BattleLogTextTone::Positive);
        frame.output.logEvents.push_back(std::move(log));
    }
    if (damage.shieldAbsorbed > 0)
    {
        BattleLogEvent log;
        log.type = BattleLogEventType::Status;
        log.sourceUnitId = target;
        log.targetUnitId = source;
        log.amount = damage.shieldAbsorbed;
        log.perspective = BattleLogPerspective::SourceOnly;
        log.segments = logSegments<BattleLogTextTone::Positive>(
            "護盾吸收 ", std::pair{ BattleLogTextTone::ShieldValue, damage.shieldAbsorbed });
        frame.output.logEvents.push_back(std::move(log));
    }

    const auto logProtection = [&](const char* name, int frames, Status id = Status::None)
    {
        if (frames <= 0) return;
        BattleLogEvent log;
        log.type = BattleLogEventType::Status;
        log.sourceUnitId = log.targetUnitId = target;
        log.amount = frames;
        log.statusId = id;
        log.segments = logStatusFrames<BattleLogTextTone::Positive>(name, frames);
        frame.output.logEvents.push_back(std::move(log));
    };
    logProtection("受傷無敵", damage.hurtInvincFrames);
    if (damage.hpRestored > 0)
        CoreDetail::appendHealEventLog(frame.output.logEvents, source, source, damage.hpRestored, "命中回血");
    if (damage.mpRestored > 0)
        CoreDetail::appendHealEventLog(frame.output.logEvents, source, source, damage.mpRestored,
            "回復內力", Resource::MagicPoints);
    if (damage.mpDrained > 0)
        CoreDetail::appendStatusEventLog(frame.output.logEvents, source, target, "吸取內力",
            Status::MagicPointsDrained, Resource::MagicPoints, damage.mpDrained);
    logProtection("死亡庇護", damage.deathPreventionFrames);
    logProtection("假死復甦：假死", damage.feignedDeathFrames, Status::FeignedDeathStarted);
    if (damage.killed)
    {
        removeAreasForSourceDeath(state, target, frame.output.logEvents);
        frame.output.gameplayEvents.push_back({ Event::UnitDied, state.movement.frame, source, target });
        frame.output.logEvents.push_back({ BattleLogEventType::UnitDied, state.movement.frame, source, target });
    }
}

void expandFrameDamageFollowUpCommands(BattleRuntimeState& state, BattleFrameContext& frame)
{
    for (const auto& followUp : frame.areaProjectiles)
    {
        if (followUp.projectile.commonVfx == BattleCommonVfx::DeathBlast)
        {
            BattleVisualEvent burst;
            burst.type = BattleVisualEventType::RoleEffect;
            burst.commonVfx = followUp.projectile.commonVfx;
            burst.sourceUnitId = followUp.cast.sourceUnitId;
            burst.targetUnitId = followUp.cast.sourceUnitId;
            burst.position = state.units.require(followUp.cast.sourceUnitId).motion.position;
            burst.position.z = 0;
            burst.fixedWorldPosition = true;
            frame.output.visualEvents.push_back(std::move(burst));
        }
        auto attacks = areaProjectiles(followUp, state.projectileFollowUps, state.units, &frame.memory);
        if (!followUp.logText.empty())
            CoreDetail::appendStatusEventLog(frame.output.logEvents, followUp.cast.sourceUnitId, -1, followUp.logText);
        if (attacks.empty())
        {
            if (followUp.ownsRootCast)
            {
                state.castLifecycle.cancelPlannedCast(
                    { followUp.cast, followUp.expansionWork },
                    state.movement.frame);
            }
            else
            {
                state.castLifecycle.completeWork(followUp.expansionWork);
            }
            continue;
        }

        BattleAttackReservationRequest reservation{
            .origin = BattleAttackOriginKind::FollowUp,
            .rootAttack = followUp.ownsRootCast,
            .mainHit = false,
            .propagation = derivedAttackPropagation(followUp.cast.propagation),
        };
        if (followUp.sourceAttack)
            reservation = BattleAttackReservationRequest::followUp(*followUp.sourceAttack);
        for (auto& request : attacks)
        {
            assert(request.initial.attackSourceUnitId == followUp.cast.sourceUnitId);
            request.reserve(state.castLifecycle, followUp.cast.castId, reservation);
            frame.commands.emplace_back(std::move(request));
            reservation.rootAttack = false;
        }
        state.castLifecycle.completeWork(followUp.expansionWork);
    }
}

bool applyFrameDefenderBlockCommands(
    BattleRuntimeState& state, BattleFrameContext& frame, const BattleDamageRequest& request)
{
    const int attacker = request.attackerUnitId;
    const int defender = request.defenderUnitId;
    assert(attacker >= 0 && defender >= 0);
    const auto chance = [&](BattleAttribute attribute)
    {
        return effectAdjustedAttribute(state, defender, attribute, 0, attacker);
    };
    const auto block = [&](const char* message)
    {
        frame.output.visualEvents.push_back(CoreDetail::roleEffectEvent(
            defender, BattleCommonVfx::Block, CoreDetail::CoreBlockAndEvadeEffectFrames));
        CoreDetail::appendStatusEventLog(frame.output.logEvents, defender, attacker, message);
    };

    // Both rolls and both cues are independent, even when the counter succeeds.
    const int luck = state.units.require(defender).damage.luckChancePct();
    const bool counter = state.random.combatChance(chance(BattleAttribute::CounterUltimateBlockChance), luck);
    const int protection = state.units.require(defender).synergy.protectorTier;
    const int bonus = SynergyRules::protectorBlockPct(protection);
    const int blockChance = combineBattleBlockChancePct(chance(BattleAttribute::BlockChance) + bonus,
        areaAttributeDelta(state, defender, BattleAttribute::BlockChance));
    const bool blocked = blockChance > 0 && state.random.defensiveChance(blockChance, luck, state.random.nextPercent());
    if (counter)
    {
        block("格擋後釋放絕招");
        frame.commands.emplace_back(BattleAutoUltimateCommand{defender, false});
    }
    if (blocked) block("格擋了本次攻擊");
    return counter || blocked;
}

bool blockedBeforeDamage(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    BattlePendingDamageIntent& intent)
{
    auto& request = intent.request;
    // A qualifying hit skips the block roll. Live reductions can still prevent execution at settlement.
    if (request.executeThresholdPct > 0)
    {
        if (request.wouldExecute(state.units.require(request.defenderUnitId).vitals, request.baseDamage))
            return false;
        request.executeThresholdPct = 0;
    }
    return intent.canTriggerDefenderBlock
        && (request.attackerUnitId == OptionalDamageAttackerUnitId
            || effectAdjustedAttribute(state, request.attackerUnitId, BattleAttribute::GuaranteedHit, 0, request.defenderUnitId) <= 0)
        && applyFrameDefenderBlockCommands(state, frame, request);
}

void dispatchDamageEvents(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleDamageRequest& request, const BattleDamageResult& result, const DamageEventData& hit)
{
    const int attacker = result.attackerId;
    const int defender = result.defenderId;
    const auto dispatch = [&](EffectEvent event, int observer)
    {
        auto header = CoreDetail::nextEffectEventHeader(state, observer);
        const std::array participants{std::min(attacker, defender), std::max(attacker, defender)};
        if (frame.contacts)
        {
            if (!state.effectRules.hasTriggers(event)
                && state.units.require(defender).status.statuses.empty()
                && (attacker < 0 || state.units.require(attacker).status.statuses.empty())) return;
            header.participants = std::span(participants).subspan(attacker < 0 || attacker == defender);
        }
        auto commands = dispatchEffects(state, header, event, hit);
        CoreDetail::reduceEffectCommandBatches(state, frame, commands);
    };
    if (request.baseDamage > 0 || request.mpDamage > 0)
    {
        ++state.effectIntegration.nextDamageTransactionId;
        if (attacker != defender)
        {
            if (attacker != OptionalDamageAttackerUnitId) dispatch(EffectEvent::DamageResolved, attacker);
            dispatch(EffectEvent::DamageResolved, defender);
        }
    }

    // An on-damage effect can replenish the shield before the break check.
    if (result.shieldAbsorbed > 0 && hit.defenderBefore.shield > 0 && !state.units.require(defender).shield)
        dispatch(EffectEvent::ShieldBroken, defender);
    if (!result.killed) return;

    dispatch(EffectEvent::UnitDied, defender);
    if (frame.contacts) return;
    CoreDetail::settleDamageAbsorptions(state, frame, state.movement.frame, defender);
    for (const auto& ally : state.units.all())
        if (ally.alive && ally.id != defender && ally.team == hit.defenderBefore.team)
            dispatch(EffectEvent::AllyDied, ally.id);
}

}  // namespace

namespace CoreDetail
{

static bool hasCommittedReflectedReturn(const BattleRuntimeState& state)
{
    const bool liveReturn = std::ranges::any_of(
        state.attacks.active,
        [](const BattleAttackInstance& attack)
        {
            return attack.state.reflectionLineage
                    == BattleAttackReflectionLineageKind::ReflectedReturn
                && !attack.finishReason
                && attack.frame < attack.state.totalFrame;
        });
    if (liveReturn)
    {
        return true;
    }

    return std::ranges::any_of(
        state.pending.attacks,
        [](const BattleAttackSpawnRequest& request)
        {
            return request.initial.reflectionLineage
                == BattleAttackReflectionLineageKind::ReflectedReturn;
        });
}

static void updateFrameBattleResultAfterDamage(BattleRuntimeState& state, BattleFrameContext& frame)
{
    if (state.result.ended)
    {
        return;
    }

    std::optional<int> aliveTeam;
    for (const auto& record : state.units.all())
    {
        if (!record.alive) continue;
        if (aliveTeam && *aliveTeam != record.team)
        {
            return;
        }
        aliveTeam = record.team;
    }

    // A reflected return projectile committed on accepted contact can still change the last surviving team;
    // even if the reflector dies to the incoming hit, that projectile and its follow-ups must finish.
    if (hasCommittedReflectedReturn(state))
    {
        return;
    }

    state.result.ended = true;
    state.result.winningTeam = aliveTeam.value_or(0);
    state.result.endedFrame = state.movement.frame;
    state.result.eventEmitted = true;
    state.result.outcome = state.result.winningTeam == 0
        ? BattleOutcome::PlayerVictory
        : BattleOutcome::PlayerDefeat;

    frame.output.gameplayEvents.push_back({
        BattleGameplayEventType::BattleEnded,
        state.movement.frame,
        -1,
        -1,
        state.result.winningTeam,
    });
    frame.output.logEvents.push_back({
        BattleLogEventType::BattleEnded,
        state.movement.frame,
        -1,
        -1,
        state.result.winningTeam,
    });
}

void settleDamageAbsorptions(
    BattleRuntimeState& state, BattleFrameContext& frame, int settlementFrame, std::optional<int> deadSource)
{
    auto& active = state.effectCommands.damageAbsorptions;
    for (auto it = active.begin(); it != active.end();)
    {
        const bool due = deadSource ? it->source.binding.ownerUnitId == *deadSource : it->expiresFrameExclusive <= settlementFrame;
        if (!due)
        {
            ++it;
            continue;
        }
        const auto absorption = std::move(*it);
        it = active.erase(it);
        const int damage = battleSaturatedInt(battleSaturatedMultiply64(absorption.accumulatedDamage, absorption.returnedPct) / 100);
        auto log = makeEffectLogEvent(state, absorption.source.binding, absorption.targetUnitId, settlementFrame);
        log.statusId = BattleStatusSemanticId::DamageAbsorptionEnded;
        log.amount = battleSaturatedInt(absorption.accumulatedDamage);
        log.secondaryAmount = damage;
        log.segments = battleLogText(std::format("傷害吸收結束（{}；累積{}，待返還{}）",
            state.units.require(absorption.source.binding.ownerUnitId).alive ? "到期" : "來源陣亡",
            absorption.accumulatedDamage, damage));
        frame.output.logEvents.push_back(std::move(log));
        if (damage <= 0) continue;

        const BattleEffectOwnedEvent event(state,
            {.frame = settlementFrame, .eventOrdinal = state.effectIntegration.nextEventOrdinal++,
             .ownerUnitId = absorption.source.binding.ownerUnitId},
            EffectEvent::FrameAdvanced, FrameTickEventData{});
        auto context = event.context();
        context.scope.binding = absorption.source.binding;
        const auto targets = BattleEffectSystem::selectTargets(absorption.returnTargets(), context, state.random);
        // The original attack grants attribution only. Returning damage cannot reopen the cast.
        for (int target : targets)
        {
            state.pending.damage.push_back({
                .request = {.attackerUnitId = absorption.source.binding.ownerUnitId, .defenderUnitId = target,
                    .baseDamage = damage, .damageKind = BattleDamageKind::Pure},
                .effectOrigin = absorption.source,
            });
        }
    }
}

void applyDamageAndLifecycle(
    BattleRuntimeState& state,
    BattleFrameContext& frame)
{
    auto& logEvents = frame.output.logEvents;
    auto& pendingDamage = state.pending.damage;

    if (state.result.ended && pendingDamage.empty())
    {
        return;
    }

    BattleFrameVector<std::pair<int, int>> newMeleeGuards(&frame.memory);
    BattleFrameVector<int> deadUnitIds(&frame.memory);
    // Damage can enqueue redirects, death effects and continuations. New entries
    // compete with pending hits using the same stable defender/damage order.
    using Priority = std::tuple<int, int, std::size_t>;
    std::priority_queue<Priority, BattleFrameVector<Priority>, std::greater<>> order(
        std::greater<>{}, BattleFrameVector<Priority>(&frame.memory));
    BattleFrameVector<bool> processed(&frame.memory);
    while (!order.empty() || processed.size() < pendingDamage.size())
    {
        for (auto i = processed.size(); i < pendingDamage.size(); ++i)
        {
            const auto& request = pendingDamage[i].request;
            order.emplace(request.defenderUnitId, -request.baseDamage, i);
        }
        processed.resize(pendingDamage.size());
        auto pendingIndex = std::get<2>(order.top());
        if (processed[pendingIndex])
        {
            order.pop();
            continue;
        }
        const auto& hit = pendingDamage[pendingIndex];
        // Splash and follow-up hits from the same melee strike must resolve after the primary hit, even if their damage is higher.
        if (const auto* attack = hit.creditedAttack(); attack && !attack->mainHit)
        {
            for (std::size_t i = 0; i < pendingIndex; ++i)
            {
                const auto& primary = pendingDamage[i];
                if (!processed[i] && primary.request.grantsMeleeGuardOnHpDamage
                    && primary.creditedAttack() && primary.creditedAttack()->attackId == attack->attackId
                    && primary.request.defenderUnitId == hit.request.defenderUnitId)
                {
                    pendingIndex = i;
                    break;
                }
            }
        }
        if (pendingIndex == std::get<2>(order.top())) order.pop();
        processed[pendingIndex] = true;
        auto intent = std::move(pendingDamage[pendingIndex]);
        const auto completeIntentDescendantWork = [&]
        {
            if (intent.contactEffects)
                settleContact(state, frame, intent.request.attackerUnitId, intent.request.defenderUnitId, *intent.contactEffects);
            completeEffectDamageContinuation(
                state,
                frame,
                intent.effectCommandContinuationId);
            if (intent.delayedCastWork.valid())
            {
                state.castLifecycle.completeWork(intent.delayedCastWork);
            }
        };
        auto& request = intent.request;
        auto& presentation = intent.presentation;
        if (intent.contactOnly || !state.units.require(request.defenderUnitId).alive || blockedBeforeDamage(state, frame, intent))
        {
            completeIntentDescendantWork();
            continue;
        }

        auto& defender = state.units.require(request.defenderUnitId);
        DamageEventData event;
        event.origin = intent.effectOrigin;
        event.defenderBefore = makeEffectUnitSnapshot(state, defender);
        if (request.attackerUnitId != OptionalDamageAttackerUnitId)
            event.attackerBefore = makeEffectUnitSnapshot(
                state, state.units.require(request.attackerUnitId));
        const auto redirect = request.redirected ? std::nullopt
            : areaDamageRedirect(state, request.defenderUnitId);
        auto modifiers = damageModifiers(state, request);
        modifiers.liveOutgoingDamagePctDelta += synergyStrikeBonus(state, intent);
        modifiers.redirectHpDamage = redirect.has_value();
        if (redirect) modifiers.meleeGuardReductionPct = 0;
        modifiers.directAttack = std::holds_alternative<BattleAttackProvenance>(intent.effectOrigin);
        auto transaction = BattleDamageSystem::apply(state, request, modifiers);
        event.finalHpDamage = transaction.finalHpDamage;
        event.damageKind = transaction.damageKind;
        event.blocked = transaction.blocked();
        event.killed = transaction.killed;
        event.critical = presentation.criticalMultiplier != 0;

        if (frame.contacts)
        {
            // Local contacts use the same ordering, effect continuations and damage transaction.
            // The caller owns death motion, reinforcements, presentation and victory conditions.
            auto& receipt = frame.contacts->emplace_back(transaction, presentation.criticalMultiplier);
            if (const auto* origin = std::get_if<EffectRuleDamageOrigin>(&event.origin))
                receipt.source = origin->binding;
            dispatchDamageEvents(state, frame, request, transaction, event);
            completeIntentDescendantWork();
            continue;
        }

        if (const auto& healing = transaction.poisonHealing)
        {
            const auto& [damage, healed] = *healing;
            const auto& owner = state.units.require(request.attackerUnitId);
            auto log = makeEffectLogEvent(state, owner.poisonConversion->binding, owner.id, state.movement.frame);
            log.type = BattleLogEventType::Heal;
            log.skillName = "化毒養身";
            log.resourceId = BattleResourceSemanticId::HitPoints;
            log.amount = healed;
            log.previousAmount = event.attackerBefore->hp;
            log.newAmount = log.previousAmount + healed;
            log.segments = battleLogText(std::format("化毒養身（回復{}，中毒傷害{}→{}）",
                healed, damage, damage - healed), BattleLogTextTone::SkillName);
            frame.output.logEvents.push_back(std::move(log));
        }
        const auto logStrengthening = [&](int id, bool outgoing)
        {
            const auto& strength = state.units.require(id).damage.strengthening;
            appendStatusEventLog(frame.output.logEvents, id, id, std::format("中堅強化{}{}%（剩餘{}次）",
                outgoing ? "增傷" : "減傷", strength.damagePercent,
                outgoing ? strength.attackCharges : strength.defenseCharges));
        };
        if (transaction.attackStrengthened) logStrengthening(request.attackerUnitId, true);
        if (transaction.defenseStrengthened) logStrengthening(request.defenderUnitId, false);
        if (const auto prevented = transaction.guardPreventedDamage)
        {
            const auto& guard = *defender.guardCharges;
            appendStatusEventLog(frame.output.logEvents, defender.id, defender.id,
                std::format("輪轉護身：消耗1層，減傷{}點（剩餘{}/{}層）",
                    *prevented, guard.charges, guard.config.maximumCharges));
            frame.output.logEvents.back().skillName = "輪轉護身";
            frame.output.logEvents.back().amount = *prevented;
        }
        if (transaction.executed)
        {
            CoreDetail::appendExecuteStatusLog(
                frame,
                transaction.attackerId,
                transaction.defenderId,
                request.damageKind == BattleDamageKind::Execute ? 0 : request.executeThresholdPct);
        }
        if (transaction.redirectedHpDamage > 0)
        {
            BattleDamageRequest redirected;
            redirected.attackerUnitId = request.attackerUnitId;
            redirected.defenderUnitId = redirect->guardianUnitId;
            BattleDamageAmount redirectedDamage{transaction.redirectedHpDamage, transaction.remainingDamageBasisPoints};
            redirectedDamage.reduce(redirect->reductionPct);
            redirected.baseDamage = redirectedDamage.value.toInt();
            redirected.preResolvedDamageReductionBasisPoints = 10'000 - redirectedDamage.remainingBasisPoints;
            redirected.damageKind = request.damageKind;
            redirected.modifierPass = DamageModifierPass::None;
            redirected.redirected = true;
            // Redirected damage keeps attacker attribution but is not a separate attack and does not re-trigger on-hit rules.
            pendingDamage.push_back({ .request = redirected, .presentation = presentation });
            auto guardCue = roleEffectEvent(redirect->guardianUnitId, BattleCommonVfx::CueGuardian, 12);
            guardCue.roleEffectType = BattleRoleEffectType::GuardianCue;
            frame.output.visualEvents.push_back(std::move(guardCue));
            appendStatusEventLog(frame.output.logEvents, redirect->guardianUnitId,
                request.defenderUnitId, "護衛承傷");
        }
        const auto* attack = intent.creditedAttack();
        if (attack)
            state.castLifecycle.recordActualHpDamage(*attack, transaction.defenderId, transaction.finalHpDamage);
        if (transaction.killed || transaction.feignedDeathFrames > 0)
            applyDefeatMotion(state, transaction, frame, intent.projectileImpactDirection);
        if (request.grantsMeleeGuardOnHpDamage && state.attacks.tagConfig.melee.guardEnabled()
            && transaction.finalHpDamage > 0 && event.attackerBefore->alive
            && state.castLifecycle.tryGrantMeleeGuard(attack->cast.castId))
        {
            newMeleeGuards.emplace_back(request.attackerUnitId, request.defenderUnitId);
        }
        if (transaction.defenseStatusConsumed)
        {
            appendStatusConsumptionLog(state, frame.output.logEvents,
                *transaction.defenseStatusConsumed, state.movement.frame);
        }
        if (transaction.recoveryTested)
        {
            appendStatusEventLog(frame.output.logEvents, transaction.defenderId, transaction.defenderId,
                transaction.recoverySucceeded ? "賭運判定成功，免死並嘗試自動絕招" : "賭運判定失敗");
            frame.output.logEvents.back().statusId = transaction.recoverySucceeded
                ? BattleStatusSemanticId::LethalRecoverySucceeded : BattleStatusSemanticId::LethalRecoveryFailed;
            frame.output.logEvents.back().semanticSourceKind = "talent";
            frame.output.logEvents.back().semanticSourceName = "賭運";
            if (transaction.recoverySucceeded)
                frame.commands.emplace_back(BattleAutoUltimateCommand{transaction.defenderId, false, true, true});
        }
        settleFeud(state, frame, intent, transaction);
        dispatchDamageEvents(state, frame, request, transaction, event);
        appendFrameDamageOutputEvents(state, frame, presentation, transaction, intent.effectOrigin);
        appendDamageEvents(state, frame, transaction, presentation.skillId, request.executeThresholdPct);
        if (transaction.feignedDeathFrames > 0) cancelDeadRuntimeActions(state);
        if (transaction.killed) deadUnitIds.push_back(request.defenderUnitId);
        completeIntentDescendantWork();
    }

    pendingDamage.clear();
    if (frame.contacts) return;
    if (!deadUnitIds.empty())
    {
        CoreDetail::applyRuntimeDeathComboConsequences(state, frame, deadUnitIds, logEvents);
        cancelDeadRuntimeActions(state);
    }

    // All damage this frame uses existing melee guards; newly acquired targets take effect next frame.
    const auto& melee = state.attacks.tagConfig.melee;
    for (const auto& [sourceId, opponentId] : newMeleeGuards)
    {
        auto& source = state.units.require(sourceId);
        if (!source.alive || source.feignedDeathFrames > 0) continue;
        source.meleeGuard = {opponentId, state.movement.frame + 1 + melee.guardFrames};
        appendStatusEventLog(frame.output.logEvents, sourceId, sourceId,
            std::format("近戰護身：與{}交手，接下來{}受到其他敵人的打擊傷害降低{}%",
                state.units.require(opponentId).name, BattleTerms::formatBattleSeconds(melee.guardFrames), melee.guardReductionPct));
        frame.output.logEvents.back().skillName = "近戰護身";
    }
    updateFrameBattleResultAfterDamage(state, frame);
    expandFrameDamageFollowUpCommands(state, frame);
}

BattleVisualEvent roleEffectEvent(int targetUnitId, BattleCommonVfx clip, int durationFrames)
{
    BattleVisualEvent event;
    event.type = BattleVisualEventType::RoleEffect;
    event.targetUnitId = targetUnitId;
    event.commonVfx = clip;
    event.durationFrames = durationFrames;
    return event;
}

void queueEffectDamage(
    BattleRuntimeState& state, BattleFrameContext& frame, const EffectCommand& command,
    const DealDamageEffectCommand& damage)
{
    if (damage.delivery.areaProjectiles)
    {
        queueAreaProjectiles(state, frame, command, damage);
        return;
    }
    const auto& source = command.metadata.binding;
    const auto& context = command.execution;
    const auto* cast = triggeringCast(context.trigger);
    const auto append = [&](int targetUnitId)
    {
        auto& intent = state.pending.damage.emplace_back();
        intent.request = {
            .attackerUnitId = source.ownerUnitId,
            .defenderUnitId = targetUnitId,
            .baseDamage = damage.amount,
            .damageKind = damage.kind,
            .modifierPass = damage.modifierPass,
            .executeThresholdPct = damage.kind == BattleDamageKind::Execute ? 100 : 0,
            .triggersDefenseEffects = damage.triggersHurtInvincibility,
        };
        intent.effectOrigin = command.damageOrigin();
        intent.creditsAttack = context.acceptedTargetId == targetUnitId && cast && cast->sourceUnitId == source.ownerUnitId;
        if (!intent.creditsAttack && cast && context.retainCastUntilDamageDescendants)
            intent.delayedCastWork = state.castLifecycle.reserveDelayedEffectCommand(cast->castId);

        const auto kind = damage.kind;
        if (command.metadata.statusContribution && damage.delivery.statusTickPresentation && isDamageOverTime(kind))
        {
            auto& presentation = intent.presentation;
            presentation.number = BattleDamagePresentation::Number::StatusTick;
            presentation.segments = battleLogText(
                kind == BattleDamageKind::Poison ? "中毒" : "流血", BattleLogTextTone::SkillName);
        }
    };

    if (!damage.delivery.targetUnitIds.empty())
    {
        for (int target : damage.delivery.targetUnitIds) append(target);
        return;
    }
    append(command.metadata.targetUnitId);
}

}  // namespace CoreDetail

}  // namespace KysChess::Battle
