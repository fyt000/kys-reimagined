#pragma once

#include "UiTask.h"
#include "SwarmPerformance.h"

namespace KysChess::Swarm
{
class Assets;
class Game;
[[nodiscard]] UiTask<> play(UiFlow& ui, Game& game, const Assets& assets, FrameBudget& budget);
}
