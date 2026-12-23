#include "BattleStatusVfx.h"
#include "ChessBattleEffectSemantics.h"
#include "battle/BattleRuntimeUnitRecord.h"

#include <algorithm>
#include <cassert>
#include <utility>

using namespace KysChess;
using namespace KysChess::Battle;

BattleStatusVfxUnit snapshotBattleStatusVfx(const BattleRuntimeUnitRecord& record)
{
    BattleStatusVfxUnit result;
    result.unitId = record.id;
    result.alive = record.alive;
    result.shield = record.shield;
    result.statusShield = record.status.statusShield;
    result.controlShield = record.status.controlShield;
    for (const auto& status : record.status.statuses)
    {
        if (status.kind == BattleStatusKind::NextAttackCritical) continue;
        if (status.kind == BattleStatusKind::Ice)
        {
            result.ice = BattleFrost{record.motion.position, status.maximumFrames - status.remainingFrames};
            continue;
        }
        const auto quantity = statusCatalogEntry(status.kind).quantity;
        auto& count = result.marks[static_cast<size_t>(status.kind)];
        if (quantity == StatusQuantityModel::None) count = 1;
        else count += status.stacks;
    }
    return result;
}

void BattleStatusVfx::clear()
{
    units_.clear();
    frame_ = -1;
}

void BattleStatusVfx::advanceTo(int frame)
{
    assert(frame >= frame_);
    const int elapsed = frame - frame_;
    frame_ = frame;
    for (auto& [id, unit] : units_)
    {
        if (auto& ice = unit.release)
        {
            ice->released += elapsed;
            if (ice->released >= (ice->shattered ? BattleFrost::BreakFrames : BattleFrost::MeltFrames))
                ice.reset();
        }
        for (auto& active : unit.pulses)
            if (active && frame_ - active->start >= appearance(active->clip).durationFrames) active.reset();
    }
}

const BattleFrost* BattleStatusVfx::frost(int unitId) const
{
    const auto it = units_.find(unitId);
    if (it == units_.end() || !it->second.current.alive) return nullptr;
    const auto& unit = it->second;
    const auto& ice = unit.current.ice ? unit.current.ice : unit.release;
    return ice ? &*ice : nullptr;
}

BattleStatusVfx::Appearance BattleStatusVfx::appearance(BattleCommonVfx clip)
{
    switch (clip)
    {
    case BattleCommonVfx::StatusApplied: return {{0, -36}, .78f, 0, 3, 12, 18};
    case BattleCommonVfx::StatusTick: return {{0, -36}, .60f, 0, 1, 8, 24};
    case BattleCommonVfx::StatusRemoved: return {{0, -36}, .70f, 0, 0, 10, 12};
    case BattleCommonVfx::StatusBreak: return {{0, -36}, .90f, 0, 5, 12, 8};
    case BattleCommonVfx::StatusGuard: return {{0, -36}, .90f, 1, 4, 14, 12};
    case BattleCommonVfx::CueHeal: return {{0, -24}, .76f, 3, 1, 22, 4};
    case BattleCommonVfx::CueCleanse: return {{0, -36}, 1.0f, 1, 7, 16, 8};
    case BattleCommonVfx::StatusMana: return {{0, -32}, .72f, 2, 1, 10, 24};
    case BattleCommonVfx::CuePositive: return {{}, .85f, 1, 1, 12, 30};
    case BattleCommonVfx::CueSword: return {{}, .90f, 1, 4, 14, 18};
    case BattleCommonVfx::CueGuardian: return {{0, -36}, 1.0f, 1, 6, 16, 12};
    case BattleCommonVfx::CueFire: return {{0, -36}, .90f, 1, 2, 12, 24};
    default: std::unreachable();
    }
}

bool BattleStatusVfx::handlesRoleEffect(const BattleVisualEvent& event)
{
    return event.type == BattleVisualEventType::RoleEffect
        && event.roleEffectType != BattleRoleEffectType::Standard && event.commonVfx.has_value();
}

void BattleStatusVfx::pulse(Unit& unit, BattleCommonVfx clip)
{
    const auto style = appearance(clip);
    auto& active = unit.pulses[style.channel];
    auto& nextAllowed = unit.nextAllowedFrames[static_cast<size_t>(clip)];
    if (frame_ < nextAllowed) return;
    // Merge same-category cues within one full animation instead of restarting at frame zero; higher-priority cues replace lower ones.
    if (active && appearance(active->clip).priority >= style.priority) return;
    active = Pulse{clip, frame_};
    nextAllowed = frame_ + style.durationFrames + style.repeatDelayFrames;
}

