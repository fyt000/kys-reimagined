#ifndef KYS_SRC_BATTLE_BATTLE_CORE_ATTACKS_H
#define KYS_SRC_BATTLE_BATTLE_CORE_ATTACKS_H

#include "BattleFrameContext.h"

namespace KysChess::Battle::CoreDetail
{

// The caller already supplied a geometric contact and base power. Rules,
// critical hits, modifiers and queued damage use the ordinary hit resolver.
void resolveLocalContact(BattleRuntimeState& state, BattleFrameContext& frame, BattleAttackHit& event,
    BattleHitResolutionInput input, bool firstHitOnEnemy);

void advanceAttacksAndResolveHits(
    BattleRuntimeState& state,
    BattleFrameContext& frame);

}    // namespace KysChess::Battle::CoreDetail

#endif // KYS_SRC_BATTLE_BATTLE_CORE_ATTACKS_H
