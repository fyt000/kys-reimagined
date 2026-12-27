#pragma once

#include "BattleFrameContext.h"
#include "BattleRuntimeState.h"

namespace KysChess::Battle::CoreDetail
{

// Compare fractions before rounding, with identical ordering for rescue, recovery and readiness.
BattleFrameVector<int> lowestHealth(const BattleRuntimeState& state, BattleFrameContext& frame, int team, int limit);
void releaseSynergies(BattleRuntimeState& state, BattleFrameContext& frame, const BattleCastInput& input,
    const BattleCastProvenance& cast, bool automatic, int target, Pointf origin);
bool avoidsCollateral(BattleRuntimeState& state, BattleFrameContext& frame, const BattleAttackHit& hit, int target);
std::optional<BattleContactEffects> qualifyContact(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAttackHit& hit);
void settleContact(BattleRuntimeState& state, BattleFrameContext& frame, int source, int target,
    const BattleContactEffects& effects);
int synergyStrikeBonus(const BattleRuntimeState& state, const BattlePendingDamageIntent& intent);
void settleFeud(BattleRuntimeState& state, BattleFrameContext& frame, const BattlePendingDamageIntent& intent,
    const BattleDamageResult& result);
void tickSynergies(BattleRuntimeState& state, BattleFrameContext& frame, int upcomingFrame);

}
