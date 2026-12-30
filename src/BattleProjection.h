#pragma once

#include "Point.h"

#include <concepts>

namespace KysChess
{
// Both games draw 72 x 36 diamonds. Their simulation spaces have different
// vertical scales and Chess shifts the origin to the middle of the map.
struct BattleProjection
{
    float yScale = .5f;
    int originCells{};
    float halfWidth = 36.f;

    constexpr float screenRowStep() const { return halfWidth * .5f; }
    constexpr float rowStep() const { return screenRowStep() / yScale; }
    Pointf screenTile(int x, int y) const
    {
        return BattleProjection{1, originCells, halfWidth}.tile(x, y);
    }
    Pointf tile(int x, int y) const
    {
        return {(x - y + originCells) * halfWidth, (x + y) * rowStep()};
    }
    template<std::floating_point T>
    Point_<T> coordinates(T x, T y) const
    {
        const T u = (x - originCells * halfWidth) / (2 * halfWidth);
        const T v = y * (T(yScale) / halfWidth);
        return {v + u, v - u};
    }
    template<std::floating_point T>
    Point grid(T x, T y) const
    {
        const auto cell = coordinates(x, y);
        return {int(std::round(cell.x)), int(std::round(cell.y))};
    }
    Pointf screen(Pointf world, Pointf camera = {}, Pointf center = {}) const
    {
        return {center.x + world.x - camera.x, center.y + (world.y - camera.y) * yScale};
    }
    Pointf world(Pointf screen, Pointf camera = {}, Pointf center = {}) const
    {
        return {camera.x + (screen.x - center.x), camera.y + (screen.y - center.y) / yScale};
    }
};
}
