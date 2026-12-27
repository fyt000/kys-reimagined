#include "BattleCoreEffects.h"
#include "BattleRuntimeState.h"
#include "BattlePresentation.h"
#include "BattleCoreActions.h"
#include "BattleCoreDamage.h"
#include "BattleCoreLogFormatting.h"
#include "../ChessBattleEffectSemantics.h"
#include "../ChessBattleTerms.h"
#include "BattleAreaEffectSystem.h"
#include "BattleEffectAttackCastSystem.h"
#include "BattleEffectEventBridge.h"
#include "BattleFrameContext.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattlePresentationVisuals.h"
#include "BattleProjectileEvents.h"
#include "BattleResourceRules.h"
#include "BattleRuntimeEffects.h"
#include "BattleStatusSystem.h"
#include "BattleVariantUtil.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <map>
#include <memory_resource>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

namespace
{

BattleVisualEvent semanticCueEvent(const BattleSemanticCueRequest& cue)
{
    BattleVisualEvent event;
    event.type = BattleVisualEventType::RoleEffect;
    event.roleEffectType = BattleRoleEffectType::StatusCue;
    event.targetUnitId = cue.targetUnitId;
    event.durationFrames = 15;
    switch (cue.family)
    {
    case BattleSemanticCueFamily::SwordIntent:
        event.commonVfx = BattleCommonVfx::CueSword;
        event.color = {160, 225, 255, 255};
        event.durationFrames = 12;
        break;
    case BattleSemanticCueFamily::Positive:
        event.commonVfx = BattleCommonVfx::CuePositive;
        event.color = { 255, 204, 96, 220 };
        break;
    case BattleSemanticCueFamily::Protection:
        event.commonVfx = BattleCommonVfx::CuePositive;
        event.color = { 112, 224, 255, 210 };
        break;
    case BattleSemanticCueFamily::Cleanse:
        event.commonVfx = BattleCommonVfx::CueCleanse;
        event.color = { 184, 255, 246, 205 };
        break;
    }
    return event;
}

void applyKnockback(BattleRuntimeState& state, BattleFrameContext& frame, const BattleKnockbackCommand& knockback)
{
    if (CoreDetail::applyKnockbackImpulse(state, knockback) && knockback.effectSource)
    {
        auto log = CoreDetail::makeEffectLogEvent(state, *knockback.effectSource,
            knockback.targetUnitId, state.movement.frame);
        log.statusId = BattleStatusSemanticId::Knockback;
        log.amount = static_cast<int>(knockback.distance);
        log.secondaryAmount = knockback.lockFrames;
        log.segments = battleLogText(std::format("{}推力（{}距離·{}）",
            knockback.semanticDirection == ForceMoveDirection::TowardSource ? "牽引" : "擊退",
            log.amount, BattleTerms::formatBattleSeconds(log.secondaryAmount)));
        frame.output.logEvents.push_back(std::move(log));
        if (knockback.semanticDirection == ForceMoveDirection::TowardSource
            && knockback.effectSource->kind == EffectSourceKind::Magic && knockback.effectSource->sourceId == 79)
        {
            BattleVisualEvent pull;
            pull.type = BattleVisualEventType::PullContact;
            pull.skillId = knockback.effectSource->sourceId;
            pull.sourceUnitId = knockback.effectSource->ownerUnitId;
            pull.targetUnitId = knockback.targetUnitId;
            pull.position = state.units.require(pull.targetUnitId).motion.position;
            pull.velocity = knockback.direction * -1.0f;
            frame.output.visualEvents.push_back(std::move(pull));
        }
    }
}

bool sameEffectRuleCommandSequence(
    const EffectCommandMetadata& lhs,
    const EffectCommandMetadata& rhs)
{
    return lhs.binding == rhs.binding
        && lhs.ruleId == rhs.ruleId
        && lhs.event == rhs.event
        && lhs.ruleOrder == rhs.ruleOrder
        && lhs.eventSourceUnitId == rhs.eventSourceUnitId
        && lhs.statusContribution == rhs.statusContribution;
}

bool isEnemyTopDebuffSource(
    const BattleRuntimeState& state,
    const EffectSourceBinding& binding)
{
    if (binding.kind != EffectSourceKind::Combo)
    {
        return false;
    }
    const auto source = state.effectSourceNames.find({ binding.kind, binding.sourceId });
    return source != state.effectSourceNames.end() && source->second == "陰險";
}

void appendEnemyTopDebuffReportEvents(
    BattleRuntimeState& state,
    int frame,
    std::vector<BattleLogEvent>& logEvents)
{
    auto& reported = state.effectIntegration.reportedEnemyTopDebuffs;
    for (auto& [key, total] : reported)
        total.previous = std::exchange(total.value, 0);
    for (const auto& modifier : state.effectCommands.attributeModifiers)
    {
        if (!isEnemyTopDebuffSource(state, modifier.binding)
            || (modifier.expiresFrameExclusive && frame >= *modifier.expiresFrameExclusive)
            || !state.units.require(modifier.targetUnitId).alive)
        {
            continue;
        }
        assert(modifier.operation == AttributeOperation::FlatAdd);
        assert(modifier.amount <= 0);
        assert(modifier.attribute == BattleAttribute::Attack || modifier.attribute == BattleAttribute::Defence);
        auto& total = reported[{modifier.targetUnitId, modifier.attribute}];
        assert(total.value == 0 || total.sourceTeam == modifier.binding.sourceTeam);
        total.sourceTeam = modifier.binding.sourceTeam;
        total.value += modifier.amount * modifier.stackCount;
    }

    // Keep expired entries until their change back to zero has been reported in target order.
    for (auto& [key, total] : reported)
    {
        const auto [targetUnitId, attribute] = key;
        const int previousValue = total.previous;
        const int newValue = total.value;
        if (previousValue == newValue || !state.units.require(targetUnitId).alive) continue;

        BattleLogEvent event;
        event.type = BattleLogEventType::Status;
        event.frame = frame;
        event.targetUnitId = targetUnitId;
        event.amount = newValue - previousValue;
        event.previousAmount = previousValue;
        event.newAmount = newValue;
        event.statusId = attribute == BattleAttribute::Attack
            ? BattleStatusSemanticId::EnemyTopAttackDebuff
            : BattleStatusSemanticId::EnemyTopDefenceDebuff;
        event.semanticSourceTeam = total.sourceTeam;
        event.semanticSourceKind = "combo";
        event.semanticSourceName = "陰險";
        event.segments = battleLogText(
            std::format("陰險：{}{:+}", attribute == BattleAttribute::Attack ? "攻擊" : "防禦", event.amount),
            BattleLogTextTone::Negative);
        logEvents.push_back(std::move(event));
    }
    std::erase_if(reported, [](const auto& entry) { return entry.second.value == 0; });
}

std::optional<BattleAreaVisualStyle> areaVisualStyle(const BattleAreaEffect& area)
{
    if (area.source.kind != EffectSourceKind::Magic)
    {
        return std::nullopt;
    }
    return battleAreaVisualStyleForMagicId(area.source.sourceId);
}

}  // namespace

