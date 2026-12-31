#include "SwarmRenderer.h"

#include "BattleSceneRenderCommon.h"
#include "BattlePieceInspector.h"
#include "ChessUiStyle.h"
#include "SwarmPerformance.h"
#include "SwarmUi.h"
#include "SystemSettings.h"
#include "TextureManager.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <ranges>
#include <utility>

namespace KysChess::Swarm
{
namespace
{
constexpr float Tau = 2 * std::numbers::pi_v<float>;
constexpr float FighterScale = .56f;
constexpr float enemyScale(Kind kind)
{
    return kind == Kind::Boss || kind == Kind::HiddenBoss ? .88f : isStrong(kind) ? .67f : FighterScale;
}

constexpr double WeatherStart = 24.0;
constexpr int FogStep = 16;
constexpr int FogWidth = 1280 / FogStep + 1;
constexpr int FogHeight = 720 / FogStep + 1;
constexpr int ColumnWidth = int(2 * Projection.halfWidth);
constexpr int RowHeight = int(Projection.screenRowStep());
constexpr int GroundMarginX = 2 * ColumnWidth;
constexpr int GroundMarginY = 6 * RowHeight;
const Rect Patch{int(BattleAmbientLayer::width / 2 - ViewCenter.x), int(BattleAmbientLayer::height / 2 - ViewCenter.y), 1280, 720};
constexpr Color White{255, 255, 255, 255};
constexpr Color Gold{238, 202, 133, 255};
constexpr Color Jade{149, 206, 178, 255};
constexpr Color Danger{216, 83, 53, 255};
constexpr Table<Art, Color> Shades{{
    {255, 205, 105, 255}, {147, 228, 255, 255}, {240, 234, 199, 255}, {134, 234, 117, 255},
    {104, 236, 253, 255}, {246, 206, 99, 255}, {124, 202, 255, 255}, {255, 172, 66, 255},
    {193, 148, 255, 255}, {255, 132, 58, 255}, {178, 238, 156, 255}, {183, 158, 255, 255},
    {127, 235, 213, 255}, {255, 221, 122, 255}, {251, 79, 103, 255}, {146, 211, 246, 255}
}};

Color fade(Color color, float opacity)
{
    color.a = static_cast<std::uint8_t>(color.a * std::clamp(opacity, 0.f, 1.f));
    return color;
}

SDL_FColor rgba(Color color)
{
    return {color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f};
}

bool visible(Pointf p, float margin = 96)
{
    return p.x > -margin && p.x < 1280 + margin && p.y > -margin && p.y < 720 + margin;
}

float angleOf(Pointf v) { return std::atan2(v.y * Projection.yScale, v.x); }

Pointf onEllipse(Pointf center, float x, float y, float angle)
{
    return {center.x + x * std::cos(angle), center.y + y * std::sin(angle)};
}

Color shade(Art art)
{
    return art == Art::Count ? Danger : Shades[id(art)];
}

float oscillate(float frame) { return .5f + .5f * std::sin(frame * .066f); }

}

Pointf Renderer::lightPoint(Pointf p, float z) const
{
    auto world = Projection.world(p, camera_, ViewCenter);
    world.z = z;
    return sight_.local(world);
}

Renderer::Renderer(const Assets& assets) : assets_(assets)
{
    sky_.configureOutdoor(assets.theme().atmosphere);
    auto* engine = Engine::getInstance();
    fogTexture_.reset(SDL_CreateTexture(engine->getRenderer(), SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING, FogWidth, FogHeight));
    if (fogTexture_)
    {
        SDL_SetTextureBlendMode(fogTexture_.get(), SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(fogTexture_.get(), SDL_SCALEMODE_LINEAR);
    }
    software_ = engine->softwareRenderer();
    // Hardware redraws one overscanned floor on demand. On the CPU a
    // second buffer lets us redraw just the newly exposed strips.
    for (auto* slot : {&groundCache_, &previousGround_})
    {
        slot->reset(SDL_CreateTexture(engine->getRenderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
            1280 + GroundMarginX * 2, 720 + GroundMarginY * 2));
        if (!*slot) break;
        SDL_SetTextureBlendMode(slot->get(), SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(slot->get(), SDL_SCALEMODE_LINEAR);
        if (!software_) break;
    }
}

void Renderer::prepareTerrainPass()
{
    // Only the terrain, soft shadows, haze and light maps use this target. The
    // HUD, actors, projectiles and attack warnings keep full canvas resolution.
    auto* renderer = Engine::getInstance()->getRenderer();
    terrainPass_.reset(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
        software_ ? 480 : 960, software_ ? 270 : 540));
    if (terrainPass_)
    {
        SDL_SetTextureBlendMode(terrainPass_.get(), SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(terrainPass_.get(), SDL_SCALEMODE_LINEAR);
    }
}

void Renderer::quad(TextureWarpper* sprite, Pointf anchor, Pointf pivot, Pointf scale, Color tint, bool flip, float angle)
{
    const int slot = sprite->count == 1 ? 0 : TextureManager::cyclicFrameIndex(*sprite, time_, sprite->num_);
    const float dx = flip ? sprite->w - pivot.x : pivot.x;
    const SDL_FRect bounds{anchor.x - dx * scale.x, anchor.y - pivot.y * scale.y, sprite->w * scale.x, sprite->h * scale.y};
    auto vertices = batch_.sprite(sprite->tex[slot], sprite->sourceRect(slot), bounds, tint, flip);
    if (!angle) return;
    const float cosine = std::cos(angle), sine = std::sin(angle);
    for (auto& v : vertices)
    {
        const float x = v.position.x - anchor.x, y = v.position.y - anchor.y;
        v.position = {anchor.x + x * cosine - y * sine, anchor.y + y * cosine + x * sine};
    }
}

void Renderer::stamp(EffectArt art, Pointf center, float width, float height, float alpha, bool flip)
{
    auto* sprite = assets_.effect(art);
    quad(sprite, center, {sprite->w * .5f, sprite->h * .5f},
        {width / sprite->w, height / sprite->h}, fade(White, alpha), flip);
}

void Renderer::line(Pointf start, Pointf end, float width, Color tint)
{
    taper(start, end, width*.5f, width*.5f, tint, tint);
}

void Renderer::taper(Pointf a, Pointf b, float widthA, float widthB, Color start, Color end)
{
    batch_.bind(nullptr);
    const auto normal = perpendicular(direction(b-a));
    const auto near = normal * widthA, far = normal * widthB;
    const int base = int(batch_.vertices.size());
    batch_.vertices.insert(batch_.vertices.end(), {
        {{a.x+near.x, a.y+near.y}, rgba(start), {}}, {{b.x+far.x, b.y+far.y}, rgba(end), {}},
        {{b.x-far.x, b.y-far.y}, rgba(end), {}}, {{a.x-near.x, a.y-near.y}, rgba(start), {}},
    });
    batch_.indices.insert(batch_.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void Renderer::ellipse(Pointf center, float rx, float ry, Color edge, Color fill, int segments)
{
    batch_.bind(nullptr);
    const int base = int(batch_.vertices.size());
    batch_.vertices.push_back({{center.x, center.y}, rgba(fill), {}});
    const auto color = rgba(edge);
    for (int i = 0; i < segments; ++i)
    {
        const auto p = onEllipse(center, rx, ry, Tau * i / segments);
        batch_.vertices.push_back({{p.x, p.y}, color, {}});
        batch_.indices.insert(batch_.indices.end(), {base, base + 1 + i, base + 1 + (i + 1) % segments});
    }
}

void Renderer::ring(Pointf center, float radius, float width, Color color, float arc)
{
    batch_.bind(nullptr);
    const auto c = rgba(color);
    const int segments = std::max(3, int(std::clamp(radius * .55f, 24.f, 88.f) * arc));
    for (int i = 0; i <= segments; ++i)
    {
        const float angle = Tau * (i * arc / segments - .25f);
        const auto unit = Pointf{std::cos(angle), std::sin(angle) * Projection.yScale};
        const int base = int(batch_.vertices.size());
        for (float offset : {0.f, width})
        {
            const auto p = center + unit * (radius - offset);
            batch_.vertices.push_back({{p.x, p.y}, c, {}});
        }
        if (i) batch_.indices.insert(batch_.indices.end(), {base - 2, base - 1, base, base, base - 1, base + 1});
    }
}

void Renderer::step(Sprite& sprite, Pointf heading, float stride, float weight)
{
    const auto& tex = *sprite.texture;
    const auto* pose = tex.fighterPose();
    if (!pose || weight <= 0 || stride == 0) return;
    auto d = direction(heading);
    d.y *= Projection.yScale;
    if (sprite.flip) d.x = -d.x;
    const BattleFootwork gait{.distance = stride / sprite.scale, .period = 154.f,
        .weight = weight * std::min(1.f, stride / 19.f)};
    sprite.motion = int(motions_.size());
    // Fade out the distant sprite's bob as the articulated gait takes over.
    sprite.lift *= 1 - weight;
    motions_.push_back(BattleFootworkPose::sample(gait, d, d.x >= 0, *pose, tex.fighterRuns(), tex.dx, tex.dy));
}

Renderer::Sprite::Placement Renderer::Sprite::placement() const
{
    if (fallen) return {{texture->w*.5f, texture->h*.5f}, scale};
    Pointf pivot{float(texture->dx), float(texture->dy)};
    if (fighter)
    {
        if (const auto* pose = texture->fighterPose())
            return {{pivot.x + pose->root.x, pivot.y + pose->root.y}, scale * pose->scale};
        return {pivot, scale};
    }
    // Kit offsets are in logical units. The original 2x bitmap includes the classic tile's vertical offset.
    return {{pivot.x * 2, (pivot.y - kClassicTileCenterOffsetPx) * 2}, scale * kBiomeKitSpriteScale};
}

SDL_FRect Renderer::Sprite::bounds() const
{
    const auto [pivot, size] = placement();
    return {foot.x - (flip ? texture->w - pivot.x : pivot.x) * size, foot.y - lift - pivot.y * size,
        texture->w * size, texture->h * size};
}

void Renderer::image(const Sprite& sprite, std::span<const BattleSceneRenderMath::WallFade> fades)
{
    auto* tex = sprite.texture;
    const int slot = tex->count == 1 ? 0 : TextureManager::cyclicFrameIndex(*tex, time_, tex->num_);
    batch_.bind(tex->tex[slot]);
    Color tint = sprite.tint;
    BattleWallShading shading{fades, sprite.foot.x};
    const bool lit = !sprite.echo && !BattleAtmosphereRenderer::selfLit(sprite.ref);
    if (lit)
    {
        const auto p = sprite.foot;
        tint = sky_.spriteLight({p.x + Patch.x, 2 * (p.y + Patch.y), sprite.lift}, tint,
            {sprite.fighter, isMeadowPlant(sprite.ref)});
        const float dark = weather_.night * (sprite.fighter ? .38f : .72f);
        tint.r = std::uint8_t(tint.r*(1-.58f*dark));
        tint.g = std::uint8_t(tint.g*(1-.33f*dark));
        tint.b = std::uint8_t(tint.b*(1-.11f*dark));
        if (sprite.hero)
        {
            // The focal fighter keeps a little of the daylight palette in deep shade.
            tint.r = std::uint8_t(std::lerp(float(tint.r), float(sprite.tint.r), .74f));
            tint.g = std::uint8_t(std::lerp(float(tint.g), float(sprite.tint.g), .74f));
            tint.b = std::uint8_t(std::lerp(float(tint.b), float(sprite.tint.b), .74f));
        }
        if (sight_.enabled() && sprite.wallPorts)
            shading.applyFog(sight_.field(), lightPoint(p), sprite.wallPorts, Projection.rowStep());
        else if (sight_.enabled() && !sprite.fighter)
            tint = sight_.field().spriteLight(lightPoint(p), tint);
    }
    const auto& field = sight_.field();
    const bool local = lit && field.hasLights();
    if (sprite.motion < 0)
    {
        const auto first = batch_.vertices.size();
        const auto bounds = sprite.bounds();
        const float left = bounds.x - sprite.foot.x, top = sprite.foot.y - sprite.lift - bounds.y;
        const BattleFogOfWar::SpriteSurface surface{lightPoint(sprite.foot, sprite.lift), {1, 0},
            left, left + bounds.w, top - bounds.h, top};
        const bool sample = local && (sprite.crowd || sprite.angle || field.lightsSprite(surface));
        if (sprite.angle)
        {
            const auto [pivot, scale] = sprite.placement();
            quad(tex, sprite.foot - Pointf{0, sprite.lift}, pivot, {scale,scale}, tint, sprite.flip, sprite.angle);
        }
        else
        {
            if (sample && !sprite.crowd)
            {
                using Grid = BattleWallShading::LightGrid;
                // Keep the center sample on small decorations without subdividing every leaf like a wall.
                shading.lightGrid = sprite.wallPorts || sprite.fighter || std::max(bounds.w, bounds.h) > 144
                    ? Grid::Full : Grid::Compact;
            }
            batch_.sprite(tex->tex[slot], tex->sourceRect(slot), bounds, tint, sprite.flip, shading);
        }
        if (sample) illuminate(sprite, std::span(batch_.vertices).subspan(first), surface, shading.gridStride());
        return;
    }
    // The same planted soles drive the articulated fighter and its ground projection.
    batch_.bind(tex->tex[0]);
    const auto& gait = motions_[sprite.motion];
    auto& mesh = strideMesh_;
    // Use roughly ten screen pixels per cell on a small moving fighter.
    // Keep the hero's boot and weapon detail even in a dense formation.
    const float cell = sprite.hero ? 12.f : std::clamp(10.f / sprite.scale, 12.f, 20.f);
    BattleSceneRenderCommon::buildFootworkMesh(mesh, *tex, gait, gait.articulation ? cell : 32.f);
    const auto src = tex->sourceRect();
    const auto color = rgba(tint);
    const int base = int(batch_.vertices.size());
    const float sx = sprite.flip ? -sprite.scale : sprite.scale;
    for (std::size_t i = 0; i < mesh.local.size(); ++i)
    {
        const auto p = mesh.local[i];
        const auto uv = mesh.source[i];
        batch_.vertices.push_back({{sprite.foot.x + p.x * sx, sprite.foot.y - sprite.lift - p.z * sprite.scale}, color,
            {(src.x + uv.x * tex->pixelsPerUnit) / tex->tex[0]->w, (src.y + uv.y * tex->pixelsPerUnit) / tex->tex[0]->h}});
    }
    if (!fades.empty())
        for (auto& v : std::span(batch_.vertices).subspan(base))
            v.color.a *= BattleSceneRenderMath::wallOpacityAt(fades, v.position);
    for (int index : mesh.indices) batch_.indices.push_back(base + index);
    if (local)
    {
        const auto bounds = sprite.bounds();
        const float top = sprite.foot.y - sprite.lift - bounds.y;
        illuminate(sprite, std::span(batch_.vertices).subspan(base),
            {.anchor = lightPoint(sprite.foot, sprite.lift), .minZ = top - bounds.h, .maxZ = top}, 0);
    }
}

void Renderer::illuminate(const Sprite& sprite, std::span<SDL_Vertex> vertices,
    const BattleFogOfWar::SpriteSurface& surface, int stride)
{
    // Preserve painter order by applying the shared diffuse/scatter samples in the atlas batch.
    const auto& field = sight_.field();
    auto apply = [&](SDL_Vertex& v, BattleSurfaceLight light) {
        auto& color = v.color;
        const auto d = light.diffuse;
        const float gain = 1.f / (255.f + .65f * std::max({d.r, d.g, d.b}));
        color.r += d.r * gain + light.scatter.r / 255.f;
        color.g += d.g * gain + light.scatter.g / 255.f;
        color.b += d.b * gain + light.scatter.b / 255.f;
        if (software_)
        {
            const float peak = std::max({1.f, color.r, color.g, color.b});
            color.r /= peak;
            color.g /= peak;
            color.b /= peak;
        }
    };
    if (sprite.crowd)
    {
        // Small fighters share one vertical light column across their width. This also
        // avoids tracing the same wall occlusion for every vertex in a walking pose.
        field.prepareSpriteColumn(surface, 0, column_);
        if (column_.empty()) return;
        float previous{};
        BattleSurfaceLight light;
        for (auto& v : vertices)
        {
            const float height = sprite.foot.y - v.position.y;
            if (&v == vertices.data() || previous != height) light = column_.sample(height);
            previous = height;
            apply(v, light);
        }
        return;
    }
    if (sprite.motion >= 0 || sprite.angle)
    {
        // A deformed mesh no longer has straight columns.
        for (auto& v : vertices)
            apply(v, field.surfaceLight({surface.anchor.x + (v.position.x - sprite.foot.x),
                surface.anchor.y, sprite.foot.y - v.position.y}));
        return;
    }
    assert(stride > 0 && vertices.size() % stride == 0);
    for (int i = 0; i < stride; ++i)
    {
        field.prepareSpriteColumn(surface, vertices[i].position.x - sprite.foot.x, column_);
        if (column_.empty()) continue;
        for (std::size_t j = i; j < vertices.size(); j += stride)
            apply(vertices[j], column_.sample(sprite.foot.y - vertices[j].position.y));
    }
}

void Renderer::rebuildGround(const World& world, int column, int centerRow)
{
    terrainTiles_.clear();
    ripples_.clear();
    ramparts_.clear();
    terrainColumn_ = column;
    terrainRow_ = centerRow;
    const auto& palette = assets_.theme();
    // A small margin lets the camera move between rebuilds without touching the full world.
    const int rows = groundCache_ ? GroundMarginY / RowHeight : 0;
    const int columns = 11 + (groundCache_ ? GroundMarginX / ColumnWidth : 0);
    const int last = centerRow + 23 + rows;
    for (int row = centerRow - 25 - rows; row <= last + (world.enclosed() ? 8 : 0); ++row)
    {
        const auto start = terrainTiles_.size();
        for (int col = column - columns; col <= column + columns; ++col)
        {
            const int x = col + (row >> 1) + (row & 1);
            const int y = row - x;
            const auto p = World::tile(x, y);
            // The upper part of a wall can enter view before its foot does.
            if (const auto ports = world.barrier(x,y)) ramparts_.push_back({p, ports});
            if (row > last) continue;
            const auto center = ViewCenter + Projection.screenTile(x, y);
            terrainTiles_.push_back({assets_.tile(x, y), center});
            const auto surface = world.surface(x,y);
            if (surface != Surface::Land)
            {
                terrainTiles_.push_back({.sprite = assets_.floor(surface,x,y), .position = center,
                    .surface = surface, .layer = 1});
                if (surface == Surface::Pond)
                {
                    const int edge = world.shore(x,y);
                    if (edge) terrainTiles_.push_back({.sprite = assets_.shoreline(edge), .position = center,
                        .surface = surface, .layer = 2});
                    const unsigned variation = unsigned(x)*73856093u ^ unsigned(y)*19349663u;
                    if (variation % 5 == 1) ripples_.push_back(p);
                    if (variation % 9 == 3 && !edge)
                        terrainTiles_.push_back({.sprite = assets_.world(WorldArt::Lotus, variation % 49),
                            .position = center, .surface = surface, .layer = 3});
                }
                continue;
            }
            if (palette.path.pack == BiomeKitPack::PalaceEstate)
            {
                if (world.trail(p) < .6f) continue;
                int mask{};
                constexpr float half = Projection.rowStep();
                if (world.trail(p + Pointf{36, -half}) < .6f) mask |= 1;
                if (world.trail(p + Pointf{36, half}) < .6f) mask |= 2;
                if (world.trail(p + Pointf{-36, half}) < .6f) mask |= 4;
                if (world.trail(p + Pointf{-36, -half}) < .6f) mask |= 8;
                auto* carpet = mask ? assets_.sprite({palette.path.pack, PalaceKitSprite::kGroundCarpetBorderBase + mask - 1})
                                    : assets_.pathTile(x, y);
                terrainTiles_.push_back({carpet, center, true});
                continue;
            }
            // Sample the four corners in world space. GPU interpolation softens the shoulders of the path.
            const float a = world.trail(p + Pointf{-36, -24}), b = world.trail(p + Pointf{36, -24});
            const float c = world.trail(p + Pointf{36, 24}), d = world.trail(p + Pointf{-36, 24});
            if (a + b + c + d > 0) terrainTiles_.push_back({assets_.pathTile(x, y), center, true, {a, b, c, d}});
        }
        // Tiles in one row have disjoint interiors. Keep adjacent rows in painter's order.
        std::ranges::sort(std::span(terrainTiles_).subspan(start), [](const GroundTile& a, const GroundTile& b) {
            if (a.layer != b.layer) return a.layer < b.layer;
            if (a.overlay != b.overlay) return !a.overlay;
            return std::less<>{}(a.sprite->tex[0], b.sprite->tex[0]);
        });
    }
}

SDL_FRect Renderer::groundSource() const
{
    const auto p = Projection.screen(camera_);
    return {p.x - terrainColumn_ * ColumnWidth + GroundMarginX,
        p.y - terrainRow_ * RowHeight + GroundMarginY, 1280, 720};
}

void Renderer::ground(const World& world)
{
    const auto camera = Projection.screen(camera_);
    const float dx = camera.x - terrainColumn_ * ColumnWidth, dy = camera.y - terrainRow_ * RowHeight;
    if (terrainTiles_.empty() || std::abs(dx) > (groundCache_ ? GroundMarginX : ColumnWidth)
        || std::abs(dy) > (groundCache_ ? GroundMarginY : 2 * RowHeight))
    {
        // Bias the next padded view into the direction of travel, keeping
        // enough overlap for an immediate turn. A jump starts centered.
        const bool pan = groundCache_ && !terrainTiles_.empty() && std::abs(dx) < 2*GroundMarginX &&
            std::abs(dy) < 2*GroundMarginY;
        const float leadX = pan && std::abs(dx) > GroundMarginX ? std::copysign(float(ColumnWidth), dx) : 0.f;
        const float leadY = pan && std::abs(dy) > GroundMarginY ? std::copysign(3.f * RowHeight, dy) : 0.f;
        const int column = int(std::round((camera.x + leadX) / ColumnWidth));
        const int row = int(std::round((camera.y + leadY) / RowHeight));
        const int shiftX = (terrainColumn_ - column) * ColumnWidth, shiftY = (terrainRow_ - row) * RowHeight;
        const bool reuse = previousGround_ && !terrainTiles_.empty();
        rebuildGround(world, column, row);
        if (groundCache_) cacheGround(shiftX, shiftY, reuse);
    }
    if (groundCache_)
    {
        const auto source = groundSource();
        const SDL_FRect screen{0, 0, 1280, 720};
        SDL_RenderTexture(Engine::getInstance()->getRenderer(), groundCache_.get(), &source, &screen);
    }
    else paintGround(camera, 1280, 720);
}

void Renderer::cacheGround(int shiftX, int shiftY, bool reuse)
{
    // Redraw only the exposed strips. Copy the shared interior last to remove partial edge tiles.
    // Both buffers contain just the static floor. Shadows, lamps and weather stay live.
    auto* engine = Engine::getInstance();
    auto* target = engine->getRenderTarget();
    const Rect bounds{0, 0, groundCache_->w, groundCache_->h};
    Rect cached{};
    if (reuse)
    {
        previousGround_.swap(groundCache_);
        const Rect moved{shiftX, shiftY, bounds.w, bounds.h};
        SDL_GetRectIntersection(&bounds, &moved, &cached);
    }
    if (!SDL_SetRenderTarget(engine->getRenderer(), groundCache_.get()))
    {
        groundCache_.reset();
        return;
    }
    engine->fillColor({26, 30, 28, 255}, 0, 0, bounds.w, bounds.h, BLENDMODE_NONE);
    paintGround({float(terrainColumn_ * ColumnWidth - GroundMarginX), float(terrainRow_ * RowHeight - GroundMarginY)},
        bounds.w, bounds.h, cached);
    batch_.flush();
    if (!SDL_RectEmpty(&cached))
    {
        Rect from{cached.x - shiftX, cached.y - shiftY, cached.w, cached.h};
        engine->renderTexture(previousGround_.get(), &from, &cached);
    }
    engine->setRenderTarget(target);
}

void Renderer::paintGround(Pointf offset, int width, int height, Rect cached)
{
    const auto& palette = assets_.theme();
    for (const auto& tile : terrainTiles_)
    {
        const auto p = tile.position - offset;
        if (p.x <= -36 || p.x >= width + 36 || p.y <= -18 || p.y >= height + 18) continue;
        if (p.x - 36 >= cached.x && p.x + 36 <= cached.x + cached.w
            && p.y - 18 >= cached.y && p.y + 18 <= cached.y + cached.h) continue;
        auto tint = tile.overlay ? palette.pathTint : palette.shade;
        Pointf pivot{72, 36};
        if (tile.layer)
        {
            tint = {215, 217, 213, 255};
            if (tile.surface == Surface::Pond)
            {
                tint = White;
                if (tile.layer == 3) pivot = {76, 72};
            }
            if (tile.surface == Surface::Slate) pivot = {72, 52};
        }
        quad(tile.sprite, p, pivot, .5f, tint);
        if (tile.overlay)
        {
            auto* corners = batch_.vertices.data() + batch_.vertices.size() - 4;
            for (int i = 0; i < 4; ++i) corners[i].color.a *= tile.alpha[i];
        }
    }
}

Renderer::Sprite* Renderer::scenery(TextureWarpper* tex, Pointf foot, float scale, float opacity,
    BiomeKitSpriteRef ref, bool flip, int wallPorts, float lift)
{
    Sprite sprite{.texture = tex, .foot = foot, .scale = scale, .tint = fade(White, opacity),
        .flip = flip, .lift = lift, .ref = ref, .wallPorts = wallPorts};
    const auto r = sprite.bounds();
    // A neighbor just outside the viewport can join or clip a visible wall shadow.
    if (ref.valid() && r.x < 1280 + ColumnWidth && r.x + r.w > -ColumnWidth &&
        r.y < 720 + 2 * RowHeight && r.y + r.h > -2 * RowHeight)
        props_.push_back({ref, {Patch.x + foot.x, Patch.y + foot.y}, scale});
    if (r.x > 1281 || r.x + r.w < -1 || r.y > 721 || r.y + r.h < -1) return nullptr;
    sprites_.push_back(sprite);
    return &sprites_.back();
}

void Renderer::prop(WorldArt art, Pointf p, float scale, float opacity, bool flip, float lift)
{
    auto* sprite = scenery(assets_.world(art), p, scale, opacity, {}, flip, 0, lift);
    if (art == WorldArt::Lamp || art == WorldArt::Candles || art == WorldArt::Votives || art == WorldArt::Incense)
    {
        const float height = art == WorldArt::Lamp ? 56.f : art == WorldArt::Incense ? 67.f : 45.f;
        if (sprite) sprite->lantern = int(lanterns_.size());
        lanterns_.push_back({p, lift + height * scale, opacity * (.63f + weather_.night*.61f)});
    }
}

void Renderer::rooms(const World& world)
{
    using enum WorldArt;
    for (const auto& room : world.rooms())
    {
        const auto p = project(room.center, camera_);
        if (!visible(p, 490)) continue;
        const auto& site = world.sites()[room.site];
        const int w = room.halfX, h = room.halfY;
        const auto at = [&](int x, int y) { return project(room.center+World::tile(x,y), camera_); };
        const auto kit = [&](BiomeKitSpriteRef ref, int x, int y, float scale = 1) {
            scenery(assets_.sprite(ref), at(x, y), scale, 1, ref);
        };
        const bool bamboo = room.house == House::Cottage || room.house == House::Herbs;
        const bool timber = room.floor() == Surface::Boards || room.house == House::Smithy;
        // Keep interiors open from every camera distance. Split each side corner into a tall
        // end post and a low return. Both runs use the actual doorway and collision graph.
        for (int y = -h; y <= h; ++y)
            for (int x = -w; x <= w; ++x)
            {
                if (!room.wall(x,y)) continue;
                const int mask = room.ports(x,y);
                if (x == w || y == h)
                {
                    const int rail = x == -w ? 2 : y == -h ? 4 : mask;
                    kit(timber ? BiomeKitSpriteRef{BiomeKitPack::MountainSect, SectKitSprite::kWoodFenceBase + rail}
                        : BiomeKitSpriteRef{BiomeKitPack::PalaceEstate, PalaceKitSprite::kBalustradeBase + rail}, x, y);
                }
                if (x != -w && y != -h) continue;
                const int back = x == w ? 8 : y == h ? 1 : mask;
                if (!bamboo)
                {
                    const auto wall = assets_.wall(room.house, back);
                    scenery(assets_.sprite(wall), at(x,y), 1, 1, wall, false, back);
                    continue;
                }
                // Dragon's -i,+j,+i,-j ports correspond to N,E,S,W after exchanging scene axes.
                constexpr std::array part{-1, 0, 1, 2, 3, 4, 5, -1, 0, 6, 7, -1, 8, -1, -1, -1};
                const bool window = (x+y+int(site.variation%3))%4 == 0;
                auto* wall = assets_.world(Bamboo, part[back]);
                if (back == 5) wall = window ? assets_.world(Bamboo, 10) : assets_.world(CaneX, y & 3);
                if (back == 10) wall = window ? assets_.world(Bamboo, 9) : assets_.world(CaneY, x & 3);
                // Raw bamboo art uses the kit wall's footprint and directional shadow.
                scenery(wall, at(x,y), 1, 1, {BiomeKitPack::MountainSect, SectKitSprite::kBambooWallBase + back},
                    back == 8, back);
            }
        // Furnish the side bays, leaving a clear aisle across the interactable object.
        namespace Sect = SectKitSprite;
        namespace Palace = PalaceKitSprite;
        const auto sect = [&](int i, int x, int y, float scale = .8f) {
            kit({BiomeKitPack::MountainSect, i}, x, y, scale);
        };
        const auto palace = [&](int i, int x, int y, float scale = .8f) {
            kit({BiomeKitPack::PalaceEstate, i}, x, y, scale);
        };
        const int a = w-1, b = h-1;
        switch (room.house)
        {
        case House::Smithy:
            palace(Palace::kBrazier, -a,-b);
            prop(Spears, at(-a,b), .8f);
            prop(Blades, at(a,-b), .8f);
            prop(Dummy, at(a,b), .74f);
            break;
        case House::Library:
        case House::Palace:
            palace(Palace::kBookshelfSe, -a,b);
            palace(Palace::kBookshelfSw, a,-b);
            palace(Palace::kDeskSw, -a,-b);
            palace(room.house == House::Library ? Palace::kBonsaiStand : Palace::kArmchairSe, a,b, .66f);
            break;
        case House::Tea:
        case House::Pavilion:
            sect(Sect::kStoneGoTable, -a,-b);
            sect(Sect::kStoneStool, -a+1,-b);
            sect(Sect::kStoneStool, -a,-b+1);
            prop(Teaware, at(-a,b), .73f);
            prop(TreePot, at(a,-b), .82f);
            break;
        case House::Cottage:
        case House::Inn:
        case House::Herbs:
            if (room.house == House::Herbs) prop(Plant, at(-a,-b), .91f);
            else sect(Sect::kCottageBed, -a+1,-b+1, .78f);
            sect(Sect::kCottageCabinetClosed, -a,b);
            sect(Sect::kCeladonBambooVase, a,-b);
            sect(Sect::kCottageWaterVat, a,b, .72f);
            break;
        case House::Stupa:
            sect(Sect::kBronzeCauldron, -a,-b, .74f);
            palace(Palace::kFloorLamp, -a,b);
            palace(Palace::kFloorLamp, a,-b);
            sect(Sect::kMeditationCushion, a,b);
            break;
        case House::Pagoda:
            palace(Palace::kDeskSw, -a,-b);
            prop(Candles, at(-a+1,-b), .6f);
            prop(Votives, at(a,-b), .78f);
            prop(Incense, at(-a,b), .65f);
            sect(Sect::kMeditationCushion, a,b);
            break;
        default:
            prop(Incense, at(-a,-b), .8f);
            prop(Votives, at(-a,b), .72f);
            prop(Candles, at(a,-b), .74f);
            sect(Sect::kMeditationCushion, a, b);
            break;
        }
        // Keep the door tracks free. Gate lamps are attached to the sides, outside both jambs.
        for (int side : {-1, 1})
        {
            const auto lamp = room.sideDoor ? at(-2, (h+1)*side) : at((w+1)*side, -2);
            prop(Lamp, lamp, .87f);
        }
        if (room.house == House::Shrine || room.house == House::Pagoda || room.house == House::Stupa)
        {
            palace(Palace::kStoneLionSe, w+1, 2, .74f);
            palace(Palace::kStoneLionSw, -w-1, 2, .74f);
        }
        const int side = site.variation & 1 ? -1 : 1;
        const auto annex = at(side*(w+1), -side*(h+1));
        prop(room.floor() == Surface::Boards ? Cart : room.floor() == Surface::Slate ? Barrow : TreePot,
            annex, .88f, 1, side > 0);
        if (room.floor() == Surface::Boards) prop(Rope, annex+Pointf{38,13}, .77f);
    }
}

void Renderer::terrain(const Combat& f)
{
    const auto& palette = assets_.theme();
    ground(f.world);
    sprites_.clear();
    props_.clear();
    lanterns_.clear();
    const auto kit = [&](BiomeKitSpriteRef ref, Pointf p, float scale, float opacity) {
        scenery(assets_.sprite(ref), p, scale, opacity, ref);
    };
    const auto stage = f.expedition.stage;
    const auto rampart = stage == Stage::Palace ? House::Palace : stage == Stage::Temple ? House::Pagoda :
        stage == Stage::Snow ? House::Pavilion : House::Tomb;
    for (const auto& wall : ramparts_)
    {
        const auto ref = assets_.wall(rampart, wall.ports);
        scenery(assets_.sprite(ref), project(wall.position,camera_), 1, 1, ref, false, wall.ports);
    }
    rooms(f.world);
    for (const auto& gate : f.world.treasureGates())
        for (int side = 0; side < 2; ++side)
        {
            const auto p = project(gate[side],camera_);
            if (!visible(p, 280)) continue;
            kit(palette.accents[side], p, .9f, 1);
            prop(WorldArt::Votives, p + Pointf{0,24}, .82f);
        }
    for (const auto& camp : f.world.camps())
    {
        const auto center = project(camp.position,camera_);
        if (!visible(center, 480)) continue;
        const auto at = [&](int x,int y) { return project(camp.position+World::tile(x,y),camera_); };
        const auto& territory = Territories[id(stage)];
        for (int side : {-1,1})
        {
            const auto p = at(4*side,-4*side);
            if (camp.sect == territory.home)
                kit({BiomeKitPack::MountainSect,side < 0 ? SectKitSprite::kWarBanner :
                    SectKitSprite::kWarBannerFlip}, p, .96f, 1);
            else if (camp.sect == territory.sword)
                prop(side < 0 ? WorldArt::Blades : WorldArt::Spears, p, .97f);
            else
                kit({BiomeKitPack::ChessHubs, ChessHubKitSprite::kStarPillar}, p, .92f, 1);
            prop(stage == Stage::Sanctum ? WorldArt::Votives : WorldArt::Lamp, at(4*side,4*side), .91f);
        }
    }
    f.world.nearby(camera_, 960, 1024, [&](const Scenery& prop) {
        const auto pos = project(prop.position, camera_);
        if (!visible(pos, 310)) return;
        const auto v = prop.variation;
        const int count = stage == Stage::Bamboo || stage == Stage::Peach ? 5 : stage == Stage::Summit ? 4 : 2;
        for (int i = 0; i < count; ++i)
        {
            const auto offset = polar((v % 360) + i * 2.04f) * (42 + 21 * i);
            const auto location = prop.position + offset;
            if (f.world.trail(location) > .5f || f.world.surfaceAt(location) != Surface::Land) continue;
            const auto ref = palette.decorations[(v >> (4 * i)) % 4];
            kit(ref, project(location,camera_), .51f + .012f * (v % 29), .87f);
        }
        if (!prop.radius) return;
        const auto ref = palette.obstacles[(v >> 8) % 4];
        const float scale = .72f + (v % 33) * .01f;
        if ((stage == Stage::Bamboo || stage == Stage::Peach) && v%7 == 0)
            this->prop(v&1 ? WorldArt::Tree : WorldArt::FruitTree, pos, scale);
        else kit(ref, pos, scale, .96f);
        if (stage == Stage::Bamboo && v % 3 == 0)
            kit(palette.accents[2], pos + Pointf{44, -13}, scale * .8f, .94f);
    });
    for (const auto& site : f.world.sites())
    {
        const auto p = project(site.position, camera_);
        if (!visible(p, 320) || !sight_.known(site.position)) continue;
        const float opacity = site.visited ? .64f : 1.f;
        if (site.room < 0)
        {
            const auto center = World::grid(site.position);
            const auto at = [&](int x, int y) { return project(World::tile(center.x+x, center.y+y),camera_); };
            if (site.source == Source::Drum)
            {
                namespace Sect = SectKitSprite;
                kit({BiomeKitPack::MountainSect,Sect::kWarBanner}, at(-3,2), .76f, 1);
                kit({BiomeKitPack::MountainSect,Sect::kWarBannerFlip}, at(2,-3), .76f, 1);
                for (int side : {-1,1}) prop(WorldArt::HandDrum,at(2+side,2-side),.68f);
            }
            else if (site.source == Source::Sword)
            {
                prop(WorldArt::Blades, at(-3,1), .82f);
                prop(WorldArt::Spears, at(1,-3), .87f);
                prop(WorldArt::Dummy, at(-2,-2), .93f);
                for (int side : {-1,1}) prop(WorldArt::Lamp, at(side*3,-side*2),.69f);
            }
            else if (site.source == Source::Spring)
            {
                prop(WorldArt::Reeds, at(-2,-2), .71f);
                prop(WorldArt::Pampas, at(2,-3), .86f);
                prop(WorldArt::Lamp,at(-1,1),.74f);
                prop(WorldArt::TreePot,at(1,-1),.78f);
            }
            else if (site.source == Source::Bell)
            {
                for (int side : {-1,1})
                {
                    kit({BiomeKitPack::ChessHubs, ChessHubKitSprite::kStarPillar},at(3*side,-3*side),.74f,1);
                    prop(WorldArt::Votives, at(-2+side,-2-side), .67f);
                }
            }
            else if (site.source == Source::Map)
            {
                prop(WorldArt::Lamp, at(-1,1), .70f);
                prop(WorldArt::TreePot, at(1,-1), .67f);
            }
            else
                for (int side : {-1,1}) kit(palette.accents[side < 0 ? 0 : 1], at(side*2,-side*2), .85f, .95f);
        }
        switch (site.source)
        {
        case Source::Chest: prop(site.visited ? WorldArt::OpenChest : WorldArt::Chest, p, .71f); break;
        case Source::Stele: prop(WorldArt::Stone, p, 1.f, opacity); break;
        case Source::Forge: kit({BiomeKitPack::ChessHubs, ChessHubKitSprite::kForgeAnvil}, p, 1.1f, opacity); break;
        case Source::Spring: prop(WorldArt::Basin, p, 1.13f, opacity); break;
        case Source::Drum: prop(WorldArt::Drum, p, .86f, opacity); break;
        case Source::Scroll: kit({BiomeKitPack::ChessHubs, ChessHubKitSprite::kDivineStall}, p, .97f, opacity); break;
        case Source::Sword: prop(site.visited ? WorldArt::Boulder : WorldArt::Sword, p, .88f); break;
        case Source::Bell: prop(WorldArt::Bell, p, .84f, opacity); break;
        case Source::Map:
            kit({BiomeKitPack::PalaceEstate, PalaceKitSprite::kDeskSw}, p, .8f, opacity);
            if (!site.visited) prop(WorldArt::Candles, p+Pointf{18,0}, .46f, 1, false, 22);
            break;
        case Source::Arsenal:
            prop(site.visited ? WorldArt::OpenChest : WorldArt::Blades, p, .84f, opacity);
            break;
        case Source::Courier: prop(WorldArt::Cart, p, .85f, opacity); break;
        case Source::Shrine:
            prop(WorldArt::Incense, p, .95f, opacity);
            if (f.world.shrineOpen())
                for (int side : {-1,1}) prop(WorldArt::Candles, p+Pointf{56.f*side,7}, .8f, opacity);
            break;
        default: std::unreachable();
        }
    }
    for (auto position : ripples_)
    {
        const auto cell = World::grid(position);
        const auto edge = f.world.shore(cell.x,cell.y);
        if (!edge || f.expedition.stage == Stage::Snow || f.expedition.stage == Stage::Sanctum) continue;
        const auto p = project(position,camera_);
        prop(WorldArt(id(WorldArt::Reeds) + std::abs(cell.x)%3), p, .54f);
    }
    if (f.world.enclosed()) return;
    for (const auto& edge : {Pointf{-1, 0}, Pointf{1, 0}, Pointf{0, -1}, Pointf{0, 1}})
    {
        const auto p = project(edge * f.world.extent(), camera_);
        const auto side = perpendicular(edge) * (f.world.extent() * 2);
        if (std::abs(dot(p, edge)) < 1400)
        {
            line(p - side, p + side, 44, {43, 29, 21, 124});
            line(p - side, p + side, 4, Gold);
        }
    }
}

void Renderer::addCaster(const Sprite& sprite)
{
    if (sprite.echo || sprite.fallen) return;
    auto& tex = *sprite.texture;
    const auto p = sprite.foot;
    const float scale = sprite.scale;
    float opacity = sprite.tint.a / 255.f;
    if (!sprite.fighter && sprite.ref.pack == BiomeKitPack::None)
    {
        opacity *= .82f;
    }
    else if (!sprite.fighter)
    {
        const auto fixture = BattleAtmosphere::fixtureLight(sprite.ref);
        if (fixture != StageLight::None)
        {
            const auto light = fixture == StageLight::Starlight ? Color{98, 192, 255, 255} : Color{255, 140, 46, 255};
            lights_.push_back({lightPoint(p, 32), 158, light, 0, .42f});
        }
        opacity *= sky_.silhouetteOpacity(sprite.ref);
        if (!opacity) return;
    }
    else if (const auto* pose = tex.fighterPose())
    {
        const auto* motion = sprite.motion < 0 ? nullptr : &motions_[sprite.motion];
        const auto shadow = BattleSceneRenderCommon::fighterShadow(tex, *pose, sprite.lift / scale, motion);
        auto caster = shadow.classic(p, !pose->footCount, opacity, scale, sprite.flip);
        // Distant rank-and-file use rigid poses. Keep both contact shadows but
        // skip the per-leg subdivision of the projected silhouette.
        if (sprite.distant) caster.contact.otherSole = {};
        casters_.push_back(caster);
        return;
    }
    const int slot = tex.count == 1 ? 0 : TextureManager::cyclicFrameIndex(tex, time_, tex.num_);
    const auto source = tex.sourceRect(slot);
    const auto& footprint = tex.shadowFootprint(slot);
    const float factor = scale * (sprite.fighter ? 1.f : kBiomeKitSpriteScale) / tex.pixelsPerUnit;
    const float dx = tex.dx * scale, dy = (tex.dy - (sprite.fighter ? 0 : kClassicTileCenterOffsetPx)) * scale;
    auto caster = BattleAtmosphere::makeClassicSilhouetteCaster(tex.tex[slot], source, float(source.w),
        float(source.h), dx, dy, p.x, p.y, factor, opacity, footprint,
        sprite.fighter ? BattleAtmosphere::fighterContact(footprint, factor, dx, sprite.lift) : BattleFootContact{},
        sprite.lift);
    if (sprite.flip)
    {
        caster.footX = p.x - (caster.footX - p.x);
        caster.groundSlope *= -1;
        caster.dx = caster.scaledW - caster.dx;
        caster.contact.offset *= -1;
        caster.flip = true;
    }
    casters_.push_back(caster);
}

void Renderer::prepareWave(const WaveFront& wave, Battle::BattleAttackForm shape, const Technique& skill)
{
    // Hit tests use this same radius at fixed-step boundaries. Both the ribbon
    // and its light samples use the interpolated position between boundaries.
    if (activeCrests_ == crests_.size()) crests_.emplace_back();
    auto& crest = crests_[activeCrests_++];
    crest.WugongVfx = skill.profile;
    crest.VisualEffectId = crest.WugongVfx->id;
    crest.AttackForm = shape;
    crest.RenderDirection = wave.forward;
    crest.FanSlope = wave.slope;
    crest.TravelOrigin = wave.origin;
    crest.TravelTarget = wave.origin + wave.forward * wave.range;
    crest.Pos = wave.origin + wave.forward * wave.radius(sample_);
    crest.Frame = int(sample_.tick(wave.age));
    crest.TotalFrame = crest.TotalEffectFrame = wave.duration;
    const auto first = lights_.size();
    appendBattleAttackLights(lights_, crest, crest.Pos);
    for (auto& light : std::span(lights_).subspan(first)) light.position = sight_.local(light.position);
}

void Renderer::lightScene(const Combat& f)
{
    batch_.flush();
    casters_.clear();
    lights_.clear();
    for (const auto& sprite : sprites_) addCaster(sprite);
    // Silhouettes share a maximum-coverage mask, so they may be sorted by atlas page without changing depth.
    std::ranges::sort(casters_, std::less<>{}, &BattleSilhouetteCaster::texture);
    auto* engine = Engine::getInstance();
    sky_.updateOutdoorShadows(props_, Projection.screen(camera_) - ViewCenter - Pointf{float(Patch.x), float(Patch.y)});
    sky_.drawClassicGroundLighting(engine, Patch, {}, 1280, 720, WeatherStart + time_, casters_);
    conditions(f);
    // Fallen art projects flat onto the ground even with atmospheric shadows disabled.
    const bool fallback = !sky_.usesSilhouetteShadows();
    for (const auto& sprite : sprites_)
    {
        if (sprite.fallen)
        {
            const auto shadow = BattleSceneRenderCommon::fallenShadow(sprite.lift, sprite.scale, sprite.tint.a);
            quad(sprite.texture, sprite.foot + Pointf{0, float(shadow.offsetY)}, sprite.placement().pivot,
                {shadow.scale, shadow.scale}, shadow.tint, sprite.flip, sprite.angle);
        }
        else if (fallback && sprite.fighter && !sprite.echo)
            ellipse(sprite.foot, 19, 8, {}, {12, 13, 18, 180}, 12);
    }
    batch_.flush();

    const auto emit = [&](Pointf position, Color color, float radius, float power, float height) {
        const auto p = project(position, camera_);
        if (visible(p, radius))
            lights_.push_back({lightPoint(p, height), radius, color, power, power * 1.55f});
    };
    for (const auto& lamp : lanterns_)
        lights_.push_back({lightPoint(lamp.base, lamp.height), 142, {255, 142, 53, 255},
            lamp.strength*.32f, lamp.strength*.73f});
    for (const auto& site : f.world.sites())
        if (site.seen && f.world.marked(site, false) && sight_.visible(site.position)) emit(site.position, siteStyle(site.source).tint,
            106, .17f + .038f * oscillate(frame_), 15);
    activeCrests_ = 0;
    if (f.wave) prepareWave(*f.wave, f.wave->form(), assets_.counter(f.wave->move));
    for (const auto& palm : f.palms)
        if (palm.age > 0) prepareWave(palm, Battle::BattleAttackForm::Fan, assets_.technique(Art::Dragon));
    for (const auto& shot : f.missiles)
    {
        const bool enemy = shot.art == Art::Count;
        const auto position = sample_.position(shot);
        if (!sight_.visible(position)) continue;
        const auto& look = assets_.technique(shot.art);
        auto color = shade(shot.art);
        if (look.profile)
        {
            const auto c = look.profile->color;
            color = {c.r, c.g, c.b, 255};
        }
        const float energy = (.91f + .09f * oscillate(shot.life*2.f)) * (enemy ? .66f : .62f);
        // Follow the luminous part of the frame, just behind its registered impact tip.
        auto center = position - direction(shot.velocity)*(enemy ? 11.f : 19.f);
        center.z = enemy ? 15.f : 24.f;
        const float radius = enemy ? 74.f : 80.f + std::min(23.f, .5f * shot.radius);
        if (visible(project(center, camera_), radius))
            lights_.push_back(battleProjectileLight(sight_.local(center), radius, color, energy));
    }
    for (int i = 0; i < f.bellCount() * (f.build.evolved(Art::Bell) ? 2 : 1); ++i)
    {
        if (f.looseBell(i)) continue;
        const auto p = f.bellPosition(i, sample_);
        if (sight_.visible(p)) emit(p, Shades[id(Art::Bell)], 81, .32f, 20);
    }
    for (const auto& zone : f.fields)
    {
        const auto position = zone.follows ? camera_ : zone.position;
        if (!zone.hostile && !sight_.visible(position)) continue;
        const float t = 1 - sample_.age(zone);
        emit(position, shade(zone.art), zone.radius + 34, zone.hostile ? .16f * (1 - t) : .22f * t, 8);
    }
    for (const auto& effect : f.effects)
    {
        const auto p = effect.kind == Visual::Chain ? effect.end : effect.position;
        if (!sight_.visible(p)) continue;
        const auto color = effect.kind == Visual::Dash ? Jade : shade(effect.art);
        const float life = 1 - sample_.age(effect);
        if (effect.kind == Visual::Impact) emit(p, color, 68, .30f * life * life, 20);
        else emit(p, color, std::clamp(effect.radius + 50, 78.f, 161.f),
            (effect.kind == Visual::Dash ? .09f : .24f) * life, 24);
    }
    // SWARM concentrates many small emitters in one view. The cache holds
    // daylight albedo even at night, so adapt incident light before mixing.
    const float groundGain = .52f - .13f * weather_.night;
    const float actorGain = .43f - .07f * weather_.night;
    for (auto& light : lights_)
    {
        light.strength *= groundGain;
        light.actorStrength *= actorGain;
    }
    sight_.setLights(lights_);
    if (!groundCache_) return;
    const auto source = groundSource();
    const auto low = lightPoint({0, 0});
    const auto high = Projection.world({source.w, source.h}, low);
    const auto project = [=](float x, float y) -> FPoint {
        const auto p = Projection.screen({x, y}, low);
        return {p.x, p.y};
    };
    lighting_.drawGround(groundCache_.get(), sight_.field(), low, high, project,
        [=](float x, float y) -> FPoint {
            const auto p = project(x, y);
            return {source.x + p.x, source.y + p.y};
        });
}

void Renderer::updateFog()
{
    // One extra row and column on each side supply all four softening taps.
    constexpr int stride = FogWidth + 2;
    fogCoverage_.resize(stride * (FogHeight + 2));
    const auto point = [this](int x, int y) {
        return Projection.world({float(x*FogStep), float(y*FogStep)}, camera_, ViewCenter);
    };
    for (int y = -1; y <= FogHeight; ++y)
        for (int x = -1; x <= FogWidth; ++x)
            fogCoverage_[(y+1)*stride+x+1] = sight_.strength(point(x, y));
    void* pixels{};
    int pitch{};
    if (!SDL_LockTexture(fogTexture_.get(), nullptr, &pixels, &pitch)) return;
    for (int y = 0; y < FogHeight; ++y)
    {
        auto* row = reinterpret_cast<Color*>(static_cast<std::uint8_t*>(pixels) + y*pitch);
        const float* center = fogCoverage_.data() + (y+1)*stride+1;
        for (int x = 0; x < FogWidth; ++x)
        {
            const float obscured = 1 - .52f*center[x] - .12f*(center[x-1] + center[x+1]
                + center[x-stride] + center[x+stride]);
            row[x] = {13, 21, 33, std::uint8_t(obscured > 0 ? obscured*(183-68*sight_.memory(point(x, y))) : 0)};
        }
    }
    SDL_UnlockTexture(fogTexture_.get());
    fogRevision_ = sight_.revision();
    fogCamera_ = camera_;
}

void Renderer::drawFog()
{
    if (!sight_.enabled() || !fogTexture_) return;
    if (fogRevision_ != sight_.revision()) updateFog();
    if (!fogRevision_) return;
    // Sight changes after four world units of motion. The half-texel border
    // covers the intervening camera movement at fractional display ticks.
    const auto offset = project(fogCamera_, camera_);
    const SDL_FRect dest{offset.x - ViewCenter.x - FogStep/2, offset.y - ViewCenter.y - FogStep/2,
        FogWidth*FogStep, FogHeight*FogStep};
    SDL_RenderTexture(Engine::getInstance()->getRenderer(), fogTexture_.get(), nullptr, &dest);
}

void Renderer::hiddenMark(const Combat& f)
{
    const auto mark = f.hiddenMark();
    if (!mark) return;
    const auto distance = (*mark-f.player.position).norm();
    if (distance >= 220 || !sight_.visible(*mark)) return;
    // Small, weathered marks on the ground. No beacon, pulse or map icon.
    const auto p = project(*mark, camera_);
    const float fadeIn = std::min(1.f, (220-distance)/70);
    const auto sand = fade({224, 191, 131, 155}, fadeIn);
    const auto ink = fade({40, 29, 21, 173}, fadeIn);
    const auto stud = [&](Pointf at) {
        ellipse(at, 3.6f, 2.8f, ink, sand, 8);
        ellipse(at-Pointf{0,1}, 2, 1.5f, sand, sand, 6);
    };
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
        for (int i = 0; i < 4; ++i)
            taper(p, onEllipse(p, 10, 8, i*Tau/4), 3, 0, sand, ink);
        stud(p);
        break;
    case Stage::Peach:
        for (int i = 0; i < 4; ++i) stud(onEllipse(p, 10, 7, i*Tau/4));
        break;
    case Stage::Summit:
        ellipse(p, 26, 12, ink, fade({125,113,91,185}, fadeIn), 4);
        for (int i : {-1,0,1})
            line(p+Pointf{i*8.f-3,3}, p+Pointf{i*8.f+3,-3}, 1.5f, sand);
        break;
    case Stage::Sanctum:
        for (int i = 0; i < 8; ++i)
        {
            const auto angle = i*Tau/8;
            line(onEllipse(p, 17, 13, angle-.23f), onEllipse(p, 17, 13, angle+.23f), 2, sand);
        }
        stud(p-Pointf{0,20});
        break;
    case Stage::Pass:
        for (const auto offset : {Pointf{-20,-6}, {-11,-3}, {-5,3}, {4,4}, {10,-4}, {20,-2}, {17,7}})
            stud(p+offset);
        break;
    default: std::unreachable();
    }
}

void Renderer::cues(const Game& game)
{
    const auto& f = game.fight();
    hiddenMark(f);
    for (const auto& body : f.bodies)
    {
        const auto position = sample_.position(body);
        const auto p = project(position, camera_);
        if (!visible(p,64) || !sight_.visible(position)) continue;
        const float strength = body.opacity() * (1-sample_.height(body)/84.f);
        ellipse(p, 33, 11, {}, fade({16, 14, 13, 193}, strength), 12);
        if (body.grounded && body.grounded < 13)
        {
            const float t = body.grounded / 13.f;
            for (int i = 0; i < 5; ++i)
            {
                const auto dust = onEllipse(p, 28*t, 12*t, i*1.32f+body.fighter);
                ellipse(dust, 12, 7, {}, fade({217, 190, 143, 143}, 1-t), 8);
            }
        }
    }
    const auto& trial = game.trial();
    if (trial.remaining) trialArea(trial);
    for (auto& site : f.world.sites())
    {
        if (!site.seen || !f.world.marked(site, trial.remaining > 0) || !sight_.visible(site.position)) continue;
        const auto p = project(site.position, camera_);
        if (!visible(p, 160)) continue;
        const auto color = siteStyle(site.source).tint;
        ellipse(p, 55, 25, {}, fade(color, .24f));
        for (int j = 0; j < 3; ++j)
        {
            const float phase = std::fmod(frame_*.014f + j*.327f, 1.f);
            const float glow = std::sin(phase * Tau * .5f);
            const auto mote = p + Pointf{(j-1)*21.f + 5*std::sin(phase*4+j), 9 - 38*phase};
            ellipse(mote, 5, 5, {}, fade(color, .45f * glow), 8);
            ellipse(mote, 1.25f, 2.3f, fade(color, glow), fade(White, glow), 4);
        }
    }
    const auto heroPos = sample_.position(f.player);
    if (f.player.guard > 0)
    {
        const auto foot = project(heroPos, camera_);
        const bool parry = f.player.perfectParry();
        const float ratio = float(f.player.guard) / Player::GuardDuration;
        const Color aura = parry ? Color{255, 232, 138, 255} : Color{138, 235, 214, 255};
        ellipse(foot, 46, 35, fade(aura, .48f * ratio), fade(aura, parry ? .22f : .12f), 28);
        ring(foot, 46, parry ? 3.5f : 2.2f, fade(aura, .88f));
        if (parry) ring(foot, 54 + 8 * (1.f - ratio), 2.f, fade(White, .72f));
    }
    else if (f.frame < f.player.parryBuffUntil)
    {
        const auto foot = project(heroPos, camera_);
        const float remain = float(f.player.parryBuffUntil - f.frame) / Player::ParryBuffDuration;
        ring(foot, 32, 2.f, fade(Gold, .55f * remain), remain);
    }
    if (f.build.rank(Art::Sun) && f.sunCharge() > 0)
    {
        const float charge = f.sunCharge();
        const auto foot = project(heroPos, camera_);
        const auto color = shade(Art::Sun);
        ring(foot, 26, 2.5f, fade(color, .46f + .46f * charge), charge);
        const auto spark = onEllipse(foot, 25, 19, Tau * (charge - .25f));
        ellipse(spark, 9, 7, {}, fade(color, charge));
        ellipse(spark, 2, 2, White, White, 8);
    }
    if (f.stoneCount())
    {
        const auto n = f.stoneCount();
        const auto tint = shade(Art::Board);
        for (int i=0; i<n; ++i)
        {
            if (!sight_.visible(f.stone(i))) continue;
            const auto p = project(f.stone(i),camera_);
            for (int j=i+1; j<n+f.build.evolved(Art::Board); ++j)
            {
                const auto end = j == n ? heroPos : f.stone(j);
                if (!sight_.visible(end)) continue;
                const auto q = project(end,camera_);
                line(p,q,14*f.build.stats().size,fade(tint,.15f));
                line(p,q,2,fade(tint,.85f));
            }
            ellipse(p,10,8,tint,i%2 ? White : Color{30,40,50,255},16);
        }
    }
    warnings_.clear();
    for (const auto& zone : f.fields)
    {
        const auto position = zone.follows ? heroPos : zone.position;
        const auto p = project(position, camera_);
        if (!visible(p, zone.radius) || (!zone.hostile && !sight_.visible(position))) continue;
        const float phase = sample_.age(zone);
        if (zone.hostile)
        {
            if (std::ranges::any_of(warnings_, [&](const auto& w) { return w.coincides(zone); })) continue;
            warnings_.push_back({&zone});
            const float heat = phase * phase;
            ellipse(p, zone.radius, zone.radius * Projection.yScale, fade({141, 38, 24, 128}, .43f + .42f * heat),
                fade({103, 25, 22, 102}, .39f + .49f * heat), 48);
        }
        else if (zone.effect == GroundEffect::FireLine)
        {
            const auto start = project(zone.start,camera_);
            line(start,p,zone.radius*2,fade(shade(zone.art),.25f));
            line(start,p,4,fade(Gold,.8f));
        }
        else if (zone.effect == GroundEffect::Frost || zone.effect == GroundEffect::SunMark ||
            zone.effect == GroundEffect::IceCore || zone.effect == GroundEffect::Flower)
        {
            const auto tint = shade(zone.art);
            ellipse(p,zone.radius,zone.radius*Projection.yScale,fade(tint,.1f),fade(tint,.19f),40);
            ring(p,zone.radius,2,fade(tint,.6f));
        }
        else if (zone.art == Art::Taiji)
        {
            const auto tint = shade(zone.art);
            ring(p, zone.radius, 2, fade(tint, .42f));
            ring(p, zone.radius, 3, fade(White, .65f), phase);
            for (int side : {0, 1})
            {
                const auto color = side ? tint : White;
                const float r = zone.radius * (.87f - .56f * phase * phase);
                const float angle = Tau * (phase + side * .5f);
                const auto head = onEllipse(p, r, r * Projection.yScale, angle);
                for (int i = 1; i <= 10; ++i)
                {
                    const float width = (7.f + zone.absorbed) * (1 - i * .08f);
                    const auto trail = onEllipse(p, r, r * Projection.yScale, angle - .12f * i);
                    ellipse(trail, width, width * Projection.yScale, {}, fade(color, .78f), 8);
                }
                ellipse(head, 11, 8, {}, color);
                ellipse(head, 4, 3, color, White, 8);
            }
        }
        else if (zone.art == Art::Board)
        {
            if (f.build.form(zone.art) == Form::Hidden)
            {
                for (int serial : zone.actors)
                {
                    const auto e = std::ranges::find(f.crowd.enemies,serial,&Enemy::serial);
                    if (e == f.crowd.enemies.end() || !sight_.visible(e->position)) continue;
                    const auto q = project(sample_.position(*e),camera_);
                    line(p,q,2,fade(shade(zone.art),.6f));
                    ellipse(q,7,5,White,Gold,12);
                }
                if (zone.sequence && sight_.visible(zone.start))
                    line(p, project(zone.start, camera_), 2, fade(Gold, .55f));
                ring(p, 20, 2, White);
                continue;
            }
            const auto pattern = f.boardPattern();
            const auto tint = shade(zone.art);
            for (int i = 0; i < pattern.lines; ++i)
            {
                const auto arm = pattern.axis(i) * zone.radius;
                const auto axis = project(position + arm, camera_) - p;
                line(p - axis, p + axis, 2 * pattern.width, fade(tint, .06f + .1f * phase));
                line(p - axis, p + axis, 1.5f, fade(tint, .62f));
                for (int side : {-1, 1})
                {
                    const auto stone = p + axis * (side * (1 - phase * phase));
                    ellipse(stone, 9, 7, tint, {27, 35, 50, 255}, 16);
                    ellipse(stone, 7, 5, side > 0 ? White : Color{33, 40, 54, 255},
                        side > 0 ? White : Color{86, 99, 113, 255}, 16);
                }
            }
        }
        else if (zone.art == Art::Flames || zone.art == Art::Venom)
        {
            const bool fire = zone.art == Art::Flames;
            const float breath = oscillate(frame_ + zone.position.x);
            const float size = zone.radius * (2.20f + .065f * breath);
            const float strength = std::min(1.f, (1 - phase) * 4.f);
            // Keep overlapping flame trails translucent. The painted boundary follows the hit radius.
            stamp(fire ? EffectArt::Fire : EffectArt::Venom, p, size, size * Projection.yScale,
                strength * (fire ? .46f : .68f), int(zone.position.x) % 2 != 0);
        }
    }
    for (const auto& enemy : f.crowd.enemies)
    {
        if (enemy.kind == Kind::Star)
        {
            const auto pos = sample_.position(enemy);
            if (sight_.visible(pos)) ring(project(pos,camera_), 19, 2, Gold);
            continue;
        }
        if (!enemy.strong()) continue;
        const auto position = sample_.position(enemy);
        if (!sight_.visible(position)) continue;
        const auto p = project(position, camera_);
        if (visible(p))
        {
            if (enemy.unit->invincible)
                stamp(EffectArt::Ward, p, 178, 135, .72f + .14f * oscillate(frame_));
            else if (enemy.kind == Kind::Keeper)
                stamp(EffectArt::Ward, p, 92, 70, .62f);
        }
        if (enemy.kind == Kind::FengGuard)
            ring(p, enemy.radius * 1.65f, 2, f.fengPatched ? Jade : Danger);
        if (enemy.kind == Kind::Duelist)
        {
            const auto accent = siteStyle(Source::Sword).tint;
            ring(p, enemy.radius * 1.65f, 2, accent);
            for (float side : {-1.f, 1.f})
                taper(p+Pointf{15*side, -63}, p+Pointf{-15*side, -93}, 2.3f, .1f, accent, Gold);
        }
    }
    // All parts of a warning belong to the ground, including its glyph and
    // timing stroke. Actors and structures occlude them at every crowd density.
    telegraphs();
    for (const auto& enemy : f.crowd.enemies)
        if (enemy.winding && sight_.visible(sample_.position(enemy))) windup(f.world, enemy);
}

void Renderer::windup(const World& world, const Enemy& enemy)
{
    const bool charge = enemy.charges();
    const int spread = enemy.volleySpread();
    const float tension = sample_.tick(enemy.windupFrames - enemy.winding) / enemy.windupFrames;
    const auto position = sample_.position(enemy);
    const auto start = project(position, camera_);
    const float reach = charge ? enemy.chargeLength() * Enemy::ChargeStep : 422.f;
    for (int i = -spread; i <= spread; ++i)
    {
        const auto heading = enemy.shotDirection(i);
        float distance = reach;
        for (float step = Enemy::ChargeStep; step <= reach; step += Enemy::ChargeStep)
            if (world.wallAt(position + heading*step, charge ? enemy.radius : 2))
            {
                distance = step;
                break;
            }
        const auto end = project(position + heading*distance, camera_);
        const auto direction = Swarm::direction(end - start); // Screen projection compresses the travel axis.
        const float width = charge ? enemy.radius * 1.12f : 4.8f;
        const float alpha = (spread && i ? .66f : 1.f) * (.62f + .38f * tension);
        const float length = (end-start).norm();
        // The painted stroke occupies the middle 15% of the cell vertically,
        // and runs from u=.1 to .91. Register its tip on the last reachable point.
        auto* ink = assets_.effect(EffectArt::DangerStroke);
        quad(ink, end, {ink->w * .91f, ink->h * .489f},
            {length / (.81f * ink->w), width * 2.f / (.15f * ink->h)},
            fade(White, .91f * alpha), false, std::atan2(direction.y, direction.x));
        const auto tip = start + direction * (length * tension);
        taper(tip - direction * std::min(length * tension, charge ? 79.f : 43.f), tip,
            charge ? 3.6f : 1.9f, .6f, fade(Danger, .10f), fade({255, 223, 165, 255}, alpha));
    }
}

void Renderer::telegraphs()
{
    if (warnings_.empty()) return;
    // Apply one continuous painted edge across overlapping attack footprints.
    // Keep the texture and the timing stroke on exactly the same sampled arc.
    auto* brush = assets_.effect(EffectArt::DangerRing);
    const auto src = brush->sourceRect();
    auto* page = brush->tex[0];
    const auto band = [&](const Warning& warning, Texture* texture, auto vertex) {
        batch_.bind(texture);
        const int base = int(batch_.vertices.size());
        const auto& axes = Warning::directions();
        for (int i = 0; i < Warning::Segments; ++i)
        {
            const auto axis = axes[i];
            for (bool outside : {false, true})
                batch_.vertices.push_back(vertex(axis, outside, warning.edge[i]));
            const int a = base + i*2, b = base + (i+1) % Warning::Segments * 2;
            batch_.indices.insert(batch_.indices.end(), {a, a+1, b, b, a+1, b+1});
        }
    };
    for (auto& warning : warnings_)
    {
        warning.trace(warnings_);
        const auto& zone = *warning.zone;
        const auto p = project(zone.position, camera_);
        const float t = sample_.age(zone);
        band(warning, page, [&](Pointf axis, bool outside, float coverage) -> SDL_Vertex {
            // Normalized brush center and radius in the source cell.
            const auto q = axis * (outside ? 1.055f : .45f);
            const float u = (src.x + src.w*(.475f + q.x * .3735f)) / page->w;
            const float v = (src.y + src.h*(.479f + q.y * .3735f)) / page->h;
            return {{p.x + q.x * zone.radius, p.y + q.y * zone.radius * Projection.yScale},
                {1, 1, 1, coverage * (.52f + .36f*t*t)}, {u, v}};
        });
    }
    for (const auto& warning : warnings_)
    {
        const auto& zone = *warning.zone;
        const auto p = project(zone.position, camera_);
        const float t = sample_.age(zone);
        const auto stroke = [&](float radius, float width, Color color) {
            band(warning, nullptr, [&](Pointf axis, bool outside, float coverage) -> SDL_Vertex {
                const float r = outside ? radius : radius - width;
                return {{p.x + axis.x * r, p.y + axis.y * r * Projection.yScale}, rgba(fade(color, coverage)), {}};
            });
        };
        stroke(zone.radius, 1.6f, fade({249, 120, 79, 255}, .73f + .27f * t));
        stroke(zone.radius*(.27f + .73f*t), 1.5f + t*t, fade({255, 218, 148, 255}, .10f + .90f*t*t));
    }
    for (const auto& warning : warnings_)
    {
        if (!warning.glyph) continue;
        const auto& zone = *warning.zone;
        const auto p = project(zone.position, camera_);
        auto* glyph = TextureManager::getInstance()->getTexture("chess-status", int(battleInspectorStatusIcon(zone.affliction)));
        const float size = std::clamp(zone.radius * .31f, 17.f, 23.f);
        const auto scale = Pointf{size / glyph->w, size / glyph->h};
        const Pointf pivot{glyph->w * .5f, glyph->h * .5f};
        quad(glyph, p + Pointf{0, 1}, pivot, scale, {56, 23, 18, 190});
        quad(glyph, p, pivot, scale, fade({255, 222, 168, 242}, .70f + .30f * sample_.age(zone)));
    }
}

void Renderer::trialArea(const Trial& trial)
{
    const auto tint = siteStyle(trial.source).tint;
    if (trial.source == Source::Drum)
    {
        const auto p = project(trial.position, camera_);
        ellipse(p, Trial::Radius, Trial::Radius * Projection.yScale, fade(Gold, .26f), fade(Gold, .04f));
        ring(p, Trial::Radius, 3, fade(Gold, .62f));
        ring(p, Trial::Radius + 6, 5, Jade, float(trial.progress) / Trial::Required);
    }
    else if (trial.source == Source::Bell)
    {
        for (int i = trial.progress; i < trial.goal(); ++i)
        {
            const auto p = project(trial.seals[i], camera_);
            const bool next = i == trial.progress;
            const auto color = next ? tint : fade(White, .44f);
            const float radius = Trial::Touch;
            ellipse(p, radius, radius*Projection.yScale, fade(color, .54f), {17, 49, 48, 152});
            ring(p, radius, next ? 3.f : 1.5f, color);
            if (next)
            {
                const float pulse = float((trial.remaining % 48))/48;
                ring(p, radius+13*pulse, 3*(1-pulse), fade(tint, 1-pulse));
            }
            for (int n = 0; n <= i; ++n)
            {
                const auto mark = p + Pointf{float(n*11 - i*5), 0};
                ellipse(mark, 4, 9, color, White, 4);
            }
        }
    }
}

void Renderer::towerGate(const TowerGate& gate)
{
    constexpr std::array colors{Color{255,207,71,255}, Color{90,208,255,255}, Color{255,103,96,255}};
    const auto draw = [&](Pointf at, int color, bool door) {
        const auto p = project(at,camera_);
        const auto tint = colors[color];
        ellipse(p, 32, 24, {13,18,26,175}, {14,18,24,236});
        ring(p, TowerGate::Touch, 2, tint);
        if (door)
        {
            for (int side : {-1,1})
                line(p+Pointf{side*12.f,-12}, p+Pointf{side*12.f,9}, 4, tint);
            line(p+Pointf{-19,-13}, p+Pointf{19,-13}, 4, tint);
            line(p+Pointf{-16,9}, p+Pointf{16,9}, 3, tint);
            if (gate.hasKey()) ring(p, 40, 2, White);
        }
        else
        {
            ring(p-Pointf{9,2}, 10, 4, tint);
            line(p+Pointf{-2,-2}, p+Pointf{18,-2}, 4, tint);
            for (float x : {9.f,16.f}) line(p+Pointf{x,-2},p+Pointf{x,5},4,tint);
        }
        // One, two or three studs also identify the key without relying on color.
        for (int i = 0; i <= color; ++i)
            ellipse(p+Pointf{float(i*9-color*4),15}, 3, 3, tint, White, 8);
    };
    draw(gate.door, gate.seal.color, true);
    if (!gate.hasKey())
        for (int i = 0; i < int(gate.keys.size()); ++i)
            if (!gate.taken[i]) draw(gate.keys[i], i, false);
}

void Renderer::pickups(const Combat& f)
{
    for (const auto& drop : f.loot)
    {
        const auto position = sample_.position(drop);
        const auto pos = project(position, camera_);
        if (!visible(pos, 28) || !sight_.visible(position)) continue;
        const bool jewel = drop.kind == Loot::Jade;
        const auto art = jewel ? (drop.value < 3 ? EffectArt::Jade : drop.value < 10 ? EffectArt::Azure : EffectArt::Violet)
            : drop.kind == Loot::Medicine ? EffectArt::Medicine : drop.kind == Loot::Magnet ? EffectArt::Magnet
            : drop.kind == Loot::Coin ? EffectArt::Coin : EffectArt::Chest;
        const float size = jewel ? (drop.value < 3 ? 16.f : drop.value < 10 ? 21.f : 26.f)
            : drop.kind == Loot::Chest ? 39.f : 30.f;
        const float lift = size * .23f + 1.5f * oscillate(frame_ + position.x);
        if (!jewel) ellipse(pos, size * .36f, size * .14f, {}, {20, 22, 32, 145}, 8);
        stamp(art, pos - Pointf{0, lift}, size, size);
    }
}

void Renderer::prepareActors(const Combat& f)
{
    const auto& player = f.player;
    motions_.clear();
    bars_.clear();
    // Count nearby bodies, not enemies waiting outside the arena view. Keep
    // the hero, bosses and champions independent of the crowd's detail level.
    CrowdDetail detail(reduced_);
    float nearby{};
    for (const auto& e : f.crowd.enemies)
    {
        const auto position = sample_.position(e);
        if (!sight_.visible(position)) continue;
        const float distance = (camera_ - position).norm();
        if (!e.strong()) detail.observe(distance);
        nearby += std::max(0.f, 1.f - distance / 108.f);
    }
    pressure_ = std::clamp((nearby - 1.f) / 8.f, 0.f, 1.f);
    const float range = detail.radius();
    for (const auto& e : f.crowd.enemies)
    {
        const auto position = sample_.position(e);
        const auto p = project(position, camera_);
        if (!visible(p, 112) || !sight_.visible(position)) continue;
        const auto offset = camera_ - position;
        const float stride = sample_.stride(e);
        const auto facing = e.winding || e.charging ? e.aim : offset;
        const bool attacking = e.charging || e.winding || lengthSquared(offset) < 62 * 62;
        const float phase = !attacking ? -1.f : e.winding ? .48f * (1.f - float(e.winding) / e.windupFrames) : .48f;
        const auto pose = assets_.fighter(e.unit->fighterId).pose(facing, phase);
        const float lift = attacking || e.unit->controlled() ? 0.f : 2.2f * std::abs(std::sin(stride * .083f));
        // Preserve the original costume palette, with a crisp white-gold pop + recoil on direct hits.
        const bool crispHit = e.flash >= 6;
        Color tint = crispHit ? Color{255, 252, 238, 255}
            : e.winding ? Color{255, 196, 155, 255}
            : e.flash ? Color{255, 224, 196, 255}
            : e.chilled() ? Color{183, 214, 228, 255} : e.strong() ? White : Color{206, 207, 199, 255};
        if (!e.flash && !e.winding && !e.chilled() && e.unit->status.has(BattleStatusKind::Poison))
            tint = {192, 215, 171, 255};
        tint = fade(tint, sight_.strength(position)*3.f);
        const float size = enemyScale(e.kind) * (crispHit ? 1.07f : 1.f);
        const Pointf jolt = crispHit && lengthSquared(e.momentum) > .01f ? direction(e.momentum) * 2.5f : Pointf{};
        sprites_.push_back({pose.sprite, p + jolt, size * pose.scale, tint, pose.flip, true, lift});
        if (e.strong())
        {
            bars_.push_back({e.serial, p - Pointf{0, e.phases > 1 ? 106.f : 81.f},
                float(std::max(0, e.unit->vitals.hp)) / e.unit->vitals.maxHp, e.unit->invincible > 0});
        }
        if (e.strong() || e.kind == Kind::Guard)
        {
            sprites_.back().cues = &e.cues;
            sprites_.back().cueScale = size;
        }
        sprites_.back().crowd = !e.strong();
        sprites_.back().distant = !e.strong() && lengthSquared(offset) >= range * range;
        if (!attacking && !e.unit->controlled() && !sprites_.back().distant)
        {
            const float weight = e.strong() ? 1.f : std::clamp((range - offset.norm()) / 72.f, 0.f, 1.f);
            step(sprites_.back(), facing, stride, weight);
        }
    }
    const auto& heroFighter = assets_.fighter(player.unit->fighterId);
    std::vector<BattleFallenFootprint::WallBlock> blocks;
    for (const auto& body : f.bodies)
    {
        const auto position = sample_.position(body);
        auto p = project(position, camera_);
        if (!visible(p, 105) || !sight_.visible(position)) continue;
        const auto& fighter = assets_.fighter(body.fighter);
        const bool right = body.impact.headOnRight;
        auto* tex = fighter.fallen[right && fighter.fallen[1]];
        bool flip = right && !fighter.fallen[1];
        float angle = body.impact.radians();
        const float lift = sample_.height(body);
        float scale = enemyScale(body.kind);
        if (tex)
        {
            scale *= BattleSceneRenderCommon::FallenScale;
            const auto& walls = f.world.wallsAt(position);
            if (!walls.empty() && BattleFallenFootprint::nearFloor(lift) && !tex->fighterRuns().empty())
            {
                const auto bounds = BattleFallenFootprint::classic(tex->w, tex->h, tex->fighterRuns(), angle, scale, flip);
                // Swarm wall anchors already sit at tile centers. Measure relative
                // to the body so camera motion never changes the resting pose.
                const auto grid = [&](Pointf point) {
                    const auto delta = point - position;
                    return BattleFallenFootprint::grid({delta.x, 2 * Projection.yScale * delta.y});
                };
                blocks.clear();
                for (const auto& wall : walls)
                    blocks.push_back(bounds.expand(grid(wall.a), grid(wall.a + wall.delta)));
                const auto offset = bounds.resolve(blocks, lift, 0);
                p += Pointf{offset.x, offset.y * .5f};
            }
        }
        else
        {
            const auto pose = fighter.pose({right ? -1.f : 1.f, 1}, -1);
            tex = pose.sprite;
            flip = pose.flip;
            scale *= pose.scale;
            angle = right ? Tau*.25f : -Tau*.25f;
        }
        sprites_.push_back({.texture = tex, .foot = p, .scale = scale, .tint = fade(White, body.opacity()),
            .flip = flip, .fighter = true, .lift = lift, .angle = angle, .fallen = true, .crowd = true});
    }
    for (const auto& effect : f.effects)
    {
        if (effect.kind != Visual::Dash || !sight_.visible(effect.position)) continue;
        const auto p = project(effect.position, camera_);
        if (!visible(p)) continue;
        const auto actor = heroFighter.pose(effect.end, -1);
        const float life = 1 - sample_.age(effect);
        sprites_.push_back({actor.sprite, p, FighterScale * actor.scale, fade({177, 202, 198, 255}, life * .35f),
            actor.flip, true, 0, {}, true});
    }
    const auto mid = project(sample_.position(player), camera_);
    const bool returning = f.wave && f.wave->age <= 19;
    const float phase = (returning ? sample_.tick(f.wave->age) : std::max(0.f, frame_ - player.lastCast)) / 19.f;
    const float stride = sample_.stride(player);
    const auto& skill = returning ? assets_.counter(f.wave->move) : assets_.technique(player.casting);
    const auto facing = returning ? f.wave->forward : player.facing;
    const auto actor = heroFighter.pose(facing, phase < 1 ? phase : -1, phase < 1 ? skill.style : -1);
    const Color tint = player.lastWound && f.frame - player.lastWound < 8 ? Color{255, 85, 75, 255}
        : player.unit->invincible
        ? fade({221, 236, 232, 255}, .85f + .13f * std::cos(frame_ * .51f)) : White;
    const float lift = player.dash ? 7.f : phase < 1 ? 0.f : 2.2f * std::abs(std::sin(stride * .066f));
    auto& hero = sprites_.emplace_back(Sprite{.texture = actor.sprite, .foot = mid, .scale = FighterScale * actor.scale,
        .tint = tint, .flip = actor.flip, .fighter = true, .lift = lift, .hero = true});
    hero.cues = &player.cues;
    hero.cueScale = FighterScale;
    if (phase >= 1 && !player.dash) step(hero, player.heading, stride, 1);
    marker_ = mid - Pointf{0, 69};
    BattleSceneRenderMath::sortClassicSprites(sprites_, &Sprite::foot, &Sprite::fallen);
}

void Renderer::drawStatus(const Sprite& sprite, int frame)
{
    const auto& pulses = *sprite.cues;
    auto cue = pulses.primary(frame);
    // Only the strongest cue is shown over the silhouette. When healing and
    // control coincide, let the control response finish first.
    if (!cue) cue = pulses.healing(frame);
    if (!cue) return;
    cue->alpha *= sprite.hero ? .92f : .68f * (sprite.tint.a / 255.f);
    // Center status flourishes on the torso of the small combat sprites.
    if (cue->offset.y < 0) cue->offset.y -= 16;
    const auto anchor = sprite.foot - Pointf{0, sprite.lift};
    batch_.flush();
    drawBattleVfxSprites({&*cue, 1}, anchor, sprite.cueScale, BattleVfxTextureScale::Game);
}

void Renderer::drawSprites(int frame)
{
    using namespace BattleSceneRenderMath;
    // Classic wall contact uses a diamond in a plane with twice screen Y.
    const auto ground = [](Pointf p) { return Pointf{p.x, 2 * p.y}; };
    const auto heroIt = std::ranges::find(sprites_, true, &Sprite::hero);
    const auto center = heroIt != sprites_.end() ? heroIt->foot : project(camera_, camera_);
    const auto foot = ground(center);
    float opacity = 1;
    for (const auto& sprite : sprites_)
        if (sprite.wallPorts) opacity = std::min(opacity, wallContactOpacity(foot, ground(sprite.foot), 36));
    auto hero = WallFade::classic({center.x, center.y}, opacity, .72f);
    // Several wall tiles can overlap at a corner. Keep the player's torso
    // readable through the stack without fading the whole building.
    hero.coreFraction = .59f;
    // Use the chess wall mask on foreground fighters too. Only the part
    // between the camera and the hero's torso recedes, preserving foot order.
    const WallFade focus{{center.x, center.y - 32}, .10f * (1 - pressure_),
        37 + 6 * pressure_, 57 + 10 * pressure_, .64f * pressure_};
    wallFades_.clear();
    wallFades_.add(0, foot, hero);
    bool passedHero{};
    for (const auto& sprite : sprites_)
    {
        std::span<const WallFade> contacts;
        if (sprite.hero)
        {
            if (pressure_ > 0)
                ellipse(center - Pointf{0, 31}, 57, 65, {}, fade({12, 17, 19, 222}, pressure_));
            passedHero = true;
            hero.opacity = .19f;
            wallFades_.markDrawn(0, hero.opacity);
        }
        else if (sprite.fighter)
        {
            if (!sprite.fallen && !sprite.echo)
                wallFades_.addDrawn(WallFade::classic({sprite.foot.x, sprite.foot.y}, 1.f, sprite.scale));
            if (passedHero && !sprite.echo && std::abs(sprite.foot.x - center.x) < 104
                && sprite.foot.y < center.y + 143 && focus.intersects(sprite.bounds()))
                contacts = {&focus, 1};
        }
        else
        {
            const auto bounds = sprite.bounds();
            if (sprite.wallPorts) contacts = wallFades_.forWall(bounds, ground(sprite.foot), 36.f);
            else if (passedHero && bounds.h > 55 && hero.intersects(bounds)) contacts = {&hero, 1};
        }
        image(sprite, contacts);
        if (sprite.cues) drawStatus(sprite, frame);
        if (sprite.lantern >= 0) fixture(lanterns_[sprite.lantern]);
    }
}

void Renderer::drawMarkers(const Combat& f)
{
    for (const auto& bar : bars_)
    {
        const auto start = bar.center - Pointf{28, 0};
        line(start, start + Pointf{56, 0}, 6, {28, 22, 17, 235});
        line(start, start + Pointf{56.f * bar.fraction, 0}, 3, bar.invincible ? Gold : ChessUiStyle::enemyHealth);
    }
    const auto& player = f.player;
    const auto& life = player.unit->vitals;
    const int age = f.frame - player.lastWound;
    const bool hit = player.lastWound && age < 24;
    const auto start = marker_ - Pointf{36, 15};
    const auto end = start + Pointf{72, 0};
    const float hp = std::clamp(float(life.hp) / life.maxHp, 0.f, 1.f);
    const auto current = start + Pointf{72 * hp, 0};
    line(start - Pointf{2, 0}, end + Pointf{2, 0}, 12, {23, 16, 14, 255});
    if (hit) line(start - Pointf{1, 0}, end + Pointf{1, 0}, 10, fade(Danger, 1 - age / 24.f));
    line(start, end, 8, {68, 33, 31, 255});
    if (hit && player.lastHpLoss)
    {
        const float lost = std::min(1 - hp, float(player.lastHpLoss) / life.maxHp);
        line(current, current + Pointf{72 * lost, 0}, 8, fade(White, (24 - age) / 14.f));
    }
    line(start, current, 8, hp < .25f ? ChessUiStyle::enemyHealth : ChessUiStyle::allyHealth);
    const auto marker = marker_;
    for (float side : {-1.f, 1.f})
    {
        const auto end = marker + Pointf{side * 8, -6};
        taper(marker, end, 3, 1.7f, {33, 25, 15, 230}, {33, 25, 15, 180});
        taper(marker, end, 1.9f, .65f, {255, 231, 166, 255}, Gold);
    }
}

float Renderer::effectOpacity(Art art, Pointf position, bool flight) const
{
    if (art == Art::Count) return 1.f;
    const float distance = (position - Pointf{640, 345}).norm();
    const float floor = flight ? .18f : .62f;
    return std::clamp(floor + distance * .0095f - .09f * pressure_, floor, .94f);
}

void Renderer::impact(const Effect& effect, Pointf position, float size)
{
    const auto& look = assets_.technique(effect.art);
    if (!look.group) return;
    const auto& clip = battleImpactClip(*look.profile, effect.contact);
    const auto frame = battleVfxFrame(clip, BattleVfxPhase::Impact,
        sample_.tick(effect.duration - effect.life), effect.duration);
    if (frame < 0) return;
    drawBattleVfxSpriteTexture(look.group->group_[frame]->atGameScale(), clip.scale, clip.alpha,
        position, size, 0, 1, effectOpacity(effect.art, position, false), &batch_);
}

void Renderer::projectile(const Missile& shot, int frame, bool ground)
{
    const auto& look = assets_.technique(shot.art);
    if (!look.group || (ground && look.profile->shadow == BattleVfxShadow::None)) return;
    const auto position = sample_.position(shot);
    const bool hostile = shot.art == Art::Count;
    const auto p = project(position, camera_) - Pointf{0, hostile ? 12.f : 24.f};
    if (!visible(p, 180) || !sight_.visible(position)) return;
    const float size = hostile ? .53f : std::clamp(shot.radius / 52.f, .50f, .94f);
    const auto& profile = *look.profile;
    const float distance = shot.visibleLength(position);
    const float reveal = battleProjectileReveal(distance, battleWugongBodyLength(profile) * size);
    const float opacity = effectOpacity(shot.art, p, true);
    if (ground)
    {
        if (const auto shadow = battleProjectileShadow(profile, position, shot.velocity, reveal, opacity, size))
        {
            batch_.flush();
            drawBattleProjectileShadow(*shadow, [this](Pointf foot) { return project(foot, camera_); });
        }
        return;
    }
    const auto vel = Projection.screen(shot.velocity);
    if (const float speed = vel.norm(); !hostile && speed > .5f)
    {
        const auto trailLen = std::clamp(speed * (shot.art == Art::Swords || shot.art == Art::Meridians ? 5.2f : 3.6f), 18.f, 72.f);
        const auto tail = p - vel * (std::min(trailLen, distance) / speed);
        const auto color = shade(shot.art);
        taper(p, tail, shot.lob ? 7.f : 4.6f, .6f, fade(color, .68f), fade(color, .04f));
        taper(p, tail, 1.8f, .2f, fade(White, .72f), fade(White, .0f));
    }
    const auto& clip = profile.flight;
    const int index = battleVfxFrame(clip, BattleVfxPhase::Flight, float((hostile ? shot.life : frame) / 2), clip.count);
    if (index < 0) return;
    drawBattleVfxSpriteTexture(look.group->group_[index]->atGameScale(), clip.scale, clip.alpha,
        p, size, angleOf(shot.velocity), reveal, opacity, &batch_);
}

void Renderer::groundWaves(const Combat& f)
{
    for (const auto& shot : f.missiles) projectile(shot, f.frame, true);
    const auto groundPoint = [this](Pointf world) {
        return project(world, camera_) - Pointf{0, world.z * FighterScale};
    };
    for (const auto& crest : std::span(crests_).first(activeCrests_))
    {
        batch_.flush();
        waves_.draw(crest, groundPoint, FighterScale);
    }
    for (const auto& effect : f.effects)
    {
        const bool cleave = effect.kind == Visual::Cleave;
        if (effect.kind != Visual::Ring && effect.kind != Visual::Flash && !cleave) continue;
        if (!sight_.visible(effect.position)) continue;
        const auto p = project(effect.position, camera_);
        if (!visible(p, effect.radius + 40)) continue;
        const float t = sample_.age(effect);
        if (effect.kind == Visual::Flash && (effect.art == Art::Frost || effect.art == Art::Count))
        {
            const float size = effect.radius * (1.2f + .86f * std::min(1.f, 4 * t));
            stamp(effect.art == Art::Frost ? EffectArt::Frost : EffectArt::Ward, p, size, size * Projection.yScale, 1 - t);
            continue;
        }
        pulse_.WugongVfx = assets_.technique(effect.art).profile;
        pulse_.VisualEffectId = pulse_.WugongVfx ? pulse_.WugongVfx->id : -1;
        pulse_.AttackForm = cleave ? Battle::BattleAttackForm::Fan : Battle::BattleAttackForm::Ring;
        pulse_.RenderDirection = cleave ? effect.end : Pointf{1, 0};
        pulse_.FanSlope = effect.slope;
        pulse_.TravelOrigin = effect.position;
        pulse_.TravelTarget = pulse_.Pos = effect.position + pulse_.RenderDirection * effect.radius;
        pulse_.Tint = fade(shade(effect.art), effect.art == Art::Count ? .42f : .64f);
        batch_.flush();
        waves_.draw(pulse_, groundPoint, pulse_.WugongVfx && pulse_.WugongVfx->ring ? FighterScale : 1.f, t);
    }
}

void Renderer::attacks(const Combat& f)
{
    // Keep dash targets and primed hits legible above the crowd.
    for (const auto& e : f.crowd.enemies)
    {
        if (e.bloodMark <= f.frame && e.fireSeed <= f.frame && e.exposedUntil <= f.frame) continue;
        const auto position = sample_.position(e);
        const auto p = project(position, camera_) - Pointf{0, e.strong() ? 66.f : 47.f};
        if (!visible(p) || !sight_.visible(position)) continue;
        if (e.bloodMark > f.frame)
        {
            taper(p + Pointf{-6, 7}, p + Pointf{6, -7}, 4, 1, shade(Art::Blood), White);
            taper(p + Pointf{6, 7}, p + Pointf{-6, -7}, 4, 1, shade(Art::Blood), White);
        }
        if (e.fireSeed > f.frame)
            ellipse(p + Pointf{9, 0}, 3, 5, Gold, shade(Art::Flames), 8);
        if (e.exposedUntil > f.frame)
            ring(p, 9, 2, shade(Art::Meridians));
    }
    for (const auto& shot : f.missiles)
        if (shot.art != Art::Count) projectile(shot, f.frame, false);
    for (int i=0; i<f.storedSwords()+f.swordGuards(); ++i)
    {
        const bool ward = i >= f.storedSwords();
        const float angle = i*Tau/8 + sample_.tick(f.frame) * (ward ? -.035f : .045f);
        const auto ray = polar(angle);
        const auto p = project(sample_.position(f.player) + ray*(ward ? 72.f : 48.f),camera_) - Pointf{0,25};
        taper(p, p+ray*25, 3.5f, .3f, ward ? Gold : shade(Art::Swords), White);
    }
    const auto n = f.bellCount();
    const int totalBells = n * (f.build.evolved(Art::Bell) ? 2 : 1);
    for (int i = 0; i < totalBells; ++i)
    {
        if (f.looseBell(i)) continue;
        const auto position = f.bellPosition(i, sample_);
        if (!sight_.visible(position)) continue;
        const auto p = project(position, camera_) - Pointf{0, 20};
        // The orbit is a persistent contact weapon. Keep its head visible even
        // when nearby projectiles fade, and trail the cord along the tangent.
        const auto tangent = perpendicular(position - sample_.position(f.player)) * (i < n ? 1.f : -1.f);
        const auto forward = direction(Projection.screen(tangent));
        const auto gold = shade(Art::Bell);
        taper(p, p - forward * 36.f, 5.f, .4f, fade(gold, .85f), fade(gold, 0.f));
        ellipse(p, 15, 15, fade(gold, 0.f), gold, 20);
        ellipse(p, 6, 6, {183, 100, 20, 255}, White, 16);
        ellipse(p, 4, 4, gold, White, 16);
        const auto& bell = assets_.technique(Art::Bell);
        if (!bell.group) continue;
        const auto& clip = bell.profile->flight;
        const int index = battleVfxFrame(clip, BattleVfxPhase::Flight, (f.frame % 24) * clip.count / 24.f, clip.count);
        if (index >= 0) drawBattleVfxSpriteTexture(bell.group->group_[index]->atGameScale(), clip.scale, clip.alpha,
            p - forward * 24.f, 1.2f, angleOf(tangent), 1, 1.f, &batch_);
    }
    for (const auto& effect : f.effects)
    {
        if (effect.kind == Visual::Beam)
        {
            const auto color = shade(effect.art);
            const float glow = 1.f - sample_.age(effect);
            const auto axis = effect.end - effect.position;
            const int segments = int(std::ceil(axis.norm() / 32));
            for (int i = 0; i < segments; ++i)
            {
                const auto middle = effect.position + axis * ((i + .5f) / segments);
                if (!sight_.visible(middle)) continue;
                const auto a = project(effect.position + axis * (float(i) / segments), camera_) - Pointf{0, 25};
                const auto b = project(effect.position + axis * (float(i + 1) / segments), camera_) - Pointf{0, 25};
                line(a, b, effect.radius * 2 * glow, fade(color, .28f * glow));
                line(a, b, 10 * glow, fade(color, .78f * glow));
                line(a, b, 3 * glow, fade(White, glow));
            }
            continue;
        }
        if (effect.kind != Visual::Impact && effect.kind != Visual::Chain) continue;
        if (!sight_.visible(effect.kind == Visual::Chain ? effect.end : effect.position)) continue;
        if (effect.kind == Visual::Chain && effect.art != Art::Thunder && !sight_.visible(effect.position)) continue;
        const auto p = project(effect.position, camera_);
        const float t = sample_.age(effect);
        if (effect.kind == Visual::Chain)
        {
            const bool lightning = effect.art == Art::Thunder;
            link_.WugongVfx = assets_.technique(effect.art).profile;
            link_.VisualEffectId = link_.WugongVfx->id;
            link_.AttackForm = Battle::BattleAttackForm::Chain;
            link_.TravelOrigin = effect.position;
            link_.TravelTarget = link_.ImpactPosition = link_.Pos = effect.end;
            link_.Frame = int(sample_.tick(effect.duration - effect.life));
            link_.TotalFrame = effect.duration;
            link_.ImpactFrames = battleLinkContactFrames(link_) - int(t * battleLinkFadeFrames(link_));
            link_.VisualAttackId = int(effect.end.x);
            batch_.flush();
            drawBattleConduction(link_, [&](Pointf world, Pointf direction) -> std::optional<BattleVfxProjection> {
                if (!lightning && !sight_.visible(world)) return {};
                return BattleVfxProjection{project(world, camera_) - Pointf{0, 27}, angleOf(direction), FighterScale};
            }, BattleVfxTextureScale::Game);
            impact(effect, project(effect.end, camera_) - Pointf{0, 27}, .48f);
            continue;
        }
        if (visible(p, 255))
            impact(effect, p - Pointf{0, 20}, effect.art == Art::Count ? .38f : .64f);
    }
}

void Renderer::damageNumbers(const Combat& f)
{
    // Reserve the hero silhouette and the encounter bars. Prefer recent critical
    // hits in each patch of the screen and leave the rest to the damage panel.
    std::array<BattleFloatingTextDraw, 18> labels;
    std::size_t used{};
    for (bool critical : {true, false})
        for (const auto& text : f.numbers | std::views::reverse)
        {
            if (used == labels.size()) break;
            if ((text.CriticalMultiplier != 0) != critical || !sight_.visible(text.Pos)) continue;
            auto p = project(text.Pos, camera_) - Pointf{0, 65};
            for (const auto& bar : bars_)
                if (bar.serial == text.FollowUnitId) p = bar.center - Pointf{0, 26};
            p.y -= sample_.tick(text.Frame) * .85f;
            if (!visible(p, -16) || (std::abs(p.x - marker_.x) < 60 &&
                p.y > marker_.y - 26 && p.y < marker_.y + 96)) continue;
            if (std::ranges::any_of(bars_, [&](const auto& bar) {
                return std::abs(p.x - bar.center.x) < 56 && std::abs(p.y + 8 - bar.center.y) < 16;
            })) continue;
            if (std::ranges::any_of(std::span(labels).first(used), [&](const auto& other) {
                return std::abs(p.x - other.anchor.x) < 38 && std::abs(p.y - other.anchor.y) < 18;
            })) continue;
            labels[used++] = {&text, {p.x, p.y}, text.Size};
        }
    if (!used) return;
    batch_.flush();
    BattleSceneRenderCommon::drawBattleFloatingTexts(std::span(labels).first(used));
}

void Renderer::enemyShots(const Combat& f)
{
    // Two passes keep every projectile legible on top of friendly attacks without a texture
    // change for each trail. The blade tip is registered at the collision point.
    for (const auto& shot : f.missiles)
    {
        if (shot.art != Art::Count) continue;
        const auto position = sample_.position(shot);
        if (!sight_.visible(position)) continue;
        const auto p = project(position, camera_) - Pointf{0, 12};
        if (!visible(p)) continue;
        const auto travel = direction(Projection.screen(shot.velocity));
        auto* ink = assets_.effect(EffectArt::DangerStroke);
        quad(ink, p, {ink->w * .91f, ink->h * .489f}, {68.f / ink->w, 52.f / ink->h},
            fade(White, .75f), false, std::atan2(travel.y, travel.x));
    }
    for (const auto& shot : f.missiles)
        if (shot.art == Art::Count) projectile(shot, f.frame, false);
}

void Renderer::fixture(const Lantern& lamp)
{
    const auto p = lamp.base - Pointf{0,lamp.height};
    const float glow = lamp.strength*(.89f+.11f*std::sin(p.x*.01f+float(time_)*5));
    ellipse(p, 43, 38, {}, fade({255, 128, 33, 167}, glow), 16);
    ellipse(p, 14, 14, {}, fade({255, 188, 75, 220}, glow), 12);
    ellipse(p, 4, 6, {}, fade({255, 246, 189, 250}, glow), 8);
}

void Renderer::fieldTexture(WorldArt art, Pointf offset, float scale, Color tint)
{
    const auto tex = assets_.world(art);
    const auto wrap = [](float v, float size) { return v-std::ceil(v/size)*size; };
    const float w = tex->w*scale, h = tex->h*scale;
    for (float y = wrap(offset.y, h); y < 720; y += h)
        for (float x = wrap(offset.x, w); x < 1280; x += w)
            quad(tex, {x,y}, {}, scale, tint);
}

void Renderer::conditions(const Combat& f)
{
    const float rain = weather_.weight[id(Weather::Rain)];
    const float dark = weather_.night;
    auto* engine = Engine::getInstance();
    if (dark > .01f) engine->fillColor(fade({9, 20, 48, 141}, dark), 0, 0, 1280, 720);
    if (rain > .01f)
    {
        const Pointf offset{-camera_.x, -camera_.y*Projection.yScale};
        fieldTexture(WorldArt::Wet, offset, 1.29f, fade({119, 171, 201, 56}, rain));
        if (!reduced_)
            fieldTexture(WorldArt::Glints, offset + Pointf{frame_*.56f, frame_*.31f}, .84f,
                fade({180, 213, 236, 27}, rain));
    }
    for (const auto location : ripples_)
    {
        const auto p = project(location, camera_);
        if (!visible(p, 36)) continue;
        const float phase = frame_*.043f + location.x*.019f;
        for (int j = 0; j < 3; ++j)
        {
            const float curve = phase+j*1.64f;
            const auto from = p + Pointf{-7+7*std::cos(curve), j*5.f-4+3*std::sin(curve)};
            const auto color = fade({147, 223, 237, 133}, .5f+.5f*std::cos(curve));
            ellipse(from, 10, 1.8f, {}, color, 10);
        }
    }
    if (f.world.surfaceAt(camera_) == Surface::Pond)
        for (int i = 0; i < 2; ++i)
        {
            const float t = std::fmod(frame_+21*i,42.f)/42;
            ring(project(camera_,camera_), 13 + t*31, 1.5f, fade({173, 231, 241, 186}, 1-t));
        }
    batch_.flush();
}

void Renderer::haze()
{
    const auto& strength = weather_.weight;
    const float rain = strength[id(Weather::Rain)];
    const float snow = strength[id(Weather::Snow)];
    const float mist = strength[id(Weather::Mist)];
    const float dust = strength[id(Weather::Dust)];
    const float drift = frame_ * .29f + 35.f*weather_.wind;
    if (const float veil = mist + .51f*rain + dust + .55f*snow; veil > .01f)
    {
        const auto tint = dust > mist + rain + snow ? Color{249, 182, 103, 162} : Color{199, 220, 237, 167};
        fieldTexture(WorldArt::Haze, {drift-camera_.x*.86f, -.64f*camera_.y-drift*.22f}, 1.84f, fade(tint,veil));
    }
}

void Renderer::atmosphere(const Combat& f)
{
    batch_.flush();
    const auto stage = f.expedition.stage;
    const auto& strength = weather_.weight;
    const float rain = strength[id(Weather::Rain)];
    const float snow = strength[id(Weather::Snow)];
    const float dust = strength[id(Weather::Dust)];
    const float flame = strength[id(Weather::Embers)];
    if (stage != Stage::Snow || snow > .7f)
    {
        const auto origin = Projection.screen(camera_) - ViewCenter;
        sky_.drawSceneOverlay(Engine::getInstance(), 1280, 720, origin.x, origin.y, WeatherStart+time_);
    }
    const float drift = frame_ * .29f + 35.f*weather_.wind;
    if (rain > .01f)
    {
        const auto wrap = [](float n, float size) { return n - std::floor(n/size)*size; };
        for (int i = 0; i < (reduced_ ? 100 : 176); ++i)
        {
            const float speed = .61f + .09f*(i%7);
            const float x = wrap(i*631.f-camera_.x+frame_*1.6f+drift,1320)-20;
            const float y = wrap(i*739.f-camera_.y*Projection.yScale+frame_*speed*12,780)-30;
            const auto patch = f.world.surfaceAt(Projection.world({x, y}, camera_, ViewCenter));
            if (patch != Surface::Land && patch != Surface::Pond) continue;
            const auto color = fade({196, 219, 248, 100}, rain*speed);
            const Pointf tip{x,y};
            const auto tail = tip - Pointf{3.6f+weather_.wind*1.7f, 15.f*speed};
            taper(tail, tip, .22f, .72f, fade(color, .12f), color);
            if (i%8==0)
            {
                const float t = std::fmod(frame_+i,21.f)/21;
                const auto center = Pointf{x,y} - Pointf{1.6f, speed*12} * (t*21);
                ellipse(center, 3+t*8, 1+t*3, fade(color,1-t), {}, 10);
            }
        }
    }
    const int count = stage == Stage::Snow ? int(snow*141) : 24 + int(86*flame + dust*62);
    const auto tint = assets_.theme().mote;
    const float direction = stage == Stage::Sanctum ? -1.f : 1.f;
    for (int i = 0; i < count; i += reduced_ ? 2 : 1)
    {
        const float scale = (i % 5) * .2f + .62f;
        const float sway = frame_ * .018f + i;
        const float x = i * 697.f + std::cos(sway) * 18 + drift*scale - camera_.x * scale;
        const float y = i * 367.f + frame_ * .63f * direction * scale - camera_.y * .83f * scale;
        const Pointf p{x - std::floor(x / 1310) * 1310 - 15, y - std::floor(y / 750) * 750 - 15};
        const auto color = fade(tint, (.67f + std::sin(sway) * .31f) * (1-rain*.8f));
        if (stage == Stage::Snow) ellipse(p, scale * 1.7f, scale * 2, color, White, 6);
        else if (stage == Stage::Peach || stage == Stage::Summit)
            ellipse(p, scale * (3.f + std::sin(sway)), scale * 2, color, fade(White, .5f), 5);
        else if (stage == Stage::Bamboo)
        {
            ellipse(p, scale * 8, scale * 8, {}, fade(color, .35f), 7);
            ellipse(p, scale * 1.6f, scale * 1.6f, color, fade(White, color.a/255.f), 5);
        }
        else line(p, p + polar(sway) * (scale * 5), 2 * scale, color);
    }
    if (f.player.lastWound && f.frame - f.player.lastWound < 17)
    {
        const float alpha = (17 - (f.frame - f.player.lastWound)) * .02f;
        for (int i = 0; i < 6; ++i)
        {
            const auto color = fade(Danger, alpha * (6 - i) / 6);
            line({0, i * 12.f}, {1280, i * 12.f}, 13, color);
            line({0, 720 - i * 12.f}, {1280, 720 - i * 12.f}, 13, color);
        }
    }
}

Pointf CameraShake::offset(double nowMs, bool enabled)
{
    constexpr double DurationMs = 180;
    const float strength = std::exchange(pending_, 0.f);
    if (!enabled || nowMs - startMs_ >= DurationMs) amplitude_ = 0;
    // Ignore routine hits and let a heavy impact settle before starting another.
    if (enabled && !amplitude_ && strength >= 5.f)
    {
        startMs_ = nowMs;
        amplitude_ = 2.5f * std::min(1.f, (strength - 4.f) / 8.f);
    }
    if (!amplitude_) return {};

    // One eased pulse in real time, independent of refresh rate and combat hitstop.
    const float angle = Tau * float((nowMs - startMs_) / DurationMs);
    const float x = std::cos(angle);
    const float envelope = .5f * (1.f - x);
    return Pointf{x, .5f * std::sin(angle)} * (amplitude_ * envelope);
}

void Renderer::draw(const Game& game, FrameSample sample, bool reduced)
{
    const auto& f = game.fight();
    sample_ = sample;
    frame_ = sample.tick(f.frame);
    const auto& settings = SystemSettings::getInstance()->data();
    camera_ = sample.position(f.player) + shake_.offset(Engine::getTicks(), settings.swarmScreenShake);
    time_ = double(frame_) / TickRate;
    weather_ = f.world.climate(f.frame, camera_);
    sight_.update(f.world, camera_, weather_, settings.battleFogOfWar);
    auto* engine = Engine::getInstance();
    auto* target = engine->getRenderTarget();
    if (reduced && !reduced_ && !terrainPass_) prepareTerrainPass();
    reduced_ = reduced;
    if (reduced_ && terrainPass_)
    {
        const float scale = terrainPass_->w / 1280.f;
        if (SDL_SetRenderTarget(engine->getRenderer(), terrainPass_.get()))
            SDL_SetRenderScale(engine->getRenderer(), scale, scale);
        else terrainPass_.reset();
    }
    engine->fillColor({26, 30, 28, 255}, 0, 0, 1280, 720, BLENDMODE_NONE);
    terrain(f);
    prepareActors(f);
    lightScene(f);
    drawFog();
    haze();
    if (reduced_ && terrainPass_)
    {
        batch_.flush();
        engine->setRenderTarget(target);
        engine->renderTexture(terrainPass_.get(), 0, 0, 1280, 720);
    }
    groundWaves(f);
    cues(game);
    pickups(f);
    drawSprites(f.frame);
    if (f.tower) towerGate(*f.tower);
    attacks(f);
    enemyShots(f);
    atmosphere(f);
    damageNumbers(f);
    drawMarkers(f);
    batch_.flush();
}
} // namespace KysChess::Swarm
