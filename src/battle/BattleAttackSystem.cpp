#include "BattleAttackSystem.h"
#include "BattleAttackForm.h"
#include "BattleWaveGeometry.h"

#include "BattleMath.h"
#include "BattleRuntimeUnits.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

namespace
{
bool canAttack(const BattleRuntimeUnit& source, const BattleAttackPayload& attack)
{
    return source.alive || attack.operationType == BattleOperationType::RangedProjectile;
}

bool blockedByInvincibility(const BattleAttackInstance& attack, const BattleRuntimeUnit& target)
{
    return target.invincible > 0 && !attack.state.executeContact.allows(attack.provenance.mainHit);
}

bool usesUltimateChainPower(const BattleAttackInstance& attack)
{
    return attack.continuesUltimateChain
        || (attack.state.attackForm == BattleAttackForm::Chain && attack.provenance.cast.ultimate
            && attack.provenance.mainHit && attack.state.reflectionLineage == BattleAttackReflectionLineageKind::Ordinary);
}

const BattleRuntimeUnit* nearestTarget(const BattleRuntimeUnits& units, int team, Pointf origin,
    auto eligible, std::uint64_t rangeSquared = std::numeric_limits<std::uint64_t>::max())
{
    const BattleRuntimeUnit* best = nullptr;
    for (const auto& enemy : units.enemiesOf(team))
    {
        if (!eligible(enemy)) continue;
        const auto distance = battleDistanceSquared2d(enemy.motion.position, origin);
        if (distance > rangeSquared || (best && distance == rangeSquared && enemy.id > best->id)) continue;
        best = &enemy;
        rangeSquared = distance;
    }
    return best;
}

Pointf projectileEntryPoint(Pointf start, Pointf end, Pointf center, double radius)
{
    // The fixed-point sweep already confirmed the hit. Intersect its path
    // with the target circle without feeding floating-point rounding back
    // into the combat decision. A shot starting inside hits immediately.
    const auto step = end - start;
    const auto toTarget = center - start;
    const double lengthSq = double(step.x) * step.x + double(step.y) * step.y;
    const double outside = double(toTarget.x) * toTarget.x + double(toTarget.y) * toTarget.y - radius * radius;
    if (outside <= 0 || lengthSq == 0) return start;
    const double along = double(toTarget.x) * step.x + double(toTarget.y) * step.y;
    const double root = std::sqrt(std::max(0., along * along - lengthSq * outside));
    return start + step * static_cast<float>(std::clamp((along - root) / lengthSq, 0., 1.));
}

}  // namespace

BattleAttackEvent BattleAttackState::makeAttackEvent(
    BattleAttackEventType type, const BattleAttackInstance& attack, int unitId) const
{
    assert(attack.provenance.valid());
    return {
        .type = type,
        .attackIndex = static_cast<std::size_t>(&attack - active.data()),
        .unitId = unitId,
        .position = attack.state.position,
        .velocity = attack.state.velocity,
    };
}

BattleAttackHit BattleAttackState::contact(const BattleAttackEvent& event) const
{
    assert(event.type == BattleAttackEventType::Hit);
    const auto& attack = active[event.attackIndex];
    BattleAttackHit hit{
        .unitId = event.unitId,
        .frame = attack.frame,
        .travelDecayPct = tagConfig.travelDecayPct(attack.state.attackForm),
        .provenance = attack.provenance,
        .payload = attack.state,
    };
    hit.payload.position = event.position;
    if (hit.payload.delivery == BattleAttackDelivery::Projectile)
    {
        // Tracking may have steered velocity. Use the segment that actually hit.
        hit.projectileImpactDirection = event.position - attack.previousPosition;
        if (isBattleWave(hit.payload.attackForm))
            hit.projectileImpactDirection = event.position - hit.payload.travelOrigin;
    }
    if (hit.payload.attackForm == BattleAttackForm::Ring && hit.provenance.cast.ultimate
        && hit.provenance.mainHit && hit.unitId == hit.payload.primaryTargetUnitId)
    {
        hit.targetStrengthPct = tagConfig.ring.ultimatePrimaryStrengthPct;
    }
    if (hit.payload.attackForm == BattleAttackForm::Chain)
    {
        const bool ultimateChain = usesUltimateChainPower(attack)
            && (!hit.payload.through || attack.hitUnitIds.front() == event.unitId);
        const int power = tagConfig.chain.strengthPct(ultimateChain, hit.payload.totalBounceFalloffPct);
        // Bonuses scale base strength. Bounce reductions still apply after flat damage modifiers.
        if (power < 100 && hit.payload.totalBounceFalloffPct > 0)
            hit.bounceDamageReductionPct = 100 - power;
        else if (power != 100)
            hit.payload.strengthPct = static_cast<int>(std::int64_t{hit.payload.strengthPct} * power / 100);
    }
    return hit;
}

