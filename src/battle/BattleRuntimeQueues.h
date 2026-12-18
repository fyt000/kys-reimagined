#ifndef KYS_SRC_BATTLE_BATTLE_RUNTIME_QUEUES_H
#define KYS_SRC_BATTLE_BATTLE_RUNTIME_QUEUES_H

#include "BattleAttackSystem.h"
#include "BattleDamageQueue.h"

#include <cassert>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

struct BattlePendingWork
{
    // Everything appended after damage settlement belongs to the next frame.
    std::vector<BattlePendingDamageIntent> damage;
    std::vector<BattleAttackSpawnRequest> attacks;

    void queueAttack(BattleAttackSpawnRequest request)
    {
        assert(request.reserved());
        attacks.push_back(std::move(request));
    }

    // Child casts may schedule next-frame attacks before this frame has
    // spawned its own attacks. Alternate the buffers to preserve both orders.
    std::vector<BattleAttackSpawnRequest>& beginSpawns()
    {
        assert(spawning.empty());
        spawning.swap(attacks);
        return spawning;
    }

    void cancelForBattleEnd(BattleCastLifecycle& lifecycle)
    {
        for (const auto& request : attacks)
            lifecycle.completeWork(request.castWork, AttackFinishReason::BattleEnded);
        for (const auto& hit : damage)
            if (hit.delayedCastWork.valid()) lifecycle.completeWork(hit.delayedCastWork);
        attacks.clear();
        damage.clear();
    }

private:
    std::vector<BattleAttackSpawnRequest> spawning;
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_RUNTIME_QUEUES_H
