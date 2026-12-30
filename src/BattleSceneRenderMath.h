#ifndef KYS_SRC_BATTLE_SCENE_RENDER_MATH_H
#define KYS_SRC_BATTLE_SCENE_RENDER_MATH_H

#include "BattleFightLayout.h"
#include "BiomeKit.h"
#include "BattleProjection.h"
#include "BattleWugongVfx.h"
#include "Engine.h"
#include "FighterCalibration.h"
#include "Point.h"
#include "TextureUpload.h"
#include "Types.h"
#include "UiTypes.h"
#include "battle/BattleFacing.h"
#include "battle/BattleMath.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory_resource>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

namespace BattleSceneRenderMath
{
inline constexpr int ClassicActorLightCellSize = 16;
inline constexpr int PaperActorLightCellSize = 16;
inline constexpr float PaperCameraMinHeight = 80.f;

// Classic projects altitude into the picture, but the footprint determines
// depth. Preserve the original order of attachments sharing one anchor.
template<class Sprite>
void sortClassicSprites(std::vector<Sprite>& sprites, Pointf Sprite::*foot, bool Sprite::*corpse)
{
    for (std::size_t i = 0; i < sprites.size(); ++i) sprites[i].insertionOrder = i;
    std::sort(sprites.begin(), sprites.end(), [=](const Sprite& a, const Sprite& b) {
        const auto& left = a.*foot;
        const auto& right = b.*foot;
        if (left.y != right.y) return left.y < right.y;
        if (a.*corpse != b.*corpse) return a.*corpse;
        if (left.x != right.x) return left.x < right.x;
        return a.insertionOrder < b.insertionOrder;
    });
}

// A sole in a painted stance may be in front of or behind the upright billboard.
// Intersect its view ray with the ground. Leave simulation altitude out of the
// intersection so knockback lifts the sprite away from its shadow.
inline Pointf paperSoleOnGround(Pointf camera, Pointf actor, Pointf right, FPoint sole)
{
    const Pointf point = Pointf{actor.x, actor.y, -sole.y} + right * sole.x;
    const float t = camera.z / (camera.z - point.z);
    return {std::lerp(camera.x, point.x, t), std::lerp(camera.y, point.y, t), 0};
}

inline SDL_FRect fighterSelection(const KysChess::FighterPose* pose, float top)
{
    if (pose) return pose->selection();
    const float height = std::min(128.f, top);
    return {-36, -height, 72, height + 8};
}

// Use the same frame-local bounds for billboard grounding and shadow projection.
// Kit props have a Classic pivot offset and a faint painted oval below the solid base.
inline std::optional<Rect> paperSilhouetteBounds(Rect source, std::optional<Rect> alphaBounds,
    const SpriteShadowFootprint* prop)
{
    if (prop && prop->valid) alphaBounds = prop->solidBounds;
    const Rect frame{0, 0, source.w, source.h};
    Rect crop{};
    if (!alphaBounds || !SDL_GetRectIntersection(&frame, &*alphaBounds, &crop)) return std::nullopt;
    return crop;
}

inline float groundedSilhouetteTop(float dy, float scale, const std::optional<Rect>& bounds)
{
    if (!bounds || bounds->w <= 0 || bounds->h <= 0) return dy;
    return std::min(dy, static_cast<float>(bounds->y + bounds->h) * scale);
}

// Frame-local horizontal offsets and heights above the feet. Bound the influence of
// arms and raised weapons, while following a crouch or a cropped HD frame.
inline SDL_FRect fighterTorso(Rect solid, float dx, float top)
{
    const float height = std::min(float(solid.h), 108.f);
    const float width = std::min(float(solid.w), height * .28f);
    const float left = solid.x - dx;
    const float x = std::clamp(-width * .5f, left, left + (solid.w - width));
    return {x, top - (solid.y + solid.h) + height * .32f, width, height * .42f};
}

// The union grows in painter's order. Most walls are far from every visible fighter.
class VisibleTorsos
{
public:
    VisibleTorsos(std::pmr::memory_resource* memory, std::size_t capacity) : bodies_(memory)
    {
        bodies_.reserve(capacity);
    }

    void add(SDL_FRect body)
    {
        if (empty())
        {
            left_ = body.x;
            top_ = body.y;
            right_ = body.x + body.w;
            bottom_ = body.y + body.h;
        }
        else
        {
            left_ = std::min(left_, body.x);
            top_ = std::min(top_, body.y);
            right_ = std::max(right_, body.x + body.w);
            bottom_ = std::max(bottom_, body.y + body.h);
        }
        bodies_.push_back(body);
    }

    bool empty() const { return bodies_.empty(); }

