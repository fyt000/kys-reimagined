#ifndef KYS_SRC_BATTLE_BATTLE_CORE_DAMAGE_H
#define KYS_SRC_BATTLE_BATTLE_CORE_DAMAGE_H

#include "BattleCommonVfx.h"
#include "BattleCoreLogFormatting.h"
#include "BattleCoreRescue.h"
#include "BattleFrameContext.h"
#include "BattleProjectileEvents.h"
#include "BattleStatusSystem.h"

#include <optional>

namespace KysChess::Battle::CoreDetail
{

inline constexpr int CoreRoleStatusEffectFrames = 48;

inline constexpr int CoreBlockAndEvadeEffectFrames = 18;

void settleDamageAbsorptions(
    BattleRuntimeState& state, BattleFrameContext& frame, int settlementFrame,
    std::optional<int> deadSource = {});

void applyDamageAndLifecycle(
    BattleRuntimeState& state,
    BattleFrameContext& frame);

BattleVisualEvent roleEffectEvent(int targetUnitId, BattleCommonVfx clip, int durationFrames);

void queueEffectDamage(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    const EffectCommand& command, const DealDamageEffectCommand& damage);

}    // namespace KysChess::Battle::CoreDetail

#endif // KYS_SRC_BATTLE_BATTLE_CORE_DAMAGE_H
