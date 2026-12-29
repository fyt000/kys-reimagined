#pragma once

#include "UiTask.h"

namespace KysChess { class ChessGameContent; }
namespace KysChess::Swarm
{
class Game;
class FrameBudget;

UiTask<> chooseReward(UiFlow ui, Game& game, const ChessGameContent& content, FrameBudget& budget);
} // namespace KysChess::Swarm