    std::span<const SDL_FRect> candidates(SDL_FRect wall) const
    {
        if (wall.x >= right_ || wall.y >= bottom_ || wall.x + wall.w <= left_ || wall.y + wall.h <= top_)
            return {};
        return bodies_;
    }

private:
    std::pmr::vector<SDL_FRect> bodies_;
    float left_{}, top_{}, right_{}, bottom_{};
};

inline float wallFadeOpacity(float t)
{
    return 1.f - .46f * t * t * (3.f - 2.f * t);
}

// A fighter can be sorted in front of a wall while straddling its base.
// Measure distance to the diamond in world coordinates, allowing half a stance
// beyond its edge so the fade eases out as the fighter steps clear.
inline constexpr float WallStanceMargin = 14.f;
inline float wallContactOpacity(Pointf foot, Pointf center, float tileWidth)
{
    const float distance = std::abs(foot.x - center.x) + std::abs(foot.y - center.y);
    return wallFadeOpacity(1.f - std::clamp((distance - tileWidth) / WallStanceMargin, 0.f, 1.f));
}

inline float wallBaseOpacity(std::span<const Pointf> feet, Pointf center, float tileWidth)
{
    float opacity = 1.f;
    for (const auto& p : feet)
        opacity = std::min(opacity, wallContactOpacity(p, center, tileWidth));
    return opacity;
}

// Wall art extends past the half-tile join. Hold the shared shade across
// that overlap and interpolate only along the middle of the wall face.
inline float classicWallShade(float offset, float tileWidth, float left, float right)
{
    return std::lerp(left, right, std::clamp(.5f + offset * 2.f / tileWidth, 0.f, 1.f));
}

// Adjacent wall faces sample the same soft ellipse in screen space.
struct WallFade
{
    FPoint center;
    float opacity;
    float radiusX, radiusY;
    // A stack of foreground sprites can accumulate substantial opacity even
    // near the center. A flat core keeps the subject visible through the stack.
    float coreFraction{};

    static WallFade classic(FPoint foot, float opacity, float scale = 1.f)
    {
        return {{foot.x, foot.y - 52.f * scale}, opacity, 36.f * scale, 68.f * scale};
    }

    bool intersects(SDL_FRect wall) const
    {
        return wall.x < center.x + radiusX && wall.x + wall.w > center.x - radiusX
            && wall.y < center.y + radiusY && wall.y + wall.h > center.y - radiusY;
    }

    float sample(FPoint p) const
    {
        const float x = (p.x - center.x) / radiusX;
        const float y = (p.y - center.y) / radiusY;
        float t = std::min(1.f, x * x + y * y);
        if (coreFraction > 0)
        {
            const float core = coreFraction * coreFraction;
            t = std::max(0.f, (t - core) / (1.f - core));
        }
        return std::lerp(opacity, 1.f, t * t * (3.f - 2.f * t));
    }
};

inline float wallOpacityAt(std::span<const WallFade> fades, FPoint screen)
{
    float opacity = 1.f;
    for (const auto& fade : fades) opacity = std::min(opacity, fade.sample(screen));
    return opacity;
}

class FighterWallFades
{
    struct Fighter
    {
        int id;
        Pointf foot;
        WallFade fade;
        bool drawn{};
    };
    std::pmr::vector<Fighter> fighters_;
    std::pmr::vector<WallFade> nearby_;

public:
    FighterWallFades(std::pmr::memory_resource* memory, std::size_t count) : fighters_(memory), nearby_(memory)
    {
        fighters_.reserve(count);
        nearby_.reserve(count);
    }

    void clear() { fighters_.clear(); }
    void add(int id, Pointf foot, WallFade fade) { fighters_.push_back({id, foot, fade}); }
    // Actors already submitted in painter order need no speculative contact or ID lookup.
    void addDrawn(WallFade fade)
    {
        fade.opacity = wallFadeOpacity(1.f);
        fighters_.push_back({-1, {}, fade, true});
    }

    void markDrawn(int id, float foregroundOpacity = wallFadeOpacity(1.f))
    {
        for (auto& fighter : fighters_)
            if (fighter.id == id)
            {
                fighter.drawn = true;
                fighter.fade.opacity = foregroundOpacity;
                return;
            }
    }

    // Valid until the next wall. Before a fighter is drawn, include the full
    // contact distance plus one neighboring cell so the fade crosses the join.
    std::span<const WallFade> forWall(SDL_FRect bounds, Pointf center, float tileWidth)
    {
        nearby_.clear();
        for (const auto& fighter : fighters_)
        {
            if (!fighter.fade.intersects(bounds)) continue;
            if (!fighter.drawn && (fighter.fade.opacity == 1.f || std::abs(fighter.foot.x - center.x)
                + std::abs(fighter.foot.y - center.y) > 3 * tileWidth + WallStanceMargin)) continue;
            nearby_.push_back(fighter.fade);
        }
        return nearby_;
    }
};

struct PaperWallStyle
{
    std::array<float, 4> shade{1, 1, 1, 1};
    std::span<const WallFade> fades;

