#include "BattleCoreAntiCombo.h"

#include "BattleEffectCommandSystem.h"
#include "BattleLogSegments.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <map>

namespace KysChess::Battle::CoreDetail
{

namespace
{

BattleRuntimeUnitRecord* nextOwner(BattleRuntimeState& state, int team, int comboId)
{
    BattleRuntimeUnitRecord* best = nullptr;
    for (auto& candidate : state.units.live())
    {
        if (candidate.team != team || !candidate.comboFacts.isMember(comboId)
            || candidate.comboFacts.hasApplied(comboId))
            continue;
        if (!best || candidate.cost > best->cost
            || (candidate.cost == best->cost && candidate.star > best->star))
            best = &candidate;
    }
    return best;
}

void transferOpeningEffects(BattleRuntimeState& state, BattleFrameContext& frame,
    int sourceId, BattleRuntimeUnitRecord& target, int comboId)
{
    EffectCommands commands;
    std::pmr::map<BattleAttribute, std::int64_t> liveBonuses(&frame.memory);
    for (auto& effect : state.antiCombo.openingEffects)
    {
        auto& metadata = effect.metadata;
        if (metadata.binding.sourceId != comboId || metadata.binding.ownerUnitId != sourceId)
            continue;

        metadata.binding.ownerUnitId = target.id;
        metadata.binding.sourceTeam = target.team;
        metadata.binding.runtimeInstanceId = 0;
        metadata.targetUnitId = target.id;
        if (metadata.eventSourceUnitId == sourceId) metadata.eventSourceUnitId = target.id;

        if (const auto* attribute = std::get_if<ModifyAttributeEffectCommand>(&effect.value))
        {
            // Preserve the live bonus while combining all opening grants before rounding.
            auto& basis = state.antiCombo.attributes.at({target.id, attribute->attribute});
            const auto current = static_cast<std::int64_t>(*target.coreAttribute(attribute->attribute));
            liveBonuses.try_emplace(attribute->attribute, current - basis.value());
            basis.add(*attribute);
        }
        else
        {
            commands.push_back({metadata, effect.value, {.frame = state.movement.frame}});
        }
    }
    for (const auto& [attribute, bonus] : liveBonuses)
    {
        const auto value = state.antiCombo.attributes.at({target.id, attribute}).value() + bonus;
        *target.coreAttribute(attribute) = static_cast<int>(std::clamp<std::int64_t>(
            value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
        if (attribute == BattleAttribute::MaxHp)
        {
            auto& vitals = target.vitals;
            vitals.hp = std::min(vitals.hp, vitals.maxHp);
        }
    }
    state.effectCommands.inheritModifiers(sourceId, target, comboId);
    frame.queueEffectCommands(std::move(commands));
}

}  // namespace

void applyRuntimeDeathComboConsequences(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    std::span<const int> deadUnitIds,
    std::vector<BattleLogEvent>& logEvents)
{
    for (int id : deadUnitIds)
    {
        const auto& dead = state.units.require(id);
        // A clone inherits the benefits but never passes them on a second time.
        if (dead.cloneSourceUnitId >= 0) continue;
        for (int comboId : dead.comboFacts.appliedComboIds())
        {
            if (!state.antiCombo.ids.contains(comboId)) continue;
            auto* target = nextOwner(state, dead.team, comboId);
            if (!target) continue;
            transferOpeningEffects(state, frame, id, *target, comboId);
            state.effectRules.inheritRules(id, target->id, target->team, comboId);
            target->comboFacts.addApplied(comboId);

            BattleLogEvent log;
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = id;
            log.targetUnitId = target->id;
            log.segments = battleLogText("獨行轉移", BattleLogTextTone::SkillName);
            logEvents.push_back(std::move(log));
        }
    }
}

}  // namespace KysChess::Battle::CoreDetail
