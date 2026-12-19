#pragma once

#include "ChessProgressionPlan.h"
#include "ChessUiStyle.h"
#include "UiTask.h"
#include <cstdint>
#include <string>

namespace KysChess
{
class ChessGameSession;

struct ChessProgressionTagVisual
{
    ChessUiStyle::Icon icon;
    Color tint;
};

Color progressionThemeAccent(ChessStageThemeId theme, std::uint8_t alpha = 255);
void drawProgressionStageStrip(ChessStageThemeId theme, UiRect frame);
ChessProgressionTagVisual progressionRewardTagVisual(ChessProgressionRewardKind kind);
ChessProgressionTagVisual progressionEnemyArmedTagVisual();
std::string progressionEnemyArmedDetail(const ChessProgressionNode& node);
UiTask<> showChessProgressionScreen(UiFlow& ui, const ChessGameSession& session);
}
