#include "BattleCoreLogFormatting.h"

#include "../ChessBattleEffectSemantics.h"
#include "../ChessBattleTerms.h"
#include "BattleCoreDamage.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattleRuntimeState.h"
#include "BattleVariantUtil.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <string_view>

namespace KysChess::Battle::CoreDetail
{

std::string_view effectSourceKindName(EffectSourceKind kind)
{
    switch (kind)
    {
    case EffectSourceKind::Combo: return "combo";
    case EffectSourceKind::Equipment: return "equipment";
    case EffectSourceKind::EquipmentSynergy: return "equipment_synergy";
    case EffectSourceKind::Neigong: return "neigong";
    case EffectSourceKind::Magic: return "magic";
    }
    assert(false);
    return {};
}

namespace
{

struct ResourceLabel
{
    BattleResourceSemanticId id;
    std::string_view text;
};

ResourceLabel resourceLabel(BattleResource resource)
{
    using enum BattleResourceSemanticId;
    switch (resource)
    {
    case BattleResource::Shield: return {Shield, "護盾"};
    case BattleResource::StatusShield: return {StatusShield, "狀態護盾"};
    case BattleResource::StaggerShield: return {StaggerShield, "控制護盾"};
    case BattleResource::ActiveCooldown: return {Cooldown, "下次出招等待時間"};
    case BattleResource::ControlImmunityFrames: return {ControlImmunity, "控場免疫"};
    case BattleResource::InvincibilityFrames: return {Invincibility, "無敵"};
    case BattleResource::Hp:
    case BattleResource::Mp: return {None, {}};
    }
    std::unreachable();
}

}    // namespace

std::string attributeModifierText(
    BattleAttribute attribute,
    AttributeOperation operation,
    int amount)
{
    const auto label = battleAttributeInfo(attribute).label;
    switch (operation)
    {
    case AttributeOperation::FlatAdd:
        return std::format("{}數值{:+}", label, amount);
    case AttributeOperation::PercentAdd:
        return std::format("{}百分比{:+}%", label, amount);
    case AttributeOperation::PercentagePointAdd:
        return std::format("{}百分點{:+}", label, amount);
    case AttributeOperation::Override:
        return std::format("{}設為{}", label, amount);
    case AttributeOperation::Multiply:
        return std::format("{}倍率{}%", label, amount);
    case AttributeOperation::AtLeast:
        return std::format("{}至少{}", label, amount);
    }
    assert(false);
    return {};
}

std::string damageModifierText(
    DamageModifierPerspective perspective,
    DamageModifierOperation operation,
    int amount)
{
    const std::string_view subject = perspective == DamageModifierPerspective::Outgoing
        ? "輸出傷害"
        : "承受傷害";
    switch (operation)
    {
    case DamageModifierOperation::FlatAdd:
        return std::format("{}{:+}", subject, amount);
    case DamageModifierOperation::PercentAdd:
        return std::format("{}百分比{:+}%", subject, amount);
    case DamageModifierOperation::Multiply:
        return std::format("{}倍率{}%", subject, amount);
    case DamageModifierOperation::IgnoreDefensePercent:
        return std::format("{}忽略防禦{:+}%", subject, amount);
    case DamageModifierOperation::CapSingleHitAtMaxHpPercent:
        return std::format("{}上限{}%最大生命", subject, amount);
    case DamageModifierOperation::CapSingleHitAtValue:
        return std::format("{}上限{}", subject, amount);
    case DamageModifierOperation::ExecuteBelowMaxHpPercent:
        return std::format("{}低於{}%最大生命時處決", subject, amount);
    }
    assert(false);
    return {};
}

namespace
{

BattleStatusSemanticId statusSemanticId(BattleStatusKind status)
{
    using enum BattleStatusSemanticId;
    switch (status)
    {
    case BattleStatusKind::Stun: return Stun;
    case BattleStatusKind::Poison: return Poison;
    case BattleStatusKind::Bleed: return Bleed;
    case BattleStatusKind::MpBlocked: return MpBlocked;
    case BattleStatusKind::TrueQi: return TrueQi;
    case BattleStatusKind::BattleSpirit: return BattleSpirit;
    default: return None;
    }
}

std::vector<BattleLogTextSegment> statusLogSegments(
    BattleStatusKind status,
    int durationFrames,
    int stackCount)
{
    if (durationFrames > 0)
    {
        return logStatusFrames(battleStatusLabel(status), durationFrames);
    }

    const auto counter = statusQuantityCounter(statusCatalogEntry(status).quantity);
    if (stackCount > 0 && !counter.empty())
    {
        return logSegments<BattleLogTextTone::SkillName>(
            battleStatusLabel(status),
            "（",
            std::pair{ BattleLogTextTone::ResourceValue, stackCount },
            std::pair{ BattleLogTextTone::ResourceValue, counter },
            "）");
    }
    return battleLogText(std::string(battleStatusLabel(status)), BattleLogTextTone::SkillName);
}

void appendMpResourceEffectLogEvents(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logEvents,
    const EffectCommandMetadata& metadata,
    const ChangeResourceEffectCommand& command,
    const BattleResourceEffectResult& result,
    int frame)
{
    const auto reason = [&]() -> std::string_view
    {
        switch (command.kind)
        {
        case ResourceChangeKind::Restore: return "回復內力";
        case ResourceChangeKind::Grant: return "獲得內力";
        case ResourceChangeKind::Drain: return "吸取內力";
        case ResourceChangeKind::Transfer: return "轉移內力";
        default: return {};
        }
    }();

    const int removed = result.front().before - result.front().after;
    if (removed > 0
        && (command.kind == ResourceChangeKind::Drain
            || command.kind == ResourceChangeKind::Transfer))
    {
        auto event = makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, frame);
        event.amount = removed;
        event.statusId = BattleStatusSemanticId::MagicPointsDrained;
        event.resourceId = BattleResourceSemanticId::MagicPoints;
        event.segments = battleLogText(std::string(reason), BattleLogTextTone::SkillName);
        logEvents.push_back(std::move(event));
    }

