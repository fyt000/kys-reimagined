#ifndef KYS_SRC_CHESS_GLOSSARY_UI_H
#define KYS_SRC_CHESS_GLOSSARY_UI_H

#include "ChessUiCommon.h"
#include "UiRegion.h"
#include "UiScrollArea.h"

namespace KysChess
{
struct ChessTermMark
{
    ChessGlossaryTopic topic;
    UiRect frame;
    int sourceRow{};
    int sourceOffset{};
    int sourceColumn{};
};

struct ChessTermTarget
{
    ChessGlossaryTopic topic;
    UiRegion* control;
};

struct ChessInfoCardContent
{
    std::string title;
    std::string description;
    Color titleColor = ChessUiStyle::context;
    std::vector<PanelTextSourceRow> rows;
};

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color);
std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, int x, int y);
std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, const UiScrollArea& body);
bool drawChessTermPreview(std::span<const ChessTermTarget> targets, const Widget* target);
void drawChessGlossaryPreview(ChessGlossaryTopic topic, UiRect anchor);
void drawChessInfoPreview(const ChessInfoCardContent& content, UiRect anchor);
UiAction chessInfoPopoverAction(UiRect anchor, ChessInfoCardContent content);
UiAction chessGlossaryAction(UiRect anchor, ChessGlossaryTopic topic);
}

#endif // KYS_SRC_CHESS_GLOSSARY_UI_H
