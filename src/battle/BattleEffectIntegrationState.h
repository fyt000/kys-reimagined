#pragma once

#include "BattleCastSystem.h"
#include "BattleEffectSystem.h"
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

struct BattleEffectCastRuntimeContext
{
    int originalTargetUnitId = -1;
    bool transferApplied{};
    bool lowerVolume{};
    bool fortune{};
    bool windReady{};
    int windDamage{};
    Pointf releasePosition;
    Pointf releaseFacing;
    std::vector<int> synergyContactTargets;
    BattleCastSkillState skill;
    BattleOperationType operationType = BattleOperationType::None;
    // Only a converted opening needs a separate prototype for spawned attacks.
    std::shared_ptr<const BattleAttackPayload> originalOpeningAttack;
};

struct BattleEffectDamageContinuationRuntime
{
    int remainingDamageTransactions{ };
    EffectCommands commandBatch;
};

struct BattleEnemyTopDebuffReportState
{
    int value{};
    int previous{};
    int sourceTeam = -1;
};

struct BattleEffectIntegrationRuntimeState
{
    std::uint64_t nextEventOrdinal = 1;
    std::uint64_t nextDamageTransactionId = 1;
    std::uint64_t nextDamageContinuationId = 1;
    int nextSharedHitGroupId = 1;
    std::map<BattleCastId, BattleEffectCastRuntimeContext> casts;
    std::map<std::uint64_t, BattleEffectDamageContinuationRuntime> damageContinuations;
    std::map<std::pair<int, BattleAttribute>, BattleEnemyTopDebuffReportState> reportedEnemyTopDebuffs;
};

}
