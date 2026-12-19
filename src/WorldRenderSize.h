#pragma once

#include <SDL3/SDL_render.h>
#include <algorithm>

namespace WorldRender
{
// Use eighths to keep common desktop modes pixel-exact and avoid reallocating
// two large textures for every pixel while the user drags a window edge.
constexpr int StepsPerUnit = 8;
constexpr int QhdSteps = 2 * StepsPerUnit;

inline bool initializeTarget(SDL_Renderer* renderer, SDL_Texture* target, int logicalW, int logicalH)
{
    if (!SDL_SetTextureScaleMode(target, SDL_SCALEMODE_LINEAR)
        || !SDL_SetRenderTarget(renderer, target)
        || !SDL_SetRenderScale(renderer, float(target->w) / logicalW, float(target->h) / logicalH))
        return false;

    // A new target can be presented or receive a translucent old frame before a scene draws.
    SDL_FColor previous;
    if (!SDL_GetRenderDrawColorFloat(renderer, &previous.r, &previous.g, &previous.b, &previous.a)) return false;
    const bool cleared = SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer);
    return SDL_SetRenderDrawColorFloat(renderer, previous.r, previous.g, previous.b, previous.a) && cleared;
}

constexpr int scaleSteps(int logicalW, int logicalH, SDL_Rect output, int textureLimit, bool software)
{
    if (software) return StepsPerUnit;
    const int desired = std::max((output.w * StepsPerUnit + logicalW - 1) / logicalW,
        (output.h * StepsPerUnit + logicalH - 1) / logicalH);
    int cap = QhdSteps;
    if (textureLimit > 0)
        cap = std::min(cap, textureLimit * StepsPerUnit / std::max(logicalW, logicalH));
    return std::clamp(desired, StepsPerUnit, std::max(StepsPerUnit, cap));
}

constexpr bool needsNativeLayer(SDL_Rect output, int worldW, int worldH, bool software)
{
    return !software && (output.w > worldW || output.h > worldH);
}

// Crop rectangles come from the logical camera. Transform both edges together
// so adjacent regions agree even at fractional render scales.
inline SDL_Rect pixelRect(SDL_Rect rect, int pixelW, int pixelH, int logicalW, int logicalH)
{
    const auto x = [=](int value) { return (value * pixelW + logicalW / 2) / logicalW; };
    const auto y = [=](int value) { return (value * pixelH + logicalH / 2) / logicalH; };
    return {x(rect.x), y(rect.y), x(rect.x + rect.w) - x(rect.x), y(rect.y + rect.h) - y(rect.y)};
}
}
