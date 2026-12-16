#include "BattleDigestEvent.h"
#include "BattlePresentation.h"

namespace KysChess::Battle
{
std::vector<BattleDigestEvent> battleDigestEvents(const BattlePresentationFrame& frame)
{
    std::vector<BattleDigestEvent> result;
    for (const auto& event : frame.gameplayEvents)
    {
        if (event.type == BattleGameplayEventType::ProjectileMoved)
        {
            continue;
        }
        result.push_back({
            event.type,
            event.frame,
            event.sourceUnitId,
            event.targetUnitId,
            event.amount,
            event.effectId,
            event.skillId,
            event.statusId,
            event.resourceId,
        });
    }
    return result;
}
}
