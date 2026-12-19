#include "BattleMirrorRing.h"
#include "BattlePresentationEffects.h"
#include "BattleSceneRenderMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace
{
constexpr float Pi = std::numbers::pi_v<float>;
constexpr float Tau = 2 * Pi;
constexpr int Mirrors = 6;
constexpr int Steps = 40;
constexpr int Rows = Mirrors * Steps;
constexpr int BandSize = (Rows + 1) * 5;
constexpr int ThreadSize = (Rows + 1) * 3;
constexpr int Ornaments = 3 * BandSize + 2 * ThreadSize;
constexpr int Rays = 12;
constexpr int Disc = Rays + 1;
constexpr int Decorations = Mirrors * 3;
constexpr std::array StripStarts{0, BandSize, 2 * BandSize, 3 * BandSize, 3 * BandSize + ThreadSize};

constexpr SDL_FColor Violet{.52f, .31f, 1, 1}, Ice{.20f, .75f, 1, 1};
constexpr SDL_FColor Lilac{.91f, .76f, 1, 1}, Cyan{.73f, 1, 1, 1}, White{1, .99f, 1, 1};

Pointf direction(float angle)
{
    return {std::cos(angle), std::sin(angle)};
}

struct Basis
{
    Pointf center, radial, tangent;
};
}

void BattleMirrorRing::prepareMesh(bool strip)
{
    constexpr int StripIndices = Rows * (3 * 4 + 2 * 2) * 6;
    // The unwrapped strip needs a copy of the first glint at the other end.
    const int ornaments = Decorations + int(strip);
    const int vertexCount = Ornaments + ornaments * 3 * Disc;
    if (int(vertices_.size()) == vertexCount) return;
    vertices_.resize(vertexCount);
    indices_.resize(StripIndices + ornaments * 3 * Rays * 3);
    auto remaining = std::span(indices_);
    for (const int start : StripStarts)
    {
        const int columns = start < 3 * BandSize ? 4 : 2;
        const int count = Rows * columns * 6;
        BattleSceneRenderMath::writeGridIndices(columns, Rows, remaining.first(count), start);
        remaining = remaining.subspan(count);
    }
    auto* out = remaining.data();
    for (int base = Ornaments; base < int(vertices_.size()); base += Disc)
        for (int k = 0; k < Rays; ++k)
        {
            *out++ = base;
            *out++ = base + 1 + k;
            *out++ = base + 1 + (k + 1) % Rays;
        }
    assert(out == indices_.data() + indices_.size());
}

template<class Project>
bool BattleMirrorRing::buildMesh(float cycle, float alpha, bool strip, Project project)
{
    // Keep topology across frames and simultaneous casts. Only the vertex data moves.
    prepareMesh(strip);
    static const auto rays = [] {
        std::array<Pointf, Rays> result;
        for (int i = 0; i < Rays; ++i) result[i] = direction(Tau * i / Rays);
        return result;
    }();
    const auto vertex = [alpha](Pointf p, SDL_FColor color, float opacity) {
        color.a = opacity * alpha;
        return SDL_Vertex{{p.x, p.y}, color, {}};
    };
    int cursor = Ornaments;
    const auto jewel = [&](Pointf center, Pointf radial, Pointf tangent, float size, SDL_FColor color, bool mirror) {
        // Three fans make a soft halo, a cut gemstone and a white glint.
        for (int layer = 0; layer < 3; ++layer)
        {
            vertices_[cursor++] = vertex(center, layer ? White : color, layer ? 1.f : .72f);
            for (int k = 0; k < Rays; ++k)
            {
                const auto axis = rays[k];
                const bool tip = k % 3 == 0;
                const float r = layer == 0 ? 2.35f : layer == 1 ? (mirror && !tip ? .50f : 1.f) : (tip ? 1.65f : .16f);
                const auto p = center + (radial * axis.x + tangent * (axis.y * (mirror ? 1.45f : 1.f))) * (size * r);
                const auto edge = layer == 2 ? White : layer == 1 && tip ? Lilac : color;
                vertices_[cursor++] = vertex(p, edge, layer == 1 ? .98f : 0.f);
            }
        }
    };
    const auto band = [&](int offset, Pointf center, Pointf radial, SDL_FColor ink, SDL_FColor edge, float width) {
        const auto step = radial * width;
        vertices_[offset] = vertex(center - step * 4.5f, ink, 0);
        vertices_[offset + 1] = vertex(center - step, ink, .84f);
        vertices_[offset + 2] = vertex(center, White, 1);
        vertices_[offset + 3] = vertex(center + step, edge, .98f);
        vertices_[offset + 4] = vertex(center + step * 3.f, ink, 0);
    };

    for (int j = 0; j < Mirrors; ++j)
    {
        const float phase = cycle + Tau * j / Mirrors;
        const float pulse = .5f + .5f * std::cos(2 * phase - cycle);
        const float pearl = .5f + .34f * std::sin(phase);
        for (int k = 0; k <= Steps; ++k)
        {
            // Sample the moving pearl on the same curve, between the fixed mesh rows.
            const float u = k == Steps ? pearl : float(k) / Steps;
            const auto basis = project((j + u) / Mirrors, k == 0 || k == Steps);
            if (!basis) return false;
            const auto& [p, radial, tangent] = *basis;
            const float taper = std::sin(Pi * u);
            const float bend = (7 + 10 * pulse) * taper * (1 + .23f * std::cos(Tau * u + phase));
            if (k == 0)
            {
                const float size = 6 + 3 * (1 - pulse);
                jewel(p, radial, tangent, size, Violet, true);
                if (strip && j == 0) jewel(p + Pointf{0, FrameHeight}, radial, tangent, size, Violet, true);
            }
            else if (k == Steps)
            {
                jewel(p - radial * bend, radial, tangent, 3.8f, Ice, false);
                jewel(p + radial * bend, radial, tangent, 3.8f, Violet, false);
                continue;
            }
            const int row = j * Steps + k;
            band(row * 5, p, radial, Violet, Lilac, 1.15f);
            for (int side = 0; side < 2; ++side)
            {
                const auto normal = side ? radial : -radial;
                const auto edge = side ? Lilac : Cyan;
                band((side + 1) * BandSize + row * 5, p + normal * bend, normal,
                    side ? Violet : Ice, edge, .55f + 1.45f * taper);
                const auto thread = p + normal * (bend * 1.29f + 3);
                const int offset = 3 * BandSize + side * ThreadSize + row * 3;
                vertices_[offset] = vertex(thread - radial * 1.2f, edge, 0);
                vertices_[offset + 1] = vertex(thread, edge, .86f * taper);
                vertices_[offset + 2] = vertex(thread + radial * 1.2f, edge, 0);
            }
        }
    }
    // Close each strip with an exact copy of its first cross-section.
    for (const int start : StripStarts)
    {
        const int stride = start < 3 * BandSize ? 5 : 3;
        auto last = vertices_.begin() + start + Rows * stride;
        std::copy_n(vertices_.begin() + start, stride, last);
        if (strip)
            for (int k = 0; k < stride; ++k) last[k].position.y += FrameHeight;
    }
    assert(cursor == int(vertices_.size()));
    return true;
}

