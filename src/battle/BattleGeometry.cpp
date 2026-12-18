#include "BattleGeometry.h"
#include "BattleCastSystem.h"
#include "BattleAttackForm.h"

#include <algorithm>
#include <cassert>

namespace KysChess::Battle
{

BattleMovementConfig makeBattleMovementConfig(double tileWidth, double maxRangedReach,
    double meleeAttackEffectOffset, double meleeAttackHitRadius)
{
    assert(tileWidth > 0.0 && maxRangedReach > 0.0);
    assert(meleeAttackEffectOffset > 0.0 && meleeAttackHitRadius > 0.0);
    BattleMovementConfig config;
    config.tileWidth = tileWidth;
    config.bodyRadius = tileWidth * 1.5;
    config.engagementDeadband = tileWidth / 2.0;
    config.engagementArriveDistance = tileWidth - config.engagementDeadband / 2.0;
    // Keep half the hit radius beyond cast range for movement during the windup.
    config.meleeAttackReach = meleeAttackEffectOffset + meleeAttackHitRadius / 2.0;
    config.meleeLocalTargetRadius = meleeAttackEffectOffset + meleeAttackHitRadius
        + config.engagementArriveDistance;
    config.maxDashDistance = config.meleeLocalTargetRadius;
    config.maxRangedReach = maxRangedReach;
    config.movementDashDistanceMultiplier = meleeAttackEffectOffset / tileWidth;
    return config;
}

double battleAttackReach(
    BattleAttackForm form,
    int selectDistance,
    const BattleMovementConfig& movement,
    const BattleCastGeometry& cast,
    const BattleAttackTagConfig& tags,
    double meleeAttackHitRadius)
{
    // Rings expand from around the caster; cast range uses the configured ring reach while the wave front can pass over the frontline.
    if (form == BattleAttackForm::Ring)
        return std::min(movement.maxRangedReach, tags.ring.castReachPixels);
    if (form == BattleAttackForm::Melee)
        return std::min(movement.maxRangedReach, movement.meleeAttackReach);
    const double safetyMargin = meleeAttackHitRadius - movement.tileWidth / 2.0;
    const double reach = std::max(movement.tileWidth * 2.0,
        cast.projectileSpawnOffset + battleProjectileTravelDistance(cast, selectDistance) - safetyMargin);
    return std::min(movement.maxRangedReach, reach);
}

}  // namespace KysChess::Battle
