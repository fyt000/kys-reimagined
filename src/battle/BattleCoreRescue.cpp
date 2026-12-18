#include "BattleCoreRescue.h"

#include "BattleCoreActions.h"
#include "BattleCoreDamage.h"
#include "BattleResourceRules.h"
#include "BattleMath.h"
#include "BattleLogSegments.h"
#include "../ChessBattleTerms.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <memory_resource>
#include <vector>

namespace KysChess::Battle::CoreDetail
{

namespace
{

bool rescueUnitUnattendedByTeam(
    const BattleRuntimeState& state,
    Pointf targetPosition,
    int team)
{
    assert(state.rescue.executeUnattendedRadius > 0.0);
    for (const auto& unit : state.units.live())
    {
        if (unit.team == team
            && battleDistance2d(unit.motion.position, targetPosition) <= state.rescue.executeUnattendedRadius)
        {
            return false;
        }
    }
    return true;
}

BattleAttackSpawnRequest makeRescueCounterAttackSpawn(
    BattleRuntimeState& state,
    const BattleRuntimeUnit& attackerUnit,
    const BattleRuntimeUnit& targetUnit)
{
    const auto& config = state.rescue.counterAttack;
    assert(config.skillId >= 0);
    assert(config.visualEffectId >= 0);
    assert(config.projectileSpeed > 0.0);
    assert(config.meleeAttackEffectOffset > 0.0);

    auto direction = targetUnit.motion.position - attackerUnit.motion.position;
    if (direction.norm() <= 0.01)
    {
        direction = { 1, 0, 0 };
    }
    direction.normTo(1);

    BattleAttackSpawnRequest request{ BattleAttackPayload(
        BattleAttackDelivery::Contact,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary) };
    request.initial.attackSourceUnitId = attackerUnit.id;
    request.initial.skillId = config.skillId;
    request.initial.preferredTargetUnitId = targetUnit.id;
    request.initial.requirePreferredTarget = true;
    request.initial.track = true;
    request.initial.operationType = BattleOperationType::Melee;
    request.initial.visualEffectId = config.visualEffectId;
    request.initial.position = attackerUnit.motion.position;
    request.initial.position.x += static_cast<float>(config.meleeAttackEffectOffset) * direction.x;
    request.initial.position.y += static_cast<float>(config.meleeAttackEffectOffset) * direction.y;
    request.initial.position.z += static_cast<float>(config.meleeAttackEffectOffset) * direction.z;
    request.initial.velocity = targetUnit.motion.position - request.initial.position;
    if (request.initial.velocity.norm() <= 0.01)
    {
        request.initial.velocity = direction;
    }
    request.initial.velocity.normTo(static_cast<float>(config.projectileSpeed));
    request.initial.totalFrame = std::max(
        config.minimumTotalFrames,
        battleTravelFrames2d(request.initial.position, targetUnit.motion.position, config.projectileSpeed)
            + config.totalFramePadding);

    const auto cast = state.castLifecycle.beginCast({
        .sourceUnitId = attackerUnit.id,
        .magicId = config.skillId,
        .ultimate = false,
        .origin = CastOriginKind::RescueCounter,
        .propagation = CastPropagationPolicy::NoEffectRules,
    });
    request.reserve(state.castLifecycle, cast.provenance.castId, {
        .rootAttack = true,
        .mainProjectile = false,
    });
    state.castLifecycle.completeWork(cast.commitBarrier);
    return request;
}

void appendTeleportVisual(const BattleRescueTeleportDelta& move, std::vector<BattleVisualEvent>& visuals)
{
    BattleVisualEvent text;
    text.type = BattleVisualEventType::FloatingText;
    text.targetUnitId = move.unitId;
    text.text = "挪移";
    text.color = { 160, 220, 255, 255 };
    text.textSize = 24;
    visuals.push_back(std::move(text));
}

void tryApplyRescue(BattleRuntimeState& state, BattleRescuePullMode mode, int pulledUnitId,
    std::vector<BattleLogEvent>& logs, std::vector<BattleVisualEvent>& visuals)
{
    const auto move = state.rescue.reposition.destination(state.units, pulledUnitId, mode);
    if (!move) return;

    auto& pulled = state.units.require(pulledUnitId);
    auto& puller = state.units.require(move->pullerUnitId);
    state.units.setPosition(move->unitId, move->destinationPosition, state.gridTransform);
    if (mode == BattleRescuePullMode::Execute)
    {
        appendTeleportVisual(*move, visuals);
        --puller.rescue.forcePullExecuteRemaining;
        state.pending.queueAttack(makeRescueCounterAttackSpawn(state, puller, pulled));
        appendStatusEventLog(logs, puller.id, pulled.id, "處決挪移");
        return;
    }

    --puller.rescue.forcePullProtectRemaining;
    constexpr int protectionFrames = 10;
    const int healed = restoreBattleHp(state, pulled, std::max(1, pulled.vitals.maxHp / 10));
    if (healed > 0)
    {
        BattleLogEvent log;
        log.type = BattleLogEventType::Heal;
        log.sourceUnitId = puller.id;
        log.targetUnitId = pulled.id;
        log.amount = healed;
        log.resourceId = BattleResourceSemanticId::HitPoints;
        log.segments = battleLogText("保護挪移", BattleLogTextTone::SkillName);
        logs.push_back(std::move(log));
    }
    appendTeleportVisual(*move, visuals);
    pulled.invincible += protectionFrames;
    appendStatusEventLog(logs, puller.id, pulled.id, "保護挪移");
    appendStatusEventLog(logs, puller.id, pulled.id,
        std::format("短暫無敵（{}）", BattleTerms::formatBattleSeconds(protectionFrames)));
}

}  // namespace

void applyRescueRepositionForDamage(
    BattleRuntimeState& state, const DamageEventData& hit, int hpAfterHit, BattleFrameContext& frame)
{
    const auto& before = hit.defenderBefore;
    const auto crossed = [&](int percent)
    {
        const auto threshold = std::int64_t{before.maxHp} * percent;
        return std::int64_t{before.hp} * 100 > threshold && std::int64_t{hpAfterHit} * 100 <= threshold;
    };
    if (crossed(25) && hit.attackerBefore)
    {
        const auto& attacker = state.units.require(hit.attackerBefore->id);
        if (attacker.alive && attacker.team != before.team)
            tryApplyRescue(state, BattleRescuePullMode::Protect, before.id, frame.output.logEvents, frame.output.visualEvents);
    }

    // Protection can move or heal the target out of execution range.
    if (state.rescue.executeUnattendedRadius <= 0.0 || !crossed(15)) return;
    const auto& current = state.units.require(before.id);
    if (std::int64_t{current.vitals.hp} * 100 <= std::int64_t{before.maxHp} * 15
        && rescueUnitUnattendedByTeam(state, current.motion.position, 1 - current.team))
        tryApplyRescue(state, BattleRescuePullMode::Execute, current.id, frame.output.logEvents, frame.output.visualEvents);
}

std::optional<BattleRescueTeleportDelta> applyOpeningRangedReposition(
    BattleRuntimeState& state, BattleFrameContext& frame, const EffectSourceBinding& binding)
{
    assert(binding.kind == EffectSourceKind::Combo);
    std::pmr::vector<int> enemies(&frame.memory);
    std::pmr::vector<int> members(&frame.memory);
    for (auto& record : state.units.inIdOrder())
    {
        if (!record.alive) continue;
        refreshMovementProfile(state, record);
        if (record.team != binding.sourceTeam)
        {
            if (record.style == CombatStyle::Ranged) enemies.push_back(record.id);
        }
        else if (record.cloneSourceUnitId < 0 && record.comboFacts.hasApplied(binding.sourceId))
        {
            members.push_back(record.id);
        }
    }
    if (enemies.empty() || members.empty()) return std::nullopt;
    const int enemyId = enemies[state.random.nextInt(static_cast<int>(enemies.size()))];
    while (!members.empty())
    {
        const int index = state.random.nextInt(static_cast<int>(members.size()));
        if (auto move = state.rescue.reposition.destination(state.units, enemyId, BattleRescuePullMode::Execute, members[index]))
        {
            state.units.setPosition(enemyId, move->destinationPosition, state.gridTransform);
            appendTeleportVisual(*move, frame.output.visualEvents);
            appendStatusEventLog(frame.output.logEvents, move->pullerUnitId, enemyId, "開場挪移");
            return move;
        }
        members.erase(members.begin() + index);
    }
    return std::nullopt;
}

}  // namespace KysChess::Battle::CoreDetail