    SDL_FColor sample(SDL_FColor color, FPoint screen, float u, float v) const
    {
        const float light = std::lerp(std::lerp(shade[0], shade[1], u), std::lerp(shade[3], shade[2], u), v);
        return {color.r * light, color.g * light, color.b * light, color.a * wallOpacityAt(fades, screen)};
    }
};

// Only torsos already submitted in painter's order participate. Measure the covered
// fraction of the torso, so a nearby wall or a grazing sleeve does not trigger a fade.
inline float wallOpacity(const VisibleTorsos& torsos, SDL_FRect wall, auto coveredArea)
{
    float coverage = 0;
    for (const auto& torso : torsos.candidates(wall))
    {
        const float left = std::max(wall.x, torso.x);
        const float right = std::min(wall.x + wall.w, torso.x + torso.w);
        if (left >= right) continue;
        const float top = std::max(wall.y, torso.y);
        const float bottom = std::min(wall.y + wall.h, torso.y + torso.h);
        if (top >= bottom) continue;
        const SDL_FRect overlap{left, top, right - left, bottom - top};
        const float area = torso.w * torso.h;
        if (overlap.w * overlap.h <= std::max(.30f, coverage) * area) continue;
        coverage = std::max(coverage, coveredArea(overlap) / area);
        if (coverage >= .80f) break;
    }
    const float t = std::clamp((coverage - .30f) * 2.f, 0.f, 1.f);
    return wallFadeOpacity(t);
}

inline float classicWallOpacity(const VisibleTorsos& torsos, SDL_FRect wall,
    const std::array<Uint16, 16>& rows)
{
    return wallOpacity(torsos, wall, [&](SDL_FRect overlap) {
        // Weight partial cells continuously as fighters cross the coarse alpha mask.
        const float w = wall.w / 16, h = wall.h / 16;
        float area = 0;
        for (int y = 0; y < 16; ++y)
        {
            const float top = wall.y + y * h;
            const float dy = std::min(top + h, overlap.y + overlap.h) - std::max(top, overlap.y);
            if (dy <= 0) continue;
            for (int x = 0; x < 16; ++x)
            {
                if (!(rows[y] & (1 << x))) continue;
                const float left = wall.x + x * w;
                area += dy * std::max(0.f, std::min(left + w, overlap.x + overlap.w) - std::max(left, overlap.x));
            }
        }
        return area;
    });
}

inline SDL_FRect paperWallBounds(const std::array<FPoint, 4>& quad)
{
    const auto [left, right] = std::ranges::minmax(quad, {}, &FPoint::x);
    const auto [top, bottom] = std::ranges::minmax(quad, {}, &FPoint::y);
    return {left.x, top.y, right.x - left.x, bottom.y - top.y};
}

inline float paperWallOpacity(const VisibleTorsos& torsos, const std::array<FPoint, 4>& quad)
{
    const auto wall = paperWallBounds(quad);
    return wallOpacity(torsos, wall, [&](SDL_FRect overlap) {
        // Integrate the width inside the projected face, excluding the empty corners
        // of slanted sides and diamond-shaped caps.
        const float step = overlap.h / 8;
        float area = 0;
        for (int i = 0; i < 8; ++i)
        {
            const float y = overlap.y + (i + .5f) * step;
            float x0 = wall.x + wall.w, x1 = wall.x;
            auto a = quad.back();
            for (auto b : quad)
            {
                if ((a.y > y) != (b.y > y))
                {
                    const float x = std::lerp(a.x, b.x, (y - a.y) / (b.y - a.y));
                    x0 = std::min(x0, x);
                    x1 = std::max(x1, x);
                }
                a = b;
            }
            area += step * std::max(0.f, std::min(x1, overlap.x + overlap.w) - std::max(x0, overlap.x));
        }
        return area;
    });
}

inline int cyclicPropFrameIndex(int frameCount, double timeSeconds, int phaseOffset = 0)
{
    if (frameCount <= 1)
    {
        return 0;
    }
    constexpr double kPropAnimationFps = 7.5;
    const double wrapped = std::fmod(std::max(0.0, timeSeconds) * kPropAnimationFps, static_cast<double>(frameCount));
    const int base = static_cast<int>(std::floor(wrapped));
    int idx = (base + phaseOffset) % frameCount;
    if (idx < 0)
    {
        idx += frameCount;
    }
    return idx;
}

inline bool hasLightColor(Color color)
{
    return (color.r | color.g | color.b) != 0;
}

inline void collectLitTriangles(std::span<const Color> colors, std::span<const int> indices,
    std::vector<int>& litIndices)
{
    assert(indices.size() % 3 == 0);
    litIndices.clear();
    litIndices.reserve(indices.size());
    for (std::size_t i = 0; i < indices.size(); i += 3)
    {
        const int a = indices[i], b = indices[i + 1], c = indices[i + 2];
        // Preserve interpolation between lit and shadowed areas; skip only triangles where all three vertices are unlit.
        if (hasLightColor(colors[a]) || hasLightColor(colors[b]) || hasLightColor(colors[c]))
        {
            litIndices.insert(litIndices.end(), {a, b, c});
        }
    }
}

constexpr void writeGridIndices(int columns, int rows, std::span<int> indices, int base = 0)
{
    assert(indices.size() == static_cast<std::size_t>(columns * rows * 6));
    auto* next = indices.data();
    const int stride = columns + 1;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column)
        {
            const int a = base + row * stride + column, b = a + stride;
            *next++ = a;
            *next++ = a + 1;
            *next++ = b + 1;
            *next++ = b + 1;
            *next++ = b;
            *next++ = a;
        }
}

struct ConductionMesh
{
    static constexpr int Steps = 16;
    BattleVfxProjection tip;
    std::array<FPoint, (Steps + 1) * 2> destination, source;
    std::array<Color, (Steps + 1) * 2> colors;
    static constexpr auto indices = [] {
        std::array<int, Steps * 6> result{};
        writeGridIndices(1, Steps, result);
        return result;
    }();

    struct Ribbon
    {
        float textureStart{};
        bool flip{};
        bool curved{};
    };