void BattleAttackState::publishNextContact(BattleAttackInstance& attack, const BattleRuntimeUnits& units,
    std::pmr::vector<BattleAttackEvent>& events)
{
    while (!attack.contactQueue.empty())
    {
        const int id = attack.contactQueue.back();
        const auto& target = units.require(id);
        // Earlier hits in this frame may have moved the target or made it immune.
        if (blockedByInvincibility(attack, target) || !canContactTarget(units, attack, target))
        {
            attack.contactQueue.pop_back();
            continue;
        }
        auto& event = events.emplace_back(makeAttackEvent(BattleAttackEventType::Hit, attack, id));
        if (isBattleWave(attack.state.attackForm))
            event.position = target.motion.position;
        else if (attack.state.attackForm == BattleAttackForm::Ranged
            && attack.state.delivery == BattleAttackDelivery::Projectile)
            event.projectileContact = projectileEntryPoint(
                attack.previousPosition, attack.state.position, target.motion.position, hitRadius);
        attack.hitUnitIds.push_back(id);
        if (const int group = attack.provenance.sharedHitGroupId; group > 0)
            sharedHitGroupTargets[group].push_back(id);
        return;
    }
    if (attack.frame >= attack.state.totalFrame)
    {
        if (!attack.finishReason) attack.finishReason = AttackFinishReason::Expired;
        events.push_back(makeAttackEvent(BattleAttackEventType::Expired, attack));
    }
}

void BattleAttackPayload::scaleStrength(int percent)
{
    assert(percent >= 0);
    const auto scale = [percent](int& strength)
    {
        const auto scaled = std::int64_t{strength} * percent / 100;
        assert(strength >= 0 && scaled <= std::numeric_limits<int>::max());
        strength = static_cast<int>(scaled);
    };
    scale(strengthPct);
    for (auto& strength : additionalHitStrengthPcts) scale(strength);
}

void BattleAttackPayload::aimChainAt(Pointf target)
{
    assert(attackForm == BattleAttackForm::Chain);
    totalFrame = BattleChainTravelFrames;
    velocity = (target - position) * (1.f / totalFrame);
}

double BattleAttackPayload::derivedProjectileSpeed() const
{
    if (skillProjectileSpeed) return *skillProjectileSpeed;
    return Point_<double>{velocity.x, velocity.y, velocity.z}.norm();
}

std::int64_t BattleAttackHit::hitPotencyBasisPoints() const
{
    const int bounceStrengthPct = 100 - bounceDamageReductionPct;
    if (payload.isScriptedImpact()) return 100 * bounceStrengthPct;
    return battleTravelStrength(strengthPct() * bounceStrengthPct,
        travelDecayPct, frame, payload.totalFrame);
}

BattleAttackEvent BattleAttackState::spawn(
    BattleAttackSpawnRequest&& request,
    BattleCastLifecycle& castLifecycle)
{
    assert(request.initial.attackSourceUnitId >= 0);
    assert(request.initialFrame >= 0);
    assert(request.spawnDelayFrames == 0);
    assert(request.initial.totalFrame > 0);
    assert(request.initial.remainingBounces >= 0);
    assert(request.initial.bounceRange >= 0);
    assert(request.initial.projectileClearRadiusPct == 0
        || request.initial.projectileClearRadiusPct >= 100);
    assert(request.reserved());

    auto& attack = active.emplace_back(std::move(request.initial));
    attack.state.travelOrigin = attack.state.position;
    attack.id = nextAttackId++;
    attack.castWork = std::exchange(request.castWork, {});
    attack.provenance = castLifecycle.activateAttack(
        {std::exchange(request.provenance, {}), attack.castWork}, battleAttackIdFromRuntimeId(attack.id));
    attack.previousPosition = attack.state.position;
    attack.frame = request.initialFrame;
    attack.spiral = request.spiral;
    return makeAttackEvent(BattleAttackEventType::AttackSpawned, attack, attack.state.preferredTargetUnitId);
}

