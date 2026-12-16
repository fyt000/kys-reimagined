#ifndef KYS_SRC_BATTLE_BATTLE_DIGEST_EVENT_H
#define KYS_SRC_BATTLE_BATTLE_DIGEST_EVENT_H

#include "BattleGameplayEvent.h"

#include <compare>

#include <cstdint>
#include <vector>

namespace KysChess::Battle
{

struct BattlePresentationFrame;

struct BattleDigestEvent
{
    BattleGameplayEventType type{};
    int frame{};
    int sourceUnitId = -1;
    int targetUnitId = -1;
    int amount{};
    int stableEffectId = -1;
    int skillId = -1;
    BattleStatusSemanticId statusId = BattleStatusSemanticId::None;
    BattleResourceSemanticId resourceId = BattleResourceSemanticId::None;

    auto operator<=>(const BattleDigestEvent&) const = default;
};

std::vector<BattleDigestEvent> battleDigestEvents(const BattlePresentationFrame& frame);

}

#endif // KYS_SRC_BATTLE_BATTLE_DIGEST_EVENT_H