    bool build(const BattleConductionPath& path, const BattleVfxProjector& project,
        FPoint atlasOrigin, FPoint size, float width, float alpha)
    {
        auto direction = path.to - path.from;
        direction.normXYTo(1);
        return buildRibbon([&](float t) { return project(path.at(std::lerp(path.tail, path.head, t)), direction); },
            atlasOrigin, size, width, alpha, {.textureStart = path.tail, .flip = path.flip});
    }

    bool buildRibbon(const auto& sample, FPoint atlasOrigin, FPoint size, float width, float alpha,
        Ribbon ribbon)
    {
        // Project the whole visible span so a bolt cannot bridge an occluded interval.
        std::array<BattleVfxProjection, Steps + 1> points;
        for (int i = 0; i <= Steps; ++i)
        {
            const auto p = sample(float(i) / Steps);
            if (!p) return false;
            points[i] = *p;
        }
        tip = points.back();
        auto axis = tip.anchor - points.front().anchor;
        const float length = axis.norm();
        if (length < 1) return false;
        axis.normXYTo(1);
        for (int i = 0; i <= Steps; ++i)
        {
            const float t = float(i) / Steps;
            // Adjacent strips share both edge vertices, including on a tight return arc.
            if (ribbon.curved)
            {
                axis = points[std::min(i + 1, Steps)].anchor - points[std::max(i - 1, 0)].anchor;
                axis.normXYTo(1);
            }
            const Pointf normal{-axis.y, axis.x};
            const float scale = std::clamp(points[i].scale, .65f, 1.6f);
            const float halfWidth = .5f * std::min(width * scale, length * .58f);
            // Unfold a complete bolt to the moving spark, then cut away its spent tail.
            const float u = std::lerp(ribbon.textureStart, 1.f, t);
            const auto opacity = static_cast<uint8_t>(alpha * std::min(t * 8, 1.f));
            for (int side = 0; side < 2; ++side)
            {
                const int j = i * 2 + side;
                const auto edge = points[i].anchor + normal * (side ? halfWidth : -halfWidth);
                destination[j] = {edge.x, edge.y};
                source[j] = {atlasOrigin.x + u * size.x, atlasOrigin.y + (ribbon.flip ? 1 - side : side) * size.y};
                colors[j] = {255, 255, 255, opacity};
            }
        }
        return true;
    }
};

struct SpriteSurfaceMesh
{
    std::vector<Pointf> local;
    std::vector<FPoint> source;
    std::vector<int> indices;
    std::size_t stride{};

    void build(FPoint size, FPoint anchor, float cellSize,
        const std::optional<Rect>& alphaBounds = std::nullopt);
};

inline void SpriteSurfaceMesh::build(FPoint size, FPoint anchor, float cellSize,
    const std::optional<Rect>& alphaBounds)
{
    assert(size.x > 0 && size.y > 0 && cellSize > 0);
    const int fullColumns = static_cast<int>(std::ceil(size.x / cellSize));
    const int fullRows = static_cast<int>(std::ceil(size.y / cellSize));
    int firstColumn = 0, firstRow = 0;
    int columns = fullColumns, rows = fullRows;
    if (alphaBounds)
    {
        const auto& [x, y, w, h] = *alphaBounds;
        if (w == 0 || h == 0)
        {
            local.clear();
            source.clear();
            indices.clear();
            stride = 0;
            return;
        }
        // Preserve original mesh sample positions plus a 1-pixel filter margin.
        firstColumn = static_cast<int>(std::max(0, x - 1) * fullColumns / size.x);
        firstRow = static_cast<int>(std::max(0, y - 1) * fullRows / size.y);
        columns = std::min(fullColumns, static_cast<int>(std::ceil((x + w + 1) * fullColumns / size.x))) - firstColumn;
        rows = std::min(fullRows, static_cast<int>(std::ceil((y + h + 1) * fullRows / size.y))) - firstRow;
    }
    const auto previousStride = stride;
    stride = columns + 1;
    const auto vertexCount = stride * (rows + 1);
    local.resize(vertexCount);
    source.resize(vertexCount);
    for (int column = 0; column <= columns; ++column)
    {
        const float x = size.x * (firstColumn + column) / fullColumns;
        local[column].x = x - anchor.x;
        source[column].x = x;
    }
    for (int row = 0; row <= rows; ++row)
    {
        const float y = size.y * (firstRow + row) / fullRows;
        for (int column = 0; column <= columns; ++column)
        {
            const auto index = row * stride + column;
            local[index] = {local[column].x, 0, anchor.y - y};
            source[index] = {source[column].x, y};
        }
    }
    const auto indexCount = std::size_t(columns) * rows * 6;
    if (previousStride != stride || indices.size() != indexCount)
    {
        indices.resize(indexCount);
        writeGridIndices(columns, rows, indices);
    }
}

inline float projectedProjectileAngle(FPoint from, FPoint to)
{
    return std::atan2(to.y - from.y, to.x - from.x);
}

