#pragma once

#include "UiTask.h"

namespace KysChess::Swarm
{
class Game;
class FrameBudget;

UiTask<> pauseRun(UiFlow ui, Game& game, FrameBudget& budget);
UiTask<> inspectBattle(UiFlow ui, const Game& game, bool effects);
UiTask<> inspectExpedition(UiFlow ui, const Game& game);
} // namespace KysChess::Swarm
