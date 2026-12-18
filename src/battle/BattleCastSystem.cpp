#include "BattleCastSystem.h"
#include "BattleAttackForm.h"

#include "BattleLogSegments.h"
#include "../Find.h"
#include "BattleMath.h"
#include "BattleCombatIntent.h"
#include "BattleRuntimeRandom.h"
#include "BattleRuntimeState.h"
#include "BattleFrameContext.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <ranges>
#include <vector>

namespace KysChess::Battle
{

int battleActionCooldownFloor(const BattleCastConfig& config, BattleOperationType operationType)
{
    const int operationIndex = battleOperationIndex(operationType);
    assert(config.castFrames[operationIndex] > 0);
    assert(config.castFrameJitterRadius >= 0);
    assert(config.minimumCooldownAfterCastPadding >= 0);
    return config.castFrames[operationIndex]
        + config.castFrameJitterRadius
        + config.minimumCooldownAfterCastPadding;
}

int battleActionCooldownFrames(const BattleCastConfig& config, BattleOperationType operationType,
    int effectiveSpeed, int proficiency, int attackSpeedPct)
{
    const int floorFrames = battleActionCooldownFloor(config, operationType);
    assert(config.minimumAttackSpeedFactorPct > 0);
    assert(config.maximumAttackSpeedFactorPct >= config.minimumAttackSpeedFactorPct);
    const std::int64_t factor = std::clamp<std::int64_t>(
        std::int64_t{ 100 } + static_cast<std::int64_t>(attackSpeedPct),
        config.minimumAttackSpeedFactorPct,
        config.maximumAttackSpeedFactorPct);
    if (operationType == BattleOperationType::Dash)
    {
        assert(config.dashBaseCooldownFrames > 0);
        const std::int64_t numerator = static_cast<std::int64_t>(config.dashBaseCooldownFrames) * 100;
        if (factor >= numerator)
        {
            return floorFrames;
        }
        const std::int64_t frames = (numerator + factor / 2) / factor;
        return static_cast<int>(std::max<std::int64_t>(floorFrames, frames));
    }
    const std::int64_t baseRate = operationType == BattleOperationType::Melee
        ? config.meleeBaseAttackRateMilli
        : config.nonMeleeBaseAttackRateMilli;
    assert(baseRate > 0);
    assert(config.attackRateMilliPerStat >= 0);
    const std::int64_t clampedSpeed = std::max<std::int64_t>(0, effectiveSpeed);
    const std::int64_t clampedProficiency = std::max<std::int64_t>(0, proficiency);
    constexpr std::int64_t kNumerator = 6'000'000;
    if (factor >= kNumerator || clampedSpeed >= kNumerator || clampedProficiency >= kNumerator)
    {
        return floorFrames;
    }
    const std::int64_t rate = baseRate
        + static_cast<std::int64_t>(config.attackRateMilliPerStat) * (clampedSpeed + clampedProficiency);
    if (rate >= kNumerator)
    {
        return floorFrames;
    }
    const std::int64_t denom = rate * factor;
    const std::int64_t frames = (kNumerator + denom / 2) / denom;
    return static_cast<int>(std::max<std::int64_t>(floorFrames, frames));
}

double battleEffectiveAttackSpeed(const BattleCastConfig& config, BattleOperationType operationType,
    int effectiveSpeed, int proficiency, int attackSpeedPct)
{
    const int interval = battleActionCooldownFrames(config, operationType, effectiveSpeed, proficiency, attackSpeedPct);
    return 60.0 / static_cast<double>(interval);
}

double battleProjectileTravelDistance(const BattleCastGeometry& geometry, int selectDistance)
{
    assert(selectDistance > 0);
    assert(geometry.projectileBaseTravel > 0.0);
    assert(geometry.projectileTravelPerSelectDistance >= 0.0);
    return geometry.projectileBaseTravel
        + (selectDistance - 1) * geometry.projectileTravelPerSelectDistance;
}

BattleAttackTravel battleAttackTravel(const BattleCastGeometry& geometry, const BattleAttackTagConfig& tags,
    BattleAttackForm form, bool ultimate, int selectDistance, double speed, int travelPct)
{
    assert(speed > 0.0);
    if (form == BattleAttackForm::Ring)
    {
        const double radius = (ultimate ? tags.ring.ultimateRadiusPixels : tags.ring.normalRadiusPixels)
            * travelPct / 100.0;
        // Fit the wave to whole simulation frames without shortening its radius.
        const int frames = std::max(1, static_cast<int>(std::round(radius / speed)));
        return {radius / frames, frames};
    }
    const double extraTravelPixels = battleAttackExtraTravelPixels(tags, form, ultimate);
    const double travel = std::max(0.0, battleProjectileTravelDistance(geometry, selectDistance) + extraTravelPixels)
        * travelPct / 100.0;
    return {speed, std::max(1, static_cast<int>(travel / speed))};
}

int advanceOperationCountAfterCommittedCast(int operationCount,
                                            bool ultimate,
                                            BattleOperationType operationType,
                                            int strengthenedMeleeOperationCountThreshold)
{
    assert(operationCount >= 0);
    assert(strengthenedMeleeOperationCountThreshold >= 0);

    if (operationType != BattleOperationType::Melee)
    {
        return operationCount;
    }
    if (ultimate || operationCount >= strengthenedMeleeOperationCountThreshold)
    {
        return 0;
    }
    return operationCount + 1;
}

double BattleCastInput::targetDistance() const
{
    return battleDistance2d(position, target.motion.position);
}

Pointf BattleCastInput::facing() const
{
    const double minimum = state.castConfig.minimumFacingNorm;
    auto direction = target.motion.position - position;
    if (direction.norm() <= minimum) direction = unit.motion.facing;
    return normalizedTo(direction, 1.0, minimum);
}

BattleOperationType BattleCastInput::selectOperation() const
{
    const auto& movement = state.movement.config;
    const auto distance = targetDistance();
    if (skill.form == BattleAttackForm::Melee && dashAttackEnabled
        && distance > movement.meleeAttackReach
        && distance <= movement.meleeAttackReach + movement.meleeLocalTargetRadius)
        return BattleOperationType::Dash;
    const double reach = skill.form == BattleAttackForm::Melee ? movement.meleeAttackReach : skill.reach;
    if (!blinkAttackEnabled && distance > reach) return BattleOperationType::None;
    return skill.operation();
}

namespace
{

double projectileSpeedForSkill(const BattleCastGeometry& geometry, const BattleCastSkillState& skill)
{
    assert(geometry.projectileSpeed > 0.0);
    assert(skill.projectileSpeedMultiplierPct > 0);
    return geometry.projectileSpeed * skill.projectileSpeedMultiplierPct / 100.0;
}

double strengthenedMeleeSpeed(const BattleCastConfig& config, const BattleCastSkillState& skill)
{
    assert(skill.selectDistance > 0);
    assert(skill.projectileSpeedMultiplierPct > 0);
    assert(config.strengthenedMeleeSelectDistanceDivisor > 0.0);
    return skill.selectDistance / config.strengthenedMeleeSelectDistanceDivisor
        * skill.projectileSpeedMultiplierPct / 100.0;
}

BattlePresentationColor ultimateTextColor()
{
    return { 255, 215, 0, 255 };
}

BattleAttackForm deliveredForm(const BattleCastSkillState& skill, BattleOperationType operation)
{
    if (operation == BattleOperationType::RangedProjectile) return skill.form;
    return BattleAttackForm::Melee;
}

BattleAttackSpawnRequest makeBaseRequest(const BattleCastInput& input, BattleOperationType operation,
    BattleAttackCastSubrequestKind kind, Pointf facing)
{
    const auto& geometry = input.state.castGeometry;
    auto delivery = BattleAttackDelivery::Contact;
    double offset = geometry.meleeAttackEffectOffset;
    if (operation == BattleOperationType::RangedProjectile)
    {
        delivery = BattleAttackDelivery::Projectile;
        offset = geometry.projectileSpawnOffset;
    }
    assert(offset > 0.0);
    BattleAttackSpawnRequest request{ BattleAttackPayload(delivery,
        BattleProjectilePayloadKind::Combat, BattleAttackReflectionLineageKind::Ordinary) };
    auto& hit = request.initial;
    input.skill.applyTo(hit);
    hit.attackSourceUnitId = input.unit.id;
    hit.damageKind = BattleDamageKind::Skill;
    hit.skillEffectId = input.skill.visualEffectId;
    hit.operationType = operation;
    hit.visualEffectId = input.skill.visualEffectId;
    hit.preferredTargetUnitId = input.target.id;
    hit.position = input.position + scaled(facing, offset);
    hit.castSubrequestKind = kind;
    return request;
}

BattleAttackSpawnRequest makeSkillRequest(const BattleCastInput& input,
                                         BattleOperationType operationType,
                                         BattleAttackCastSubrequestKind kind)
{
    const auto& selectedSkill = input.skill;
    const auto facing = input.facing();
    auto request = makeBaseRequest(input, operationType, kind, facing);
    auto& hit = request.initial;
    const auto form = deliveredForm(selectedSkill, operationType);
    hit.attackForm = form;
    const bool ultimate = input.ultimate;
    const bool primary = kind == BattleAttackCastSubrequestKind::SkillHit;
    const auto& tags = input.state.attacks.tagConfig;
    const auto& config = input.state.castConfig;
    if (form == BattleAttackForm::Melee)
    {
        const bool strengthened = input.unit.operationCount >= config.strengthenedMeleeOperationCountThreshold;
        hit.totalFrame = config.meleeHitTotalFrame;
        if (ultimate || (primary && strengthened))
        {
            hit.totalFrame = config.strengthenedMeleeTotalFrame;
            hit.track = true;
            hit.velocity = scaled(facing, strengthenedMeleeSpeed(config, selectedSkill));
            hit.strengthPct = config.strengthenedMeleeStrengthPct;
        }
        hit.sharedMeleeSplashCount = (ultimate ? 1 : 0) + (primary ? selectedSkill.extraProjectileCount : 0);
        return request;
    }
    hit.bounceDamageReductionPerBouncePct = tags.chain.normalFalloffPct;
    if (form == BattleAttackForm::Chain)
    {
        const auto chain = battleChainDelivery(tags.chain, ultimate);
        hit.aimChainAt(input.target.motion.position);
        hit.bounces.native = chain.bounceCount;
        hit.bounceDamageReductionPerBouncePct = chain.damageReductionPerBouncePct;
        hit.bounceRange = chain.bounceRange;
        hit.bounceChancePct = 100;
    }
    else
    {
        const double speed = projectileSpeedForSkill(input.state.castGeometry, selectedSkill);
        hit.skillProjectileSpeed = speed;
        const auto travel = battleAttackTravel(input.state.castGeometry, tags, form, ultimate,
            selectedSkill.selectDistance, speed, selectedSkill.travelPct);
        hit.velocity = scaled(facing, travel.speed);
        hit.totalFrame = travel.frames;
        hit.through = form == BattleAttackForm::Ranged;
        if (isBattleWave(hit.attackForm))
        {
            hit.delivery = BattleAttackDelivery::Effect;
            hit.through = true;
            if (form == BattleAttackForm::Ring)
            {
                hit.position = input.position;
                if (ultimate) hit.strengthPct += tags.ring.ultimateBonusPct;
            }
        }
        if (primary) hit.preferredTargetUnitId = -1;
    }
    if (primary) hit.additionalHitStrengthPcts.assign(selectedSkill.extraProjectileCount, 100);
    const auto followUp = tags.followUp(form, ultimate);
    hit.additionalHitStrengthPcts.insert(hit.additionalHitStrengthPcts.end(), followUp.count, followUp.strengthPct);
    return request;
}

void appendDashRequests(const BattleCastInput& input, std::vector<BattleAttackSpawnRequest>& requests)
{
    const auto& selectedSkill = input.skill;
    assert(input.dashHitCount > 0);
    assert(input.state.castGeometry.dashHitPositionSpacing > 0.0);
    assert(input.state.castGeometry.dashHitFrameStep > 0);
    requests.reserve(input.dashHitCount + 1);
    const auto base = makeBaseRequest(input, BattleOperationType::Dash,
        BattleAttackCastSubrequestKind::DashHit, input.facing());
    assert(input.dashVelocity.norm() > input.state.castConfig.minimumFacingNorm);
    const auto dashHitOffset = normalizedTo(
        input.dashVelocity,
        input.state.castGeometry.dashHitPositionSpacing,
        input.state.castConfig.minimumFacingNorm);
    for (int i = 0; i < input.dashHitCount; ++i)
    {
        auto hit = base;
        hit.initial.position = base.initial.position + scaled(dashHitOffset, i - 1);
        hit.initial.velocity = input.dashVelocity;
        hit.initialFrame = (i + 1) * input.state.castGeometry.dashHitFrameStep;
        hit.initial.totalFrame = input.state.castConfig.dashHitTotalFrame;
        requests.push_back(std::move(hit));
    }

    if (input.dashAttackEnabled)
    {
        requests.push_back(makeSkillRequest(input, selectedSkill.operation(), BattleAttackCastSubrequestKind::DashFollowUpSkill));
    }
}

const BattleRuntimeUnit& dualWieldFollowUpTarget(
    const BattleRuntimeUnits& units, const BattleRuntimeUnit& source, const BattleRuntimeUnit& primary)
{
    const double primaryDistanceSquared = battleDistanceSquared2d(source.motion.position, primary.motion.position);
    const double maximumAlternateDistanceSquared = std::max(128.0 * 128.0, primaryDistanceSquared * 2.25);

    const BattleRuntimeUnit* selected = nullptr;
    double selectedDistanceSquared = 0.0;
    for (const auto& record : units.enemiesOf(source.team))
    {
        if (record.id == primary.id)
        {
            continue;
        }
        const double distanceSquared = battleDistanceSquared2d(source.motion.position, record.motion.position);
        if (distanceSquared > maximumAlternateDistanceSquared)
        {
            continue;
        }
        if (!selected
            || distanceSquared < selectedDistanceSquared
            || (distanceSquared == selectedDistanceSquared && record.id < selected->id))
        {
            selected = &record;
            selectedDistanceSquared = distanceSquared;
        }
    }
    return selected ? *selected : primary;
}

void retargetDualWieldFollowUp(
    BattleAttackSpawnRequest& request,
    const BattleRuntimeUnit& source,
    const BattleRuntimeUnit& target)
{
    auto direction = target.motion.position - source.motion.position;
    assert(direction.norm() > 0.01);

    const double spawnOffset = pointDistance(source.motion.position, request.initial.position);
    request.initial.position = source.motion.position + normalizedTo(direction, spawnOffset, 0.01);
    request.initial.preferredTargetUnitId = target.id;
    request.initial.requirePreferredTarget = true;
    request.initial.track = true;
    request.initial.through = false;

    double speed = request.initial.velocity.norm();
    if (speed <= 0.01)
    {
        const double remainingDistance = std::max(
            1.0,
            pointDistance(request.initial.position, target.motion.position));
        speed = remainingDistance / std::max(1, request.initial.totalFrame / 2);
    }
    request.initial.velocity = normalizedTo(direction, speed, 0.01);
}

}  // namespace

void BattleCastInput::emitStart(BattleFrameContext& frame, BattleOperationType operation, bool announceUltimate) const
{
    BattleGameplayEvent gameplayEvent;
    gameplayEvent.type = BattleGameplayEventType::CastStarted;
    gameplayEvent.sourceUnitId = unit.id;
    gameplayEvent.targetUnitId = target.id;
    gameplayEvent.effectId = skill.id;
    gameplayEvent.skillId = skill.id;
    frame.output.gameplayEvents.push_back(std::move(gameplayEvent));

    BattleLogEvent logEvent;
    logEvent.type = BattleLogEventType::Status;
    logEvent.sourceUnitId = unit.id;
    logEvent.targetUnitId = target.id;
    logEvent.category = BattleLogCategory::Cast;
    logEvent.skillName = skill.name;
    logEvent.skillId = skill.id;
    if (skill.name.empty())
    {
        logEvent.segments = battleLogText("出手");
    }
    else
    {
        logEvent.segments = logSegments(
            "施放",
            std::pair{ BattleLogTextTone::SkillName, skill.name });
    }
    frame.output.logEvents.push_back(std::move(logEvent));

    if (announceUltimate && !skill.name.empty())
    {
        BattleVisualEvent textEvent;
        textEvent.type = BattleVisualEventType::FloatingText;
        textEvent.targetUnitId = unit.id;
        textEvent.text = skill.name;
        textEvent.skillName = skill.name;
        textEvent.textSize = 36;
        textEvent.color = ultimateTextColor();
        frame.output.visualEvents.push_back(std::move(textEvent));
    }

    if (skill.visualEffectId >= 0)
    {
        BattleVisualEvent effectEvent;
        effectEvent.type = BattleVisualEventType::RoleEffect;
        effectEvent.sourceUnitId = unit.id;
        effectEvent.targetUnitId = unit.id;
        effectEvent.skillId = skill.id;
        effectEvent.attackForm = deliveredForm(skill, operation);
        effectEvent.skillMagicType = skill.magicType;
        effectEvent.velocity = (target.motion.position - position).normXYTo(1.0f);
        effectEvent.visualEffectId = skill.visualEffectId;
        effectEvent.durationFrames = state.castConfig.castFrames[battleOperationIndex(operation)];
        frame.output.visualEvents.push_back(std::move(effectEvent));
    }
}

std::vector<BattleAttackSpawnRequest> BattleCastInput::release(BattleOperationType operation) const
{
    assert(isBattleOperation(operation) && skill.id >= 0);
    std::vector<BattleAttackSpawnRequest> requests;
    if (operation == BattleOperationType::Dash)
        appendDashRequests(*this, requests);
    else
        requests.push_back(makeSkillRequest(*this, operation, BattleAttackCastSubrequestKind::SkillHit));

    for (auto& request : requests)
    {
        request.provenance.origin = BattleAttackOriginKind::CastDerived;
        request.provenance.propagation = CastPropagationPolicy::SourceHitRulesOnly;
    }
    auto& first = requests.front().provenance;
    first.rootAttack = true;
    first.origin = BattleAttackOriginKind::Initial;
    first.propagation = CastPropagationPolicy::SourceRules;
    return requests;
}

void retargetBlinkAttacks(const BattleCastInput& input, const BattleRuntimeUnit& target,
    Pointf destination, std::span<BattleAttackSpawnRequest> requests)
{
    const auto committedFacing = input.facing();
    auto blinkFacing = target.motion.position - destination;
    assert(blinkFacing.norm() > 0.01);
    blinkFacing = normalizedTo(blinkFacing, 1.0, 0.01);
    const double rotation = deterministicAtan2(blinkFacing.y, blinkFacing.x)
        - deterministicAtan2(committedFacing.y, committedFacing.x);

    for (auto& request : requests)
    {
        assert(request.initial.attackSourceUnitId == input.unit.id);
        const auto sourceOffset = request.initial.position - input.position;
        request.initial.position = destination + rotateBattlePoint(sourceOffset, rotation);
        if (request.initial.preferredTargetUnitId == input.target.id)
        {
            request.initial.preferredTargetUnitId = target.id;
        }
        if (request.initial.attackForm == BattleAttackForm::Chain)
        {
            const auto& aimTarget = request.initial.preferredTargetUnitId >= 0
                ? input.state.units.require(request.initial.preferredTargetUnitId)
                : target;
            request.initial.aimChainAt(aimTarget.motion.position);
        }
        else
        {
            request.initial.velocity = rotateBattlePoint(request.initial.velocity, rotation);
        }
    }
}

void appendDualWieldFollowUp(const BattleCastInput& input, const DelayedAlternateAttackBehavior& behavior,
    int normalAttackActType, std::vector<BattleAttackSpawnRequest>& requests)
{
    assert(behavior.damagePct > 0);
    assert(behavior.attackerBlockGainChancePct > 0);
    assert(behavior.attackerBlockGainChancePct <= 100);
    assert(behavior.delayFrames > 0);
    assert(normalAttackActType >= 0);
    assert(!requests.empty());

    const auto prototype = std::ranges::find_if(
        requests,
        [](const BattleAttackSpawnRequest& request)
        {
            return request.provenance.mainProjectile;
        });
    assert(prototype != requests.end());

    auto followUp = *prototype;
    followUp.initial.castSubrequestKind = BattleAttackCastSubrequestKind::DualWieldFollowUp;
    followUp.initial.roleAttackEchoActType = normalAttackActType;
    followUp.initial.skillName = "左右互搏";
    followUp.provenance.rootAttack = false;
    followUp.provenance.mainProjectile = false;
    followUp.provenance.propagation = CastPropagationPolicy::SuppressUltimateRules;
    followUp.provenance.origin = BattleAttackOriginKind::FollowUp;
    followUp.provenance.parentAttackId.reset();
    followUp.provenance.sharedHitGroupId = 0;
    followUp.initial.suppressNearbyTrackingProjectileProc = true;
    followUp.initial.bounces = {};
    followUp.initial.bounceRange = 0;
    followUp.initial.bounceChancePct = 0;
    followUp.initial.bounceRollPct = 0;
    followUp.initial.strengthPct = followUp.initial.strengthPct * behavior.damagePct / 100;
    followUp.initialFrame = 0;
    followUp.spawnDelayFrames = behavior.delayFrames;
    followUp.attackerDualWieldBlockGainChancePct = behavior.attackerBlockGainChancePct;

    const auto& target = dualWieldFollowUpTarget(input.state.units, input.unit, input.target);
    retargetDualWieldFollowUp(followUp, input.unit, target);
    requests.push_back(std::move(followUp));
}

void BattleCastInput::primeProjectileBounces(std::span<BattleAttackSpawnRequest> requests,
    const BattleAttackBouncePrime& prime) const
{
    if (prime.count <= 0) return;
    auto& random = state.random;
    std::optional<int> retryRoll;
    for (auto& request : requests)
    {
        if (!tryApplyProjectileBouncePrime(request, prime))
        {
            continue;
        }
        const int chancePct = request.initial.bounceChancePct;
        if (chancePct <= 0 || prime.rollPct < chancePct)
        {
            continue;
        }
        // Draw one retry sample per cast; each projectile tests against its own probability threshold.
        if (!retryRoll)
        {
            retryRoll = random.combatChanceRetry(
                unit.damage.luckChancePct(), prime.rollPct, [&]
                {
                    return random.nextInt(100);
                });
        }
        if (*retryRoll < chancePct)
        {
            request.initial.bounceRollPct = *retryRoll;
        }
    }
}

}  // namespace KysChess::Battle
