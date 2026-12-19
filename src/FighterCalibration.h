#pragma once

#include <SDL3/SDL_rect.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace KysChess
{
// Each strip stores right-up and right-down at their original IDs. The same
// number of left-facing slots immediately after them have no image on disk.
inline std::vector<int> pairedFighterFrames(const std::vector<bool>& stored)
{
    std::vector<int> pairs;
    for (int start = 0; start < int(stored.size());)
    {
        int end = start;
        while (end < int(stored.size()) && stored[end]) ++end;
        const int count = end - start;
        if (!count || count % 2) throw std::invalid_argument("Incomplete right-facing fighter strip");
        for (int i = start; i < end; ++i)
        {
            if (i + count < int(stored.size()) && stored[i + count])
                throw std::invalid_argument("Overlapping mirrored fighter frames");
            pairs.push_back(i + count);
        }
        for (int i = start; i < end; ++i) pairs.push_back(i);
        start = end + count;
    }
    return pairs;
}

// Both raw authoring coordinates and resolved battle coordinates use the
// fighter's pivot as x = 0. Preserve which sole is nearer the camera.
template<class Pose>
Pose mirrorFighterPose(Pose pose)
{
    // Subtract from positive zero to keep zero-valued editor readouts unsigned.
    pose.root.x = 0.f - pose.root.x;
    pose.pick.x = 0.f - pose.pick.x;
    for (auto& p : pose.feet) p.x = 0.f - p.x;
    pose.shadow.x = -pose.shadow.x - pose.shadow.w;
    return pose;
}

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

// A row of opaque pixels in a trimmed image, in unscaled game units.
// Shared textures can use different pivots, so the runs have no baked anchor.
struct FighterRun
{
    int16_t y, left, right;
};

// This is exclusively a rendering correction after a confirmed hit. Work in
// the visible billboard plane, where a lateral graze and a head-on impact
// have different entry points, even in a rotated view.
inline SDL_FPoint fighterContactOffset(const FighterPose& pose, std::span<const FighterRun> runs,
    int dx, int dy, SDL_FPoint contact, SDL_FPoint direction)
{
    const auto box = pose.selection();
    const auto pivot = pose.anchor(dx, dy);
    const auto length = std::hypot(direction.x, direction.y);
    if (length > 0)
    {
        direction.x /= length;
        direction.y /= length;
    }
    SDL_FPoint onPath{}, nearest{};
    float best = std::numeric_limits<float>::max(), shortest = best;
    for (const auto& run : runs)
    {
        const float y = (run.y + .5f) * pose.scale - pivot.y;
        if (y < box.y || y > box.y + box.h) continue;
        const float left = std::max(box.x, run.left * pose.scale - pivot.x);
        const float right = std::min(box.x + box.w, run.right * pose.scale - pivot.x);
        if (right <= left) continue;
        const float v = y - contact.y;
        const float horizontal = std::clamp(contact.x, left, right) - contact.x;
        const float squared = horizontal * horizontal + v * v;
        if (squared < shortest)
        {
            shortest = squared;
            nearest = {horizontal, v};
        }
        // Prefer continuing along the attack line to jumping sideways to a
        // different limb. Minimize distance² + twice the lateral distance².
        const float x = contact.x + 2 * v * direction.x * direction.y / (1 + 2 * direction.y * direction.y);
        const float u = std::clamp(x, left, right) - contact.x;
        const float across = u * direction.y - v * direction.x;
        const float score = u * u + v * v + 2 * across * across;
        if (score < best)
        {
            best = score;
            onPath = {u, v};
        }
    }
    // The burst's painted edge covers small gaps. If following the incoming
    // line costs more than the margin, take the shortest path to the sprite.
    constexpr float margin = 3, maxShift = 52, maxLateral = 16;
    if (shortest <= margin * margin || shortest == std::numeric_limits<float>::max()) return {};
    const auto closest = std::hypot(onPath.x, onPath.y) <= std::sqrt(shortest) + margin ? onPath : nearest;
    const float distance = std::hypot(closest.x, closest.y);
    const float fraction = std::min(distance - margin, maxShift) / distance;
    const SDL_FPoint shift{closest.x * fraction, closest.y * fraction};
    // Preserve the character of a straight shot on a large painted leap.
    // A glancing visual miss is preferable to chasing the pose across the screen.
    const float lateral = shift.x * direction.y - shift.y * direction.x;
    const float excess = lateral - std::clamp(lateral, -maxLateral, maxLateral);
    return {shift.x - excess * direction.y, shift.y + excess * direction.x};
}

inline std::vector<FighterPose> readFighterPoses(const std::string& data, size_t count, std::span<const int> pairs = {})
{
    assert(pairs.empty() || pairs.size() == count);
    std::istringstream in(data);
    float scale{};
    if (!(in >> scale) || scale <= 0) throw std::invalid_argument("Invalid fighter scale");
    std::vector<FighterPose> poses(count);
    for (int index = 0; index < int(count); ++index)
    {
        auto& pose = poses[index];
        if (!pairs.empty() && pairs[index] < index)
        {
            pose = mirrorFighterPose(poses[pairs[index]]);
            continue;
        }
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