void BattleStatusVfx::synchronize(int frame, std::span<const BattleStatusVfxUnit> snapshots,
    std::span<const BattleLogEvent> events, std::span<const BattleVisualEvent> visualEvents)
{
    if (frame == frame_) return;
    assert(frame > frame_);
    advanceTo(frame);
    for (const auto& snapshot : snapshots)
    {
        const auto [it, inserted] = units_.try_emplace(snapshot.unitId);
        auto& unit = it->second;
        if (!inserted && snapshot.alive)
        {
            for (size_t i = 0; i < snapshot.marks.size(); ++i)
            {
                const auto kind = static_cast<BattleStatusKind>(i);
                if (snapshot.marks[i] > unit.current.marks[i])
                    pulse(unit, statusCatalogEntry(kind).negative() ? BattleCommonVfx::StatusApplied
                        : kind == BattleStatusKind::SwordGuard ? BattleCommonVfx::CueSword : BattleCommonVfx::CuePositive);
                if (snapshot.marks[i] == 0 && unit.current.marks[i] > 0
                    && statusCatalogEntry(kind).negative()) pulse(unit, BattleCommonVfx::StatusRemoved);
            }
            if (snapshot.shield > unit.current.shield || snapshot.statusShield > unit.current.statusShield
                || snapshot.controlShield > unit.current.controlShield) pulse(unit, BattleCommonVfx::StatusGuard);
            if (unit.current.shield > 0 && snapshot.shield == 0) pulse(unit, BattleCommonVfx::StatusBreak);
            // Blocks and misses reuse existing hit presentation rather than stacking a large barrier on every charge spent.
        }
        // A missing status melts in place. Only a natural expiry carries a fracture event.
        if (!snapshot.alive || snapshot.ice) unit.release.reset();
        else if (unit.current.ice)
        {
            unit.release = unit.current.ice;
            unit.release->released = 0;
        }
        unit.current = snapshot;
        if (!snapshot.alive) unit.pulses = {};
    }
    for (const auto& event : events)
    {
        const auto it = units_.find(event.targetUnitId);
        if (it == units_.end() || !it->second.current.alive) continue;
        auto& unit = it->second;
        if (event.type == BattleLogEventType::Heal && event.amount > 0)
            pulse(unit, event.resourceId == BattleResourceSemanticId::MagicPoints ? BattleCommonVfx::StatusMana : BattleCommonVfx::CueHeal);
        else if (event.statusId == BattleStatusSemanticId::Revived) pulse(unit, BattleCommonVfx::CueHeal);
        if (event.type == BattleLogEventType::Damage && event.amount > 0)
        {
            if (event.damageKind == BattleDamageKind::Poison || event.damageKind == BattleDamageKind::Bleed)
                pulse(unit, BattleCommonVfx::StatusTick);
        }
        if (event.statusId == BattleStatusSemanticId::StatusRemoved) pulse(unit, BattleCommonVfx::CueCleanse);
        if (event.resourceId == BattleResourceSemanticId::MagicPoints && event.newAmount > event.previousAmount
            && event.statusId == BattleStatusSemanticId::ResourceChanged) pulse(unit, BattleCommonVfx::StatusMana);
    }
    for (const auto& event : visualEvents)
    {
        if (event.type == BattleVisualEventType::FrostBreak)
        {
            auto& unit = units_.at(event.targetUnitId);
            if (unit.release)
            {
                unit.release->origin = event.position;
                unit.release->shattered = true;
                unit.release->spreadRadius = event.frostSpreadRadius;
            }
            continue;
        }
        if (!handlesRoleEffect(event)) continue;
        const auto it = units_.find(event.targetUnitId);
        assert(it != units_.end());
        if (it->second.current.alive) pulse(it->second, *event.commonVfx);
    }
}

std::pmr::vector<BattleVfxSprite> BattleStatusVfx::sprites(int unitId, std::pmr::memory_resource* memory) const
{
    std::pmr::vector<BattleVfxSprite> out(memory);
    const auto it = units_.find(unitId);
    if (it == units_.end() || !it->second.current.alive) return out;
    const auto& unit = it->second;
    const Pulse* primary{};
    for (size_t channel = 0; channel < 3; ++channel)
        if (const auto& active = unit.pulses[channel]; active
            && (!primary || appearance(active->clip).priority > appearance(primary->clip).priority))
            primary = &*active;
    for (const auto* active : {primary, unit.pulses[3] ? &*unit.pulses[3] : nullptr})
    {
        if (!active) continue;
        const int age = frame_ - active->start;
        const auto style = appearance(active->clip);
        // Hold full brightness until the final four frames; anchor over the unit body rather than floating above the head.
        Pointf offset = style.offset;
        float fade = std::min(1.0f, (style.durationFrames - age) / 4.0f);
        if (active->clip == BattleCommonVfx::CueHeal)
        {
            // Rise gently from feet upward through the character's torso without double-fading the baked tail.
            const float progress = static_cast<float>(age) / static_cast<float>(std::max(1, style.durationFrames));
            offset.y -= progress * 14.0f;
            fade = std::min(1.0f, (style.durationFrames - age) / 3.0f);
        }
        out.push_back({active->clip, age, offset, style.scale, fade, style.durationFrames});
    }
    return out;
}
