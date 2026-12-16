#pragma once

#include "ChessSessionTypes.h"
#include "battle/BattlePresentation.h"
#include <optional>
#include <vector>

namespace KysChess
{

struct ChessAutomaticAdvanceResult
{
    int framesAdvanced{};
    std::vector<Battle::BattlePresentationFrame> frames;
    std::optional<ChessActionResult> completedAction;
};

}
