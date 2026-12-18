#pragma once

#include "UiTask.h"
#include <string>

namespace KysChess
{
class ChessGameSession;
struct ChessProgressionNode;

std::string progressionEnemyArmedDetail(const ChessProgressionNode& node);
UiTask<> showChessProgressionScreen(UiFlow& ui, const ChessGameSession& session);
}
