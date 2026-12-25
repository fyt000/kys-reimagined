#include "BattleSynergies.h"
#include "../ChessSynergyRules.h"

#include "BattleCoreDamage.h"
#include "BattleMath.h"
#include "BattleRuntimeEffects.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace KysChess::Battle::CoreDetail
{

std::vector<int> lowestHealth(const BattleRuntimeState& state, int team, int limit, int excluded, int requiredCombo)
{
    std::vector<int> ids;
    for (const auto& unit : state.units.live())
        if (unit.team == team && unit.id != excluded && (requiredCombo < 0 || unit.comboFacts.hasApplied(requiredCombo)))
            ids.push_back(unit.id);
    std::ranges::sort(ids, [&](int lhs, int rhs)
    {
        const auto& a = state.units.require(lhs).vitals;
        const auto& b = state.units.require(rhs).vitals;
        const auto l = std::int64_t{a.hp} * b.maxHp;
        const auto r = std::int64_t{b.hp} * a.maxHp;
        return l == r ? lhs < rhs : l < r;
    });
    if (ids.size() > static_cast<size_t>(limit)) ids.resize(limit);
    return ids;
}

namespace
{

EffectSourceBinding sourceOf(const BattleRuntimeUnitRecord& owner, int combo)
{
    return {.kind = EffectSourceKind::Combo, .sourceId = combo, .ownerUnitId = owner.id, .sourceTeam = owner.team};
}

void apply(BattleRuntimeState& state, BattleFrameContext& frame, const EffectSourceBinding& source,
    int target, EffectCommandValue action, int at = -1)
{
    reduceEffectCommand(state, {.metadata = {.binding = source, .event = EffectEvent::AttackCommitted,
        .targetUnitId = target, .eventSourceUnitId = source.ownerUnitId}, .value = std::move(action),
        .execution = {.frame = at < 0 ? state.movement.frame : at}}, &frame);
}

void effectDamage(BattleRuntimeState& state, BattleFrameContext& frame, const EffectSourceBinding& source,
    int target, int amount, const char* label)
{
    if (amount <= 0) return;
    apply(state, frame, source, target, DealDamageEffectCommand{.amount = amount, .kind = BattleDamageKind::Effect});
    auto& presentation = state.pending.damage.back().presentation;
    presentation.damageSource = source;
    presentation.skillName = label;
    presentation.number = BattleDamagePresentation::Number::Normal;
}

void ensemble(BattleRuntimeState& state, BattleFrameContext& frame, const BattleRuntimeUnitRecord& actor, bool automatic)
{
    const int tier = actor.synergy.ensembleTier;
    const auto source = sourceOf(actor, actor.synergy.ensembleComboId);
    auto& beats = state.teamSynergies[actor.team].beats;
    const bool chorus = ++beats == SynergyRules::ensembleInterval;
    if (chorus) beats = 0;
    const bool harmony = !automatic && state.random.combatChance(25, actor.damage.luckChancePct());
    if (!harmony && !chorus) return;
    if (harmony) appendStatusEventLog(frame.output.logEvents, actor.id, actor.id, "全隊回內");
    if (chorus) appendStatusEventLog(frame.output.logEvents, actor.id, actor.id, "合奏");
    for (const auto& unit : state.units.live())
    {
        if (unit.team != actor.team)
        {
            if (chorus) effectDamage(state, frame, source, unit.id, unit.vitals.hp / 50, "合奏");
            continue;
        }
        if (harmony)
            apply(state, frame, source, unit.id, ChangeResourceEffectCommand{.resource = BattleResource::Mp,
                .amount = SynergyRules::ensembleMp(tier), .kind = ResourceChangeKind::Restore});
        if (chorus && tier >= 4)
            apply(state, frame, source, unit.id, ChangeResourceEffectCommand{.resource = BattleResource::Shield,
                .amount = 50, .kind = ResourceChangeKind::RefreshToAtLeast});
    }
    if (chorus && tier == 6)
        for (int id : lowestHealth(state, actor.team, 2))
        {
            apply(state, frame, source, id, ChangeResourceEffectCommand{.resource = BattleResource::ActiveCooldown,
                .amount = state.units.require(id).animation.cooldown, .kind = ResourceChangeKind::Remove});
            apply(state, frame, source, id, RemoveStatusAction{.negativeOnly = true, .count = 1});
        }
}

double windExtension(const BattleGridTransform& grid, Pointf target, Pointf direction)
{
    // In grid space each axis spans half a tile beyond the outermost cell centres.
    const double tile = grid.tileWidth;
    const double x = target.x - grid.coordCount * tile;
    const double farEdge = (2 * grid.coordCount - 1) * tile;
    double extension = SynergyRules::windExtensionUnits;
    for (int sign : {-1, 1})
    {
        const double position = target.y + sign * x;
        const double rate = direction.y + sign * direction.x;
        if (rate > 0) extension = std::min(extension, (farEdge - position) / rate);
        if (rate < 0) extension = std::min(extension, (-tile - position) / rate);
    }
    return std::max(0.0, extension);
}

void addChill(BattleRuntimeState& state, BattleFrameContext& frame, const EffectSourceBinding& source,
    int tier, BattleRuntimeUnitRecord& target, int at)
{
    auto& facts = target.synergy;
    if (!target.alive || at < facts.chillReadyFrame) return;
    const auto frost = SynergyRules::frost(tier);
    if (++facts.chill < frost.layers)
    {
        appendStatusEventLog(frame.output.logEvents, source.ownerUnitId, target.id, std::format("寒氣{}層", facts.chill));
        return;
    }
    facts.chill = 0;
    facts.chillReadyFrame = at + frost.cooldownFrames;
    apply(state, frame, source, target.id, ApplyStatusAction{
        .status = BattleStatusKind::Ice, .durationFrames = frost.iceFrames, .synergyTier = tier}, at);
    const int damage = static_cast<int>(std::int64_t{target.vitals.maxHp} * frost.damagePerThousand / 1000);
    effectDamage(state, frame, source, target.id, std::min(damage, frost.damageCap), "玄陰寒勁");
}

}

void tickSynergies(BattleRuntimeState& state, BattleFrameContext& frame, int upcomingFrame)
{
    struct Thaw
    {
        int target;
        EffectSourceBinding source;
        int tier;
    };
    std::vector<Thaw> thaw;
    for (auto& unit : state.units.inIdOrder())
    {
        if (!unit.alive) continue;
        const auto* ice = unit.status.find(BattleStatusKind::Ice);
        if (ice && ice->remainingFrames == 1)
            thaw.emplace_back(unit.id, ice->source.binding, ice->synergyTier);
    }
    BattleStatusSystem::tick(state.units);
    // Spread after every timer has advanced. A new freeze must keep its full duration.
    for (const auto& [id, source, tier] : thaw)
    {
        const int ownerId = source.ownerUnitId;
        const auto& center = state.units.require(id);
        const double radius = SynergyRules::frost(tier).spreadRadiusUnits;
        frame.output.visualEvents.push_back({.type = BattleVisualEventType::FrostBreak,
            .sourceUnitId = ownerId, .targetUnitId = id, .position = center.motion.position,
            .frostSpreadRadius = static_cast<float>(radius)});
        if (!radius) continue;
        appendStatusEventLog(frame.output.logEvents, ownerId, id, "寒氣散發");
        for (auto& unit : state.units.inIdOrder())
        {
            if (!unit.alive || unit.team != center.team || unit.id == id || unit.invincible > 0) continue;
            if (battleWithinRadius(unit.motion.position, center.motion.position, radius))
                addChill(state, frame, source, tier, unit, upcomingFrame);
        }
    }
}

void releaseSynergies(BattleRuntimeState& state, BattleFrameContext& frame, const BattleCastInput& input,
    const BattleCastProvenance& cast, bool automatic, int target, Pointf origin)
{
    assert(cast.natural());
    auto& actor = input.unit;
    auto& facts = actor.synergy;
    auto& release = state.effectIntegration.casts.at(cast.castId);
    release.originalTargetUnitId = target;
    if (facts.yinTier)
    {
        if (cast.ultimate)
        {
            facts.upperVolume = !facts.upperVolume;
            const auto yin = SynergyRules::nineYin(facts.yinTier);
            for (auto& unit : state.units.live())
                if (unit.id == actor.id || (yin.share && unit.team == actor.team && unit.synergy.yinTier))
                    unit.synergy.combinedUntil = state.movement.frame + yin.combinedFrames;
            appendStatusEventLog(frame.output.logEvents, actor.id, actor.id, "兩卷同時生效");
        }
        release.lowerVolume = !facts.upperVolume || facts.combined(state.movement.frame);
    }
    if (facts.windTier && ++facts.windReleases % SynergyRules::windInterval(facts.windTier) == 0)
    {
        release.windReady = true;
        release.windDamage = effectAndAreaAdjustedSpeed(state, actor.id, actor.stats.speed) * 3 / 10;
        release.releasePosition = origin;
        release.releaseFacing = state.units.require(target).motion.position - origin;
        release.releaseFacing.z = 0;
        if (release.releaseFacing.norm() <= 0.01) release.releaseFacing = actor.motion.facing;
    }
    if (const auto* wound = actor.status.find(BattleStatusKind::InternalInjury))
    {
        const auto source = wound->source.binding;
        const auto yin = SynergyRules::nineYin(wound->synergyTier);
        actor.status.clear(BattleStatusKind::InternalInjury);
        const int amount = std::max(yin.minimumDamage, input.skill.magicPower * yin.injuryPct / 100);
        effectDamage(state, frame, source, actor.id, amount, "內傷反噬");
        appendStatusEventLog(frame.output.logEvents, source.ownerUnitId, actor.id, "反噬");
    }
    if (facts.ensembleTier) ensemble(state, frame, actor, automatic);
}

bool avoidsCollateral(BattleRuntimeState& state, BattleFrameContext& frame, const BattleAttackHit& hit, int target)
{
    const auto& victim = state.units.require(target);
    const auto& payload = hit.payload;
    if (!victim.synergy.escape || payload.primaryTargetUnitId < 0 || target == payload.primaryTargetUnitId
        || std::int64_t{victim.vitals.hp} * 2 > victim.vitals.maxHp || !isStrikeDamage(payload.damageKind)
        || hit.provenance.cast.origin == CastOriginKind::Reflection
        || payload.isScriptedImpact() || victim.team == state.units.require(payload.attackSourceUnitId).team)
        return false;
    appendStatusEventLog(frame.output.logEvents, payload.attackSourceUnitId, target, "避禍");
    return true;
}

std::optional<BattleContactEffects> qualifyContact(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAttackHit& hit)
{
    const auto& attack = hit.provenance;
    auto& victim = state.units.require(hit.unitId);
    if (!attack.mainHit || victim.invincible > 0 || hit.payload.isScriptedImpact()
        || !isStrikeDamage(hit.payload.damageKind)
        || !attack.cast.natural())
        return {};
    const auto found = state.effectIntegration.casts.find(attack.cast.castId);
    if (found == state.effectIntegration.casts.end()) return {};
    auto& release = found->second;
    const auto& owner = state.units.require(attack.cast.sourceUnitId);
    if (release.lowerVolume && !victim.status.has(BattleStatusKind::InternalInjury))
    {
        release.lowerVolume = false;
        apply(state, frame, sourceOf(owner, owner.synergy.yinComboId), victim.id,
            ApplyStatusAction{.status = BattleStatusKind::InternalInjury, .synergyTier = owner.synergy.yinTier});
    }

    BattleContactEffects effects;
    if (owner.synergy.frostTier && !std::ranges::contains(release.chilledTargets, victim.id))
    {
        release.chilledTargets.push_back(victim.id);
        effects.chill = true;
    }
    if (release.windReady && attack.rootAttack && victim.id == release.originalTargetUnitId)
    {
        release.windReady = false;
        effects.windDamage = release.windDamage;
        effects.windEnd = release.releasePosition;
        auto direction = victim.motion.position - effects.windEnd;
        direction.z = 0;
        const double length = direction.norm();
        if (length < 0.01) direction = release.releaseFacing;
        if (direction.norm() < 0.01) direction = {1, 0, 0};
        direction.normTo(1.0f);
        const double reach = length + windExtension(state.gridTransform, victim.motion.position, direction);
        effects.windStart = effects.windEnd + direction * reach;
        for (const auto& enemy : state.units.enemiesOf(owner.team))
        {
            const auto offset = enemy.motion.position - effects.windEnd;
            const double along = offset.x * direction.x + offset.y * direction.y;
            const double side = offset.x * direction.y - offset.y * direction.x;
            if (along >= -0.001 && along <= reach + 0.001 && std::abs(side) <= SynergyRules::windHalfWidthUnits + 0.001)
                effects.windTargets.push_back(enemy.id);
        }
    }
    if (!effects.chill && !effects.windDamage) return {};
    return effects;
}

void settleContact(BattleRuntimeState& state, BattleFrameContext& frame, int source, int target,
    const BattleContactEffects& effects)
{
    const auto& owner = state.units.require(source);
    if (effects.chill)
        addChill(state, frame, sourceOf(owner, owner.synergy.frostComboId), owner.synergy.frostTier,
            state.units.require(target), state.movement.frame);
    if (!effects.windDamage) return;
    frame.output.visualEvents.push_back({.type = BattleVisualEventType::ReturnWind,
        .sourceUnitId = source, .targetUnitId = target, .durationFrames = 27,
        .travelOrigin = effects.windStart, .travelTarget = effects.windEnd});
    appendStatusEventLog(frame.output.logEvents, source, target, "回風");
    for (int id : effects.windTargets)
        if (state.units.require(id).alive)
            effectDamage(state, frame, sourceOf(owner, owner.synergy.windComboId), id, effects.windDamage, "回風");
}

void settleFeud(BattleRuntimeState& state, BattleFrameContext& frame, const BattlePendingDamageIntent& intent,
    const BattleDamageResult& result)
{
    auto& victim = state.units.require(intent.request.defenderUnitId);
    auto& facts = victim.synergy;
    const auto* attack = std::get_if<BattleAttackProvenance>(&intent.effectOrigin);
    if (facts.feudTier && result.finalHpDamage > 0 && attack && attack->cast.origin != CastOriginKind::Reflection
        && intent.canTriggerDefenderBlock && isStrikeDamage(intent.request.damageKind))
    {
        auto& attacker = state.units.require(intent.request.attackerUnitId);
        if (attacker.team != victim.team)
        {
            if (state.castLifecycle.tryShareInjury(attack->cast.castId))
            {
                const int amount = injuryMp(result.finalHpDamage, victim.vitals.maxHp);
                for (int id : lowestHealth(state, victim.team, 1, victim.id, facts.feudComboId))
                    apply(state, frame, sourceOf(victim, facts.feudComboId), id,
                        ChangeResourceEffectCommand{.resource = BattleResource::Mp, .amount = amount,
                            .kind = ResourceChangeKind::Restore});
            }
            if (facts.feudTier == 4 && attacker.alive && attacker.synergy.markedByComboId < 0)
            {
                attacker.synergy.markedByComboId = facts.feudComboId;
                appendStatusEventLog(frame.output.logEvents, victim.id, attacker.id, "標記仇敵");
            }
        }
    }
    if (victim.alive) return;
    victim.status.clear(BattleStatusKind::InternalInjury);
    facts.chill = 0;
    const int combo = std::exchange(facts.markedByComboId, -1);
    if (!result.killed || combo < 0 || intent.request.attackerUnitId < 0) return;
    const auto& killer = state.units.require(intent.request.attackerUnitId);
    if (killer.team == victim.team) return;
    for (auto& enemy : state.units.live())
        if (enemy.team == victim.team) enemy.synergy.markedByComboId = -1;
    for (const int id : lowestHealth(state, killer.team, 2, -1, combo))
    {
        const int amount = static_cast<int>(std::int64_t{state.units.require(id).vitals.maxHp} * 22 / 100);
        apply(state, frame, sourceOf(killer, combo), id, ChangeResourceEffectCommand{.resource = BattleResource::Hp,
            .amount = amount, .kind = ResourceChangeKind::Restore, .healSourcePolicy = EffectHealSourcePolicy::AllowDead});
        appendStatusEventLog(frame.output.logEvents, killer.id, id, "恩仇了斷");
    }
}

}
