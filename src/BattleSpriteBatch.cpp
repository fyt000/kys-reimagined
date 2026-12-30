#include "BattleSpriteBatch.h"

#include "BattleFogOfWar.h"
#include "BattleSceneRenderMath.h"

#include <array>
#include <cmath>

namespace
{
template<int rows, int cols = BattleWallShading::Columns>
void drawSpriteGrid(BattleSpriteBatch& batch, Texture* page, const std::array<SDL_Vertex, 4>& quad,
    const BattleWallShading& face)
{
    constexpr int stride = cols + 1;
    static constexpr auto indices = [] {
        std::array<int, cols * rows * 6> result{};
        BattleSceneRenderMath::writeGridIndices(cols, rows, result);
        return result;
    }();
    std::array<SDL_Vertex, stride * (rows + 1)> mesh;
    const auto& a = quad[0];
    const auto& b = quad[2];
    for (int x = 0; x <= cols; ++x)
    {
        const float u = float(x) / cols;
        const float px = std::lerp(a.position.x, b.position.x, u);
        const float shade = BattleSceneRenderMath::classicWallShade(px - face.anchorX, face.tileWidth, face.left, face.right);
        for (int y = 0; y <= rows; ++y)
        {
            const float v = float(y) / rows;
            auto& vertex = mesh[y * stride + x];
            vertex.position = {px, std::lerp(a.position.y, b.position.y, v)};
            vertex.tex_coord = {std::lerp(a.tex_coord.x, b.tex_coord.x, u), std::lerp(a.tex_coord.y, b.tex_coord.y, v)};
            vertex.color = {a.color.r * shade, a.color.g * shade, a.color.b * shade, a.color.a};
            if (!face.contacts.empty())
                vertex.color.a *= BattleSceneRenderMath::wallOpacityAt(face.contacts, vertex.position);
        }
    }
    batch.append(page, mesh, indices);
}
}

void BattleWallShading::applyFog(const BattleFogOfWar& fog, Pointf center, int ports, float rowStep)
{
    // Each join averages the same two tile centers, even if one is off screen.
    // NESW ports project onto two sides. At a bend the nearer face wins.
    const auto shade = [&](Pointf p) { return fog.spriteLight(p, {255, 255, 255, 255}).r / 255.f; };
    const float middle = shade(center);
    const auto edge = [&](float dx, int front, int back) {
        if (!(ports & (front | back))) return middle;
        return .5f * (middle + shade(center + Pointf{dx, ports & front ? rowStep : -rowStep}));
    };
    left = edge(-tileWidth, 4, 8);
    right = edge(tileWidth, 2, 1);
}

void BattleSpriteBatch::bind(Texture* texture)
{
    if (page_ == texture) return;
    flush();
    page_ = texture;
}

void BattleSpriteBatch::flush()
{
    if (indices.empty()) return;
    auto* engine = Engine::getInstance();
    if (page_)
    {
        Engine::setColor(page_, {255, 255, 255, 255});
        engine->renderTexturedGeometry(page_, vertices, indices);
    }
    else engine->renderColoredMesh(vertices, indices);
    vertices.clear();
    indices.clear();
    page_ = nullptr;
}

void BattleSpriteBatch::append(Texture* texture, std::span<const SDL_Vertex> mesh, std::span<const int> triangles)
{
    if (!texture || mesh.empty() || triangles.empty()) return;
    bind(texture);
    const int base = static_cast<int>(vertices.size());
    vertices.insert(vertices.end(), mesh.begin(), mesh.end());
    for (int i : triangles) indices.push_back(base + i);
}

std::span<SDL_Vertex> BattleSpriteBatch::sprite(Texture* texture, Rect source, SDL_FRect bounds,
    Color tint, bool flip, const BattleWallShading& shading)
{
    bind(texture);
    const auto first = vertices.size();
    const float invW = 1.f / texture->w, invH = 1.f / texture->h;
    float u0 = source.x * invW, u1 = (source.x + source.w) * invW;
    const float v0 = source.y * invH, v1 = (source.y + source.h) * invH;
    if (flip) std::swap(u0, u1);
    const float left = bounds.x, top = bounds.y, right = left + bounds.w, bottom = top + bounds.h;
    using Grid = BattleWallShading::LightGrid;
    const bool flat = shading.lightGrid == Grid::None && shading.contacts.empty() && shading.left == shading.right;
    const float shade = flat ? shading.left : 1.f;
    const SDL_FColor color{tint.r * shade / 255.f, tint.g * shade / 255.f, tint.b * shade / 255.f, tint.a / 255.f};
    const std::array<SDL_Vertex, 4> quad{{
        {{left, top}, color, {u0, v0}}, {{right, top}, color, {u1, v0}},
        {{right, bottom}, color, {u1, v1}}, {{left, bottom}, color, {u0, v1}},
    }};
    if (!shading.contacts.empty()) drawSpriteGrid<10>(*this, texture, quad, shading);
    else if (shading.lightGrid == Grid::Full) drawSpriteGrid<6>(*this, texture, quad, shading);
    else if (shading.lightGrid == Grid::Compact)
        drawSpriteGrid<2, BattleWallShading::CompactColumns>(*this, texture, quad, shading);
    else if (!flat) drawSpriteGrid<1>(*this, texture, quad, shading);
    else
    {
        const int base = static_cast<int>(first);
        vertices.insert(vertices.end(), quad.begin(), quad.end());
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    return std::span(vertices).subspan(first);
}
