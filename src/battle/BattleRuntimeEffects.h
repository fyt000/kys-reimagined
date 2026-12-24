#ifndef KYS_SRC_BATTLE_BATTLE_RUNTIME_EFFECTS_H
#define KYS_SRC_BATTLE_BATTLE_RUNTIME_EFFECTS_H

#include "BattleEffectSystem.h"

#include <span>

namespace KysChess::Battle
{

struct BattleRuntimeState;
struct BattleRuntimeUnitRecord;

bool isYueSwordEffect(const BattleRuntimeState& state, const EffectSourceBinding& source);

// Shared runtime attribute queries. effectAdjustedAttribute keeps the optional
// event source so conditional rules evaluate in the caller's event context;
// call sites without one use the -1 default.
int effectAdjustedAttribute(
    const BattleRuntimeState& state,
    int unitId,
    BattleAttribute attribute,
    int baseValue,
    int eventSourceUnitId = -1);
int areaAdjustedSpeed(const BattleRuntimeState& state, int unitId, int baseSpeed);
int effectAndAreaAdjustedRateAttribute(
    const BattleRuntimeState& state,
    int unitId,
    BattleAttribute attribute,
    int baseValue);
int effectAndAreaAdjustedSpeed(const BattleRuntimeState& state, int unitId, int baseSpeed);

// Runtime setup calls this once after every canonical unit (including clones)
// has been appended. Each unit owns one binding for its selected ultimate.
void appendRuntimeMagicEffectRules(
    BattleRuntimeState& runtime,
    std::span<const ChessMagicEffectDefinition> definitions);

EffectUnitSnapshot makeEffectUnitSnapshot(const BattleRuntimeUnitRecord& record);
EffectUnitSnapshot makeEffectUnitSnapshot(const BattleRuntimeState& runtime, const BattleRuntimeUnitRecord& record);

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_RUNTIME_EFFECTS_H
