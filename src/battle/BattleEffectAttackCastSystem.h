#ifndef KYS_SRC_BATTLE_BATTLE_EFFECT_ATTACK_CAST_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_EFFECT_ATTACK_CAST_SYSTEM_H

#include "BattleCastSystem.h"
#include "BattleEffectSystem.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace KysChess::Battle
{

namespace BattleEffectAttackCastSystem
{
    void applyAttackCommands(const BattleCastInput& input,
        std::pmr::vector<BattleAttackSpawnRequest>& requests, std::span<const EffectCommand> commands,
        std::optional<BattleAttackId> parentAttackId = {}, BattleAttackPayload* rootReplacement = nullptr);
}

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_EFFECT_ATTACK_CAST_SYSTEM_H
