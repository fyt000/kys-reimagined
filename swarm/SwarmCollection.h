#pragma once

#include "SwarmJourney.h"
#include "UiTask.h"

namespace KysChess::Swarm
{
class Catalog;
class Game;
[[nodiscard]] UiTask<bool> editOutfit(UiFlow& ui, Legacy& collection, const Catalog& content);
[[nodiscard]] UiTask<bool> chooseStory(UiFlow& ui, Legacy& collection, Stage stage, const Catalog& content);
[[nodiscard]] UiTask<> inspectPack(UiFlow& ui, Game& game);
} // namespace KysChess::Swarm