void BattleAttackState::tick(const BattleRuntimeUnits& units, std::pmr::vector<BattleAttackEvent>& events)
{
    assert(hitRadius > 0.0);
    assert(minimumVectorNorm > 0.0);
    assert(defaultProjectileSpeed > 0.0);

    for (auto& attack : active)
    {
        assert(attack.provenance.valid() && attack.castWork.valid());
        assert(attack.provenance.attackId == battleAttackIdFromRuntimeId(attack.id));
        assert(attack.contactQueue.empty());
        ++attack.frame;
        moveAttack(attack);
    }

    // Resolve sweeping interception after all movement, before any unit contact.
    clearProjectilesAlongPaths(units);

    for (auto& attack : active)
    {
        events.push_back(makeAttackEvent(BattleAttackEventType::Moved, attack));

        if (attack.finishReason == AttackFinishReason::ProjectileCleared)
        {
            events.push_back(makeAttackEvent(BattleAttackEventType::ProjectileCleared, attack));
            continue;
        }

        const auto& payload = attack.state;
        const bool wave = isBattleWave(payload.attackForm);
        const BattleRuntimeUnit* target = nullptr;
        if (!wave || payload.requirePreferredTarget) target = selectTarget(units, attack);
        if (!target && payload.requirePreferredTarget)
        {
            attack.frame = std::max(payload.totalFrame - 5, attack.frame);
            if (!attack.finishReason)
            {
                attack.finishReason = AttackFinishReason::TargetLost;
                events.push_back(makeAttackEvent(BattleAttackEventType::TargetLost, attack));
            }
        }
        if (!wave && target && payload.track && attack.hitUnitIds.empty()) trackTarget(attack, *target);

        auto& contacts = attack.contactQueue;
        const auto inspect = [&](const BattleRuntimeUnit& unit)
        {
            if (!canContactTarget(units, attack, unit)) return;
            if (!blockedByInvincibility(attack, unit))
                contacts.push_back(unit.id);
            else if (!wave && !std::ranges::contains(attack.invincibleBlockedUnitIds, unit.id))
            {
                attack.invincibleBlockedUnitIds.push_back(unit.id);
                events.push_back(makeAttackEvent(BattleAttackEventType::BlockedByInvincible, attack, unit.id));
            }
        };
        if (payload.requirePreferredTarget || (!payload.through && target && target->id == payload.preferredTargetUnitId))
        {
            if (target) inspect(*target);
        }
        else if (!attack.finishReason)
        {
            const auto& source = units.require(payload.attackSourceUnitId);
            for (const auto& unit : units.enemiesOf(source.team)) inspect(unit);
        }

        if (contacts.size() > 1)
        {
            const Pointf origin = wave ? payload.travelOrigin : attack.previousPosition;
            const auto order = [&](int id)
            {
                return std::pair{battleDistanceSquared2d(units.require(id).motion.position, origin), id};
            };
            if (payload.through)
                std::ranges::sort(contacts, std::ranges::greater{}, order);
            else
                contacts.assign(1, std::ranges::min(contacts, {}, order));
        }
        publishNextContact(attack, units, events);
    }
}

