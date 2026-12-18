#ifndef KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H

#include "../ChessBattleEffectTypes.h"
#include "../Point.h"
#include "BattleAttackSystem.h"
#include "BattleOperation.h"
#include "BattleRuntimeUnitRecord.h"
#include "BattleUnitStore.h"
#include <array>
#include <span>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeState;
class BattleFrameContext;

int advanceOperationCountAfterCommittedCast(int operationCount,
    bool ultimate,
    BattleOperationType operationType,
    int strengthenedMeleeOperationCountThreshold);

struct BattleCastGeometry
{
    double meleeAttackEffectOffset{ };
    double projectileSpeed{ };
    double projectileSpawnOffset{ };
    double projectileBaseTravel{ };
    double projectileTravelPerSelectDistance{ };
    double dashHitPositionSpacing{ };
    double dashVelocityMagnitude{ };
    int dashHitFrameStep{ };
};

double battleProjectileTravelDistance(const BattleCastGeometry& geometry, int selectDistance);
struct BattleAttackTravel
{
    double speed;
    int frames;
};

BattleAttackTravel battleAttackTravel(const BattleCastGeometry& geometry, const BattleAttackTagConfig& tags,
    BattleAttackForm form, bool ultimate, int selectDistance, double speed, int travelPct);

struct BattleCastConfig
{
    std::array<int, 3> castFrames{ };
    std::array<int, 3> recoveryFrames{ };
    int castFrameJitterRadius{ };
    int minimumCooldownAfterCastPadding{ };
    int meleeBaseAttackRateMilli{ };
    int nonMeleeBaseAttackRateMilli{ };
    int attackRateMilliPerStat{ };
    int dashBaseCooldownFrames{ };
    int minimumAttackSpeedFactorPct{ };
    int maximumAttackSpeedFactorPct{ };
    int normalCastMpDelta{ };
    double minimumFacingNorm{ };
    int meleeHitTotalFrame{ };
    int strengthenedMeleeTotalFrame{ };
    double strengthenedMeleeSelectDistanceDivisor{ };
    int strengthenedMeleeStrengthPct{ };
    int dashHitTotalFrame{ };
    int strengthenedMeleeOperationCountThreshold{ };
    double blinkWeakTargetDefWeight{};
    int projectileBounceRange{};
};

int battleActionCooldownFloor(const BattleCastConfig& config, BattleOperationType operationType);
int battleActionCooldownFrames(const BattleCastConfig& config, BattleOperationType operationType,
    int effectiveSpeed, int proficiency, int attackSpeedPct = 0);
double battleEffectiveAttackSpeed(const BattleCastConfig& config, BattleOperationType operationType,
    int effectiveSpeed, int proficiency, int attackSpeedPct = 0);

// Valid only during planning or release. A windup retains the planned skill
// and reads the current units again at release.
struct BattleCastInput
{
    BattleRuntimeState& state;
    BattleRuntimeUnitRecord& unit;
    const BattleRuntimeUnit& target;
    BattleCastSkillState skill;
    bool ultimate{};
    Pointf position = unit.motion.position;
    bool dashAttackEnabled{};
    bool blinkAttackEnabled{};
    int dashHitCount = 1;
    Pointf dashVelocity;

    double targetDistance() const;
    Pointf facing() const;
    BattleOperationType selectOperation() const;
    void emitStart(BattleFrameContext& frame, BattleOperationType operation, bool announceUltimate) const;
    std::vector<BattleAttackSpawnRequest> release(BattleOperationType operation) const;
    void primeProjectileBounces(std::span<BattleAttackSpawnRequest> requests, const BattleAttackBouncePrime& prime) const;
};

void appendDualWieldFollowUp(const BattleCastInput& input, const DelayedAlternateAttackBehavior& behavior,
    int normalAttackActType, std::vector<BattleAttackSpawnRequest>& requests);

void retargetBlinkAttacks(const BattleCastInput& input, const BattleRuntimeUnit& target,
    Pointf destination, std::span<BattleAttackSpawnRequest> requests);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H