// TextureManager subtracts the unscaled index anchor; pre-compensate so the scaled, rotated tip still lands at the target point.
inline FPoint directionalSpriteRenderPosition(FPoint position, FPoint size, FPoint anchor,
    FPoint scale, float radians)
{
    const FPoint center{float(int(size.x * scale.x)) / 2, float(int(size.y * scale.y)) / 2};
    const FPoint local{anchor.x * scale.x - center.x, anchor.y * scale.y - center.y};
    const float cos = std::cos(radians), sin = std::sin(radians);
    const FPoint rotated{local.x * cos - local.y * sin, local.x * sin + local.y * cos};
    return {position.x + anchor.x - center.x - rotated.x,
        position.y + anchor.y - center.y - rotated.y};
}

struct DirectionalSpriteMesh
{
    std::array<FPoint, 6> positions{};
    std::array<FPoint, 6> source{};
    std::array<float, 6> opacity{};
};

// A rotated or partially revealed strike can cross the viewport with its anchor outside it.
inline bool spriteIntersectsCanvas(const DirectionalSpriteMesh& mesh, int width, int height)
{
    float left = mesh.positions[0].x, right = left, top = mesh.positions[0].y, bottom = top;
    for (auto p : mesh.positions)
    {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
        top = std::min(top, p.y);
        bottom = std::max(bottom, p.y);
    }
    return right > 0 && bottom > 0 && left < width && top < height;
}

inline DirectionalSpriteMesh revealedDirectionalSprite(FPoint position, FPoint size,
    FPoint anchor, FPoint scale, float radians, float reveal, FPoint atlasOrigin, int pixelsPerUnit,
    float cropLeft = 0)
{
    assert(reveal >= 0 && reveal <= 1);
    DirectionalSpriteMesh mesh;
    // Clip the full-size sprite from the hand plane as it leaves; feather the cut edge without squashing the core or tail.
    const float left = (anchor.x + cropLeft) * (1 - reveal) - cropLeft;
    const float feather = reveal < 1 ? std::clamp((anchor.x - left) * .4f, 0.f, 12.f) : 0;
    // Intersect the original reveal ramp with the retained pixels.
    const std::array columns{std::clamp(left, 0.f, size.x), std::clamp(left + feather, 0.f, size.x), size.x};
    const float cos = std::cos(radians), sin = std::sin(radians);
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 2; ++row)
        {
            const int i = col * 2 + row;
            mesh.source[i] = {atlasOrigin.x + columns[col] * pixelsPerUnit,
                atlasOrigin.y + row * size.y * pixelsPerUnit};
            const FPoint local{(columns[col] - anchor.x) * scale.x,
                (row * size.y - anchor.y) * scale.y};
            mesh.positions[i] = {position.x + local.x * cos - local.y * sin,
                position.y + local.x * sin + local.y * cos};
            mesh.opacity[i] = feather > 0 && columns[col] < left + feather
                ? std::clamp((columns[col] - left) / feather, 0.f, 1.f) : 1.f;
        }
    return mesh;
}

inline constexpr int HurtFlashFrames = 4;

inline float unitShakeOffset(int remainingShakeFrames, int unitId)
{
    // Shake tracks the hit effect's own remaining frames so it pauses in sync during hitstop and slow motion.
    uint32_t state = static_cast<uint32_t>(remainingShakeFrames)
        ^ (static_cast<uint32_t>(unitId) * 0x9e3779b9u);
    state ^= state >> 16;
    state *= 0x7feb352du;
    state ^= state >> 15;
    state *= 0x846ca68bu;
    state ^= state >> 16;
    return -2.5f + static_cast<float>(state & 0xffffu) * (5.0f / 65535.0f);
}

inline Pointf realTowardsFromFaceTowards(int faceTowards)
{
    return KysChess::Battle::realTowardsFromFaceTowards(faceTowards);
}

inline int calRenderUnitPic(const BattleFightLayout& layout, const Pointf& realTowards, int style, int frame)
{
    const int facing = realTowardsToFaceTowards(realTowards);
    const int strip = layout.resolve(style);
    if (strip < 0) return facing;

    const auto& counts = layout.counts;
    const int first = 4 * std::accumulate(counts.begin(), counts.begin() + strip, 0);
    const bool idle = style < 0 || style >= BattleFightLayout::StyleCount;
    return first + counts[strip] * facing + (idle ? 0 : std::min(frame, counts[strip] - 1));
}

inline void decreaseToZero(int& value)
{
    if (value > 0)
    {
        --value;
    }
}

template <typename T>
void decreaseToZero(T& value, T step)
{
    if (value > 0)
    {
        value -= step;
    }
    if (value < 0)
    {
        value = 0;
    }
}

inline Color hurtFlashColor(int timer, const Color& baseColor)
{
    if (timer <= 0)
    {
        return baseColor;
    }

    // Brief warm highlight preserves outfit colors instead of repeatedly washing the whole body in red.
    const float amount = .22f * std::clamp(float(timer) / HurtFlashFrames, 0.0f, 1.0f);
    const auto lift = [amount](std::uint8_t channel, int highlight) {
        return static_cast<std::uint8_t>(channel + (255 - channel) * amount * highlight / 255);
    };
    return {lift(baseColor.r, 255), lift(baseColor.g, 190), lift(baseColor.b, 150), baseColor.a};
}

