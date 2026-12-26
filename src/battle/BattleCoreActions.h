#ifndef KYS_SRC_BATTLE_BATTLE_CORE_ACTIONS_H
#define KYS_SRC_BATTLE_BATTLE_CORE_ACTIONS_H

#include "BattleFrameContext.h"
#include "BattleEffectIntegrationState.h"
#include "BattleEffectEventBridge.h"

namespace KysChess::Battle::CoreDetail
{

void queueDodgeCounter(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAttackHit& hit, int powerPct);

void queueFreeChildCast(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    const BattleCastLifecycleEvent& event,
    const BattleEffectCastRuntimeContext& parent,
    const EffectCommandMetadata& source);

bool applyKnockbackImpulse(
    BattleRuntimeState& state,
    const BattleKnockbackCommand& knockback);

void advanceActionFrameUnits(BattleRuntimeState& state, BattleFrameContext& frame);

bool tryCommitAutoUltimate(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    const BattleAutoUltimateCommand& command,
    std::vector<BattleAttackSpawnRequest>& attackSpawns);

// Reach, style and the returned dash flag come from the same planned skill.
bool refreshMovementProfile(const BattleRuntimeState& state, BattleRuntimeUnitRecord& unit, BattleMovementUnit& plan);

void cancelDeadRuntimeActions(BattleRuntimeState& state);

double battleRuntimeUnitAttackSpeed(const BattleRuntimeState& state, int unitId);

}    // namespace KysChess::Battle::CoreDetail

#endif // KYS_SRC_BATTLE_BATTLE_CORE_ACTIONS_H
