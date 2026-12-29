#pragma once

#include "UiTask.h"

namespace KysChess { class ChessGameContent; }
namespace KysChess::Swarm
{
class Game;
class FrameBudget;
struct Enemy;

const Enemy* duel(const Game& game);
UiTask<> pauseRun(UiFlow ui, Game& game, const ChessGameContent& content, FrameBudget& budget);
UiTask<> inspectBattle(UiFlow ui, const Game& game, bool effects);
UiTask<> inspectExpedition(UiFlow ui, const Game& game);
} // namespace KysChess::Swarm