inline Rect classicZoomSourceRect(Rect baseWorld, Rect zoomedWorld, Rect sceneDestination, int sceneW, int sceneH)
{
    const int x = std::clamp(sceneDestination.x + (zoomedWorld.x - baseWorld.x), 0, std::max(0, sceneW - 1));
    const int y = std::clamp(sceneDestination.y + (zoomedWorld.y - baseWorld.y), 0, std::max(0, sceneH - 1));
    const int w = std::clamp(zoomedWorld.w, 1, std::max(1, sceneW - x));
    const int h = std::clamp(zoomedWorld.h, 1, std::max(1, sceneH - y));
    return {x, y, w, h};
}

struct ClassicOverlayTransform
{
    FPoint origin{};
    FPoint scale{1.0f, 1.0f};
    Rect sceneSource{};

    FPoint worldToUi(double wx, double wy) const
    {
        return {
            static_cast<float>((wx - origin.x) * scale.x),
            static_cast<float>((wy - origin.y) * scale.y),
        };
    }
};

// Classic 2D sprites draw into the scene target at 1:1, then the cropped sceneSource stretches to uiW x uiH.
inline ClassicOverlayTransform makeClassicOverlayTransform(
    Rect baseWorld, Rect sceneDestination, Rect sceneSource, int uiW, int uiH)
{
    const float sx = sceneSource.w > 0 ? float(uiW) / sceneSource.w : 1.0f;
    const float sy = sceneSource.h > 0 ? float(uiH) / sceneSource.h : 1.0f;
    return {
        {float(baseWorld.x - sceneDestination.x + sceneSource.x),
         float(baseWorld.y - sceneDestination.y + sceneSource.y)},
        {sx, sy},
        sceneSource,
    };
}

inline Pointf clampPaperCameraCenter(Pointf center, float groundWidth, float groundHeight)
{
    assert(groundWidth > 0.0f);
    assert(groundHeight > 0.0f);
    center.x = std::clamp(center.x, 0.0f, groundWidth);
    center.y = std::clamp(center.y, 0.0f, groundHeight);
    center.z = 0.0f;
    return center;
}

// Classic uses the texture pivot as-is. Paper grounds the visible bottom at the feet.
inline float classicRoleInfoAnchorZ(int textureDy, const std::optional<Rect>& bounds)
{
    return static_cast<float>(std::max(0, textureDy - (bounds ? bounds->y : 0)));
}

inline float paperRoleInfoAnchorZ(int textureDy, const std::optional<Rect>& bounds)
{
    const float top = groundedSilhouetteTop(static_cast<float>(textureDy), 1.0f, bounds);
    return std::max(0.0f, top - (bounds ? bounds->y : 0));
}

inline constexpr int StatusBarWidth = 48;
inline constexpr int StatusBarHeight = 6;
inline constexpr int ManaBarHeight = 3;
inline constexpr int CooldownBarHeight = 2;
inline constexpr int RecoveryBarHeight = 4;
inline constexpr int ManaOffset = StatusBarHeight + 1;
inline constexpr int ActionOffset = ManaOffset + ManaBarHeight + 1;
inline constexpr int StatusBarStackHeight = ActionOffset + RecoveryBarHeight;
inline constexpr float OverlapBackBarOpacity = 0.62f;

inline int statusBarFillWidth(int value, int maximum)
{
    assert(maximum > 0);
    if (value <= 0) return 0;
    if (value >= maximum) return StatusBarWidth;
    // The first and last pixels distinguish critical health from zero, and damage from full health.
    return std::clamp(int(std::round(double(value) * StatusBarWidth / maximum)), 1, StatusBarWidth - 1);
}

struct RoleBarAnchor
{
    int unitId{};
    UiPoint head;
};

enum class BarLayer { Action, Mana, Pause, Health };

inline UiRect roleHealthBar(UiPoint head, int viewportTop)
{
    // Reserve the tall stun row even when idle. Only the viewport edge can move HP.
    const int top = int(std::round(head.y)) - StatusBarStackHeight - 3;
    return {int(std::round(head.x)) - StatusBarWidth / 2,
        head.y >= viewportTop ? std::max(top, viewportTop + 3) : top, StatusBarWidth, StatusBarHeight};
}

inline constexpr UiRect roleBarStackBounds(UiRect hp, bool feignedDeath = false, bool controlled = false)
{
    if (feignedDeath)
        return {hp.x - 1, hp.y + ActionOffset - 1, StatusBarWidth + 2, RecoveryBarHeight + 2};
    // Controlled bars draw a 6 px pause backing starting at ActionOffset - 1 (extending to ActionOffset + 5).
    const int height = controlled ? (ActionOffset + 6) : (ActionOffset + CooldownBarHeight + 2);
    return {hp.x - 1, hp.y - 1, StatusBarWidth + 2, height};
}

inline constexpr bool roleBarsOverlap(UiRect a, UiRect b)
{
    return a.x < b.x + b.w && a.x + a.w > b.x && a.y < b.y + b.h && a.y + a.h > b.y;
}

inline constexpr bool isLowHealthForBarPriority(int hp, int maxHp)
{
    return maxHp > 0 && std::int64_t{hp} * 4 < maxHp;
}

inline bool isRoleBarOccludedByFront(std::span<const UiRect> sortedStackBounds, std::size_t index)
{
    const UiRect bounds = sortedStackBounds[index];
    for (std::size_t front = index + 1; front < sortedStackBounds.size(); ++front)
    {
        if (roleBarsOverlap(bounds, sortedStackBounds[front])) return true;
    }
    return false;
}

