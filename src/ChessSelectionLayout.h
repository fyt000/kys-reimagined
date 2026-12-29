#ifndef KYS_SRC_CHESS_SELECTION_LAYOUT_H
#define KYS_SRC_CHESS_SELECTION_LAYOUT_H

#include "UiPages.h"
#include "UiTypes.h"

#include <algorithm>
#include <utility>

namespace KysChess
{

enum class ChessSelectionLayout { Catalogue, ItemReward, Neigong, ShortChoice, Talent, Overview, Tabbed };

inline constexpr int chessNeigongSingleRow = 6;
inline constexpr int chessNeigongRewardPageSize = 10;

constexpr int chessNeigongPageSize(bool browseOnly)
{
    // Catalogue cards have no purchase button or lineup strip.
    return browseOnly ? 20 : chessNeigongRewardPageSize;
}

inline int chessNeigongGridSlots(const UiPages& pages)
{
    // Keep the grid stable between pages. A single row can center its paintings individually.
    const int largest = pages.largestPageSize();
    return largest <= chessNeigongSingleRow ? pages.end() - pages.first() : largest;
}

constexpr UiRect chessSelectionCatalogueFrame(ChessSelectionLayout layout, bool browseOnly)
{
    return {16, 80, 1248, layout == ChessSelectionLayout::Neigong && browseOnly ? 624 : 560};
}

inline constexpr UiRect chessTalentSelectionTableFrame{ 388, 270, 852, 348 };
inline constexpr int chessTalentSelectionTableFontSize = 18;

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

constexpr ChessSelectionGrid chessSelectionGrid(ChessSelectionLayout layout, bool browseOnly = false, int choices = 0)
{
    using enum ChessSelectionLayout;
    switch (layout)
    {
    case Catalogue: return {4, 138, {8, 10}, true};
    case ItemReward:
        if (choices > 0 && choices <= 4) return {choices, 324, {8, 10}, true};
        return {4, 242, {8, 10}, true};
    case Neigong:
        if (choices <= chessNeigongSingleRow) return {std::max(1, choices), 486, {12, 12}};
        if (browseOnly && choices > chessNeigongRewardPageSize)
            return {choices <= 12 ? 4 : 5, choices > 15 ? 136 : 182, {8, 8}};
        return {(std::min(choices, chessNeigongRewardPageSize) + 1) / 2, 243, {12, 12}};
    case Overview: return {1, browseOnly ? 60 : 50, {0, browseOnly ? 4 : 6}, true};
    case ShortChoice: return {choices ? choices : 3, 504, {12, 0}};
    case Talent: return {1, 98, {0, 10}, true};
    case Tabbed: return {};
    }
    std::unreachable();
}

} // namespace KysChess

#endif // KYS_SRC_CHESS_SELECTION_LAYOUT_H