bool BattleMirrorRing::build(Pointf origin, float radius, const BattleWaveSample& wave, float alpha,
    const std::function<std::optional<Pointf>(Pointf)>& project)
{
    // Narrow the pattern near the caster so the middle stays open during release.
    const float scale = widthAt(wave.width, radius) / (DesignWidth * 8);
    return buildMesh(wave.phase, alpha, false, [&](float t, bool ornament) -> std::optional<Basis> {
        const auto axis = direction(wave.rotation + Tau * t);
        const auto at = origin + axis * radius;
        const auto p = project(at), outer = project(at + axis * 8);
        if (!p || !outer) return {};
        Basis result{*p, (*outer - *p) * scale, {}};
        if (ornament)
        {
            const auto across = project(at + Pointf{-axis.y, axis.x} * 8);
            if (!across) return {};
            result.tangent = (*across - *p) * scale;
        }
        return result;
    });
}

bool BattleMirrorRing::preload(SDL_Renderer* renderer)
{
    if (atlas_) return true;
    decltype(atlas_) atlas{SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
        FrameWidth * FrameCount, FrameHeight), SDL_DestroyTexture};
    if (!atlas || !SDL_SetTextureScaleMode(atlas.get(), SDL_SCALEMODE_LINEAR)
        || !SDL_SetTextureBlendMode(atlas.get(), SDL_BLENDMODE_BLEND_PREMULTIPLIED)) return false;

    prepareMesh(true);
    auto* previous = SDL_GetRenderTarget(renderer);
    SDL_FColor color;
    SDL_BlendMode mode;
    SDL_GetRenderDrawColorFloat(renderer, &color.r, &color.g, &color.b, &color.a);
    SDL_GetRenderDrawBlendMode(renderer, &mode);
    if (!SDL_SetRenderTarget(renderer, atlas.get())) return false;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    bool ok = SDL_RenderClear(renderer);
    // Draw in strip coordinates, once per cycle. The long axis wraps around the attack radius.
    // Size the glints for a mid-flight radius of 240 world units.
    for (int i = 0; ok && i < FrameCount; ++i)
    {
        const auto frame = frameRect(i);
        buildMesh(Tau * i / FrameCount, 1, true, [](float t, bool) {
            return std::optional{Basis{{FrameWidth * .5f, FrameHeight * t},
                {FrameWidth / DesignWidth, 0}, {0, FrameHeight / (Tau * 240.f)}}};
        });
        ok = SDL_SetRenderViewport(renderer, &frame)
            && SDL_RenderGeometry(renderer, nullptr, vertices_.data(), int(vertices_.size()),
                indices_.data(), int(indices_.size()));
    }
    SDL_SetRenderViewport(renderer, nullptr);
    SDL_SetRenderTarget(renderer, previous);
    SDL_SetRenderDrawBlendMode(renderer, mode);
    SDL_SetRenderDrawColorFloat(renderer, color.r, color.g, color.b, color.a);
    if (ok) atlas_ = std::move(atlas);
    return ok;
}
