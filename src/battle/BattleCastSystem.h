#ifndef KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H

#include "../ChessBattleEffectTypes.h"
#include "../Point.h"
#include "BattleAttackSystem.h"
#include "BattleOperation.h"
#include "BattleRuntimeUnitRecord.h"
#include "BattleUnitStore.h"
#include <array>
#include <memory_resource>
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
};

struct BattleAttackTravel
{
    double speed;
    int frames;
};

BattleAttackTravel battleAttackTravel(const BattleAttackTagConfig& tags,
    BattleAttackForm form, bool ultimate, int travelUnits, double speed, int travelPct);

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
    int strengthenedMeleeStrengthPct{ };
    int strengthenedMeleeOperationCountThreshold{ };
    double blinkWeakTargetDefWeight{};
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

    double targetDistance() const;
    Pointf facing() const;
    BattleOperationType selectOperation() const;
    void emitStart(BattleFrameContext& frame, BattleOperationType operation, bool announceUltimate) const;
    std::pmr::vector<BattleAttackSpawnRequest> release(BattleOperationType operation,
        std::pmr::memory_resource* memory = std::pmr::get_default_resource()) const;
    void appendUltimateProjectiles(std::pmr::vector<BattleAttackSpawnRequest>& requests, int count) const;
};

void appendDualWieldFollowUp(const BattleCastInput& input, const DelayedAlternateAttackBehavior& behavior,
    int normalAttackActType, std::pmr::vector<BattleAttackSpawnRequest>& requests);

void retargetBlinkAttacks(const BattleCastInput& input, const BattleRuntimeUnit& target,
    Pointf destination, std::span<BattleAttackSpawnRequest> requests);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_CAST_SYSTEM_H
