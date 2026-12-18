#ifndef KYS_SRC_CHESS_SELECTION_LAYOUT_H
#define KYS_SRC_CHESS_SELECTION_LAYOUT_H

#include "UiTypes.h"

#include <algorithm>
#include <utility>

namespace KysChess
{

enum class ChessSelectionLayout { Catalogue, ShortChoice, Talent, Overview, Tabbed, CharacterDialog };

inline constexpr UiRect chessTalentSelectionTableFrame{ 336, 256, 908, 382 };
inline constexpr int chessTalentSelectionTableFontSize = 20;

inline UiRect chessSelectionHeaderNoteBounds(int titleRight, bool exitable)
{
    const int x = titleRight + 24;
    return {x, 34, std::max(0, (exitable ? 1064 : 1248) - x), 16};
}

constexpr int chessSelectionOverviewTitleWidth(int panelWidth)
{
    return std::min(480, panelWidth - 84 - 16);
}

struct ChessSelectionGrid
{
    int columns = 1;
    int rowStep{};
    UiSize gap{};
    bool scrollable{};
};

constexpr ChessSelectionGrid chessSelectionGrid(ChessSelectionLayout layout, bool browseOnly = false)
{
    using enum ChessSelectionLayout;
    switch (layout)
    {
    case Catalogue: return {4, 138, {8, 10}, true};
    case Overview: return {1, browseOnly ? 60 : 50, {0, browseOnly ? 4 : 6}, true};
    case ShortChoice: return {3, 504, {12, 0}};
    case Talent: return {1, 104, {0, 8}};
    case Tabbed:
    case CharacterDialog: return {};
    }
    std::unreachable();
}

} // namespace KysChess

#endif // KYS_SRC_CHESS_SELECTION_LAYOUT_H
