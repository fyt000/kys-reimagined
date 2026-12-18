#pragma once

#include "UiNavigation.h"
#include "UiTypes.h"
#include <cmath>
#include <limits>

template<class Enabled>
int nextUiFocus(int current, int count, int step, Enabled enabled, bool wrap = true)
{
    if (current < 0 || current >= count) current = step < 0 ? count : -1;
    for (int visited = 0; visited < count; ++visited)
    {
        current += step;
        if (current < 0 || current >= count)
        {
            if (!wrap) break;
            current = step < 0 ? count - 1 : 0;
        }
        if (enabled(current)) return current;
    }
    return -1;
}

inline int nextUiFocus(int current, int count, int step = 1)
{
    return nextUiFocus(current, count, step, [](int) { return true; });
}

template<class Frame, class Enabled>
int spatialUiFocus(int current, int count, UiNavigation direction, Frame frame, Enabled enabled)
{
    if (current < 0) return nextUiFocus(-1, count, 1, enabled);
    const auto origin = frame(current).center();
    float best = std::numeric_limits<float>::max();
    int chosen = current;
    for (int i = 0; i < count; ++i)
    {
        if (i == current || !enabled(i)) continue;
        const auto [x, y] = frame(i).center() - origin;
        const float forward = direction.dx() * x + direction.dy() * y;
        if (forward <= 0) continue;
        const float across = std::abs(direction.dx() * y - direction.dy() * x);
        if (float score = forward + across * 3; score < best)
        {
            best = score;
            chosen = i;
        }
    }
    return chosen;
}
