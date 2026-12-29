#ifndef KYS_SRC_CHESS_BATTLE_OVERVIEW_LAYOUT_H
#define KYS_SRC_CHESS_BATTLE_OVERVIEW_LAYOUT_H

#include "UiGeometry.h"
#include <cassert>

namespace KysChess::ChessBattleOverviewLayout
{
inline constexpr int maximumUnits = 13;
inline constexpr int rowsTop = 152;
inline constexpr int synergiesPerRow = 8;
inline constexpr int synergiesPerPage = 2 * synergiesPerRow;
inline constexpr int synergyRowHeight = 32;
inline constexpr UiGeometry::TableColumns<10> columns{ { 0, 48, 180, 224, 308, 376, 444, 512, 520, 592 } };
inline constexpr UiRect mapFormation{ 854, 658, 154, 46 };
inline constexpr UiRect proceed{ 1020, 658, 228, 46 };
inline constexpr int statColumnStart = 3;
inline constexpr int statColumnEnd = 7;
inline constexpr int equipmentColumn = 8;

inline constexpr UiRect team(int side)
{
    return { 16 + side * 632, 80, 616, 560 };
}

inline UiRect neigong(int side)
{
    const auto frame = team(side);
    return { frame.x + 156, frame.y + 8, frame.w - 168, 34 };
}

inline constexpr int skillStep = 32;

inline constexpr UiRect neigongStrip(UiRect button)
{
    return {button.x + 80, button.y, button.w - 112, button.h};
}

inline constexpr int neigongIcons(int width, int count)
{
    return count * skillStep <= width ? count : (width - 40) / skillStep;
}

inline int rowHeight(int rowCount)
{
    assert(rowCount >= 1 && rowCount <= maximumUnits);
    constexpr int available = team(0).y + team(0).h - rowsTop - 16 - 2 * synergyRowHeight;
    return std::min(54, available / rowCount);
}

inline UiRect row(int side, int index, int rowCount)
{
    assert(side >= 0 && side < 2 && index >= 0 && index < rowCount);
    const int height = rowHeight(rowCount);
    return { team(side).x + 12, rowsTop + index * height, 592, height };
}

inline int swapTarget(UiPoint point, int source, int allies, int rowCount)
{
    for (int i = 0; i < allies; ++i)
        if (i != source && row(0, i, rowCount).contains(point)) return i;
    return -1;
}

inline UiRect equipment(UiRect rowFrame, int slot)
{
    const auto cell = columns.cell(rowFrame, equipmentColumn);
    const int size = std::min(34, cell.h - 2);
    return { cell.x + slot * 38, cell.y + (cell.h - size) / 2, size, size };
}

inline int synergyTopFor(int rowCount)
{
    return rowsTop + rowCount * rowHeight(rowCount) + 8;
}

inline UiRect synergy(int side, int index, int rowCount)
{
    assert(index >= 0 && index < synergiesPerPage);
    return { team(side).x + 12 + index % synergiesPerRow * 70,
        synergyTopFor(rowCount) + index / synergiesPerRow * synergyRowHeight, 68, synergyRowHeight - 2 };
}

inline UiRect synergyPager(int side, int rowCount)
{
    const auto last = synergy(side, synergiesPerRow - 1, rowCount);
    return { last.x + last.w + 4, last.y, 30, 2 * synergyRowHeight - 2 };
}
}    //namespace KysChess::ChessBattleOverviewLayout

#endif // KYS_SRC_CHESS_BATTLE_OVERVIEW_LAYOUT_H