std::optional<BattleAttackSpawnRequest> BattleAttackState::settleHit(std::size_t attackIndex,
    const BattleRuntimeUnits& units, BattleCastLifecycle& castLifecycle,
    std::pmr::vector<BattleAttackEvent>& events, bool reflected,
    std::span<const ProjectileBounceAttackBehavior> extraPaths)
{
    assert(!active[attackIndex].contactQueue.empty() && !active[attackIndex].finishReason);
    const auto& target = units.require(active[attackIndex].contactQueue.back());
    bool continued{};
    if (!reflected)
    {
        if (active[attackIndex].state.remainingBounces > 0)
            continued = tryBounce(attackIndex, target, units, castLifecycle, events, nullptr);
        for (const auto& path : extraPaths)
            tryBounce(attackIndex, target, units, castLifecycle, events, &path);
    }

    // Each new path can reallocate active. Only a continuing chain consumes its source.
    auto& attack = active[attackIndex];
    attack.contactQueue.pop_back();
    const auto spend = [&](AttackFinishReason reason)
    {
        attack.contactQueue.clear();
        attack.frame = std::max(attack.state.totalFrame - 15, attack.frame);
        if (!attack.finishReason) attack.finishReason = reason;
    };

    if (reflected)
    {
        // Copy the projectile at contact. The event can contain a target-specific
        // position or an opening damage bonus that must not carry over.
        BattleAttackSpawnRequest request(attack.state);
        request.spiral = attack.spiral;
        spend(AttackFinishReason::ReflectedAtHit);
        publishNextContact(attack, units, events);
        return request;
    }

    if (attack.state.remainingBounces > 0)
    {
        attack.state.remainingBounces = 0;
        spend(continued ? AttackFinishReason::SpentOnHit : AttackFinishReason::NoBounceTarget);
        if (!continued)
            events.push_back(makeAttackEvent(BattleAttackEventType::ChainNoTargetInRange, attack, target.id));
    }
    else if (attack.provenance.origin == BattleAttackOriginKind::Bounce)
    {
        if (!attack.finishReason) attack.finishReason = AttackFinishReason::ChainEnded;
        events.push_back(makeAttackEvent(BattleAttackEventType::ChainEnded, attack, target.id));
    }
    if (!attack.state.through) spend(AttackFinishReason::SpentOnHit);
    publishNextContact(attack, units, events);
    return std::nullopt;
}

void BattleAttackState::clearProjectilesAlongPaths(const BattleRuntimeUnits& units)
{
    // A sweep intercepted in this pass can still intercept its opponent.
    const auto flying = [](const BattleAttackInstance& attack)
    {
        return attack.state.delivery == BattleAttackDelivery::Projectile
            && (!attack.finishReason || attack.finishReason == AttackFinishReason::ProjectileCleared);
    };
    for (auto& sweep : active)
    {
        sweep.interceptedProjectile = false;
        const bool ring = sweep.state.attackForm == BattleAttackForm::Ring && !sweep.finishReason;
        if (!sweep.state.projectileClearRadiusPct || (!ring && !flying(sweep))) continue;
        const int team = units.require(sweep.state.attackSourceUnitId).team;
        const double radius = hitRadius * sweep.state.projectileClearRadiusPct / 100.0;
        for (auto& target : active)
        {
            if (target.finishReason || !flying(target) || units.require(target.state.attackSourceUnitId).team == team) continue;
            if (ring)
            {
                const auto center = sweep.state.travelOrigin;
                const auto hit = battleRingIntercept(center, (sweep.previousPosition - center).norm(),
                    (sweep.state.position - center).norm(), target.previousPosition, target.state.position);
                if (!hit) continue;
                target.ringIntercept = hit;
            }
            else if (!battleSegmentsWithinRadius(sweep.previousPosition, sweep.state.position,
                    target.previousPosition, target.state.position, radius, true)) continue;
            sweep.interceptedProjectile = true;
            target.frame = target.state.totalFrame;
            target.finishReason = AttackFinishReason::ProjectileCleared;
        }
    }
}

void BattleAttackState::completeFinished(BattleCastLifecycle& castLifecycle)
{
    for (auto& attack : active)
    {
        if (attack.frame < attack.state.totalFrame) continue;
        assert(attack.finishReason && attack.castWork.valid());
        castLifecycle.completeWork(std::exchange(attack.castWork, {}), *attack.finishReason);
    }
}

void BattleAttackState::eraseFinished()
{
    std::erase_if(active, [](const auto& attack) { return !attack.castWork.valid(); });
}