    for (const auto& delta : result)
    {
        const int restored = delta.after - delta.before;
        if (restored <= 0)
        {
            continue;
        }
        auto event = makeEffectLogEvent(state, metadata.binding, delta.unitId, frame);
        event.type = BattleLogEventType::Heal;
        event.amount = restored;
        event.resourceId = BattleResourceSemanticId::MagicPoints;
        event.segments = battleLogText(std::string(reason), BattleLogTextTone::SkillName);
        logEvents.push_back(std::move(event));
    }
}

void appendPersistentBehaviorModifierLogs(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logEvents,
    const EffectCommandMetadata& metadata,
    int stacks,
    const ApplyStatusAction& command,
    int frame)
{
    if (!command.behavior) return;
    for (const auto& action : command.behavior->passiveActions())
    {
        auto event = makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, frame);
        event.stackCount = stacks;
        std::string description;
        bool negative = true;
        if (const auto* attribute = std::get_if<ModifyAttributeAction>(&action))
        {
            event.amount = attribute->amount.flat;
            event.statusId = BattleStatusSemanticId::AttributeModifier;
            description = attributeModifierText(attribute->attribute, attribute->operation, event.amount);
            negative = modifierIsNegative(attribute->resolved(event.amount));
        }
        else if (const auto* damage = std::get_if<ModifyDamageAction>(&action))
        {
            event.amount = passiveEffectAmount(damage->amount, stacks);
            event.statusId = BattleStatusSemanticId::DamageModifier;
            description = damageModifierText(damage->perspective, damage->operation, event.amount);
            negative = modifierIsNegative(damage->resolved(event.amount));
        }
        else if (const auto* healing = std::get_if<HealingReceivedAction>(&action))
        {
            event.amount = healing->percent;
            event.statusId = BattleStatusSemanticId::HealModifier;
            description = event.amount == 0 ? "禁止受療" : std::format("受療{}%", event.amount);
        }
        else continue;
        event.segments = battleLogText(std::format("{}：{}", battleStatusLabel(command.status), description),
            negative ? BattleLogTextTone::Negative : BattleLogTextTone::Positive);
        logEvents.push_back(std::move(event));
    }
}

std::string formatExecuteStatus(int thresholdPct)
{
    if (thresholdPct <= 0)
    {
        return "觸發處決";
    }
    return std::format("觸發處決（斬殺線{}%）", thresholdPct);
}

}  // namespace

void appendExecuteStatusLog(
    BattleFrameContext& frame,
    int attackerUnitId,
    int defenderUnitId,
    int thresholdPct)
{
    CoreDetail::appendStatusEventLog(
        frame.output.logEvents,
        attackerUnitId,
        defenderUnitId,
        formatExecuteStatus(thresholdPct));
    frame.output.logEvents.back().statusId = BattleStatusSemanticId::ExecuteTriggered;
}

