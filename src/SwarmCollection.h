#pragma once

#include "SwarmJourney.h"
#include "UiTask.h"

namespace KysChess { class ChessGameContent; }
namespace KysChess::Swarm
{
class Game;
[[nodiscard]] UiTask<bool> editOutfit(UiFlow& ui, Legacy& collection, const ChessGameContent& content);
[[nodiscard]] UiTask<bool> chooseStory(UiFlow& ui, Legacy& collection, Stage stage, const ChessGameContent& content);
[[nodiscard]] UiTask<> inspectPack(UiFlow& ui, Game& game, const ChessGameContent& content);
} // namespace KysChess::Swarm
