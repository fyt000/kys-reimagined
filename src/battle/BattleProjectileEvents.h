#pragma once

#include "BattleAttackSystem.h"
#include "BattlePresentation.h"

namespace KysChess::Battle
{

void appendProjectileEvents(const BattleAttackEvent& event, const BattleAttackState& world,
    BattlePresentationFrame& output);

void appendProjectileStatusLogEvents(const BattleAttackState& world,
    const std::pmr::vector<BattleAttackEvent>& events, std::vector<BattleLogEvent>& logs, bool chains);

}  // namespace KysChess::Battle
