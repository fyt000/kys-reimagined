#include "BattleEffectCommandSystem.h"

#include "../ChessBattleEffectSemantics.h"
#include "../ChessVfxIds.h"
#include "BattleCoreDamage.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattleResourceRules.h"
#include "BattleRuntimeEffects.h"
#include "BattleVariantUtil.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <format>
#include <iterator>
#include <limits>
#include <ranges>
#include <tuple>
#include <type_traits>
#include <utility>

namespace KysChess::Battle
{

bool modifierIsNegative(const ModifyAttributeEffectCommand& command)
{
    switch (command.operation)
    {
    case AttributeOperation::AtLeast: return false;
    case AttributeOperation::Multiply: return command.amount < 100;
    default: return command.amount < 0;
    }
}

bool modifierIsNegative(const ModifyDamageEffectCommand& command)
{
    const bool outgoing = command.perspective == DamageModifierPerspective::Outgoing;
    switch (command.operation)
    {
    case DamageModifierOperation::CapSingleHitAtMaxHpPercent:
    case DamageModifierOperation::CapSingleHitAtValue:
        return outgoing;
    case DamageModifierOperation::ExecuteBelowMaxHpPercent:
        return !outgoing;
    case DamageModifierOperation::Multiply:
        return outgoing ? command.amount < 100 : command.amount > 100;
    default:
        return outgoing ? command.amount < 0 : command.amount > 0;
    }
}

namespace
{
// Initialization and status previews can run the same reducers outside a simulation tick.
std::pmr::memory_resource* frameResource(BattleFrameContext* frame)
{
    return frame ? &frame->memory : std::pmr::get_default_resource();
}


bool sameStackSource(const EffectSourceBinding& lhs, const EffectSourceBinding& rhs)
{
    return lhs.kind == rhs.kind
        && lhs.sourceId == rhs.sourceId;
}

bool sameDamageAbsorptionDomain(
    const BattleDamageAbsorptionInstance& absorption,
    const EffectCommandMetadata& metadata)
{
    return absorption.source.binding.sameBinding(metadata.binding)
        && absorption.source.ruleId == metadata.ruleId
        && absorption.source.actionOrder == metadata.actionOrder
        && absorption.source.statusContribution == metadata.statusContribution
        && absorption.targetUnitId == metadata.targetUnitId;
}

std::optional<std::int64_t> modifierExpiry(int frame, int durationFrames)
{
    if (durationFrames == 0)
    {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(frame) + durationFrames;
}

bool expiryLater(
    const std::optional<std::int64_t>& candidate,
    const std::optional<std::int64_t>& current)
{
    if (!candidate)
    {
        return current.has_value();
    }
    return current && *candidate > *current;
}

BattleSemanticCueFamily modifierCueFamily(const BattleAttributeModifierInstance& modifier)
{
    using enum BattleSemanticCueFamily;
    switch (modifier.attribute)
    {
    case BattleAttribute::GuaranteedHit:
        return SwordIntent;
    case BattleAttribute::Defence:
    case BattleAttribute::DodgeChance:
    case BattleAttribute::BlockChance:
    case BattleAttribute::DamageReduction:
    case BattleAttribute::ControlResistance:
    case BattleAttribute::ProjectileReflectChance:
    case BattleAttribute::SkillReflectPercent:
    case BattleAttribute::CounterUltimateBlockChance:
        return Protection;
    default:
        return Positive;
    }
}

BattleSemanticCueFamily modifierCueFamily(const BattleDamageModifierInstance& modifier)
{
    if (modifier.perspective == DamageModifierPerspective::Incoming) return BattleSemanticCueFamily::Protection;
    return BattleSemanticCueFamily::Positive;
}

BattleSemanticCueFamily statusCueFamily(BattleStatusKind status)
{
    switch (status)
    {
    case BattleStatusKind::NextAttackMiss:
    case BattleStatusKind::BladeParry:
    case BattleStatusKind::DamageBlockLayer:
    case BattleStatusKind::SingleHitCapLayer:
    case BattleStatusKind::Shadowless:
    case BattleStatusKind::SwordGuard:
        return BattleSemanticCueFamily::Protection;
    default:
        return BattleSemanticCueFamily::Positive;
    }
}

void queueStatusApplyCue(
    BattleFrameContext& frame,
    const EffectCommandMetadata& metadata,
    BattleStatusKind kind,
    int requestedStacks,
    const BattleStatusApplyResult& result)
{
    if (metadata.event == EffectEvent::BattleInitialized) return;
    switch (result.outcome)
    {
    case BattleStatusApplyOutcome::BlockedByStatusShield:
    case BattleStatusApplyOutcome::BlockedByControlShield:
    case BattleStatusApplyOutcome::BlockedByControlImmunity:
        if (frame.contacts)
            frame.contactChanges.push_back({metadata.targetUnitId, BattleContactChange::Kind::Protected, kind});
        else frame.queueSemanticCue(metadata.targetUnitId, BattleSemanticCueFamily::Protection);
        return;
    case BattleStatusApplyOutcome::Applied:
    case BattleStatusApplyOutcome::Replaced:
        break;
    case BattleStatusApplyOutcome::StackChanged:
        // Cue only the primary application; later stack or frame growth stays silent.
        if (!result.applied || result.value > requestedStacks)
        {
            return;
        }
        break;
    case BattleStatusApplyOutcome::Refreshed:
    case BattleStatusApplyOutcome::KeptStronger:
    case BattleStatusApplyOutcome::TargetDead:
        return;
    }
    if (frame.contacts)
        frame.contactChanges.push_back({metadata.targetUnitId, BattleContactChange::Kind::Applied, kind});
    else if (!isNegativeBattleStatus(kind))
        frame.queueSemanticCue(metadata.targetUnitId, statusCueFamily(kind));
}

std::string modifierText(const BattleAttributeModifierInstance& modifier, int amount)
{
    return CoreDetail::attributeModifierText(modifier.attribute, modifier.operation, amount);
}

std::string modifierText(const BattleDamageModifierInstance& modifier, int amount)
{
    return CoreDetail::damageModifierText(modifier.perspective, modifier.operation, amount);
}

template<class Modifier, class Command>
void applyModifier(
    BattleRuntimeState& state, const EffectCommandMetadata& metadata, int frame, const Command& command,
    std::vector<Modifier>& modifiers, std::uint64_t& nextSequence, BattleFrameContext* frameContext,
    int initialStacks = 1)
{
    auto& target = state.units.require(metadata.targetUnitId);
    const bool negative = modifierIsNegative(command);
    int duration = command.durationFrames;
    if (negative && BattleStatusSystem::blockWithStatusShield(target.status, duration))
    {
        if (frameContext && metadata.event != EffectEvent::BattleInitialized)
            frameContext->queueSemanticCue(target.id, BattleSemanticCueFamily::Protection);
        return;
    }

    const auto expiry = modifierExpiry(frame, duration);
    int eventSource = -1;
    if (command.stackScope == EffectStackScope::EventSource) eventSource = metadata.eventSourceUnitId;
    const auto sameDomain = [&](const Modifier& existing)
    {
        if (existing.targetUnitId != metadata.targetUnitId || !sameStackSource(existing.binding, metadata.binding))
            return false;
        if constexpr (std::is_same_v<Modifier, BattleAttributeModifierInstance>)
        {
            if (existing.attribute != command.attribute) return false;
            if (command.stackScope == EffectStackScope::SharedSourceAttribute) return existing.negative == negative;
        }
        else if (existing.perspective != command.perspective || existing.stage != command.stage
            || existing.channel != command.channel)
            return false;

        return existing.ruleId == metadata.ruleId && existing.actionOrder == metadata.actionOrder
            && existing.eventSourceUnitId == eventSource;
    };

    const auto make = [&]
    {
        Modifier modifier;
        modifier.sequence = nextSequence++;
        modifier.binding = metadata.binding;
        modifier.ruleId = metadata.ruleId;
        modifier.actionOrder = metadata.actionOrder;
        modifier.targetUnitId = metadata.targetUnitId;
        modifier.eventSourceUnitId = eventSource;
        if constexpr (std::is_same_v<Modifier, BattleAttributeModifierInstance>)
            modifier.attribute = command.attribute;
        else
        {
            modifier.perspective = command.perspective;
            modifier.stage = command.stage;
            modifier.channel = command.channel;
        }
        modifier.operation = command.operation;
        modifier.amount = command.amount;
        modifier.stackCount = initialStacks;
        modifier.appliedFrame = frame;
        modifier.expiresFrameExclusive = expiry;
        modifier.fromInitialization = metadata.event == EffectEvent::BattleInitialized;
        modifier.negative = negative;
        if (negative) modifier.negativeEffectSequence = target.status.nextNegativeEffectSequence++;
        return modifier;
    };

    const auto policy = command.stack;
    assert(policy != EffectStackPolicy::Replace); // Replacement belongs to status packets.
    auto current = modifiers.end();
    if (policy != EffectStackPolicy::Independent)
        current = std::ranges::find_if(modifiers, sameDomain);

    bool changed = true;
    bool cue = true;
    if (current == modifiers.end())
    {
        modifiers.push_back(make());
        current = std::prev(modifiers.end());
    }
    else if (policy == EffectStackPolicy::KeepStrongest)
    {
        // Attack-speed auras and slows share the strongest magnitude and longest lifetime.
        const auto strength = std::abs(static_cast<std::int64_t>(command.amount));
        const auto existing = std::abs(static_cast<std::int64_t>(current->amount));
        if (strength < existing) return;
        if (strength == existing)
        {
            if (!expiryLater(expiry, current->expiresFrameExclusive)) return;
            current->appliedFrame = frame;
            current->expiresFrameExclusive = expiry;
            cue = false;
        }
        else
        {
            auto replacement = make();
            replacement.sequence = current->sequence;
            if (current->negative && negative) replacement.negativeEffectSequence = current->negativeEffectSequence;
            if (expiryLater(current->expiresFrameExclusive, expiry))
                replacement.expiresFrameExclusive = current->expiresFrameExclusive;
            *current = replacement;
        }
    }
    else
    {
        auto stacks = current->stackCount;
        if (policy == EffectStackPolicy::AddStack)
        {
            assert(command.stackLimit);
            stacks = std::min(battleSaturatedAdd(stacks, 1), *command.stackLimit);
        }
        cue = policy == EffectStackPolicy::AddStack && stacks == 1;
        changed = current->stackCount != stacks || current->operation != command.operation
            || current->amount != command.amount || current->expiresFrameExclusive != expiry;
        current->stackCount = stacks;
        current->operation = command.operation;
        current->amount = command.amount;
        current->appliedFrame = frame;
        current->expiresFrameExclusive = expiry;
        if (negative && !current->negative) current->negativeEffectSequence = target.status.nextNegativeEffectSequence++;
        if (!negative) current->negativeEffectSequence = 0;
        current->negative = negative;
    }

    auto& nextExpiry = state.effectCommands.nextModifierExpiry;
    if (current->expiresFrameExclusive) nextExpiry = std::min(nextExpiry, *current->expiresFrameExclusive);
    if (!frameContext) return;
    // A one-frame attribute maintained every frame is not a new buff.
    if (std::is_same_v<Modifier, BattleAttributeModifierInstance>
        && metadata.event == EffectEvent::FrameAdvanced && current->expiresFrameExclusive == frame + 1)
        return;
    if (changed)
    {
        auto event = CoreDetail::makeEffectLogEvent(state, metadata.binding, current->targetUnitId, frame);
        if constexpr (std::is_same_v<Modifier, BattleAttributeModifierInstance>)
            event.statusId = BattleStatusSemanticId::AttributeModifier;
        else
            event.statusId = BattleStatusSemanticId::DamageModifier;
        event.amount = battleSaturatedMultiply(current->amount, current->stackCount);
        event.stackCount = current->stackCount;
        const auto tone = current->negative ? BattleLogTextTone::Negative : BattleLogTextTone::Positive;
        event.segments = battleLogText(modifierText(*current, event.amount), tone);
        if (current->expiresFrameExclusive)
            appendDurationFramesSuffix(event.segments, static_cast<int>(*current->expiresFrameExclusive - frame), tone);
        frameContext->output.logEvents.push_back(std::move(event));
    }
    if (cue && !current->negative && metadata.event != EffectEvent::BattleInitialized)
        frameContext->queueSemanticCue(target.id, modifierCueFamily(*current));
}

void applyDamageAbsorption(
    BattleRuntimeState& state,
    const EffectCommand& command, const StartDamageAbsorptionAction& action, BattleFrameContext* frameContext)
{
    const auto& metadata = command.metadata;
    const auto& context = command.execution;
    auto& active = state.effectCommands.damageAbsorptions;
    const auto current = std::ranges::find_if(active, [&](const auto& candidate)
    {
        return sameDamageAbsorptionDomain(candidate, metadata);
    });
    const bool refreshed = current != active.end();
    auto& absorption = refreshed ? *current : active.emplace_back();
    absorption = {action};
    absorption.source = command.damageOrigin();
    absorption.targetUnitId = metadata.targetUnitId;
    absorption.appliedFrame = context.frame;
    absorption.expiresFrameExclusive = std::int64_t{context.frame} + action.durationFrames;
    if (!frameContext) return;
    auto log = CoreDetail::makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, context.frame);
    log.statusId = BattleStatusSemanticId::DamageAbsorption;
    log.amount = action.absorbedPct;
    log.segments = logSegments<BattleLogTextTone::Positive>(
        refreshed ? "刷新傷害吸收" : "傷害吸收", std::format("{}%（", log.amount),
        durationLogSegment(action.durationFrames), "）");
    frameContext->output.logEvents.push_back(std::move(log));
    if (!refreshed && metadata.event != EffectEvent::BattleInitialized)
        frameContext->queueSemanticCue(metadata.targetUnitId, BattleSemanticCueFamily::Protection);
}

BattleResourceEffectResult changeDirectResource(
    BattleRuntimeState& state,
    const EffectCommandMetadata& metadata,
    const ChangeResourceEffectCommand& command,
    int mpRecoveryLimit = std::numeric_limits<int>::max())
{
    auto& target = state.units.require(metadata.targetUnitId);
    if (!target.alive) return {};

    const auto change = [&](BattleRuntimeUnitRecord& unit, ResourceChangeKind kind, int amount)
    {
        if (kind == ResourceChangeKind::Restore && command.resource == BattleResource::Mp)
        {
            const int before = unit.vitals.mp;
            changeBattleMp(state, unit, amount, mpRecoveryLimit);
            return BattleResourceDelta{unit.id, before, unit.vitals.mp};
        }
        return BattleEffectCommandSystem::changeResource(unit, command.resource, kind, amount);
    };

    const int amount = command.resolvedAmount();
    BattleResourceEffectResult result{};
    if (command.resource == BattleResource::Hp)
    {
        const auto& vitals = target.vitals;
        if (command.healRequiresFullMp && vitals.mp < vitals.maxMp) return {};
        if (command.healSourcePolicy == EffectHealSourcePolicy::RequireAlive
            && !state.units.require(metadata.binding.ownerUnitId).alive) return {};
        const int before = vitals.hp;
        restoreBattleHp(state, target, amount);
        result.front() = {target.id, before, vitals.hp};
    }
    else if (command.sourceShieldMaxHpPct)
    {
        assert(command.kind == ResourceChangeKind::Grant && command.resource == BattleResource::Shield);
        const int before = target.shield;
        const int limit = battleSaturatedInt(static_cast<std::int64_t>(target.vitals.maxHp)
            * *command.sourceShieldMaxHpPct / 100);
        target.grantSourceShield(metadata.binding, metadata.ruleId, amount, limit);
        result.front() = {target.id, before, target.shield};
    }
    else
    {
        result.front() = change(target, command.kind, amount);
        const int removed = result.front().before - result.front().after;
        if (command.kind == ResourceChangeKind::Drain)
            result.back() = change(state.units.require(metadata.binding.ownerUnitId), ResourceChangeKind::Restore, removed);
        if (command.kind == ResourceChangeKind::Transfer)
            result.back() = change(state.units.require(command.transferDestinationId), ResourceChangeKind::Grant, removed);
    }
    return result;
}

bool applyStatus(BattleRuntimeState& state, const EffectCommandMetadata& metadata,
    const ApplyStatusAction& command, int frame, BattleFrameContext* frameContext)
{
    auto& record = state.units.require(metadata.targetUnitId);
    record.status.controlResistancePct = BattleEffectCommandSystem::queryAttribute(state, {
        .unitId = metadata.targetUnitId, .attribute = BattleAttribute::ControlResistance, .frame = frame,
    });
    const auto result = BattleStatusSystem::apply(record, command, metadata.statusSource());
    if (frameContext)
    {
        queueStatusApplyCue(*frameContext, metadata, command.status, command.stacks, result);
        if (frameContext->contacts) return result.applied;
        CoreDetail::appendEffectStatusLogEvents(state, frameContext->output.logEvents, metadata, command, result, frame);
        if (result.applied && command.status == BattleStatusKind::Blinded && isYueSwordEffect(state, metadata.binding))
        {
            frameContext->output.visualEvents.push_back({.type = BattleVisualEventType::Disarm,
                .sourceUnitId = metadata.binding.ownerUnitId, .targetUnitId = record.id,
                .durationFrames = 21, .position = record.motion.position,
                .skillMagicType = record.actionPlan ? record.actionPlan->normalSkill.magicType : 1});
        }
        if (result.applied && command.status == BattleStatusKind::TransmittedPower)
        {
            const auto& source = state.units.require(metadata.binding.ownerUnitId);
            const bool inheritance = metadata.event == EffectEvent::UnitDied;
            frameContext->output.visualEvents.push_back({.type = BattleVisualEventType::TransferTrail,
                .sourceUnitId = source.id, .targetUnitId = record.id,
                .durationFrames = inheritance ? 22 : 16,
                .visualEffectId = VFX_BEIMING, .ultimateCast = inheritance,
                .travelOrigin = source.motion.position, .travelTarget = record.motion.position});
        }
    }
    return result.applied;
}

bool transferDebuff(BattleRuntimeState& state, const EffectCommandMetadata& metadata,
    const BattleStatusContribution& status, int frame, BattleFrameContext* frameContext)
{
    const ApplyStatusAction application{
        .status = status.kind, .durationFrames = status.remainingFrames, .stacks = status.stacks,
        .stack = EffectStackPolicy::KeepStrongest, .stackLimit = status.stackLimit,
        .synergyTier = status.synergyTier, .behavior = status.behavior};
    auto& destination = state.units.require(metadata.targetUnitId).status;
    const bool mergingBleed = status.kind == BattleStatusKind::Bleed && destination.has(status.kind);
    if (!applyStatus(state, metadata, application, frame, frameContext)) return false;
    // Preserve the next tick. Merging into existing bleed keeps the recipient's clock.
    if (!mergingBleed && status.behavior)
        destination.find(status.kind)->behaviorRuntime = status.behaviorRuntime;
    return true;
}

void spreadPoison(
    BattleRuntimeState& state,
    const EffectCommandMetadata& metadata,
    const SpreadPoisonAction& action,
    const EffectExecutionInputs& context, BattleFrameContext* frameContext)
{
    const auto& primary = state.units.require(metadata.targetUnitId);
    const auto* active = primary.status.find(BattleStatusKind::Poison);
    if (!active) return; // The primary target may have blocked poison with a status shield.
    const auto poison = *active;
    const auto center = primary.motion.position;
    const double radius = action.radiusUnits;
    std::pmr::vector<std::pair<double, int>> candidates(frameResource(frameContext));
    for (const auto& unit : state.units.live())
    {
        if (unit.id == primary.id || unit.team != primary.team) continue;
        const auto offset = unit.motion.position - center;
        const double distance = offset.x * offset.x + offset.y * offset.y;
        if (distance <= radius * radius) candidates.emplace_back(distance, unit.id);
    }
    std::ranges::sort(candidates);
    if (candidates.size() > static_cast<std::size_t>(action.targetCount))
        candidates.resize(action.targetCount);
    for (const auto& [distance, unitId] : candidates)
    {
        auto targetMetadata = metadata;
        targetMetadata.targetUnitId = unitId;
        if (!transferDebuff(state, targetMetadata, poison, context.frame, frameContext)) continue;
        if (frameContext)
            frameContext->output.visualEvents.push_back(CoreDetail::roleEffectEvent(
                unitId, BattleCommonVfx::PoisonSpread, CoreDetail::CoreRoleStatusEffectFrames));
    }
}

bool removeStatus(BattleRuntimeState& state, const EffectCommandMetadata& metadata,
    const RemoveStatusAction& request, int frame, BattleFrameContext* frameContext,
    const EffectCommandMetadata* transfer = nullptr)
{
    assert(!transfer || (request.negativeOnly && request.count == 1));
    auto& target = state.units.require(metadata.targetUnitId);
    auto& effects = target.status;
    auto& runtime = state.effectCommands;
    const bool clearModifiers = request.negativeOnly && request.statuses.empty() && !request.controlOnly;

    // A limited cleanse compares whole status groups and individual modifiers.
    // Permanent effects rank first, then the longest duration and the oldest application.
    enum class Storage { Status, Attribute, Damage };
    struct Candidate
    {
        Storage storage{};
        BattleStatusKind kind{};
        int duration{};
        std::uint64_t order{};
        std::uint64_t sequence{};
    };
    std::pmr::vector<Candidate> candidates(frameResource(frameContext));
    for (const auto& status : effects.statuses)
    {
        if (request.statuses.empty() && !request.negativeOnly && !request.controlOnly) break;
        if (!request.statuses.empty() && !std::ranges::contains(request.statuses, status.kind)) continue;
        if (request.negativeOnly && !isNegativeBattleStatus(status.kind)) continue;
        if (request.controlOnly && !isControlBattleStatus(status.kind)) continue;
        const auto duration = status.remainingFrames > 0 ? status.remainingFrames : std::numeric_limits<int>::max();
        const auto sequence = status.negativeEffectSequence ? status.negativeEffectSequence : status.appliedSequence;
        auto group = std::ranges::find(candidates, status.kind, &Candidate::kind);
        if (group == candidates.end())
            candidates.push_back({Storage::Status, status.kind, duration, sequence});
        else
        {
            group->duration = std::max(group->duration, duration);
            group->order = std::min(group->order, sequence);
        }
    }
    const auto matches = [&](const auto& modifier)
    {
        return modifier.targetUnitId == target.id && modifier.negative;
    };
    const auto collect = [&](const auto& modifiers, Storage storage)
    {
        for (const auto& modifier : modifiers)
        {
            if (!matches(modifier)) continue;
            const int duration = modifier.expiresFrameExclusive
                ? static_cast<int>(*modifier.expiresFrameExclusive - frame) : std::numeric_limits<int>::max();
            assert(duration > 0);
            const auto order = modifier.negativeEffectSequence ? modifier.negativeEffectSequence : modifier.sequence;
            candidates.push_back({storage, {}, duration, order, modifier.sequence});
        }
    };
    if (clearModifiers && request.count > 0)
    {
        collect(runtime.attributeModifiers, Storage::Attribute);
        collect(runtime.damageModifiers, Storage::Damage);
    }
    std::ranges::sort(candidates, {}, [](const Candidate& item)
    {
        return std::tuple{-item.duration, item.order, item.storage, item.kind};
    });
    if (request.count > 0 && candidates.size() > static_cast<std::size_t>(request.count))
        candidates.resize(request.count);

    // Report status groups first, then attribute and damage penalties. A full
    // cleanse visits modifiers in application order, a limited one in priority order.
    bool removed = false;
    const auto report = [&](std::string description)
    {
        if (frameContext->contacts)
        {
            frameContext->contactChanges.push_back({target.id, BattleContactChange::Kind::Cleansed});
            return;
        }
        auto log = CoreDetail::makeEffectLogEvent(state, metadata.binding, target.id, frame);
        log.statusId = BattleStatusSemanticId::StatusRemoved;
        log.amount = 1;
        log.segments = battleLogText("移除：" + description, BattleLogTextTone::Positive);
        frameContext->output.logEvents.push_back(std::move(log));
        if (metadata.event != EffectEvent::BattleInitialized)
            frameContext->queueSemanticCue(target.id, BattleSemanticCueFamily::Cleanse);
    };
    for (const auto& item : candidates)
    {
        if (item.storage != Storage::Status) continue;
        removed = true;
        if (frameContext) report(std::string(battleStatusLabel(item.kind)));
        if (transfer) transferDebuff(state, *transfer, *effects.find(item.kind), frame, frameContext);
        effects.clear(item.kind);
    }
    const auto clear = [&]<class Modifier>(std::vector<Modifier>& modifiers, Storage storage)
    {
        const auto describe = [&](const Modifier& modifier)
        {
            if (!frameContext) return;
            report(modifierText(modifier, battleSaturatedMultiply(modifier.amount, modifier.stackCount)));
        };
        if (request.count == 0)
        {
            std::erase_if(modifiers, [&](const Modifier& modifier)
            {
                if (!matches(modifier)) return false;
                removed = true;
                describe(modifier);
                return true;
            });
            return;
        }
        for (const auto& item : candidates)
        {
            if (item.storage != storage) continue;
            const auto it = std::ranges::find(modifiers, item.sequence, &Modifier::sequence);
            assert(it != modifiers.end());
            removed = true;
            describe(*it);
            const auto original = *it;
            modifiers.erase(it);
            if (!transfer) continue;
            const int duration = original.expiresFrameExclusive
                ? static_cast<int>(*original.expiresFrameExclusive - frame) : 0;
            if constexpr (std::is_same_v<Modifier, BattleAttributeModifierInstance>)
                applyModifier(state, *transfer, frame, ModifyAttributeEffectCommand{
                    original.attribute, original.amount, original.operation, duration},
                    modifiers, runtime.nextAttributeSequence, frameContext, original.stackCount);
            else
                applyModifier(state, *transfer, frame, ModifyDamageEffectCommand{
                    original.perspective, original.stage, original.channel, original.amount, original.operation, duration},
                    modifiers, runtime.nextDamageSequence, frameContext, original.stackCount);
        }
    };
    if (clearModifiers)
    {
        clear(runtime.attributeModifiers, Storage::Attribute);
        clear(runtime.damageModifiers, Storage::Damage);
    }
    return removed;
}

void reverseDebuffs(BattleRuntimeState& state, const EffectCommandMetadata& metadata,
    const TransferDebuffsAction& action, int frame, BattleFrameContext* frameContext)
{
    const auto& owner = state.units.require(metadata.binding.ownerUnitId);
    std::pmr::vector<std::pair<std::uint64_t, int>> allies(frameResource(frameContext));
    for (const auto& ally : state.units.live())
    {
        if (ally.team != owner.team) continue;
        allies.emplace_back(battleDistanceSquared2d(ally.motion.position, owner.motion.position), ally.id);
    }
    std::ranges::sort(allies);
    int cleansed{};
    for (const auto& [distance, id] : allies)
    {
        const auto* enemy = state.units.castTarget(state.units.require(id));
        if (!enemy) break;
        auto from = metadata;
        from.targetUnitId = id;
        auto to = metadata;
        to.targetUnitId = enemy->id;
        if (!removeStatus(state, from, {.negativeOnly = true, .count = 1}, frame, frameContext, &to)) continue;
        if (frameContext)
        {
            frameContext->output.visualEvents.push_back({.type = BattleVisualEventType::TransferTrail,
                .sourceUnitId = id, .targetUnitId = enemy->id, .durationFrames = 16,
                .visualEffectId = VFX_SIX_YANG_PALM,
                .travelOrigin = state.units.require(id).motion.position,
                .travelTarget = enemy->motion.position});
        }
        if (++cleansed == action.allyLimit) break;
    }
}

}  // namespace

BattleResourceDelta BattleEffectCommandSystem::changeResource(
    BattleRuntimeUnitRecord& unit, BattleResource resource, ResourceChangeKind kind, int amount)
{
    auto& value = [&]() -> int&
    {
        switch (resource)
        {
        case BattleResource::Mp: return unit.vitals.mp;
        case BattleResource::Shield: return unit.shield;
        case BattleResource::StatusShield: return unit.status.statusShield;
        case BattleResource::ControlShield: return unit.status.controlShield;
        case BattleResource::ActiveCooldown: return unit.animation.cooldown;
        case BattleResource::InvincibilityFrames: return unit.invincible;
        case BattleResource::Hp: std::unreachable(); // HP changes go through damage and healing.
        }
        std::unreachable();
    }();
    const int before = value;
    int after{};
    switch (kind)
    {
    case ResourceChangeKind::Restore:
    case ResourceChangeKind::Grant:
        after = battleSaturatedInt(static_cast<std::int64_t>(before) + amount);
        break;
    case ResourceChangeKind::Remove:
    case ResourceChangeKind::Drain:
    case ResourceChangeKind::Transfer:
        after = std::max(0, before - amount);
        break;
    case ResourceChangeKind::RefreshToAtLeast:
        after = std::max(before, amount);
        break;
    }
    if (resource == BattleResource::Mp)
        after = std::clamp(after, 0, unit.vitals.maxMp);
    if (resource == BattleResource::ActiveCooldown && after < before && unit.animation.acting())
    {
        // A cooldown reduction must leave enough frames to release the pending attack.
        const auto& pending = unit.pendingCast;
        if (pending && unit.animation.actFrame <= pending->castFrame)
            after = std::max(after, std::min(before, pending->castFrame - unit.animation.actFrame + 2));
    }
    if (resource == BattleResource::Shield)
        unit.setShield(after);
    else
        value = after;
    return {unit.id, before, after};
}

bool CoreDetail::reduceEffectCommand(BattleRuntimeState& state, const EffectCommand& effect,
    BattleFrameContext* frame, std::pmr::vector<BattleHitEffectModifier>* hitModifiers)
{
    const auto& context = effect.execution;
    const auto& metadata = effect.metadata;
    assert(context.frame >= 0);
    auto& runtime = state.effectCommands;
    runtime.expireModifiers(context.frame);
    if (metadata.statusContribution)
    {
        const auto& status = *metadata.statusContribution;
        const auto& holder = state.units.require(status.holderUnitId);
        if (BattleEffectCommandSystem::contributionQuantity(holder.status, status.appliedSequence, status.kind)
            != status.quantity) return false;
    }

    bool dealsDamage = false;
    const auto damage = [&](const DealDamageEffectCommand& command)
    {
        assert(command.amount >= 0);
        dealsDamage = true;
        if (frame) queueEffectDamage(state, *frame, effect, command);
    };
    std::visit(Overloaded{
        [&](const ModifyAttributeEffectCommand& command)
        {
            applyModifier(state, metadata, context.frame, command,
                runtime.attributeModifiers, runtime.nextAttributeSequence, frame);
        },
        [&](const ModifyDamageEffectCommand& command)
        {
            if (command.persistent() || metadata.event == EffectEvent::BattleInitialized)
                applyModifier(state, metadata, context.frame, command,
                    runtime.damageModifiers, runtime.nextDamageSequence, frame);
            else if (hitModifiers)
                hitModifiers->push_back({metadata, command});
        },
        [&](const StarSiphonCommand& siphon)
        {
            const auto& target = state.units.require(metadata.targetUnitId);
            const auto& owner = state.units.require(metadata.binding.ownerUnitId);
            if (!owner.alive || !target.alive || target.vitals.mp == 0) return;

            // Settle against live MP, including changes made by earlier rules on this contact.
            auto& recovered = state.effectRules.siphonRecovery(metadata.binding, siphon.castId);
            const ChangeResourceEffectCommand drain{.resource = BattleResource::Mp,
                .amount = siphon.drain, .kind = ResourceChangeKind::Drain};
            const auto changes = changeDirectResource(state, metadata, drain, siphon.restoreLimit - recovered);
            recovered += changes.back().after - changes.back().before;
            if (frame) appendEffectResourceLogEvents(state, frame->output.logEvents, metadata, drain, changes, context.frame);
            const int drained = changes.front().before - changes.front().after;
            auto self = metadata;
            self.targetUnitId = owner.id;
            reduceEffectCommand(state, {self, ChangeResourceEffectCommand{.resource = BattleResource::Hp,
                .amount = drained * siphon.hpPerMp}, context}, frame);

            // Keep a single permanent bonus, including when this skill is borrowed again.
            const auto& modifiers = runtime.attributeModifiers;
            const auto found = std::ranges::find_if(modifiers, [&](const auto& modifier)
            {
                return modifier.targetUnitId == owner.id && modifier.attribute == BattleAttribute::Attack
                    && !modifier.negative && sameStackSource(modifier.binding, metadata.binding);
            });
            const int current = found == modifiers.end() ? 0 : found->amount;
            if (current < siphon.attackLimit)
                reduceEffectCommand(state, {self, ModifyAttributeEffectCommand{.attribute = BattleAttribute::Attack,
                    .amount = std::min(siphon.attackLimit, current + drained * siphon.attackPerMp),
                    .stack = EffectStackPolicy::KeepStrongest, .stackScope = EffectStackScope::SharedSourceAttribute},
                    context}, frame);
        },
        [&](const ChangeResourceEffectCommand& command)
        {
            assert(command.resolvedAmount() >= 0);
            if (command.resource == BattleResource::Hp && command.kind != ResourceChangeKind::Restore
                && command.kind != ResourceChangeKind::Grant)
            {
                damage({.amount = command.resolvedAmount(), .kind = BattleDamageKind::Effect,
                    .delivery = {.statusTickPresentation = false}});
                return;
            }
            const auto changes = changeDirectResource(state, metadata, command);
            if (!frame) return;
            if (frame->contacts)
            {
                if (command.resource == BattleResource::Shield || command.resource == BattleResource::StatusShield)
                    for (const auto& delta : changes)
                        if (delta.after > delta.before)
                            frame->contactChanges.push_back({delta.unitId, BattleContactChange::Kind::Protected});
                return;
            }
            if (command.resource == BattleResource::Hp)
            {
                const auto& delta = changes.front();
                if (delta.after == delta.before) return;
                auto event = makeEffectLogEvent(state, metadata.binding, delta.unitId, context.frame);
                event.type = BattleLogEventType::Heal;
                event.amount = delta.after - delta.before;
                event.resourceId = BattleResourceSemanticId::HitPoints;
                event.segments = battleLogText("效果治療", BattleLogTextTone::SkillName);
                frame->output.logEvents.push_back(std::move(event));
                return;
            }
            appendEffectResourceLogEvents(state, frame->output.logEvents, metadata, command, changes, context.frame);
            if (command.resource == BattleResource::Mp || command.resource == BattleResource::ActiveCooldown
                || metadata.event == EffectEvent::BattleInitialized) return;
            for (const auto& delta : changes)
                if (delta.after > delta.before) frame->queueSemanticCue(delta.unitId, BattleSemanticCueFamily::Protection);
        },
        [&](const ApplyStatusAction& action)
        {
            applyStatus(state, metadata, action, context.frame, frame);
        },
        [&](const ConsumeThisStatusAction& action)
        {
            const auto& source = *metadata.statusContribution;
            auto& holder = state.units.require(source.holderUnitId);
            const auto spent = BattleStatusSystem::consume(holder, source.kind, source.appliedSequence, action.quantity);
            if (!spent) return;
            if (frame && !frame->contacts) appendStatusConsumptionLog(state, frame->output.logEvents, *spent, context.frame);
            if (spent->remainingStacks == 0 && action.whenDepleted)
                applyStatus(state, metadata, *action.whenDepleted, context.frame, frame);
        },
        [&](const RemoveStatusAction& request)
        {
            removeStatus(state, metadata, request, context.frame, frame);
        },
        damage,
        [&](const BattleAreaEffect& area)
        {
            createArea(state, area, frame ? &frame->output.logEvents : nullptr);
        },
        [&](const SpreadPoisonAction& action)
        {
            spreadPoison(state, metadata, action, context, frame);
        },
        [&](const TransferDebuffsAction& action)
        {
            reverseDebuffs(state, metadata, action, context.frame, frame);
        },
        [&](const StartDamageAbsorptionAction& action)
        {
            applyDamageAbsorption(state, effect, action, frame);
        },
        [&](const SettleRemainingStatusDamageAction& action)
        {
            assert(action.status == BattleStatusKind::Poison);
            const int amount = remainingPoisonDamage(state.units.require(metadata.targetUnitId));
            if (amount > 0)
                damage({.amount = amount, .kind = BattleDamageKind::Poison,
                    .modifierPass = DamageModifierPass::DefenderStatuses,
                    .delivery = {.statusTickPresentation = false}});
        },
        [&](const ModifyAttackEffectCommand& attack)
        {
            if (!frame || attack.activationLog.empty()) return;
            auto& logs = frame->output.logEvents;
            if (std::ranges::any_of(logs, [&](const BattleLogEvent& log)
            {
                return log.frame == context.frame && log.category == BattleLogCategory::Cast
                    && log.targetUnitId == metadata.targetUnitId && log.semanticSourceTeam == metadata.binding.sourceTeam
                    && log.semanticSourceKind == effectSourceKindName(metadata.binding.kind)
                    && log.skillName == attack.activationLog;
            })) return;
            auto log = makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, context.frame);
            log.category = BattleLogCategory::Cast;
            log.skillName = attack.activationLog;
            log.segments = logSegments("觸發", std::pair{BattleLogTextTone::SkillName, attack.activationLog});
            logs.push_back(std::move(log));
        },
        [&](const ForceMoveAction& move)
        {
            if (!frame) return;
            const auto& source = state.units.require(metadata.binding.ownerUnitId);
            const auto& target = state.units.require(metadata.targetUnitId);
            auto direction = target.motion.position - source.motion.position;
            if (move.direction == ForceMoveDirection::TowardSource) direction *= -1.0f;
            if (direction.norm() <= 0.01) direction = {1, 0, 0};
            frame->commands.emplace_back(BattleKnockbackCommand{
                .targetUnitId = target.id,
                .direction = direction,
                .distance = static_cast<double>(move.distanceUnits),
                .lockFrames = move.lockFrames,
                .semanticDirection = move.direction,
                .ignoreUnitCollision = true,
                .effectSource = metadata.binding,
            });
        },
        [&](const AutoUltimateCastRequest& automatic)
        {
            if (frame) frame->commands.emplace_back(BattleAutoUltimateCommand{
                metadata.targetUnitId, automatic.consumeMp, automatic.announce});
        },
        [&](const TransferRescueAction&)
        {
            if (frame) applyTransferRescue(state, *frame, effect);
        },
        [](const auto&) {}, // Other actions belong to initialization or cast planning.
    }, effect.value);
    return dealsDamage;
}