inline UiFloatRect barHitBounds(UiRect bar, Rect source, UiSize canvas)
{
    const float sx = float(canvas.w) / source.w;
    const float sy = float(canvas.h) / source.h;
    return {(bar.x - 1 - source.x) * sx, (bar.y - 1 - source.y) * sy, (bar.w + 2) * sx, (bar.h + 2) * sy};
}

inline void sortRoleBarAnchors(std::span<RoleBarAnchor> anchors, int inspectedUnitId)
{
    std::ranges::sort(anchors, [inspectedUnitId](const auto& a, const auto& b)
    {
        if ((a.unitId == inspectedUnitId) != (b.unitId == inspectedUnitId)) return b.unitId == inspectedUnitId;
        if (a.head.y != b.head.y) return a.head.y < b.head.y;
        return a.unitId < b.unitId;
    });
}

template<class Draw>
void forEachSortedRoleBar(std::span<const RoleBarAnchor> sortedAnchors, int inspectedUnitId, Draw draw)
{
    // Paint back to front in each layer. Pause glyphs sit above Mana and below Health.
    constexpr std::array layers{BarLayer::Action, BarLayer::Mana, BarLayer::Pause, BarLayer::Health};
    for (const auto layer : layers)
        for (std::size_t i = 0; i < sortedAnchors.size(); ++i)
            draw(i, sortedAnchors[i], layer, sortedAnchors[i].unitId == inspectedUnitId);
}

template<class Draw>
void forEachRoleBar(std::span<RoleBarAnchor> anchors, int inspectedUnitId, Draw draw)
{
    sortRoleBarAnchors(anchors, inspectedUnitId);
    forEachSortedRoleBar(anchors, inspectedUnitId,
        [&](std::size_t, const RoleBarAnchor& anchor, BarLayer layer, bool inspected)
        {
            draw(anchor, layer, inspected);
        });
}

inline float paperFloatingTextAnchorZ()
{
    return 80.0f;
}

// Inverse of the renderer's isometric building sweep, for attachments on sparse supports.
inline bool inBuildingRegion(Point cell, Point center, int halfWidth, int minSum, int maxSum)
{
    const int sum = cell.x - center.x + cell.y - center.y;
    return sum >= minSum && sum <= maxSum && std::abs(cell.x - center.x - sum / 2) <= halfWidth;
}

inline bool isBiomeKitCaveRock(const KysChess::BiomeKitCellLayers& cell)
{
    return cell.foregroundPrimary.pack == KysChess::BiomeKitPack::MountainCave
        && cell.foregroundPrimary.spriteId >= KysChess::CaveKitSprite::kCaveCapBase
        && cell.foregroundPrimary.spriteId < KysChess::CaveKitSprite::kCaveCliffBase + 16;
}

inline bool usesSanctumBasalt(const KysChess::BiomeKitCellLayers& cell)
{
    return cell.paperWallSide == KysChess::BiomeKitSpriteRef{
        KysChess::BiomeKitPack::MountainCave, KysChess::CaveKitSprite::kSanctumBasalt};
}

inline Rect basaltFace(Rect strip, Point cell, int edge)
{
    // Anchor U to (y - x) at each grid vertex, including around inside corners.
    // Edges 0 and 3 traverse their quarter of the strip in reverse.
    const int quarter = (cell.y - cell.x - (edge < 2 ? 1 : 0)) & 3;
    const int width = strip.w / 4;
    const bool reverse = edge == 0 || edge == 3;
    return {strip.x + (quarter + reverse) * width, strip.y, reverse ? -width : width, strip.h};
}

inline float paperCellWallHeight(const KysChess::BiomeKitCellLayers* kitCell)
{
    if (!kitCell || kitCell->paperRail.valid())
    {
        return 0.0f;
    }
    return kitCell->paperWallHeight;
}

inline bool isStructuralWall(const KysChess::BiomeKitCellLayers& cell)
{
    // Low fences and balustrades have 36-unit sides. Only full-height masonry and cliffs obscure fighters.
    return paperCellWallHeight(&cell) > 36.f;
}

inline Pointf wallCellCenter(int x, int y, int coordCount, float tileWidth)
{
    return KysChess::BattleProjection{.originCells = coordCount, .halfWidth = tileWidth}.tile(x, y);
}

inline float nearbyWallOpacity(const KysChess::BiomeKitScenePlan& plan, Pointf foot, float tileWidth, bool paper)
{
    // Paper masonry starts at the grid corner, while classic sprites are centered on it.
    if (paper) foot.y -= tileWidth;
    const auto cell = KysChess::Battle::battleIsometricGridPosition(foot, plan.kGridSize, tileWidth);
    constexpr int last = KysChess::BiomeKitScenePlan::kGridSize - 1;
    float opacity = 1.f;
    for (int y = std::max(0, cell.y - 1); y <= std::min(last, cell.y + 1); ++y)
        for (int x = std::max(0, cell.x - 1); x <= std::min(last, cell.x + 1); ++x)
        {
            const auto& tile = plan.at(x, y);
            if (!isStructuralWall(tile) || isBiomeKitCaveRock(tile)) continue;
            opacity = std::min(opacity, wallContactOpacity(foot, wallCellCenter(x, y, plan.kGridSize, tileWidth), tileWidth));
        }
    return opacity;
}

