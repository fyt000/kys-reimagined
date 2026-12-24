#include "BattleProjectileEvents.h"

#include "BattleLogSegments.h"
#include "BattleOperation.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <utility>

namespace KysChess::Battle
{
namespace
{

BattleVisualEvent& addProjectile(BattlePresentationFrame& output, const BattleAttackInstance& attack,
    const BattleAttackTagConfig& tags)
{
    const auto& payload = attack.state;
    auto& visual = output.visualEvents.emplace_back();
    visual.frame = output.frame;
    visual.effectId = attack.id;
    visual.sourceUnitId = payload.attackSourceUnitId;
    visual.targetUnitId = payload.preferredTargetUnitId;
    visual.durationFrames = payload.totalFrame;
    visual.visualEffectId = payload.visualEffectId;
    visual.commonVfx = payload.commonVfx;
    visual.skillId = payload.skillId;
    visual.skillMagicType = payload.skillMagicType;
    if (attack.provenance.cast.origin == CastOriginKind::AssistedAttack
        && attack.provenance.origin == BattleAttackOriginKind::CastDerived)
        visual.jointCasterId = payload.jointCasterId;
    visual.position = payload.position;
    visual.velocity = payload.velocity;
    visual.operationKind = toPresentationOperationKind(payload.operationType);
    visual.through = payload.through;
    visual.ultimateCast = attack.provenance.cast.ultimate;
    if (payload.sharedMeleeSplashCount > 0) visual.meleeSplashRadius = float(tags.melee.splashRadius);
    visual.fanSlope = tags.fan.slope;
    visual.attackForm = payload.attackForm;
    visual.travelOrigin = payload.travelOrigin;
    visual.travelTarget = payload.position + payload.velocity * float(std::max(0, payload.totalFrame - attack.frame));
    return visual;
}

enum class StopReason { TargetLost, ChainTargetLost, ChainEnded, ChainNoTargetInRange, Invincible };

struct StopLog
{
    int unitId;
    StopReason reason;
    int count = 1;

