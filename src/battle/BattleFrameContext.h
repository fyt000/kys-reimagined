#ifndef KYS_SRC_BATTLE_BATTLE_FRAME_CONTEXT_H
#define KYS_SRC_BATTLE_BATTLE_FRAME_CONTEXT_H

// Core-pipeline-internal frame state for BattleFrameRunner. Persistent gameplay
// lives in BattleRuntimeState; anything consumed within one frame belongs here.
// Do not pass this type to subsystem classes outside the battle core pipeline.

#include "BattleAttackSystem.h"
#include "BattleCastLifecycle.h"
#include "BattleDamageQueue.h"
#include "BattleEffectCommandSystem.h"
#include "BattleEffectSystem.h"
#include "BattleHitResolver.h"
#include "BattlePresentation.h"
#include "BattleRuntimeQueues.h"
#include "BattleRuntimeState.h"
#include "BattleUnitStore.h"
#include "BattleUnitValues.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory_resource>
#include <span>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

// Commands wait for the current phase to finish before changing motion or
// committing another attack. Hit damage follows any effects queued on contact.
using BattleFrameCommand = std::variant<BattlePendingDamageIntent, BattleAttackSpawnRequest,
    BattleAutoUltimateCommand, BattleKnockbackCommand>;

template <typename T>
using BattleFrameVector = std::pmr::vector<T>;

// Ordered by priority. Only the strongest flash per fighter survives the frame.
enum class BattleSemanticCueFamily : std::uint8_t
{
    Cleanse,
    Positive,
    SwordIntent,
    Protection,
};

struct BattleSemanticCueRequest
{
    int targetUnitId = -1;
    BattleSemanticCueFamily family{ };
};

class BattleFrameContext
{
public:
    BattleFrameContext(BattleRuntimeState& state, BattlePresentationFrame recycled, std::span<std::byte> storage,
        std::vector<BattleContactDamage>* contacts = nullptr);
    std::vector<BattleContactDamage>* contacts;
    const BattleUnitMotion& initialMotion(int unitId) const;

    void queueEffectCommands(EffectCommands batch)
    {
        if (!batch.empty()) effectBatches.push_back(std::move(batch));
    }

    void queueSemanticCue(int targetUnitId, BattleSemanticCueFamily family)
    {
        auto existing = std::ranges::find(semanticCues, targetUnitId, &BattleSemanticCueRequest::targetUnitId);
        if (existing == semanticCues.end()) semanticCues.push_back({targetUnitId, family});
        else existing->family = std::max(existing->family, family);
    }

    std::pmr::monotonic_buffer_resource memory;
    BattlePresentationFrame output;
    std::vector<BattleAttackSpawnRequest>& spawns;
    BattleFrameVector<BattleFrameCommand> commands{&memory};
    BattleFrameVector<BattleAreaProjectileFollowUp> areaProjectiles{&memory};
    BattleFrameVector<CastWorkToken> commitBarriers{&memory};
    BattleFrameVector<EffectCommands> effectBatches{&memory};
    BattleFrameVector<BattleSemanticCueRequest> semanticCues{&memory};
    BattleFrameVector<BattleContactChange> contactChanges{&memory};
    BattleFrameVector<BattleAttackEvent> attackEvents{&memory};

private:
    struct StartingPose
    {
        int id;
        BattleUnitMotion motion;
    };
    BattleFrameVector<StartingPose> poses{&memory};
};

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_FRAME_CONTEXT_H