void appendStatusEventLog(
    std::vector<BattleLogEvent>& logEvents,
    int sourceUnitId,
    int targetUnitId,
    std::string text,
    BattleStatusSemanticId statusId,
    BattleResourceSemanticId resourceId,
    int amount)
{
    BattleLogEvent event;
    event.type = BattleLogEventType::Status;
    event.sourceUnitId = sourceUnitId;
    event.targetUnitId = targetUnitId;
    event.amount = amount;
    event.statusId = statusId;
    event.resourceId = resourceId;
    event.segments = battleLogText(std::move(text), BattleLogTextTone::SkillName);
    logEvents.push_back(std::move(event));
}

void appendHealEventLog(
    std::vector<BattleLogEvent>& logEvents,
    int sourceUnitId,
    int targetUnitId,
    int amount,
    std::string text,
    BattleResourceSemanticId resourceId)
{
    BattleLogEvent event;
    event.type = BattleLogEventType::Heal;
    event.sourceUnitId = sourceUnitId;
    event.targetUnitId = targetUnitId;
    event.amount = amount;
    event.resourceId = resourceId;
    event.segments = battleLogText(std::move(text), BattleLogTextTone::SkillName);
    logEvents.push_back(std::move(event));
}

BattleLogEvent makeEffectLogEvent(
    const BattleRuntimeState& state,
    const EffectSourceBinding& binding,
    int targetUnitId,
    int frame)
{
    BattleLogEvent event;
    event.frame = frame;
    event.sourceUnitId = binding.ownerUnitId;
    event.targetUnitId = targetUnitId;
    event.semanticSourceTeam = binding.sourceTeam;
    event.semanticSourceKind = std::string(effectSourceKindName(binding.kind));
    if (const auto source = state.effectSourceNames.find({ binding.kind, binding.sourceId });
        source != state.effectSourceNames.end())
        event.semanticSourceName = source->second;
    return event;
}

void appendEffectResourceLogEvents(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logEvents,
    const EffectCommandMetadata& metadata,
    const ChangeResourceEffectCommand& command,
    const BattleResourceEffectResult& result,
    int frame)
{
    if (command.resource == BattleResource::Mp)
    {
        appendMpResourceEffectLogEvents(state, logEvents, metadata, command, result, frame);
        return;
    }

    const auto [resourceId, label] = resourceLabel(command.resource);
    if (resourceId == BattleResourceSemanticId::None) return;

    for (const auto& delta : result)
    {
        if (delta.before == delta.after)
        {
            continue;
        }
        auto event = makeEffectLogEvent(state, metadata.binding, delta.unitId, frame);
        event.amount = delta.after - delta.before;
        event.previousAmount = delta.before;
        event.newAmount = delta.after;
        event.statusId = BattleStatusSemanticId::ResourceChanged;
        event.resourceId = resourceId;
        event.skillName = command.activationLog;
        const auto tone = event.amount > 0 ? BattleLogTextTone::Positive : BattleLogTextTone::Negative;
        if (command.resource == BattleResource::Shield)
            event.segments = battleLogText(std::format("{}{:+}（{}→{}）", label, event.amount, delta.before, delta.after), tone);
        else
            event.segments = battleLogText(std::format("{}{}（{}→{}）", label,
                BattleTerms::formatSignedBattleSeconds(event.amount),
                BattleTerms::formatBattleSeconds(delta.before),
                BattleTerms::formatBattleSeconds(delta.after)), tone);
        if (!command.activationLog.empty())
            event.segments.insert(event.segments.begin(),
                {command.activationLog + "：", BattleLogTextTone::SkillName});
        logEvents.push_back(std::move(event));
    }
}

