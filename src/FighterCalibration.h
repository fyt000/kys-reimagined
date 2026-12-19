#pragma once

#include <SDL3/SDL_rect.h>
#include <array>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace KysChess
{
// Root and crop are relative to the pack's original pivot, in game units.
// Contacts and the selection offset are resolved once into the new pivot's space.
struct FighterPose
{
    float scale{};
    SDL_FPoint root{};
    SDL_FPoint pick{};
    int footCount{};
    std::array<SDL_FPoint, 2> feet{};
    SDL_Rect shadow{};

    SDL_FPoint local(SDL_FPoint source) const
    {
        return {(source.x - root.x) * scale, (source.y - root.y) * scale};
    }

    SDL_FPoint anchor(int dx, int dy) const
    {
        return {(dx + root.x) * scale, (dy + root.y) * scale};
    }

    SDL_Rect shadowBounds(SDL_Rect solid, int dx, int dy) const
    {
        if (!shadow.w) return solid;
        const SDL_Rect window{dx + shadow.x, dy + shadow.y, shadow.w, shadow.h};
        SDL_Rect visible{};
        SDL_GetRectIntersection(&window, &solid, &visible);
        return visible;
    }

    // The click target follows authored pose travel. Weapons, alpha trims, and
    // changes in apparent height during a crouch do not resize it.
    SDL_FRect selection() const { return {pick.x - 36, pick.y - 112, 72, 120}; }

    // Keep foreground wall fading near the same body even when a spark or
    // raised blade extends far beyond the pose.
    SDL_FRect torso() const { return {pick.x - 15, 34 - pick.y, 30, 45}; }
};

inline std::vector<FighterPose> readFighterPoses(const std::string& data, size_t count)
{
    std::istringstream in(data);
    float scale{};
    if (!(in >> scale) || scale <= 0) throw std::invalid_argument("Invalid fighter scale");
    std::vector<FighterPose> poses(count);
    for (auto& pose : poses)
    {
        pose.scale = scale;
        if (!(in >> pose.root.x >> pose.root.y >> pose.pick.x >> pose.pick.y >> pose.footCount)
            || pose.footCount < 0 || pose.footCount > 2)
            throw std::invalid_argument("Invalid fighter pose");
        for (int i = 0; i < pose.footCount; ++i)
        {
            auto& foot = pose.feet[i];
            in >> foot.x >> foot.y;
            foot = pose.local(foot);
        }
        auto& crop = pose.shadow;
        if (!(in >> crop.x >> crop.y >> crop.w >> crop.h))
            throw std::invalid_argument("Incomplete fighter pose");
    }
    if (!(in >> std::ws).eof()) throw std::invalid_argument("Extra fighter poses");
    return poses;
}
}