void BattleAttackState::cancelAllForBattleEnd(BattleCastLifecycle& castLifecycle)
{
    for (auto& attack : active)
        if (attack.castWork.valid()) castLifecycle.completeWork(attack.castWork, AttackFinishReason::BattleEnded);
    active.clear();
    sharedHitGroupTargets.clear();
}

bool BattleAttackState::alreadyHit(const BattleAttackInstance& attack, int unitId) const
{
    if (std::ranges::contains(attack.hitUnitIds, unitId)) return true;
    const int group = attack.provenance.sharedHitGroupId;
    if (group <= 0) return false;
    const auto found = sharedHitGroupTargets.find(group);
    return found != sharedHitGroupTargets.end() && std::ranges::contains(found->second, unitId);
}

const BattleRuntimeUnit* BattleAttackState::selectTarget(
    const BattleRuntimeUnits& units, const BattleAttackInstance& attack) const
{
    const auto& payload = attack.state;
    const auto& source = units.require(payload.attackSourceUnitId);
    if (!canAttack(source, payload)) return nullptr;

    const auto eligible = [&](const BattleRuntimeUnit& enemy)
    {
        if (!payload.through || payload.requirePreferredTarget) return true;
        return !alreadyHit(attack, enemy.id) && !std::ranges::contains(attack.invincibleBlockedUnitIds, enemy.id);
    };
    if (payload.preferredTargetUnitId >= 0)
    {
        const auto& preferred = units.require(payload.preferredTargetUnitId);
        if (preferred.alive && preferred.team != source.team && eligible(preferred)) return &preferred;
        if (payload.requirePreferredTarget) return nullptr;
    }
    // Untargeted projectiles only need a fallback for steering.
    if (!payload.track && !payload.requirePreferredTarget) return nullptr;
    return nearestTarget(units, source.team, payload.position, eligible);
}

void BattleAttackState::moveAttack(BattleAttackInstance& attack) const
{
    const Pointf positionBeforeMove = attack.state.position;
    if (auto& spiral = attack.spiral)
    {
        spiral->radius += spiral->radiusGrowth;
        spiral->angle += spiral->angularVelocity;
        const auto [sine, cosine] = deterministicSinCos(spiral->angle);
        attack.state.position = spiral->center + Pointf{
            static_cast<float>(cosine * spiral->radius),
            static_cast<float>(sine * spiral->radius),
            0.0f,
        };
        attack.state.velocity = {
            static_cast<float>(cosine * spiral->radiusGrowth),
            static_cast<float>(sine * spiral->radiusGrowth),
            0.0f,
        };
        attack.previousPosition = positionBeforeMove;
        return;
    }

    // Preserve the zero-acceleration step's positive zero on stationary axes.
    // The launch event still carries the original signed velocity.
    attack.state.velocity += Pointf{};
    attack.state.position += attack.state.velocity;
    attack.previousPosition = positionBeforeMove;
    if (attack.frame == 1
        && !isBattleWave(attack.state.attackForm)
        && attack.state.preferredTargetUnitId >= 0
        && attack.state.operationType == BattleOperationType::RangedProjectile)
    {
        attack.previousPosition = positionBeforeMove - attack.state.velocity;
    }
}

void BattleAttackState::trackTarget(
    BattleAttackInstance& attack,
    const BattleRuntimeUnit& target) const
{
    const double speed = attack.state.velocity.norm();
    if (speed <= minimumVectorNorm)
    {
        return;
    }
    auto correction = normalizedTo(target.motion.position - attack.state.position, speed / 20.0, minimumVectorNorm);
    attack.state.velocity += correction;
    attack.state.velocity = normalizedTo(attack.state.velocity, speed, minimumVectorNorm);
}

