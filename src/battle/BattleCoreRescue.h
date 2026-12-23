#ifndef KYS_SRC_BATTLE_BATTLE_CORE_RESCUE_H
#define KYS_SRC_BATTLE_BATTLE_CORE_RESCUE_H

#include "BattleFrameContext.h"
#include "BattleDamageSystem.h"

#include <optional>
#include <vector>

namespace KysChess::Battle::CoreDetail
{

void applyTransferRescue(BattleRuntimeState& state, BattleFrameContext& frame, const EffectCommand& command);

}    // namespace KysChess::Battle::CoreDetail

#endif // KYS_SRC_BATTLE_BATTLE_CORE_RESCUE_H
