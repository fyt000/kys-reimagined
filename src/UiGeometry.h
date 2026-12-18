#pragma once

#include "UiTypes.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <optional>

namespace UiGeometry
{
inline UiRect inset(UiRect frame, int horizontal, int vertical)
{
    return { frame.x + horizontal, frame.y + vertical, frame.w - horizontal * 2, frame.h - vertical * 2 };
}

inline UiRect inset(UiRect frame, int padding)
{
    return inset(frame, padding, padding);
}

// Slices a strip and subtracts the gap; callers reserve space only for sections that are actually present.
inline UiRect takeTop(UiRect& remaining, int height, int gap = 0)
{
    const UiRect section{ remaining.x, remaining.y, remaining.w, height };
    remaining.y += height + gap;
    remaining.h -= height + gap;
    return section;
}

inline UiRect takeBottom(UiRect& remaining, int height, int gap = 0)
{
    const UiRect section{ remaining.x, remaining.y + remaining.h - height, remaining.w, height };
    remaining.h -= height + gap;
    return section;
}

inline UiRect takeRight(UiRect& remaining, int width, int gap = 0)
{
    const UiRect section{ remaining.x + remaining.w - width, remaining.y, width, remaining.h };
    remaining.w -= width + gap;
    return section;
}

// Uniform-size cells in a fixed grid; the final row may be partially filled.
inline UiRect gridCell(UiRect frame, int index, int columns, int rows, UiSize gap = { })
{
    const int width = (frame.w - (columns - 1) * gap.w) / columns;
    const int height = (frame.h - (rows - 1) * gap.h) / rows;
    return { frame.x + index % columns * (width + gap.w), frame.y + index / columns * (height + gap.h), width, height };
}

inline std::optional<UiRect> intersection(UiRect a, UiRect b)
{
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    const int right = std::min(a.x + a.w, b.x + b.w), bottom = std::min(a.y + a.h, b.y + b.h);
    if (right <= x || bottom <= y) return std::nullopt;
    return UiRect{ x, y, right - x, bottom - y };
}

// Shared column bounds for headers and rows; callers control icons, alignment, and padding inside each column.
template <std::size_t N>
struct TableColumns
{
    std::array<int, N> boundaries;

    constexpr int width(std::size_t column) const
    {
        assert(column + 1 < N);
        return boundaries[column + 1] - boundaries[column];
    }

    constexpr UiRect cell(UiRect row, std::size_t column) const
    {
        return { row.x + boundaries[column], row.y, width(column), row.h };
    }
};

enum class Side { Above, Below, Left, Right };
enum class Alignment { Start, Center };

// Flip only when doing so fits the whole panel. Oversized panels stay pinned to the area's start.
inline UiRect placeNear(UiRect anchor, UiSize size, UiRect area, Side side = Side::Above,
    Alignment alignment = Alignment::Start, int gap = 8)
{
    auto position = [&](int start, int length, int extent, int low, int space, Side before, Side after) {
        int high = low + space - extent;
        int origin = start;
        if (side == before || side == after)
        {
            int first = start - gap - extent, second = start + length + gap;
            if (side == after) std::swap(first, second);
            origin = (first < low || first > high) && second >= low && second <= high ? second : first;
        }
        else if (alignment == Alignment::Center) origin += (length - extent) / 2;
        return std::clamp(origin, low, std::max(low, high));
    };
    return {position(anchor.x, anchor.w, size.w, area.x, area.w, Side::Left, Side::Right),
        position(anchor.y, anchor.h, size.h, area.y, area.h, Side::Above, Side::Below), size.w, size.h};
}
} // namespace UiGeometry
