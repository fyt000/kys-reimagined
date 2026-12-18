#pragma once

#include <cmath>

// Coordinates in the logical UI canvas. Window conversions live at the input and rendering boundaries.
struct UiPoint
{
    float x{}, y{};
    UiPoint operator+(UiPoint p) const { return {x + p.x, y + p.y}; }
    UiPoint operator-(UiPoint p) const { return {x - p.x, y - p.y}; }
    float distanceTo(UiPoint p) const { return std::hypot(x - p.x, y - p.y); }
    bool operator==(const UiPoint&) const = default;
};

struct UiSize
{
    int w{}, h{};
    bool operator==(const UiSize&) const = default;
};

template<class T>
struct UiRectangle
{
    T x{}, y{}, w{}, h{};
    UiPoint center() const { return {x + w * .5f, y + h * .5f}; }
    bool contains(UiPoint p) const { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
    bool operator==(const UiRectangle&) const = default;
};

using UiRect = UiRectangle<int>;
using UiFloatRect = UiRectangle<float>;