std::optional<int> BattleEffectCommandSystem::contributionQuantity(
    const BattleStatusEffectState& effects, std::uint64_t sequence, BattleStatusKind kind)
{
    const auto found = std::ranges::find(effects.statuses, sequence,
        &BattleStatusContribution::appliedSequence);
    if (found == effects.statuses.end() || found->kind != kind || found->stacks <= 0)
        return std::nullopt;
    return found->stacks;
}

int BattleEffectCommandSystem::queryAttribute(
    const BattleRuntimeState& state,
    const BattleAttributeQuery& query)
{
    return queryAttribute(state.effectCommands, query);
}

int BattleEffectCommandSystem::queryAttribute(
    const BattleEffectCommandRuntimeState& runtime,
    const BattleAttributeQuery& query)
{
    assert(query.unitId >= 0);
    assert(query.frame >= 0);

    const std::int64_t baseValue = query.baseValue;
    std::int64_t value = baseValue;
    for (const auto& modifier : runtime.attributeModifiers)
    {
        if (modifier.targetUnitId != query.unitId
            || (modifier.eventSourceUnitId >= 0
                && modifier.eventSourceUnitId != query.eventSourceUnitId)
            || modifier.attribute != query.attribute
            || !modifier.active(query.frame))
        {
            continue;
        }
        const std::int64_t amount = static_cast<std::int64_t>(modifier.amount)
            * modifier.stackCount;
        switch (modifier.operation)
        {
        case AttributeOperation::FlatAdd:
            value += amount;
            break;
        case AttributeOperation::PercentAdd:
            value += baseValue * amount / 100;
            break;
        case AttributeOperation::PercentagePointAdd:
            value += amount;
            break;
        case AttributeOperation::Override:
            value = amount;
            break;
        case AttributeOperation::Multiply:
            value = value * amount / 100;
            break;
        case AttributeOperation::AtLeast:
            value = std::max(value, amount);
            break;
        }
    }
    return battleSaturatedInt(value);
}

