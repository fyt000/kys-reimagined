#pragma once

#include "BattleCastSystem.h"
#include "BattleEffectSystem.h"
#include <compare>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

struct BattleEffectCastRuntimeContext
{
    int originalTargetUnitId = -1;
    EffectResourcesBeforeCastSnapshot resourcesBeforeCast;
    BattleCastSkillState skill;
    BattleOperationType operationType = BattleOperationType::None;
};

struct BattleEffectPerCastDamageKey
{
    BattleCastId castId;
    EffectSourceKind sourceKind{ };
    int sourceId{ };
    std::uint64_t sourceInstanceId{ };
    EffectRuleId ruleId;
    int targetUnitId = -1;

    auto operator<=>(const BattleEffectPerCastDamageKey&) const = default;
};

struct BattleQueuedEffectCommandBatch
{
    std::vector<EffectCommand> commands;
};

struct BattleEffectDamageContinuationRuntime
{
    int remainingDamageTransactions{ };
    BattleQueuedEffectCommandBatch commandBatch;
};

struct BattleEnemyTopDebuffReportState
{
    int value{ };
    int sourceTeam = -1;
};

struct BattleEffectIntegrationRuntimeState
{
    std::uint64_t nextEventOrdinal = 1;
    std::uint64_t nextDamageTransactionId = 1;
    std::uint64_t nextDamageContinuationId = 1;
    int nextSharedHitGroupId = 1;
    std::map<BattleCastId, BattleEffectCastRuntimeContext> casts;
    std::set<BattleEffectPerCastDamageKey> appliedPerCastDamage;
    std::vector<BattleQueuedEffectCommandBatch> queuedCommandBatches;
    std::map<std::uint64_t, BattleEffectDamageContinuationRuntime> damageContinuations;
    std::map<std::pair<int, BattleAttribute>, BattleEnemyTopDebuffReportState> reportedEnemyTopDebuffs;
};

}
