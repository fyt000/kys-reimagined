#include "BattleAreaEffectSystem.h"

#include "BattleCoreLogFormatting.h"
#include "BattleMath.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <utility>

namespace KysChess::Battle
{

Pointf BattleAreaEffect::center(const BattleRuntimeUnits& units) const
{
    if (fixedPosition) return *fixedPosition;
    return units.require(source.ownerUnitId).motion.position;
}

bool BattleAreaEffect::contains(const BattleRuntimeState& state, const BattleRuntimeUnit& unit) const
{
    if (!activeAt(state.movement.frame)) return false;

    const auto origin = center(state.units);
    const auto& grid = state.gridTransform;
    if (geometry.shape == AreaShape::GridSquare)
    {
        const auto centerCell = grid.toGrid(origin);
        const auto cell = grid.toGrid(unit.motion.position);
        const int halfSide = (geometry.squareSideTiles - 1) / 2;
        return std::abs(cell.x - centerCell.x) <= halfSide && std::abs(cell.y - centerCell.y) <= halfSide;
    }
    // Measure both distances in the same fixed-point representation, including the boundary.
    auto edge = origin;
    edge.x += static_cast<float>(geometry.radiusTiles * grid.tileWidth);
    return battleDistanceSquared2d(unit.motion.position, origin) <= battleDistanceSquared2d(origin, edge);
}

int createArea(BattleRuntimeState& state, BattleAreaEffect area, std::vector<BattleLogEvent>* logs)
{
    assert(area.source.ownerUnitId >= 0 && area.source.sourceTeam >= 0);
    assert(area.createdFrame >= 0 && area.expiresFrameExclusive > area.createdFrame);
    assert(!area.modifiers.empty());
    const auto& geometry = area.geometry;
    assert((geometry.shape == AreaShape::Circle && geometry.radiusTiles > 0 && !geometry.squareSideTiles)
        || (geometry.shape == AreaShape::GridSquare && !geometry.radiusTiles && geometry.squareSideTiles % 2 == 1));

    auto& areas = state.areas;
    const auto frame = area.createdFrame;
    const auto log = [&](const BattleAreaEffect& zone, BattleAreaChange change)
    {
        if (logs) CoreDetail::appendAreaLog(state, *logs, zone, change, frame);
    };
    if (area.merge != AreaMergePolicy::Independent)
    {
        const auto match = std::ranges::find_if(areas.active, [&](const BattleAreaEffect& existing)
        {
            return existing.merge == area.merge && existing.source.sameBinding(area.source)
                && existing.ruleId == area.ruleId && existing.targetTeamDomain == area.targetTeamDomain;
        });
        if (match != areas.active.end())
        {
            if (area.merge == AreaMergePolicy::RefreshSameSource)
            {
                area.id = match->id;
                area.createdFrame = match->createdFrame;
                *match = std::move(area);
                log(*match, BattleAreaChange::Refreshed);
                return match->id;
            }
            log(*match, BattleAreaChange::Replaced);
            areas.active.erase(match);
        }
    }
    area.id = areas.nextAreaId++;
    log(area, BattleAreaChange::Created);
    return areas.active.emplace_back(std::move(area)).id;
}

void removeExpiredAreas(BattleRuntimeState& state, int frame, std::vector<BattleLogEvent>& logs)
{
    std::erase_if(state.areas.active, [&](const BattleAreaEffect& area)
    {
        if (area.expiresFrameExclusive > frame) return false;
        CoreDetail::appendAreaLog(state, logs, area, BattleAreaChange::Expired, frame);
        return true;
    });
}

void removeAreasForSourceDeath(BattleRuntimeState& state, int sourceUnitId, std::vector<BattleLogEvent>& logs)
{
    std::erase_if(state.areas.active, [&](const BattleAreaEffect& area)
    {
        if (area.source.ownerUnitId != sourceUnitId || area.sourceDeath != AreaSourceDeathPolicy::RemoveImmediately)
            return false;
        CoreDetail::appendAreaLog(state, logs, area, BattleAreaChange::SourceDied, state.movement.frame);
        return true;
    });
}

namespace
{

// Each query folds just the relevant modifiers. No temporary areas, copies or sorting.
template<class Visit>
void visitAreaModifiers(const BattleRuntimeState& state, int unitId, AreaModifierKind kind, Visit visit)
{
    if (state.areas.active.empty()) return;
    const auto& unit = state.units.require(unitId);
    for (const auto& area : state.areas.active)
    {
        if (!area.contains(state, unit)) continue;
        const bool ally = unit.team == area.source.sourceTeam;
        for (const auto& modifier : area.modifiers)
        {
            if (modifier.kind != kind) continue;
            if (modifier.relation == EffectTeamFilter::Ally && !ally) continue;
            if (modifier.relation == EffectTeamFilter::Enemy && ally) continue;
            visit(modifier, area);
        }
    }
}

}  // namespace

int areaAttributeDelta(const BattleRuntimeState& state, int unitId, BattleAttribute attribute)
{
    int additive{};
    int strongest{};
    visitAreaModifiers(state, unitId, AreaModifierKind::Attribute, [&](const AreaModifier& modifier, const auto&)
    {
        if (modifier.attribute != attribute) return;
        const int amount = modifier.amount.flat;
        if (modifier.overlap == AreaOverlapPolicy::Add) additive += amount;
        else if (std::pair{std::abs(amount), amount} > std::pair{std::abs(strongest), strongest}) strongest = amount;
    });
    return additive + strongest;
}

int areaOutgoingDamagePctDelta(const BattleRuntimeState& state, int sourceUnitId, BattleDamageKind kind)
{
    if (sourceUnitId == OptionalDamageAttackerUnitId) return 0;
    int additive{};
    int all{};
    int specific{};
    visitAreaModifiers(state, sourceUnitId, AreaModifierKind::OutgoingDamage, [&](const AreaModifier& modifier, const auto&)
    {
        if (!matchesDamageChannel(modifier.damageChannel, battleDamageChannel(kind))) return;
        int& strongest = modifier.damageChannel == DamageChannel::All ? all : specific;
        if (modifier.overlap == AreaOverlapPolicy::Add) additive += modifier.percent;
        else if (std::abs(modifier.percent) > std::abs(strongest)) strongest = modifier.percent;
    });
    return additive + all + specific;
}

std::optional<BattleAreaDamageRedirect> areaDamageRedirect(const BattleRuntimeState& state, int unitId)
{
    std::optional<BattleAreaDamageRedirect> result;
    visitAreaModifiers(state, unitId, AreaModifierKind::DamageRedirect, [&](const AreaModifier& modifier, const auto& area)
    {
        const auto& guardian = state.units.require(area.source.ownerUnitId);
        if (!guardian.alive || guardian.id == unitId || guardian.team != state.units.require(unitId).team) return;
        if (!result || modifier.percent > result->reductionPct)
            result = BattleAreaDamageRedirect{guardian.id, modifier.percent};
    });
    return result;
}

BattleAreaAttackSpawnModifiers areaAttackSpawnModifiers(const BattleRuntimeState& state, int sourceUnitId)
{
    BattleAreaAttackSpawnModifiers result;
    int additive{};
    visitAreaModifiers(state, sourceUnitId, AreaModifierKind::AttackSpawn, [&](const AreaModifier& modifier, const auto&)
    {
        if (modifier.tracking && (!result.tracking || !*modifier.tracking)) result.tracking = modifier.tracking;
        if (!modifier.speedPct) return;

        const int delta = *modifier.speedPct - 100;
        if (modifier.speedOverlap == AreaOverlapPolicy::Add)
        {
            additive += delta;
            if (!result.speedPct) result.speedPct = 100;
        }
        else if (!result.speedPct || std::abs(delta) > std::abs(*result.speedPct - 100))
            result.speedPct = modifier.speedPct;
    });
    if (result.speedPct) *result.speedPct += additive;
    return result;
}

bool areaBlocksForcedMovement(const BattleRuntimeState& state, int targetUnitId, ForceMoveDirection direction)
{
    bool blocked{};
    visitAreaModifiers(state, targetUnitId, AreaModifierKind::ForcedMoveImmunity, [&](const AreaModifier& modifier, const auto&)
    {
        if (!modifier.blockedDirection || *modifier.blockedDirection == direction) blocked = true;
    });
    return blocked;
}

}  // namespace KysChess::Battle