void appendEffectStatusLogEvents(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logEvents,
    const EffectCommandMetadata& metadata,
    const ApplyStatusAction& command,
    const BattleStatusApplyResult& result,
    int frame)
{
    if (command.status == BattleStatusKind::Poison)
    {
        const int percent = poisonDamagePercent(command.behavior);
        const auto poisonLog = [&](BattleStatusSemanticId id, std::string text) -> BattleLogEvent&
        {
            auto& event = logEvents.emplace_back();
            event.sourceUnitId = metadata.binding.ownerUnitId;
            event.targetUnitId = metadata.targetUnitId;
            event.amount = percent;
            event.statusId = id;
            event.segments = battleLogText(std::move(text), BattleLogTextTone::Negative);
            return event;
        };
        // Record the attempted payload even if a shield or stronger poison blocked it.
        auto& payload = poisonLog(BattleStatusSemanticId::PoisonPayload,
            std::format("中毒負載{}%（預定{}次）", percent, command.stacks));
        payload.secondaryAmount = command.stacks;
        if (result.applied)
        {
            auto& applied = poisonLog(BattleStatusSemanticId::Poison, std::format("中毒{}%", percent));
            appendDurationFramesSuffix(applied.segments, result.appliedDurationFrames, BattleLogTextTone::Negative);
        }
        return;
    }
    if (!result.applied) return;
    const auto counter = statusQuantityCounter(statusCatalogEntry(command.status).quantity);
    auto event = makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, frame);
    event.statusId = statusSemanticId(command.status);
    if (!counter.empty()) event.stackCount = result.contributionStacks;
    event.amount = result.value;
    if (event.stackCount > 0) event.amount = event.stackCount;
    if (result.appliedDurationFrames > 0) event.amount = result.appliedDurationFrames;
    event.segments = statusLogSegments(command.status, result.appliedDurationFrames, event.stackCount);
    logEvents.push_back(std::move(event));

    appendPersistentBehaviorModifierLogs(state, logEvents, metadata, result.contributionStacks, command, frame);
}

void appendAreaLog(const BattleRuntimeState& state, std::vector<BattleLogEvent>& logs,
    const BattleAreaEffect& area, BattleAreaChange change, int frame)
{
    auto log = makeEffectLogEvent(state, area.source, area.source.ownerUnitId, frame);
    log.effectId = area.id;
    log.perspective = BattleLogPerspective::SourceOnly;
    if (change == BattleAreaChange::Created || change == BattleAreaChange::Refreshed)
    {
        const bool created = change == BattleAreaChange::Created;
        log.statusId = created ? BattleStatusSemanticId::AreaCreated : BattleStatusSemanticId::AreaRefreshed;
        log.amount = area.expiresFrameExclusive - frame;
        log.segments = logStatusFrames<BattleLogTextTone::Positive>(created ? "建立區域" : "刷新區域", log.amount);
    }
    else
    {
        log.statusId = BattleStatusSemanticId::AreaRemoved;
        std::string_view reason;
        switch (change)
        {
        case BattleAreaChange::Expired: reason = "到期"; break;
        case BattleAreaChange::SourceDied: reason = "來源陣亡"; break;
        case BattleAreaChange::Replaced: reason = "被取代"; break;
        default: std::unreachable();
        }
        log.segments = battleLogText(std::format("區域結束（{}）", reason));
    }
    logs.push_back(std::move(log));
}

void appendStatusConsumptionLog(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logs,
    const BattleStatusConsumptionReceipt& receipt,
    int frame,
    const StatusConsumptionLogOverride& logOverride)
{
    // Each poison charge decrement already logs a poison damage event; skip a duplicate consumption entry.
    if (receipt.kind == BattleStatusKind::Poison) return;
    BattleLogEvent log;
    if (receipt.fromRule)
        log = makeEffectLogEvent(state, receipt.binding, receipt.targetUnitId, frame);
    else
    {
        log.frame = frame;
        log.sourceUnitId = receipt.binding.ownerUnitId;
        log.targetUnitId = receipt.targetUnitId;
    }
    if (logOverride.sourceUnitId)
        log.sourceUnitId = *logOverride.sourceUnitId;
    if (logOverride.targetUnitId)
        log.targetUnitId = *logOverride.targetUnitId;
    log.statusId = BattleStatusSemanticId::StatusConsumed;
    log.amount = receipt.stacks;
    log.previousAmount = battleSaturatedAdd(receipt.remainingStacks, receipt.stacks);
    log.newAmount = receipt.remainingStacks;
    log.segments = battleLogText(std::format("{}消耗{} {}（剩餘{}）",
        logOverride.actionPrefix, battleStatusLabel(receipt.kind), receipt.stacks,
        receipt.remainingStacks));
    logs.push_back(std::move(log));
}

void appendHitDamageModifierLog(
    const BattleRuntimeState& state,
    std::vector<BattleLogEvent>& logs,
    const EffectCommandMetadata& metadata,
    const ModifyDamageEffectCommand& modifier,
    int frame)
{
    auto log = makeEffectLogEvent(state, metadata.binding, metadata.targetUnitId, frame);
    log.statusId = BattleStatusSemanticId::DamageModifier;
    log.amount = modifier.amount;
    log.segments = battleLogText("本次命中：" + damageModifierText(
        modifier.perspective, modifier.operation, modifier.amount));
    logs.push_back(std::move(log));
}

}  // namespace KysChess::Battle::CoreDetail
