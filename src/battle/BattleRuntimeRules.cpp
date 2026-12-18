#include "BattleRuntimeRules.h"

#include "BattleGeometry.h"
#include "ChessVfxIds.h"

#include <cassert>

namespace KysChess::Battle
{

BattleRuntimeRulesConfig makeHadesBattleRuntimeRules(double tileWidth, int coordCount,
    const BattleAttackTagConfig& attackTags)
{
    assert(tileWidth > 0.0);
    assert(coordCount > 0);

    constexpr int DASH_MOMENTUM_FRAMES = 5;
    constexpr double MAX_EFFECTIVE_BATTLE_REACH = 480.0;
    const double meleeAttackEffectOffset = tileWidth * 2.0;
    const double meleeAttackHitRadius = tileWidth * 2.0;
    const double projectileSpeed = tileWidth / 3.0 * 0.9;

    BattleRuntimeRulesConfig rules;
    rules.gridTransform = { tileWidth, coordCount };
    rules.attackTags = attackTags;

    rules.movementConfig = makeBattleMovementConfig(tileWidth, MAX_EFFECTIVE_BATTLE_REACH,
        meleeAttackEffectOffset, meleeAttackHitRadius);
    rules.movementConfig.dashFrames = DASH_MOMENTUM_FRAMES;
    rules.movementConfig.dashCooldownFrames = 18;
    rules.movementConfig.postDashSpreadFrames = 12;

    rules.rescueExecuteUnattendedRadius = tileWidth * 3.0;
    rules.meleeAttackHitRadius = meleeAttackHitRadius;
    rules.rescueCounterAttack.skillId = 1;
    rules.rescueCounterAttack.visualEffectId = VFX_RESCUE_COUNTER;
    rules.rescueCounterAttack.projectileSpeed = projectileSpeed;
    rules.rescueCounterAttack.meleeAttackEffectOffset = meleeAttackEffectOffset;
    rules.rescueCounterAttack.minimumTotalFrames = 20;
    rules.rescueCounterAttack.totalFramePadding = 15;

    rules.castConfig = {
        .castFrames = { 25, 20, 25 },
        .recoveryFrames = { 4, 4, DASH_MOMENTUM_FRAMES },
        .castFrameJitterRadius = 1,
        .minimumCooldownAfterCastPadding = 2,
        .meleeBaseAttackRateMilli = 400,
        .nonMeleeBaseAttackRateMilli = 300,
        .attackRateMilliPerStat = 4,
        .dashBaseCooldownFrames = 45,
        .minimumAttackSpeedFactorPct = 50,
        .maximumAttackSpeedFactorPct = 300,
        .normalCastMpDelta = 5,
        .minimumFacingNorm = 0.0001,
        .meleeHitTotalFrame = 10,
        .strengthenedMeleeTotalFrame = 30,
        .strengthenedMeleeSelectDistanceDivisor = 2.0,
        .strengthenedMeleeStrengthPct = attackTags.melee.strengthenedStrengthPct,
        .dashHitTotalFrame = 30,
        .strengthenedMeleeOperationCountThreshold = attackTags.melee.strengthenedInterval - 1,
        .blinkWeakTargetDefWeight = 4.0,
        .projectileBounceRange = 90,
    };
    rules.castGeometry = {
        .meleeAttackEffectOffset = meleeAttackEffectOffset,
        .projectileSpeed = projectileSpeed,
        .projectileSpawnOffset = tileWidth * 2.0,
        .projectileBaseTravel = attackTags.ranged.baseTravelPixels,
        .projectileTravelPerSelectDistance = attackTags.ranged.travelPerTilePixels,
        .dashHitPositionSpacing = 2.0,
        .dashVelocityMagnitude = meleeAttackHitRadius / DASH_MOMENTUM_FRAMES,
        .dashHitFrameStep = 3,
    };

    rules.projectileFollowUps.projectileSpeed = projectileSpeed;
    rules.projectileFollowUps.minimumProjectileFrames = 20;
    rules.projectileFollowUps.nearbyProjectileFramePadding = 18;
    rules.projectileFollowUps.areaProjectileFramePadding = 15;
    rules.projectileFollowUps.areaSpawnDistance = tileWidth * 1.5;

    return rules;
}

}  // namespace KysChess::Battle
