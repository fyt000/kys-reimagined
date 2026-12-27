#pragma once

#include "UiTask.h"
#include "SwarmPerformance.h"

namespace KysChess { class ChessGameContent; }
namespace KysChess::Swarm
{
class Assets;
class Game;
[[nodiscard]] UiTask<> play(UiFlow& ui, Game& game, const ChessGameContent& content, const Assets& assets, FrameBudget& budget);
}