namespace CoreDetail
{
void appendAreaDamagePulses(BattleRuntimeState& state, BattleFrameContext& frame)
{
    const int currentFrame = state.movement.frame;
    for (const auto& area : state.areas.active)
    {
        if (!area.activeAt(currentFrame)) continue;
        for (const auto& modifier : area.modifiers)
        {
            if (modifier.kind != AreaModifierKind::PeriodicDamage) continue;
            const int age = currentFrame - area.createdFrame;
            if (age <= 0 || age % modifier.intervalFrames != 0) continue;
            auto pulse = roleEffectEvent(area.source.ownerUnitId, BattleCommonVfx::CueFire, 12);
            pulse.roleEffectType = BattleRoleEffectType::FireCue;
            pulse.color = {255, 255, 255, 230};
            frame.output.visualEvents.push_back(std::move(pulse));
            for (const auto& unit : state.units.all())
            {
                if (!unit.alive || unit.team == area.source.sourceTeam
                    || !area.contains(state, unit)) continue;
                BattleDamageRequest damage;
                damage.attackerUnitId = area.source.ownerUnitId;
                damage.defenderUnitId = unit.id;
                const auto hpDamage = static_cast<std::int64_t>(unit.vitals.maxHp)
                    * modifier.targetMaxHpPercent.flat / 100;
                damage.baseDamage = battleSaturatedInt(modifier.amount.flat + hpDamage);
                damage.damageKind = BattleDamageKind::Effect;
                damage.triggersDefenseEffects = false;
                state.pending.damage.push_back({
                    .request = damage,
                    .effectOrigin = EffectRuleDamageOrigin{area.ruleId, area.source},
                });
            }
        }
    }
}

void reduceFrameCommands(BattleRuntimeState& state, BattleFrameContext& frame,
    std::vector<BattleAttackSpawnRequest>& attackSpawns)
{
    for (auto& command : std::exchange(frame.commands, {}))
    {
        if (auto* hit = std::get_if<BattlePendingDamageIntent>(&command))
        {
            state.pending.damage.push_back(std::move(*hit));
        }
        else if (auto* attack = std::get_if<BattleAttackSpawnRequest>(&command))
        {
            assert(attack->reserved());
            attackSpawns.push_back(std::move(*attack));
        }
        else if (auto* knockback = std::get_if<BattleKnockbackCommand>(&command))
        {
            applyKnockback(state, frame, *knockback);
        }
        else
        {
            const auto& ultimate = std::get<BattleAutoUltimateCommand>(command);
            const bool submitted = tryCommitAutoUltimate(state, frame, ultimate, attackSpawns);
            if (ultimate.reportSubmission)
            {
                CoreDetail::appendStatusEventLog(frame.output.logEvents, ultimate.unitId, ultimate.unitId,
                    submitted ? "賭運自動絕招已提交" : "賭運自動絕招未提交：沒有可用絕招或合法目標");
                frame.output.logEvents.back().statusId = submitted
                    ? BattleStatusSemanticId::RecoveryUltimateCommitted : BattleStatusSemanticId::RecoveryUltimateSkipped;
                frame.output.logEvents.back().semanticSourceKind = "talent";
                frame.output.logEvents.back().semanticSourceName = "賭運";
            }
        }
    }
}

void completeCastCommitBarriers(
    BattleRuntimeState& state,
    BattleFrameContext& frame)
{
    for (CastWorkToken barrier : frame.commitBarriers)
    {
        state.castLifecycle.completeWork(barrier);
    }
    frame.commitBarriers.clear();
}

void dispatchReadyCastLifecycleEffects(
    BattleRuntimeState& state,
    BattleFrameContext& frame)
{
    for (;;)
    {
        auto events = state.castLifecycle.drainReadyEvents(state.movement.frame, &frame.memory);
        if (events.empty())
        {
            break;
        }
        for (const auto& event : events)
        {
            const auto contextIt = state.effectIntegration.casts.find(
                event.provenance.castId);
            if (contextIt == state.effectIntegration.casts.end())
            {
                assert(event.provenance.propagation
                        == CastPropagationPolicy::NoEffectRules
                    || event.provenance.propagation
                        == CastPropagationPolicy::SourceHitRulesOnly);
                continue;
            }
            const auto& castContext = contextIt->second;
            const auto type = event.type == BattleCastLifecycleEventType::CastContinuation
                ? EffectEvent::CastContinuation : EffectEvent::CastSettled;
            auto dispatched = dispatchEffects(state, nextEffectEventHeader(state, event.provenance.sourceUnitId), type,
                CastAggregateEventData{
                    .provenance = event.provenance,
                    .originalTargetUnitId = castContext.originalTargetUnitId,
                    .distinctTargetCount = event.distinctTargetCount,
                });

            if (event.type == BattleCastLifecycleEventType::CastContinuation)
            {
                for (const auto& command : dispatched)
                    if (std::holds_alternative<FreeRepeatAction>(command.value))
                        queueFreeChildCast(state, frame, event, castContext, command.metadata);
            }

            reduceEffectCommandBatches(state, frame, dispatched);

            if (event.type == BattleCastLifecycleEventType::CastSettled)
                state.effectIntegration.casts.erase(event.provenance.castId);
        }
    }
}

BattlePresentationFrame finishPresentation(BattleRuntimeState& state, BattleFrameContext& frame)
{
    auto& output = frame.output;
    output.frame = state.movement.frame;
    for (auto& unit : state.units.all())
        if (std::exchange(unit.synergy.melted, false))
        {
            appendStatusEventLog(output.logEvents, unit.id, unit.id, "回復生命，解除冰封");
        }
    for (const auto& cue : frame.semanticCues)
        output.visualEvents.push_back(semanticCueEvent(cue));
    for (const auto& area : state.areas.active)
    {
        const auto style = areaVisualStyle(area);
        if (!style || !area.activeAt(state.movement.frame))
        {
            continue;
        }
        const auto pulse = std::ranges::find(area.modifiers,
            AreaModifierKind::PeriodicDamage, &AreaModifier::kind);
        output.areas.push_back({
            .areaId = area.id,
            .sourceUnitId = area.source.ownerUnitId,
            .sourceTeam = area.source.sourceTeam,
            .center = area.center(state.units),
            .radiusUnits = area.radiusUnits,
            .tileWidth = state.gridTransform.tileWidth,
            .style = *style,
            .createdFrame = area.createdFrame,
            .expiresFrameExclusive = area.expiresFrameExclusive,
            .pulseIntervalFrames = pulse == area.modifiers.end() ? 0 : pulse->intervalFrames,
        });
    }
    for (const auto& event : frame.attackEvents)
        appendProjectileEvents(event, state.attacks, output);

    const auto resolveFrame = [&](auto& event)
    {
        assert(event.frame == BattlePresentationCurrentFrame || event.frame >= 0);
        if (event.frame == BattlePresentationCurrentFrame) event.frame = output.frame;
    };
    std::ranges::for_each(output.gameplayEvents, resolveFrame);
    std::ranges::for_each(output.visualEvents, resolveFrame);
    std::ranges::for_each(output.logEvents, resolveFrame);
    return std::move(output);
}

void reduceEffectCommandBatches(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    std::span<EffectCommand> immediate,
    BattleFrameVector<BattleHitEffectModifier>* hitModifiers)
{
    auto& pendingDamage = state.pending.damage;
    // All targets of an action resolve together. Its remaining actions wait for
    // every damage transaction it queued, without delaying independent rules.
    const auto reduceBatch = [&](std::span<EffectCommand> batch, BattleFrameVector<BattleHitEffectModifier>* modifiers)
    {
        while (!batch.empty())
        {
            const auto end = std::ranges::find_if_not(batch, [&](const auto& command)
            {
                return sameEffectRuleCommandSequence(batch.front().metadata, command.metadata);
            });
            std::span rule(batch.begin(), end);
            batch = batch.subspan(rule.size());
            while (!rule.empty())
            {
                const auto order = rule.front().metadata.actionOrder;
                const auto firstDamage = pendingDamage.size();
                do
                {
                    reduceEffectCommand(state, rule.front(), &frame, modifiers);
                    rule = rule.subspan(1);
                } while (!rule.empty() && rule.front().metadata.actionOrder == order);

                if (pendingDamage.size() > firstDamage && !rule.empty())
                {
                    auto& runtime = state.effectIntegration;
                    const auto id = runtime.nextDamageContinuationId++;
                    auto& continuation = runtime.damageContinuations[id];
                    continuation.remainingDamageTransactions = static_cast<int>(pendingDamage.size() - firstDamage);
                    continuation.commandBatch.assign_range(rule | std::views::as_rvalue);
                    for (auto& hit : std::span(pendingDamage).subspan(firstDamage))
                        hit.effectCommandContinuationId = id;
                    break;
                }
            }
        }
    };

    for (auto& batch : std::exchange(frame.effectBatches, {})) reduceBatch(batch, nullptr);
    reduceBatch(immediate, hitModifiers);
}

std::vector<EffectCommand> dispatchFrameAdvancedEffects(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    int upcomingFrame)
{
    assert(upcomingFrame == state.movement.frame + 1);
    assert(!state.units.empty());
    std::vector<EffectCommand> deferredAutoUltimates;
    const auto& placeholderOwner = state.units.all().front();
    auto eventHeader = nextEffectEventHeader(state, placeholderOwner.id);
    eventHeader.executionFrame = upcomingFrame;
    const auto event = BattleEffectOwnedEvent(
        state,
        std::move(eventHeader),
        EffectEvent::FrameAdvanced,
        FrameTickEventData{});
    auto dispatched = dispatchEffects(state, event);
    for (auto& command : dispatched)
    {
        if (std::holds_alternative<AutoUltimateCastRequest>(command.value))
            deferredAutoUltimates.push_back(std::move(command));
        else
            reduceEffectCommand(state, command, &frame);
    }
    reduceEffectCommandBatches(state, frame);
    appendEnemyTopDebuffReportEvents(state, upcomingFrame, frame.output.logEvents);
    return deferredAutoUltimates;
}

void advanceRuntimeUnits(BattleRuntimeState& state)
{
    constexpr int MpRegenIntervalFrames = 3;
    constexpr int PhysicalPowerRegenIntervalFrames = 3;
    const int frame = state.movement.frame;
    for (auto& record : state.units.live())
    {
        assert(record.animation.cooldown >= 0 && record.physicalPower >= 0);
        if (record.animation.cooldown > 0 && !record.controlled()) --record.animation.cooldown;
        if (record.animation.cooldown == 0)
        {
            record.animation = {};
            if (frame % PhysicalPowerRegenIntervalFrames == 0) ++record.physicalPower;
        }
        if (frame % MpRegenIntervalFrames == 0) changeBattleMp(state, record, 1);
    }
}

BattleEffectEventHeaderInput nextEffectEventHeader(
    BattleRuntimeState& state,
    int ownerUnitId)
{
    assert(ownerUnitId >= 0);
    state.units.require(ownerUnitId);
    return {
        .frame = state.movement.frame,
        .eventOrdinal = state.effectIntegration.nextEventOrdinal++,
        .ownerUnitId = ownerUnitId,
    };
}

BattleCastProvenance plannedEffectCastProvenance(
    int sourceUnitId,
    int magicId,
    bool ultimate)
{
    return {
        .sourceUnitId = sourceUnitId,
        .magicId = magicId,
        .ultimate = ultimate,
        .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal,
        .propagation = CastPropagationPolicy::SourceRules,
    };
}

BattleCastStart beginEffectRootCast(
    BattleCastLifecycle& lifecycle,
    int sourceUnitId,
    int magicId,
    bool ultimate)
{
    return lifecycle.beginCast({
        .sourceUnitId = sourceUnitId,
        .magicId = magicId,
        .ultimate = ultimate,
        .origin = ultimate ? CastOriginKind::Ultimate : CastOriginKind::Normal,
        .propagation = CastPropagationPolicy::SourceRules,
    });
}

void cancelEffectRootCast(
    BattleRuntimeState& state,
    const BattleCastStart& start)
{
    assert(start.provenance.valid());
    state.effectRules.removeCastScopedRules(start.provenance.castId);
    state.castLifecycle.cancelPlannedCast(start, state.movement.frame);
}

void reserveEffectAttack(
    BattleCastLifecycle& lifecycle,
    const BattleCastProvenance& parent,
    BattleAttackSpawnRequest& request)
{
    assert(parent.valid());
    assert(request.initial.attackSourceUnitId >= 0);

    std::optional<BattleCastStart> assisted;
    if (request.initial.attackSourceUnitId != parent.sourceUnitId)
    {
        if (parent.magicId == 62 && request.initial.skillId == parent.magicId && parent.ultimate)
            request.initial.jointCasterId = parent.sourceUnitId;
        const auto assistedPropagation = request.provenance.propagation
                == CastPropagationPolicy::NoEffectRules
            ? CastPropagationPolicy::NoEffectRules
            : CastPropagationPolicy::SourceHitRulesOnly;
        assisted = lifecycle.beginCast({
            .sourceUnitId = request.initial.attackSourceUnitId,
            .magicId = request.initial.skillId,
            .origin = CastOriginKind::AssistedAttack,
            .propagation = assistedPropagation,
            .parentCastId = parent.castId,
        });
    }
    request.reserve(lifecycle,
        assisted ? assisted->provenance.castId : parent.castId,
        {
            .parentAttackId = request.provenance.parentAttackId,
            .origin = request.provenance.origin,
            .rootAttack = request.provenance.rootAttack,
            .mainHit = request.provenance.mainHit,
            .sharedHitGroupId = request.provenance.sharedHitGroupId,
            .propagation = request.provenance.propagation,
        });
    if (assisted)
        lifecycle.completeWork(assisted->commitBarrier);
}

void reserveEffectRootCastAttacks(
    BattleCastLifecycle& lifecycle,
    const BattleCastStart& start,
    std::span<BattleAttackSpawnRequest> requests)
{
    // Only the first blade reserves the root, but any blade sharing its hit limit
    // can deliver the initial attack to the intended target.
    SharedHitGroupId rootGroup{};
    for (auto& request : requests)
    {
        auto& attack = request.provenance;
        if (attack.rootAttack) rootGroup = attack.sharedHitGroupId;
        else if (rootGroup && attack.sharedHitGroupId == rootGroup)
            attack.origin = BattleAttackOriginKind::Initial;
        reserveEffectAttack(lifecycle, start.provenance, request);
    }
}

void completeEffectDamageContinuation(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    std::uint64_t continuationId)
{
    if (!continuationId) return;
    auto& continuations = state.effectIntegration.damageContinuations;
    auto& continuation = continuations.at(continuationId);
    assert(continuation.remainingDamageTransactions > 0);
    if (--continuation.remainingDamageTransactions) return;

    auto commandBatch = std::move(continuation.commandBatch);
    continuations.erase(continuationId);
    reduceEffectCommandBatches(state, frame, commandBatch);
}

}  // namespace CoreDetail

}  // namespace KysChess::Battle
