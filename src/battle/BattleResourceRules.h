#ifndef KYS_SRC_BATTLE_BATTLE_RESOURCE_RULES_H
#define KYS_SRC_BATTLE_BATTLE_RESOURCE_RULES_H

#include <limits>

namespace KysChess::Battle
{

struct BattleRuntimeState;
struct BattleRuntimeUnitRecord;

int restoreBattleHp(BattleRuntimeState& state, BattleRuntimeUnitRecord& target, int amount,
    int limit = std::numeric_limits<int>::max());

// Positive deltas are recovery (subject to bonuses and MP block). Grants bypass recovery rules.
int changeBattleMp(const BattleRuntimeState& state, BattleRuntimeUnitRecord& target, int delta,
    int recoveryLimit = std::numeric_limits<int>::max());

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_RESOURCE_RULES_H