bool BattleAttackState::canContactTarget(
    const BattleRuntimeUnits& units,
    const BattleAttackInstance& attack,
    const BattleRuntimeUnit& target) const
{
    if (attack.finishReason || !target.alive || alreadyHit(attack, target.id)) return false;
    const auto& source = units.require(attack.state.attackSourceUnitId);
    if (!canAttack(source, attack.state) || source.team == target.team) return false;

    if (isBattleWave(attack.state.attackForm))
    {
        const float previousRadius = (attack.previousPosition - attack.state.travelOrigin).norm();
        const float radius = (attack.state.position - attack.state.travelOrigin).norm();
        return battleWaveContacts(attack.state.attackForm, attack.state.travelOrigin, attack.state.velocity,
            previousRadius, radius, static_cast<float>(waveTargetRadius), target.motion.position,
            tagConfig.fan.slope, attack.state.fanLaunchOffset);
    }
    // A short hop can start inside the hit radius. Resolve targeted chains only
    // on arrival, keeping swept contacts for attacks that pierce along the way.
    if (attack.state.attackForm == BattleAttackForm::Chain && !attack.state.through
        && attack.state.preferredTargetUnitId >= 0 && attack.frame < attack.state.totalFrame)
        return false;
    return battlePointSegmentWithinRadius(
        target.motion.position,
        attack.previousPosition,
        attack.state.position,
        hitRadius);
}

bool BattleAttackState::tryBounce(std::size_t attackIndex, const BattleRuntimeUnit& hitTarget,
    const BattleRuntimeUnits& units, BattleCastLifecycle& castLifecycle,
    std::pmr::vector<BattleAttackEvent>& events, const ProjectileBounceAttackBehavior* newPath)
{
    const auto& source = active[attackIndex];
    const int count = newPath ? newPath->additionalHits : source.state.remainingBounces;
    const int range = newPath ? newPath->radiusUnits : source.state.bounceRange;
    assert(count > 0 && range > 0);
    const int team = units.require(source.state.attackSourceUnitId).team;
    const auto* next = nearestTarget(units, team, hitTarget.motion.position, [&](const auto& enemy)
    {
        return newPath ? enemy.id != hitTarget.id : !alreadyHit(source, enemy.id);
    }, battleDistanceSquared2d({}, {static_cast<float>(range), 0, 0}));
    if (!next) return false;

    BattleAttackInstance bounce(source.state);
    bounce.id = nextAttackId++;
    bounce.continuesUltimateChain = usesUltimateChainPower(source);
    bounce.state.remainingBounces = count - 1;
    bounce.state.bounceRange = range;
    if (newPath)
    {
        // Collateral hits and other paths do not spend this path's targets.
        bounce.hitUnitIds.push_back(hitTarget.id);
        bounce.state.operationType = BattleOperationType::RangedProjectile;
        bounce.state.additionalHitStrengthPcts.clear();
        bounce.state.sharedMeleeSplashCount = 0;
    }
    else
    {
        bounce.spiral = source.spiral;
        bounce.hitUnitIds = source.hitUnitIds;
        bounce.invincibleBlockedUnitIds = source.invincibleBlockedUnitIds;
    }
    const auto reservation = castLifecycle.reserveAttack(source.provenance.cast.castId, {
        .parentAttackId = source.provenance.attackId,
        .origin = BattleAttackOriginKind::Bounce,
        .mainHit = !newPath && source.provenance.mainHit,
        .sharedHitGroupId = newPath ? 0 : source.provenance.sharedHitGroupId,
        .propagation = derivedAttackPropagation(source.provenance.propagation),
    });
    bounce.provenance = castLifecycle.activateAttack(reservation, battleAttackIdFromRuntimeId(bounce.id));
    bounce.castWork = reservation.work;
    bounce.state.preferredTargetUnitId = next->id;
    bounce.state.requirePreferredTarget = true;
    bounce.state.track = false;
    bounce.state.through = false;
    bounce.state.totalBounceFalloffPct += source.state.bounceDamageReductionPerBouncePct;

    // Native and bonus bounces use the same travel clock as the initial cast.
    bounce.state.delivery = BattleAttackDelivery::Projectile;
    bounce.state.attackForm = BattleAttackForm::Chain;
    bounce.state.skillProjectileSpeed.reset();
    bounce.state.travelOrigin = hitTarget.motion.position;
    bounce.state.position = hitTarget.motion.position;
    bounce.previousPosition = bounce.state.position;
    bounce.state.aimChainAt(next->motion.position);

    auto event = makeAttackEvent(BattleAttackEventType::Bounce, source, next->id);
    event.bounceIndex = active.size();
    events.push_back(std::move(event));
    active.push_back(std::move(bounce));
    return true;
}

}  // namespace KysChess::Battle