// Half-cell [ix-0.5, ix+0.5] x [iy-0.5, iy+0.5] diamond corners matching battleIsometricGridPosition rounding.
inline std::array<Pointf, 4> paperCaveCellCorners(int ix, int iy, int coordCount, float tileWidth)
{
    const auto [cx, cy, cz] = wallCellCenter(ix, iy, coordCount, tileWidth);
    return {
        Pointf{ cx, cy - tileWidth, 0.0f },             // (ix - 0.5, iy - 0.5)
        Pointf{ cx + tileWidth, cy, 0.0f },             // (ix + 0.5, iy - 0.5)
        Pointf{ cx, cy + tileWidth, 0.0f },             // (ix + 0.5, iy + 0.5)
        Pointf{ cx - tileWidth, cy, 0.0f },             // (ix - 0.5, iy + 0.5)
    };
}

inline bool wallFacesCamera(const std::array<Pointf, 4>& face, Pointf eye)
{
    const auto edge = face[1] - face[0], view = eye - face[0];
    return edge.y * view.x - edge.x * view.y > 0;
}

// A corner belongs to all four incident cells. Move it toward the lone rock
// (convex) or lone floor (concave), never across a straight or diagonal join.
struct CaveCurve
{
    static constexpr int steps = 4;
    static constexpr float maxShift = 12.f;
    std::array<FPoint, 4> shift{};
    bool side{};
    bool curved{};

    static CaveCurve cap(const KysChess::BiomeKitScenePlan& plan, int x, int y)
    {
        CaveCurve curve;
        for (int i = 0; i < 4; ++i)
        {
            const int vx = x + (i == 1 || i == 2), vy = y + (i >= 2);
            if (vx == 0 || vy == 0 || vx == plan.kGridSize || vy == plan.kGridSize) continue;
            int count = 0, sx = 0, sy = 0;
            for (int u : {-1, 1})
                for (int v : {-1, 1})
                    if (isBiomeKitCaveRock(plan.at(vx + (u - 1) / 2, vy + (v - 1) / 2)))
                    {
                        ++count;
                        sx += u;
                        sy += v;
                    }
            if (count != 1 && count != 3) continue;
            // One sixth of a cell along both grid axes, in the 36px world projection.
            const float amount = count == 1 ? maxShift * .5f : -maxShift * .5f;
            curve.shift[i] = {(sx - sy) * amount, (sx + sy) * amount};
            curve.curved = true;
        }
        return curve;
    }

    CaveCurve edge(int i) const
    {
        const auto a = shift[i], b = shift[(i + 1) % 4];
        return {{a, b, b, a}, true, a.x != 0 || a.y != 0 || b.x != 0 || b.y != 0};
    }

    Pointf offset(float u, float v) const
    {
        const auto& d = shift[v < .5f ? (u < .5f ? 0 : 1) : (u < .5f ? 3 : 2)];
        const float weight = (2 * u - 1) * (side ? 1.f : 2 * v - 1);
        return {d.x * weight * weight, d.y * weight * weight, 0};
    }
};

struct PaperWallEdgeSlice
{
    float bottomZ{};
    float topZ{};
    float sortZ{};
    float uvTopY{};
    float uvBottomY{};
};

inline Color paperWallFaceTint(const Pointf& a, const Pointf& b, const Pointf& sunDirection)
{
    // The cap corners wind counterclockwise about +Z. Edge cross +Z points out of the wall.
    const auto edge = b - a;
    const float incidence = (edge.y * sunDirection.x - edge.x * sunDirection.y) / std::hypot(edge.x, edge.y);
    const float light = 0.5f + 0.5f * incidence;
    auto channel = [light](float shade, float sun) { return static_cast<uint8_t>(std::lround(std::lerp(shade, sun, light))); };
    return { channel(178, 255), channel(191, 247), channel(214, 231), 255 };
}

constexpr PaperWallEdgeSlice computePaperWallEdgeSlice(
    float neighborHeight, float wallHeight, float textureHeight)
{
    assert(wallHeight > 0.0f);
    assert(neighborHeight >= 0.0f && neighborHeight < wallHeight);
    assert(textureHeight > 0.0f);
    const float exposedRatio = (wallHeight - neighborHeight) / wallHeight;
    return {
        .bottomZ = neighborHeight,
        .topZ = wallHeight,
        .sortZ = (neighborHeight + wallHeight) * 0.5f,
        .uvTopY = 0.0f,
        .uvBottomY = textureHeight * exposedRatio,
    };
}

inline UiRect placeFloatingText(UiRect desired, UiSize canvas)
{
    constexpr int margin = 16;
    assert(canvas.w > margin * 2 && canvas.h > margin * 2);
    desired.w = std::min(desired.w, canvas.w - margin * 2);
    desired.h = std::min(desired.h, canvas.h - margin * 2);
    const auto clampToCanvas = [&](UiRect rect) {
        rect.x = std::clamp(rect.x, margin, canvas.w - margin - rect.w);
        rect.y = std::clamp(rect.y, margin, canvas.h - margin - rect.h);
        return rect;
    };
    return clampToCanvas(desired);
}

}    // namespace BattleSceneRenderMath

#endif // KYS_SRC_BATTLE_SCENE_RENDER_MATH_H
