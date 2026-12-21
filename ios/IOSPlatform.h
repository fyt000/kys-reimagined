#pragma once

#include "PointerInput.h"
#include "WorldRenderSize.h"

#include <algorithm>

namespace KysIOS
{
inline constexpr int BackButtonSize = 44;

bool initializePaths();
void installBackButton(SDL_Window* window);

// SDL finger events cover the entire window, including the unsafe margins.
// Use the existing letterbox for the UIKit button whenever it fits.
inline PresentGeometrySnapshot layout(PresentLayoutInput input, SDL_Rect safe, std::uint64_t revision)
{
    // UIKit may report transitional bounds too small to fit the control.
    if (safe.w <= BackButtonSize || safe.h <= BackButtonSize)
        return computePresentLayout(input, revision);
    const auto windowWidth = input.windowWidth;
    const auto windowHeight = input.windowHeight;
    input.windowWidth = safe.w;
    input.windowHeight = safe.h;
    auto geometry = computePresentLayout(input, revision);
    auto& rect = geometry.presentRect;
    if (safe.w - rect.w < BackButtonSize && safe.h - rect.h < BackButtonSize)
    {
        // Reserve the edge which leaves the larger game canvas.
        if ((safe.w - BackButtonSize) * rect.h >= (safe.h - BackButtonSize) * rect.w)
            input.windowWidth -= BackButtonSize;
        else
            input.windowHeight -= BackButtonSize;
        geometry = computePresentLayout(input, revision);
    }
    else if (safe.w - rect.w >= BackButtonSize)
        rect.x = std::min(rect.x, safe.w - rect.w - BackButtonSize);
    else
        rect.y = std::min(rect.y, safe.h - rect.h - BackButtonSize);

    rect.x += safe.x;
    rect.y += safe.y;
    geometry.windowWidth = windowWidth;
    geometry.windowHeight = windowHeight;
    return geometry;
}

inline SDL_Rect pixelRect(const PresentGeometrySnapshot& geometry, int width, int height)
{
    // The drawable can be ready before UIKit reports the first window size.
    if (!geometry.revision) return {};
    return WorldRender::pixelRect(geometry.presentRect, width, height, geometry.windowWidth, geometry.windowHeight);
}
}
