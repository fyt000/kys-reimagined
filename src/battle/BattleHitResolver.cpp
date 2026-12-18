#include "BattleHitResolver.h"
#include "BattlePresentation.h"

#include "../ChessBattleTerms.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattleRuntimeRandom.h"
#include "BattleRuntimeUnits.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <limits>
#include <utility>

namespace KysChess::Battle
{
namespace
{
BattleLogEvent statusEvent(int source, int target, std::vector<BattleLogTextSegment> segments,
    BattleLogPerspective perspective = BattleLogPerspective::Targeted)
{
    return {.sourceUnitId = source, .targetUnitId = target,
        .perspective = perspective, .segments = std::move(segments)};
}

BattleLogEvent statusEvent(int source, int target, std::string text,
    BattleLogPerspective perspective = BattleLogPerspective::Targeted)
{
    return statusEvent(source, target, battleLogText(std::move(text), BattleLogTextTone::SkillName), perspective);
}

Pointf normalizedFollowUpVelocity(Pointf from, Pointf to, double speed)
{
    assert(speed > 0.0);
    auto velocity = to - from;
    if (velocity.norm() <= 0.01)
    {
        velocity = { 1, 0, 0 };
    }
    velocity.normTo(static_cast<float>(speed));
    return velocity;
}

void aimTrackingProjectile(BattleAttackPayload& shot, const BattleRuntimeUnit& target, double speed,
    int minimumFrames, int padding)
{
    shot.preferredTargetUnitId = target.id;
    shot.track = true;
    shot.operationType = BattleOperationType::RangedProjectile;
    shot.velocity = normalizedFollowUpVelocity(shot.position, target.motion.position, speed);
    const int travel = battleTravelFrames2d(shot.position, target.motion.position, std::max(1.0, speed));
    shot.totalFrame = std::max(minimumFrames, travel + padding);
}

BattlePendingDamageIntent& hitDamage(BattleHitResolutionResult& result, const BattleAttackHit& hit,
    BattleDamageRequest request)
{
    request.attackerUnitId = hit.payload.attackSourceUnitId;
    request.defenderUnitId = hit.unitId;
    auto& intent = result.damage.emplace_back();
    intent.request = std::move(request);
    intent.effectOrigin = hit.provenance;
    // Status-only contacts keep their origin, but do not contribute to the attack's damage.
    intent.creditsAttack = (intent.request.baseDamage || intent.request.mpDamage) && hit.provenance.valid();
    if (intent.request.baseDamage)
    {
        intent.projectileImpactDirection = hit.projectileImpactDirection;
        intent.presentation.number = hit.provenance.cast.ultimate
            ? BattleDamagePresentation::Number::Emphasized : BattleDamagePresentation::Number::Normal;
    }
    return intent;
}

std::string appendDetail(std::string detail, const std::string& text)
{
    if (text.empty())
    {
        return detail;
    }
    if (!detail.empty())
    {
        return std::format("{}、{}", detail, text);
    }
    return text;
}

std::string projectileVariantLabel(const BattleAttackHit& event)
{
    if (event.payload.castSubrequestKind == BattleAttackCastSubrequestKind::DualWieldFollowUp)
    {
        return "左右互搏";
    }
    if (event.payload.operationType == BattleOperationType::Dash)
    {
        return "滑步";
    }
    if (event.provenance.origin == BattleAttackOriginKind::Bounce
        && (event.payload.reflectionLineage == BattleAttackReflectionLineageKind::ReflectedReturn
            || (!event.provenance.mainProjectile && event.payload.delivery == BattleAttackDelivery::Projectile
                && event.payload.attackForm == BattleAttackForm::Chain)))
    {
        return "連鎖彈";
    }
    if (event.provenance.cast.ultimate
        && event.payload.track
        && !event.provenance.mainProjectile)
    {
        return "絕招追蹤彈";
    }
    if (event.provenance.cast.ultimate && !event.provenance.mainProjectile)
    {
        return "絕招追加彈";
    }
    if (event.payload.track && !event.provenance.mainProjectile)
    {
        return "追蹤彈";
    }
    if (event.provenance.sharedHitGroupId > 0
        && !event.provenance.mainProjectile)
    {
        return "連鎖彈";
    }
    return "";
}

std::string projectileSourceLabel(const BattleAttackHit& event)
{
    const auto variant = projectileVariantLabel(event);
    if (event.payload.reflectionLineage
        == BattleAttackReflectionLineageKind::ReflectedReturn)
    {
        return appendDetail(BattleTerms::projectileCounter, variant);
    }
    return variant;
}

void addFlat(BattleDamageAmount& damage, std::int64_t amount)
{
    using Limits = std::numeric_limits<int>;
    const BattleFixed delta = battleSaturatedInt(amount);
    const auto raw = battleSaturatedAdd64(damage.value.raw(), delta.raw());
    damage.value = BattleFixed::fromRaw(std::clamp(raw, BattleFixed{Limits::min()}.raw(), BattleFixed{Limits::max()}.raw()));
}

void applyMultipliers(BattleDamageAmount& damage, std::span<const BattleHitDamageModifier> modifiers)
{
    for (const auto& modifier : modifiers)
        if (modifier.operation == DamageModifierOperation::Multiply)
            damage.multiply({modifier.amount, modifier.stackCount});
}

void applyBaseModifiers(BattleDamageAmount& damage, std::span<const BattleHitDamageModifier> modifiers,
    DamageModifierPerspective side)
{
    // Base modifiers combine additions by type. Defense reverses the order used by attack.
    std::int64_t flat{}, percent{};
    for (const auto& modifier : modifiers)
    {
        const auto amount = std::int64_t{modifier.amount} * modifier.stackCount;
        if (modifier.operation == DamageModifierOperation::PercentAdd)
            percent = battleSaturatedAdd64(percent, amount);
        else if (modifier.operation == DamageModifierOperation::FlatAdd)
            flat = battleSaturatedAdd64(flat, amount);
    }
    if (side == DamageModifierPerspective::Outgoing)
    {
        applyMultipliers(damage, modifiers);
        damage.addPercent(percent);
        addFlat(damage, flat);
    }
    else
    {
        addFlat(damage, flat);
        damage.addPercent(percent);
        applyMultipliers(damage, modifiers);
    }
}

enum class MultiplierOrder { AsListed, First };

void applyOrderedModifiers(BattleDamageAmount& damage, std::span<const BattleHitDamageModifier> modifiers,
    MultiplierOrder order = MultiplierOrder::AsListed)
{
    if (order == MultiplierOrder::First) applyMultipliers(damage, modifiers);
    for (const auto& modifier : modifiers)
    {
        const auto amount = std::int64_t{modifier.amount} * modifier.stackCount;
        switch (modifier.operation)
        {
        case DamageModifierOperation::FlatAdd:
            addFlat(damage, amount);
            break;
        case DamageModifierOperation::PercentAdd:
            damage.addPercent(amount);
            break;
        case DamageModifierOperation::Multiply:
            if (order == MultiplierOrder::AsListed) damage.multiply({modifier.amount, modifier.stackCount});
            break;
        case DamageModifierOperation::IgnoreDefensePercent:
        case DamageModifierOperation::CapSingleHitAtMaxHpPercent:
        case DamageModifierOperation::CapSingleHitAtValue:
        case DamageModifierOperation::ExecuteBelowMaxHpPercent:
            break;
        }
    }
}

int singleHitCapPct(std::span<const BattleHitDamageModifier> modifiers)
{
    int capPct{};
    for (const auto& modifier : modifiers)
    {
        if (modifier.operation != DamageModifierOperation::CapSingleHitAtMaxHpPercent
            || modifier.amount <= 0)
        {
            continue;
        }
        capPct = capPct == 0 ? modifier.amount : std::min(capPct, modifier.amount);
    }
    return capPct;
}

int executeThresholdPct(std::span<const BattleHitDamageModifier> modifiers)
{
    int result{};
    for (const auto& modifier : modifiers)
    {
        if (modifier.operation == DamageModifierOperation::ExecuteBelowMaxHpPercent)
        {
            result = std::max(result, modifier.amount);
        }
    }
    return result;
}

Pointf knockbackDirection(const BattleHitResolutionInput& input)
{
    auto direction = input.defenderPosition - input.attackerPosition;
    if (direction.norm() > 0.01f)
    {
        return direction;
    }
    direction = input.defenderFacing;
    if (direction.norm() > 0.01f)
    {
        return direction;
    }
    return { 1.0f, 0.0f, 0.0f };
}

double projectileDistanceSquared(const BattleRuntimeUnit& center, const BattleRuntimeUnit& target)
{
    const double dx = center.motion.position.x - target.motion.position.x;
    const double dy = center.motion.position.y - target.motion.position.y;
    return dx * dx + dy * dy;
}

}  // namespace

std::pmr::vector<BattleAttackSpawnRequest> nearbyProjectiles(const BattleAttackHit& hit,
    const NearbyTrackingAttackBehavior& behavior, const BattleProjectileFollowUpContext& context,
    const BattleRuntimeUnits& units, std::pmr::memory_resource* memory)
{
    const auto& center = units.require(hit.unitId);
    const double radius = behavior.rangePixels;
    std::pmr::vector<std::pair<double, int>> targets(memory);
    for (const auto& enemy : units.enemiesOf(units.require(hit.payload.attackSourceUnitId).team))
    {
        const auto distance = projectileDistanceSquared(center, enemy);
        if (distance <= radius * radius) targets.emplace_back(distance, enemy.id);
    }
    // Tracking shots break distance ties by unit ID. Area blasts use roster order.
    std::ranges::sort(targets);
    std::pmr::vector<BattleAttackSpawnRequest> attacks(memory);
    if (targets.empty()) return attacks;
    attacks.reserve(targets.size());
    const auto& source = hit.payload;
    double speed = source.derivedProjectileSpeed();
    if (speed <= 0.01) speed = context.projectileSpeed;
    // A tracking proc inherits the skill impact, but starts its own flight,
    // without bounces, splash, reflection history or a second tracking proc.
    BattleAttackPayload shot(BattleAttackDelivery::Projectile, BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary);
    shot.attackSourceUnitId = source.attackSourceUnitId;
    shot.skillId = source.skillId;
    shot.skillName = source.skillName;
    shot.skillHurtType = source.skillHurtType;
    shot.skillMagicType = source.skillMagicType;
    shot.skillAttackerActProperty = source.skillAttackerActProperty;
    shot.skillMagicPower = source.skillMagicPower;
    shot.damageKind = source.damageKind;
    shot.visualEffectId = source.visualEffectId;
    shot.commonVfx = source.commonVfx;
    shot.scriptedDamage = source.scriptedDamage;
    shot.scriptedDamageSource = source.scriptedDamageSource;
    shot.scriptedStunFrames = source.scriptedStunFrames;
    shot.scriptedBleedStacks = source.scriptedBleedStacks;
    shot.scriptedBleedProducer = source.scriptedBleedProducer;
    shot.strengthPct = source.strengthPct * std::max(1, behavior.damagePct) / 100;
    shot.suppressNearbyTrackingProjectileProc = true;
    shot.requirePreferredTarget = true;
    shot.position = source.position;
    for (const auto& [distance, id] : targets)
    {
        auto& request = attacks.emplace_back(shot);
        request.provenance.mainProjectile = false;
        aimTrackingProjectile(request.initial, units.require(id), speed,
            context.minimumProjectileFrames, context.nearbyProjectileFramePadding);
    }
    return attacks;
}

std::pmr::vector<BattleAttackSpawnRequest> areaProjectiles(const BattleAreaProjectileFollowUp& followUp,
    const BattleProjectileFollowUpContext& context, const BattleRuntimeUnits& units, std::pmr::memory_resource* memory)
{
    assert(context.projectileSpeed > 0.0 && context.minimumProjectileFrames > 0);
    assert(followUp.areaSize > 0 && followUp.maxTargets >= 0);
    assert(followUp.cast.valid() && followUp.expansionWork.valid());
    assert(!followUp.sourceAttack || followUp.sourceAttack->cast.castId == followUp.cast.castId);

    const auto& source = units.require(followUp.cast.sourceUnitId);
    std::pmr::vector<int> targets(memory);
    for (const auto& enemy : units.enemiesOf(source.team))
    {
        if (std::abs(source.grid.x - enemy.grid.x) <= followUp.areaSize
            && std::abs(source.grid.y - enemy.grid.y) <= followUp.areaSize)
            targets.push_back(enemy.id);
    }
    std::ranges::stable_sort(targets, {}, [&](int id) { return projectileDistanceSquared(source, units.require(id)); });
    if (followUp.maxTargets > 0 && std::ssize(targets) > followUp.maxTargets) targets.resize(followUp.maxTargets);

    // The triggering enemy is guaranteed a shot even beyond the normal area or cap.
    if (followUp.trackedTargetUnitId >= 0 && !std::ranges::contains(targets, followUp.trackedTargetUnitId))
    {
        const auto& target = units.require(followUp.trackedTargetUnitId);
        if (target.alive && target.team != source.team) targets.push_back(target.id);
    }
    std::pmr::vector<BattleAttackSpawnRequest> attacks(memory);
    attacks.reserve(targets.size());
    for (int id : targets)
    {
        const auto& target = units.require(id);
        auto offset = normalizedFollowUpVelocity(source.motion.position, target.motion.position, 1.0);
        offset.normTo(static_cast<float>(context.areaSpawnDistance));
        auto& shot = attacks.emplace_back(followUp.projectile).initial;
        shot.attackSourceUnitId = source.id;
        shot.skillId = followUp.cast.magicId;
        shot.position = source.motion.position + offset;
        aimTrackingProjectile(shot, target, context.projectileSpeed,
            context.minimumProjectileFrames, context.areaProjectileFramePadding);
    }
    return attacks;
}

BattleFixed BattleHitResolutionInput::shapeDamage(const BattleAttackHit& event) const
{
    const auto& hit = event.payload;
    assert(resolvedBaseDamage >= 0 && hit.strengthPct >= 0);
    assert(event.frame >= 0 && hit.totalFrame > 0);
    auto damage = BattleFixed{resolvedBaseDamage}.scaled(hit.strengthPct, 100);
    damage = BattleFixed::fromRaw(battleTravelStrength(damage.raw(), event.travelDecayPct, event.frame, hit.totalFrame));
    const auto arc = classifyBattleFacing(hit.position - defenderPosition, defenderFacing);
    if (arc == BattleFacingArc::Side) damage = damage.scaled(120, 100);
    if (arc == BattleFacingArc::Back) damage = damage.scaled(150, 100);
    if (hit.operationType == BattleOperationType::Dash) damage = damage.scaled(2, 3);
    if (hit.skillId >= 0)
    {
        const int advantage = std::clamp(attackerActProperty - defenderActProperty, -60, 60);
        damage = damage.scaled(400 + advantage, 400);
    }
    return damage;
}

BattleHitResolutionResult BattleHitResolver::resolve(
    const BattleAttackHit& event,
    const BattleHitResolutionInput& input,
    BattleRuntimeRandom& random) const
{
    const auto& payload = event.payload;
    const auto& provenance = event.provenance;
    const int attackerId = payload.attackSourceUnitId;
    const int defenderId = event.unitId;
    assert(provenance.valid());
    assert(defenderId >= 0 && (attackerId >= 0 || payload.isScriptedImpact()));
    BattleHitResolutionResult result;

    const auto tryCommitProjectileReflection = [&]
    {
        if (!payload.canReflect()
            || !random.combatChance(
                input.defenderProjectileReflectChancePct, input.defenderLuck))
        {
            return;
        }
        result.reflected = true;
        result.logEvents.push_back(statusEvent(defenderId, attackerId, "發出回擊彈道", BattleLogPerspective::SourceOnly));
    };

    if (payload.isScriptedImpact())
    {
        if (payload.scriptedStunFrames > 0 || payload.scriptedBleedStacks > 0)
        {
            BattleDamageRequest request;
            request.stunFrames = payload.scriptedStunFrames;
            request.bleedStacks = payload.scriptedBleedStacks;
            request.bleedMaxStacks = payload.scriptedBleedStacks;
            request.bleedProducer = payload.scriptedBleedProducer;
            request.acceptedHit = true;
            hitDamage(result, event, std::move(request));
            if (payload.scriptedStunFrames > 0)
            {
                result.logEvents.push_back(statusEvent(
                    attackerId,
                    defenderId,
                    logStatusFrames("眩暈", payload.scriptedStunFrames)));
            }
            if (payload.scriptedBleedStacks > 0)
            {
                result.logEvents.push_back(statusEvent(
                    attackerId,
                    defenderId,
                    std::format("螺旋流血彈流血{}層", payload.scriptedBleedStacks)));
            }
        }
        if (payload.scriptedDamage > 0)
        {
            auto& intent = hitDamage(result, event, {
                .baseDamage = payload.scriptedDamage,
                .damageKind = payload.damageKind,
                .modifierPass = payload.scriptedDamageAppliesModifiers ? DamageModifierPass::Full : DamageModifierPass::None,
                .finalDamageReductionPct = payload.bounceDamageReductionPct,
                .triggersDefenseEffects = payload.scriptedDamageTriggersDefenseEffects,
            });
            intent.presentation.skillName = payload.skillName;
            intent.presentation.damageSource = payload.scriptedDamageSource;
        }
        tryCommitProjectileReflection();
        return result;
    }

    const bool usingSkill = payload.skillId >= 0;
    const auto hitstunStack = provenance.cast.ultimate ? EffectStackPolicy::Independent : EffectStackPolicy::Refresh;
    const int impactFrozenFrames = provenance.mainProjectile
        ? (provenance.cast.ultimate ? 10 : 5)
        : 0;

    BattleDamageAmount hit{input.shapeDamage(event)};
    if (payload.operationType == BattleOperationType::Dash)
        hitDamage(result, event, {.acceptedHit = true, .hitstunFrames = 5, .hitstunStack = hitstunStack});

    auto hitVelocity = knockbackDirection(input);
    hitVelocity.normTo(1.0f);
    result.knockbacks.push_back({
        .targetUnitId = defenderId,
        .direction = hitVelocity,
        .distance = 1.0,
        .lockFrames = 1,
    });

    applyBaseModifiers(hit, input.outgoing.beforeDefense, DamageModifierPerspective::Outgoing);

    const bool critical = input.forceCritical
        || random.combatChance(input.attackerCriticalChancePct, input.attackerLuck);
    int criticalMultiplier{};
    if (critical)
    {
        criticalMultiplier = std::max(100, input.attackerCriticalMultiplierPct);
        hit.value = hit.value.scaled(criticalMultiplier, 100);
    }

    applyOrderedModifiers(hit, input.outgoing.afterDefense, MultiplierOrder::First);

    if (provenance.mainProjectile)
    {
        for (const auto& proc : input.knockbackProcs)
        {
            if (!random.combatChance(proc.chancePct, proc.luckChancePct))
            {
                continue;
            }
            assert(proc.action.direction == ForceMoveDirection::AwayFromSource);
            assert(proc.action.distancePixels > 0);
            assert(proc.action.lockFrames > 0);
            result.knockbacks.push_back({
                .targetUnitId = defenderId,
                .direction = hitVelocity,
                .distance = static_cast<double>(proc.action.distancePixels),
                .lockFrames = proc.action.lockFrames,
                .semanticDirection = proc.action.direction,
                .ignoreUnitCollision = true,
            });
            auto knockbackLog = statusEvent(
                attackerId,
                defenderId,
                std::format(
                    "擊退（{}距離·{}）",
                    proc.action.distancePixels,
                    BattleTerms::formatBattleSeconds(proc.action.lockFrames)));
            knockbackLog.statusId = BattleStatusSemanticId::Knockback;
            knockbackLog.amount = proc.action.distancePixels;
            knockbackLog.secondaryAmount = proc.action.lockFrames;
            result.logEvents.push_back(std::move(knockbackLog));
        }
    }

    const bool usingHpDamage = !usingSkill || payload.skillHurtType == 0;

    applyBaseModifiers(hit, input.incoming.beforeDefense, DamageModifierPerspective::Incoming);
    applyOrderedModifiers(hit, input.incoming.afterDefense);
    if (hit.value > BattleFixed{})
        hit.value = std::max(BattleFixed{}, hit.value + input.randomDamageVariance);
    applyOrderedModifiers(hit, input.outgoing.final);
    applyOrderedModifiers(hit, input.incoming.final);
    const int capPct = singleHitCapPct(input.incoming.final);
    const bool capped = hit.capAtMaxHpPercent(input.defenderMaxHp, capPct);
    hit.reduce(payload.bounceDamageReductionPct);
    if (capped)
    {
        result.logEvents.push_back(statusEvent(
            defenderId,
            attackerId,
            std::format("單次承傷封頂{}%最大生命", capPct)));
    }

    tryCommitProjectileReflection();

    const int skillReflectPct = input.defenderSkillReflectPercent;
    if (usingSkill && skillReflectPct > 0)
    {
        int reflectedDamage = hit.value.scaled(skillReflectPct, 100).toInt();
        if (reflectedDamage > 0)
        {
            auto& reflected = result.damage.emplace_back();
            reflected.request = { defenderId, attackerId, reflectedDamage };
            reflected.request.modifierPass = DamageModifierPass::None;
            reflected.request.triggersDefenseEffects = false;
            reflected.presentation.number = BattleDamagePresentation::Number::Normal;
            reflected.presentation.segments = battleLogText(BattleTerms::skillDamageReturn, BattleLogTextTone::SkillName);
        }
    }

    if (!payload.suppressNearbyTrackingProjectileProc)
    {
        for (const auto& proc : input.nearbyTrackingProcs)
        {
            if (!random.combatChance(proc.chancePct, proc.luckChancePct))
            {
                continue;
            }
            assert(proc.behavior.rangePixels > 0);
            assert(proc.behavior.damagePct > 0);
            result.tracking.push_back(proc);
        }
    }

    const int damage = hit.value.toInt();
    if (damage <= 0) return result;

    BattleDamageRequest request;
    request.hitstunFrames = impactFrozenFrames;
    request.hitstunStack = hitstunStack;
    if (usingHpDamage)
    {
        request.baseDamage = damage;
        request.damageKind = payload.damageKind;
        request.modifierPass = DamageModifierPass::None;
        request.executeThresholdPct = executeThresholdPct(input.outgoing.final);
        request.preResolvedDamageReductionBasisPoints = 10'000 - hit.remainingBasisPoints;
        const bool dashFollowUp = payload.castSubrequestKind == BattleAttackCastSubrequestKind::DashFollowUpSkill
            && provenance.origin == BattleAttackOriginKind::CastDerived;
        request.grantsMeleeGuardOnHpDamage = provenance.mainProjectile
            && (provenance.cast.origin == CastOriginKind::Normal || provenance.cast.origin == CastOriginKind::Ultimate)
            && (provenance.rootAttack || dashFollowUp)
            && payload.delivery == BattleAttackDelivery::Contact
            && payload.operationType == BattleOperationType::Melee && payload.attackForm == BattleAttackForm::Melee;
    }
    else
    {
        request.mpDamage = damage;
        if (provenance.origin != BattleAttackOriginKind::Echo)
            request.mpOnHit = damage * 80 / 100;
    }
    auto& intent = hitDamage(result, event, std::move(request));
    intent.canTriggerDefenderBlock = true;
    if (usingHpDamage)
    {
        auto& presentation = intent.presentation;
        if (critical) presentation.number = BattleDamagePresentation::Number::Emphasized;
        presentation.criticalMultiplier = criticalMultiplier;
        presentation.skillId = payload.skillId;
        presentation.skillName = payload.skillName;
        std::string detail;
        if (critical) detail = std::format("暴擊 {}", criticalMultiplierLabel(criticalMultiplier));
        if (auto label = projectileSourceLabel(event); !label.empty())
            detail = appendDetail(std::move(detail), label);
        presentation.segments = battleLogText(std::move(detail), BattleLogTextTone::SkillName);
    }
    return result;
}

}  // namespace KysChess::Battle