void BattleOpeningAttribute::add(const ModifyAttributeEffectCommand& command)
{
    if (command.operation == AttributeOperation::FlatAdd)
        flatTotal += command.amount;
    else
    {
        assert(command.operation == AttributeOperation::PercentAdd);
        percentTotal += command.amount;
    }
}

int BattleOpeningAttribute::value() const
{
    const auto adjusted = static_cast<std::int64_t>(baseValue) + flatTotal;
    const auto scale = std::int64_t{100} + percentTotal;
    return battleSaturatedInt(battleSaturatedMultiply64(adjusted, scale) / 100);
}

void BattleEffectCommandRuntimeState::inheritModifiers(
    int sourceUnitId, BattleRuntimeUnitRecord& target, std::optional<int> comboId)
{
    // A clone starts with every modifier on its source. A transferred combo
    // carries only its own permanent opening modifiers, with their live stacks.
    const auto inherit = [&](auto& modifiers, auto& nextSequence)
    {
        const auto count = modifiers.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& source = modifiers[i];
            if (source.targetUnitId != sourceUnitId) continue;
            if (comboId && (!source.fromInitialization || source.expiresFrameExclusive
                    || source.binding.kind != EffectSourceKind::Combo
                    || source.binding.sourceId != *comboId || source.binding.ownerUnitId != sourceUnitId))
                continue;

            auto copy = source;
            copy.sequence = nextSequence++;
            copy.targetUnitId = target.id;
            if (copy.binding.ownerUnitId == sourceUnitId)
            {
                copy.binding.ownerUnitId = target.id;
                copy.binding.sourceTeam = target.team;
                copy.binding.runtimeInstanceId = 0;
            }
            if (copy.eventSourceUnitId == sourceUnitId) copy.eventSourceUnitId = target.id;
            // Clones already inherited the entire status sequence. A new owner has its own.
            if (comboId && copy.negative)
                copy.negativeEffectSequence = target.status.nextNegativeEffectSequence++;
            modifiers.push_back(std::move(copy));
        }
    };
    inherit(attributeModifiers, nextAttributeSequence);
    inherit(damageModifiers, nextDamageSequence);
}

void BattleEffectCommandRuntimeState::expireModifiers(int frame)
{
    // Frames advance monotonically. Cleansing or extending a modifier can only
    // cause an early scan. Clones inherit an expiry already tracked here.
    if (frame < nextModifierExpiry) return;
    nextModifierExpiry = std::numeric_limits<std::int64_t>::max();
    const auto expired = [&](const BattleModifierInstance& modifier)
    {
        if (!modifier.expiresFrameExclusive) return false;
        if (*modifier.expiresFrameExclusive <= frame) return true;
        nextModifierExpiry = std::min(nextModifierExpiry, *modifier.expiresFrameExclusive);
        return false;
    };
    std::erase_if(attributeModifiers, expired);
    std::erase_if(damageModifiers, expired);
}

}  // namespace KysChess::Battle
