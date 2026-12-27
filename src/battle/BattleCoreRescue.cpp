#include "BattleCoreRescue.h"
#include "../ChessSynergyRules.h"
#include "BattleSynergies.h"
#include "BattleCoreLogFormatting.h"

namespace KysChess::Battle::CoreDetail
{

void applyTransferRescue(BattleRuntimeState& state, BattleFrameContext& frame, const EffectCommand& command)
{
    const auto& cast = *triggeringCast(command.execution.trigger);
    auto& release = state.effectIntegration.casts.at(cast.castId);
    if (std::exchange(release.transferApplied, true)) return; // Multiple borrowed copies share one transfer.
    const auto& caster = state.units.require(cast.sourceUnitId);
    auto& team = state.teamSynergies[caster.team];
    const auto allies = lowestHealth(state, frame, caster.team, 1);
    const auto enemies = lowestHealth(state, frame, 1 - caster.team, 1);
    const auto move = [&](int id, BattleRescuePullMode mode)
    {
        const auto destination = state.reposition.destination(state.units, id, mode, caster.id, &frame.memory);
        if (!destination) return false;
        const auto start = state.units.require(id).motion.position;
        state.units.setPosition(id, destination->destinationPosition, state.gridTransform);
        frame.output.visualEvents.push_back({.type = BattleVisualEventType::PullContact,
            .sourceUnitId = caster.id, .targetUnitId = id, .position = start,
            .visualEffectId = release.skill.visualEffectId, .velocity = destination->destinationPosition - start});
        return true;
    };
    auto metadata = command.metadata;
    if (!allies.empty())
    {
        auto& ally = state.units.require(allies.front());
        if (std::int64_t{ally.vitals.hp} * 4 <= ally.vitals.maxHp)
        {
            const bool moved = move(ally.id, BattleRescuePullMode::Protect);
            if (moved || !team.rescued) appendStatusEventLog(frame.output.logEvents, caster.id, ally.id, "救援");
            if (!std::exchange(team.rescued, true))
            {
                metadata.targetUnitId = ally.id;
                reduceEffectCommand(state, {metadata, ChangeResourceEffectCommand{.resource = BattleResource::Hp,
                    .amount = ally.vitals.maxHp / 10, .kind = ResourceChangeKind::Restore}, command.execution}, &frame);
                reduceEffectCommand(state, {metadata, ChangeResourceEffectCommand{.resource = BattleResource::InvincibilityFrames,
                    .amount = SynergyRules::rescueInvincibleFrames, .kind = ResourceChangeKind::Grant}, command.execution}, &frame);
            }
        }
    }
    if (enemies.empty()) return;
    const int target = enemies.front();
    if (!command.metadata.binding.runtimeInstanceId)
    {
        release.originalTargetUnitId = target;
        const auto aim = [&](auto& requests)
        {
            for (auto& shot : requests)
                if (shot.provenance.cast.castId == cast.castId && shot.provenance.mainHit)
                    shot.initial.primaryTargetUnitId = target;
        };
        aim(frame.spawns);
        aim(state.pending.attacks);
    }
    move(target, BattleRescuePullMode::Pull);
    appendStatusEventLog(frame.output.logEvents, caster.id, target, "牽引");
    if (!std::exchange(team.pulled, true))
    {
        metadata.targetUnitId = target;
        reduceEffectCommand(state, {metadata, ApplyStatusAction{.status = BattleStatusKind::Stun,
            .durationFrames = SynergyRules::pullStunFrames, .stack = EffectStackPolicy::Refresh}, command.execution}, &frame);
    }
}

}
