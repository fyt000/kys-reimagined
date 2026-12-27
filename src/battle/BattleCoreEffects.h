#ifndef KYS_SRC_BATTLE_BATTLE_CORE_EFFECTS_H
#define KYS_SRC_BATTLE_BATTLE_CORE_EFFECTS_H

#include "BattleCoreLogFormatting.h"
#include "BattleFrameContext.h"
#include "BattleEffectEventBridge.h"
#include "BattleStatusSystem.h"

namespace KysChess::Battle::CoreDetail
{

void advanceRuntimeUnits(BattleRuntimeState& state);

BattleEffectEventHeaderInput nextEffectEventHeader(
    BattleRuntimeState& state,
    int ownerUnitId);

BattleCastProvenance plannedEffectCastProvenance(
    int sourceUnitId,
    int magicId,
    bool ultimate);

BattleCastStart beginEffectRootCast(
    BattleCastLifecycle& lifecycle,
    int sourceUnitId,
    int magicId,
    bool ultimate);

void cancelEffectRootCast(
    BattleRuntimeState& state,
    const BattleCastStart& start);

void reserveEffectAttack(
    BattleCastLifecycle& lifecycle,
    const BattleCastProvenance& parent,
    BattleAttackSpawnRequest& request);

void reserveEffectRootCastAttacks(
    BattleCastLifecycle& lifecycle,
    const BattleCastStart& start,
    std::span<BattleAttackSpawnRequest> requests);

void reduceFrameCommands(BattleRuntimeState& state, BattleFrameContext& frame,
    std::vector<BattleAttackSpawnRequest>& attackSpawns);

void appendAreaDamagePulses(BattleRuntimeState& state, BattleFrameContext& frame);

void completeCastCommitBarriers(
    BattleRuntimeState& state,
    BattleFrameContext& frame);

void reduceEffectCommandBatches(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    std::span<EffectCommand> immediate = {},
    BattleFrameVector<BattleHitEffectModifier>* hitModifiers = nullptr);

void completeEffectDamageContinuation(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    std::uint64_t continuationId);

std::vector<EffectCommand> dispatchFrameAdvancedEffects(
    BattleRuntimeState& state,
    BattleFrameContext& frame,
    int upcomingFrame);

void dispatchReadyCastLifecycleEffects(
    BattleRuntimeState& state,
    BattleFrameContext& frame);

BattlePresentationFrame finishPresentation(BattleRuntimeState& state, BattleFrameContext& frame);

}    // namespace KysChess::Battle::CoreDetail

#endif // KYS_SRC_BATTLE_BATTLE_CORE_EFFECTS_H