    std::string text() const
    {
        switch (reason)
        {
        case StopReason::TargetLost: return std::format("彈道停止：{}枚目標遺失", count);
        case StopReason::ChainTargetLost: return std::format("連鎖彈道停止：{}枚原目標失效", count);
        case StopReason::ChainEnded: return std::format("連鎖彈道停止：{}枚已達最後一跳", count);
        case StopReason::ChainNoTargetInRange: return std::format("連鎖彈道停止：{}枚搜尋範圍內無可連鎖目標", count);
        case StopReason::Invincible: return std::format("彈道命中無敵：{}枚傷害忽略", count);
        }
        std::unreachable();
    }
};

}  // namespace

void appendProjectileEvents(const BattleAttackEvent& event, const BattleAttackState& world,
    BattlePresentationFrame& output)
{
    const auto& attack = world.active[event.attackIndex];
    const auto& payload = attack.state;
    auto& gameplay = output.gameplayEvents.emplace_back();
    gameplay.frame = output.frame;
    gameplay.effectId = attack.id;
    gameplay.sourceUnitId = payload.attackSourceUnitId;
    gameplay.targetUnitId = event.unitId;
    gameplay.position = event.position;
    gameplay.skillId = payload.skillId;
    if (event.type == BattleAttackEventType::BlockedByInvincible)
    {
        gameplay.type = BattleGameplayEventType::StatusApplied;
        gameplay.text = "彈道命中無敵：傷害忽略";
        return;
    }
    if (event.type == BattleAttackEventType::Missed)
    {
        gameplay.type = BattleGameplayEventType::AttackMissed;
        if (payload.through) return;
    }

    auto& visual = addProjectile(output, attack, world.tagConfig);
    switch (event.type)
    {
    case BattleAttackEventType::AttackSpawned:
        gameplay.type = BattleGameplayEventType::AttackSpawned;
        visual.type = BattleVisualEventType::ProjectileSpawned;
        visual.position = event.position;
        visual.velocity = event.velocity;
        if (payload.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile
            && attack.provenance.origin == BattleAttackOriginKind::FollowUp)
            visual.launch = BattleProjectileLaunch::FollowUp;
        if (payload.castSubrequestKind == BattleAttackCastSubrequestKind::DualWieldFollowUp)
        {
            assert(payload.roleAttackEchoActType >= 0);
            auto& echo = output.visualEvents.emplace_back();
            echo.type = BattleVisualEventType::RoleAttackEcho;
            echo.frame = output.frame;
            echo.sourceUnitId = payload.attackSourceUnitId;
            echo.targetUnitId = event.unitId;
            echo.animationActType = payload.roleAttackEchoActType;
        }
        break;
    case BattleAttackEventType::Moved:
        gameplay.type = BattleGameplayEventType::ProjectileMoved;
        visual.type = BattleVisualEventType::ProjectileMoved;
        break;
    case BattleAttackEventType::Hit:
        gameplay.type = BattleGameplayEventType::ProjectileHit;
        visual.type = BattleVisualEventType::ProjectileHit;
        visual.targetUnitId = event.unitId;
        visual.position = event.projectileContact.value_or(event.position);
        visual.impactEffectSoundId = payload.skillEffectId;
        visual.impactUnitShake = 5;
        if (!payload.isScriptedImpact())
        {
            if (visual.ultimateCast)
            {
                visual.impactSceneShake = 10;
                visual.impactUnitShake = 10;
            }
            visual.impactRumble = payload.operationType != BattleOperationType::None;
        }
        break;
    case BattleAttackEventType::Missed:
        visual.type = BattleVisualEventType::ProjectileExpired;
        break;
    case BattleAttackEventType::Expired:
    case BattleAttackEventType::ChainEnded:
    case BattleAttackEventType::ChainNoTargetInRange:
        gameplay.type = BattleGameplayEventType::ProjectileExpired;
        visual.type = BattleVisualEventType::ProjectileExpired;
        if (event.type != BattleAttackEventType::Expired) visual.targetUnitId = event.unitId;
        break;
    case BattleAttackEventType::ProjectileCleared:
        gameplay.type = BattleGameplayEventType::ProjectileCleared;
        visual.type = BattleVisualEventType::ProjectileCleared;
        if (attack.ringIntercept)
        {
            gameplay.position = visual.position = *attack.ringIntercept;
            visual.fixedWorldPosition = true;
        }
        break;
    case BattleAttackEventType::TargetLost:
        gameplay.type = BattleGameplayEventType::ProjectileTargetLost;
        visual.type = BattleVisualEventType::ProjectileTargetLost;
        visual.targetUnitId = event.unitId;
        break;
    case BattleAttackEventType::Bounce:
    {
        const auto& next = world.active[event.bounceIndex];
        gameplay.type = BattleGameplayEventType::AttackSpawned;
        gameplay.effectId = next.id;
        gameplay.position = next.state.position;
        visual.type = BattleVisualEventType::ProjectileBounced;
        visual.targetUnitId = event.unitId;
        visual.amount = next.id;
        auto& hop = addProjectile(output, next, world.tagConfig);
        hop.type = BattleVisualEventType::ProjectileSpawned;
        hop.launch = BattleProjectileLaunch::Bounce;
        break;
    }
    case BattleAttackEventType::BlockedByInvincible: std::unreachable();
    }
}

void appendProjectileStatusLogEvents(const BattleAttackState& world,
    const std::pmr::vector<BattleAttackEvent>& events, std::vector<BattleLogEvent>& logs, bool chains)
{
    std::pmr::vector<StopLog> stops(events.get_allocator().resource());
    std::pmr::vector<StopLog> blocks(events.get_allocator().resource());
    const auto add = [&](int unitId, StopReason reason)
    {
        auto& groups = reason == StopReason::Invincible ? blocks : stops;
        const auto group = std::ranges::find_if(groups, [&](const StopLog& entry)
        {
            return entry.unitId == unitId && entry.reason == reason;
        });
        if (group == groups.end()) groups.push_back({unitId, reason});
        else ++group->count;
    };
    for (const auto& event : events)
    {
        const auto& attack = world.active[event.attackIndex];
        const int source = attack.state.attackSourceUnitId;
        if (chains)
        {
            if (event.type == BattleAttackEventType::ChainEnded) add(source, StopReason::ChainEnded);
            if (event.type == BattleAttackEventType::ChainNoTargetInRange) add(source, StopReason::ChainNoTargetInRange);
        }
        else if (event.type == BattleAttackEventType::TargetLost)
            add(source, attack.provenance.parentAttackId ? StopReason::ChainTargetLost : StopReason::TargetLost);
        else if (event.type == BattleAttackEventType::BlockedByInvincible)
            add(event.unitId, StopReason::Invincible);
    }

    // Stop messages come first, then the targets whose invincibility blocked a shot.
    for (const auto* groups : {&stops, &blocks})
    {
        for (const auto& entry : *groups)
        {
            auto& log = logs.emplace_back();
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = entry.unitId;
            if (entry.reason == StopReason::Invincible) log.perspective = BattleLogPerspective::SourceOnly;
            log.segments = battleLogText(entry.text(), BattleLogTextTone::SkillName);
        }
    }
}

}  // namespace KysChess::Battle
