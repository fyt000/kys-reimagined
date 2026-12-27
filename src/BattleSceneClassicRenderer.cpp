#include "BattleSceneClassicRenderer.h"

#include "BattleMap.h"
#include "BattleSceneHud.h"
#include "BattleSceneRenderMath.h"
#include "TextureManager.h"
#include "battle/BattlePresentationVisuals.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
constexpr int TILE_W = 36;
constexpr int TILE_H = 18;
constexpr int COORD_COUNT = BATTLEMAP_COORD_COUNT;
constexpr float CAMERA_DEATH_ZOOM_SCALE = 0.5f;
constexpr double CORPSE_SHADOW_Y_OFFSET_RATIO = 0.1;
constexpr double CORPSE_BODY_SCALE_X = 0.5;
constexpr double CORPSE_BODY_SCALE_Y = 1.0;

using BattleSceneRenderMath::WallFade;

template<int rows>
void drawShadedWall(const std::array<SDL_Vertex, 4>& quad, std::span<const WallFade> contacts,
    float anchorX, float leftShade, float rightShade, auto&& submit)
{
    constexpr int cols = 6, stride = cols + 1;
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
        const float shade = BattleSceneRenderMath::classicWallShade(px - anchorX, TILE_W, leftShade, rightShade);
        for (int y = 0; y <= rows; ++y)
        {
            const float v = float(y) / rows;
            auto& vertex = mesh[y * stride + x];
            vertex.position = {px, std::lerp(a.position.y, b.position.y, v)};
            vertex.tex_coord = {std::lerp(a.tex_coord.x, b.tex_coord.x, u), std::lerp(a.tex_coord.y, b.tex_coord.y, v)};
            vertex.color = {a.color.r * shade, a.color.g * shade, a.color.b * shade, a.color.a};
            vertex.color.a *= BattleSceneRenderMath::wallOpacityAt(contacts, vertex.position);
        }
    }
    submit(mesh, indices);
}

template <typename PushBatchFn, typename FlushBatchFn>
void drawCliffMesh(BattleLightingRenderer& lighting, const BattleFogOfWar& fog,
    TextureWarpper& tex, Pointf center, Point anchor, Color sideTint, Color capTint,
    const BattleSceneRenderMath::CaveCurve& cap, int mask, const BattleAtmosphereRenderer::CaveWallLight& light,
    float intensity, TextureWarpper* basalt, Point cell, const std::array<Color, 2>& basaltTints,
    PushBatchFn&& pushBatch, FlushBatchFn&& flushBatch)
{
    // Sample the existing isometric tile at its unbent positions. The two visible
    // sides and the cap share vertices along their rim, including at tile joins.
    constexpr int maxSteps = BattleSceneRenderMath::CaveCurve::steps;
    const int n = cap.curved ? maxSteps : 1;
    std::array<SDL_Vertex, (maxSteps + 1) * (maxSteps + 5)> vertices;
    std::array<Pointf, vertices.size()> world;
    std::array<FPoint, vertices.size()> screen, uv;
    std::array<int, 6 * maxSteps * (maxSteps + 2)> indices;
    int vertexCount = 0, indexCount = 0;
    auto* texture = tex.getTexture();
    auto* sideTexture = basalt ? basalt->getTexture() : texture;
    const bool split = sideTexture != texture;
    const auto origin = tex.sourceOrigin();
    int lightStart{};
    auto surface = [&](const auto& curve, int rows, int edge, auto position) {
        const int first = vertexCount;
        const bool useStrip = basalt && curve.side;
        const auto src = useStrip ? BattleSceneRenderMath::basaltFace(basalt->sourceRect(), cell, edge) : Rect{};
        auto* material = curve.side ? sideTexture : texture;
        const Color tint = curve.side ? sideTint : capTint;
        SDL_FColor color{tint.r / 255.f, tint.g / 255.f, tint.b / 255.f, tint.a / 255.f};
        if (useStrip)
        {
            const auto shade = basaltTints[edge - 1];
            color.r *= shade.r / 255.f;
            color.g *= shade.g / 255.f;
            color.b *= shade.b / 255.f;
        }
        if (edge == light.edge) lightStart = first;
        for (int j = 0; j <= rows; ++j)
            for (int i = 0; i <= n; ++i)
            {
                const float u = float(i) / n, v = float(j) / rows;
                const auto p = position(u, v);
                const auto shift = curve.offset(u, v);
                const int k = vertexCount++;
                screen[k] = {anchor.x + p.x + shift.x, anchor.y + p.y + shift.y * .5f};
                uv[k] = useStrip ? FPoint{src.x + src.w * u, src.y + src.h * v}
                                 : FPoint{origin.x + (tex.dx + p.x) * 2, origin.y + (tex.dy + p.y) * 2};
                vertices[k] = {screen[k], color, {uv[k].x / material->w, uv[k].y / material->h}};
                const float z = curve.side ? 88.f * (1 - v) : 88.f;
                world[k] = center + Pointf{p.x, 2 * (p.y + z + KysChess::kClassicTileCenterOffsetPx), z} + shift;
            }
        auto batch = std::span(indices).subspan(indexCount, n * rows * 6);
        BattleSceneRenderMath::writeGridIndices(n, rows, batch);
        // On separate atlas pages the cap is submitted with its own vertex span.
        if (curve.side || !split)
            for (auto& index : batch) index += first;
        indexCount += int(batch.size());
    };
    constexpr float top = -88.f - KysChess::kClassicTileCenterOffsetPx;
    if (!(mask & 2)) surface(cap.edge(1), 1, 1, [](float u, float v) {
        return FPoint{TILE_W * (1 - u), top + TILE_H * u + 88 * v};
    });
    if (!(mask & 4)) surface(cap.edge(2), 1, 2, [](float u, float v) {
        return FPoint{-TILE_W * u, top + TILE_H * (1 - u) + 88 * v};
    });
    const int sideVertices = vertexCount, sideIndices = indexCount;
    surface(cap, n, 0, [](float u, float v) {
        return FPoint{TILE_W * (u - v), top + TILE_H * (u + v - 1)};
    });
    if (split)
        pushBatch(sideTexture, std::span(vertices).first(sideVertices), std::span(indices).first(sideIndices));
    pushBatch(texture, std::span(vertices).first(vertexCount).subspan(split ? sideVertices : 0),
        std::span(indices).first(indexCount).subspan(split ? sideIndices : 0));
    if (fog.hasLights() && sideVertices)
    {
        lighting.drawSurface(sideTexture, fog, std::span(world).first(sideVertices), std::span(screen).first(sideVertices),
            std::span(uv).first(sideVertices), std::span(indices).first(sideIndices), false, sideTint.a,
            [&] { flushBatch(); });
    }
    if (light.texture)
    {
        // Reuse the lit wall's projected vertices, including its isometric shear and curved ends.
        auto* atlas = light.texture;
        const auto src = light.source;
        auto face = std::span(vertices).subspan(lightStart, 2 * (n + 1));
        for (int j = 0; j <= 1; ++j)
            for (int i = 0; i <= n; ++i)
            {
                auto& vertex = face[j * (n + 1) + i];
                vertex.color = {intensity, intensity, intensity, 1};
                vertex.tex_coord = {(src.x + src.w * float(i) / n) / atlas->w, float(src.y + src.h * j) / atlas->h};
            }
        BattleSceneRenderMath::writeGridIndices(n, 1, std::span(indices).first(6 * n));
        pushBatch(atlas, face, std::span(indices).first(6 * n));
        if (light.ornament)
        {
            // The crescent is inset in the wall. A hanging lantern stays upright.
            const auto a = face.front().position, b = face[n].position;
            const FPoint mid{(a.x + b.x) * .5f, (a.y + b.y) * .5f};
            const float extent = light.ornamentSize;
            const float width = light.inset ? extent / std::sqrt(2.f) : extent;
            const float shear = light.inset ? (light.edge == 1 ? -.5f : .5f) : 0.f;
            const float left = mid.x - width * .5f;
            const float y = mid.y + 88 * (1 - KysChess::CaveArt::mountHeight) - extent * .5f;
            const auto crop = light.crop;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i)
                    vertices[j * 2 + i] = {{left + width * i, y + extent * j + shear * width * (i - .5f)}, {1, 1, 1, 1},
                        {float(crop.x + crop.w * i) / light.ornament->w, float(crop.y + crop.h * j) / light.ornament->h}};
            BattleSceneRenderMath::writeGridIndices(1, 1, std::span(indices).first(6));
            pushBatch(light.ornament, std::span(vertices).first(4), std::span(indices).first(6));
        }
    }
}

double corpseShadowY(const Pointf& position, const TextureWarpper& tex)
{
    return BattleSceneRenderCommon::renderGroundY(position) + tex.dy * CORPSE_SHADOW_Y_OFFSET_RATIO;
}

Point corpseShadowRenderPosition(
    const TextureWarpper& tex,
    const Point& bodyRenderPosition,
    double bodyScaleX,
    double bodyScaleY,
    double shadowScaleX,
    double shadowScaleY)
{
    const double bodyCenterX = bodyRenderPosition.x - tex.dx + tex.w * bodyScaleX / 2.0;
    const double bodyCenterY = bodyRenderPosition.y - tex.dy + tex.h * bodyScaleY / 2.0;
    return {
        static_cast<int>(bodyCenterX - tex.w * shadowScaleX / 2.0 + tex.dx),
        static_cast<int>(bodyCenterY - tex.h * shadowScaleY / 2.0 + tex.dy),
    };
}

Point centeredFallenPosition(const TextureWarpper& tex, int x, int y, double sx, double sy)
{
    // Match the integer destination size used by both the batch and rotated texture paths.
    return {x + tex.dx - int(tex.w * sx) / 2, y + tex.dy - int(tex.h * sy) / 2};
}

Point rotatedAnchorRenderPosition(
    const TextureWarpper& tex,
    int anchorX,
    int anchorY,
    double zoomX,
    double zoomY,
    double angle)
{
    if (angle == 0.0)
    {
        return { anchorX, anchorY };
    }

    const double width = tex.w * zoomX;
    const double height = tex.h * zoomY;
    const double centerX = width / 2.0;
    const double centerY = height / 2.0;
    const double localAnchorX = tex.dx - centerX;
    const double localAnchorY = tex.dy - centerY;
    const double radians = angle * M_PI / 180.0;
    const double rotatedAnchorX = localAnchorX * std::cos(radians) - localAnchorY * std::sin(radians);
    const double rotatedAnchorY = localAnchorX * std::sin(radians) + localAnchorY * std::cos(radians);

    return {
        static_cast<int>(anchorX + tex.dx - centerX - rotatedAnchorX),
        static_cast<int>(anchorY + tex.dy - centerY - rotatedAnchorY),
    };
}
}    // namespace

void BattleSceneClassicRenderer::invalidateBuildings()
{
    classic_building_center_.reset();
}

void BattleSceneClassicRenderer::drawClassicFog(
    const Context& ctx,
    const Rect& source,
    const Rect& destination)
{
    const auto& fog = ctx.common.fog();
    const float extent = fog.extent();
    auto project = [&](float x, float y) -> FPoint
    {
        return {destination.x + (x - source.x), destination.y + (y * 0.5f - source.y)};
    };
    const float left = static_cast<float>(source.x), right = static_cast<float>(source.x + source.w);
    const float top = source.y * 2.0f, bottom = (source.y + source.h) * 2.0f;
    if (ctx.common.fogOfWarActive())
    {
        const std::array vertices{project(left, top), project(right, top), project(right, bottom), project(left, bottom)};
        auto texel = [&](float x, float y) -> FPoint
        {
            return {0.5f + x / extent * (fog.textureSize() - 1), 0.5f + y / extent * (fog.textureSize() - 1)};
        };
        const std::array uv{texel(left, top), texel(right, top), texel(right, bottom), texel(left, bottom)};
        Engine::getInstance()->renderTextureMesh(
            ctx.common.fogTexture(), vertices, uv, Color{255, 255, 255, 255}, std::array{0, 1, 2, 2, 3, 0});
    }
    auto* earth = Engine::getInstance()->getTexture("earth_base");
    if (!earth) return;
    int width{}, height{};
    Engine::getTextureSize(earth, width, height);
    const float offsetX = std::max(0.0f, (width - extent) * .5f);
    const float offsetY = std::max(0.0f, (height - extent * .5f) * .5f) + TILE_H * 2;
    const float x0 = std::max(0.0f, left), x1 = std::min(extent, right);
    const float y0 = std::max(-float(TILE_H * 4), top), y1 = std::min(extent - TILE_H * 4, bottom);
    if (x1 <= x0 || y1 <= y0) return;
    if (!fog.hasLightInBounds({x0, y0, 0}, {x1, y1, 0}, true)) return;
    const int columns = std::max(1, int(std::ceil((x1 - x0) / 32)));
    const int rows = std::max(1, int(std::ceil((y1 - y0) / 32)));
    const int vertexCount = (columns + 1) * (rows + 1);
    auto& world = classic_ground_light_world_;
    auto& screen = classic_ground_light_screen_;
    auto& sourceUv = classic_ground_light_uv_;
    auto& indices = classic_ground_light_indices_;
    world.resize(vertexCount);
    screen.resize(vertexCount);
    sourceUv.resize(vertexCount);
    const std::array gridSize{columns, rows};
    if (classic_ground_light_grid_size_ != gridSize)
    {
        indices.resize(columns * rows * 6);
        BattleSceneRenderMath::writeGridIndices(columns, rows, indices);
        classic_ground_light_grid_size_ = gridSize;
    }
    for (int row = 0; row <= rows; ++row)
    {
        const float y = std::lerp(y0, y1, float(row) / rows);
        for (int column = 0; column <= columns; ++column)
        {
            const int index = row * (columns + 1) + column;
            const float x = std::lerp(x0, x1, float(column) / columns);
            world[index] = {x, y, 0};
            screen[index] = project(x, y);
            sourceUv[index] = {x + offsetX, y * .5f + offsetY};
        }
    }
    ctx.lightingRenderer.drawSurface(earth, fog, world, screen, sourceUv, indices, true);
}

void BattleSceneClassicRenderer::updateClassicBuildings(const Context& ctx, Point cameraCell)
{
    if (classic_building_center_ && classic_building_center_->x == cameraCell.x
        && classic_building_center_->y == cameraCell.y)
    {
        return;
    }
    classic_building_center_ = cameraCell;
    classic_buildings_.clear();
    TextureWarpper* basalt{};
    const auto& kitPlan = ctx.battleMap.biomeKitPlan();
    auto* beacon = kitPlan.mountedLights.empty() ? nullptr :
        BattleSceneMapState::resolveBiomeKitTexture(kitPlan.mountedLightSprite);
    if (!kitPlan.mountedLights.empty() && kitPlan.mountedLightSprite.valid() && !beacon)
        classic_building_center_.reset();
    for (int sum = -ctx.viewSumRegion - 4; sum <= ctx.viewSumRegion + 15; ++sum)
        for (int i = -ctx.viewWidthRegion - 2; i <= ctx.viewWidthRegion + 2; ++i)
        {
            const int x = cameraCell.x + i + sum / 2;
            const int y = cameraCell.y - i + sum - sum / 2;
            if (ctx.battleMap.isOutLine(x, y)) continue;
            const auto position = ctx.battleMap.pos45To90(x, y);
            const int animPhase = x * 3 + y * 5;
            const auto& cell = kitPlan.at(x, y);
            for (const auto ref : {cell.foregroundPrimary, cell.foregroundSecondary})
            {
                if (auto* texture = BattleSceneMapState::resolveBiomeKitTexture(ref))
                {
                    classic_buildings_.push_back({
                        .tex = texture,
                        .p = {float(position.x), float(position.y)},
                        .color = ref.pack == KysChess::BiomeKitPack::MountainCave
                            ? ctx.atmosphere.caveRockLight({255, 255, 255, 255})
                            : Color{255, 255, 255, 255},
                        .scale = KysChess::kBiomeKitSpriteScale,
                        .selfLit = ref.pack == KysChess::BiomeKitPack::MountainCave || ctx.atmosphere.selfLit(ref),
                        .meadowPlant = KysChess::isMeadowPlant(ref),
                        .structuralWall = ref == cell.foregroundPrimary && BattleSceneRenderMath::isStructuralWall(cell),
                        .animationPhase = animPhase,
                        .silhouetteOpacity = ctx.atmosphere.silhouetteOpacity(ref),
                    });
                    auto& building = classic_buildings_.back();
                    if (building.structuralWall && !BattleSceneRenderMath::isBiomeKitCaveRock(cell))
                    {
                        auto wallAt = [&](int u, int v) {
                            return !ctx.battleMap.isOutLine(u, v) && BattleSceneRenderMath::isStructuralWall(kitPlan.at(u, v));
                        };
                        building.leftWallStep = wallAt(x, y + 1) ? 1 : wallAt(x - 1, y) ? -1 : 0;
                        building.rightWallStep = wallAt(x + 1, y) ? 1 : wallAt(x, y - 1) ? -1 : 0;
                    }
                    if (BattleSceneRenderMath::isBiomeKitCaveRock(cell) && ref.pack == KysChess::BiomeKitPack::MountainCave)
                    {
                        auto& rock = classic_buildings_.back();
                        rock.curve = BattleSceneRenderMath::CaveCurve::cap(kitPlan, x, y);
                        const int mask = ref.spriteId - KysChess::CaveKitSprite::kCaveCliffBase;
                        rock.caveMask = mask < 0 ? 15 : mask;
                        if ((rock.caveMask & 6) != 6 && BattleSceneRenderMath::usesSanctumBasalt(cell))
                        {
                            if (!basalt) basalt = BattleSceneMapState::resolveBiomeKitTexture(cell.paperWallSide);
                            if (!basalt) classic_building_center_.reset();
                            rock.basalt = basalt;
                            rock.caveCell = {x, y};
                        }
                        if (cell.caveLightEdge)
                            rock.wallLight = ctx.atmosphere.caveWallLight(x, y, cell, beacon);
                    }
                }
            }
        }
    if (beacon)
    {
        for (const auto& light : kitPlan.mountedLights)
        {
            const auto cell = light.cell;
            if (kitPlan.at(cell.x, cell.y).caveLightEdge) continue;
            if (!BattleSceneRenderMath::inBuildingRegion(cell, cameraCell, ctx.viewWidthRegion + 2,
                -ctx.viewSumRegion - 4, ctx.viewSumRegion + 15)) continue;
            const auto p = ctx.battleMap.pos45To90(cell.x, cell.y) + KysChess::BattleAtmosphere::beaconAnchor(
                kitPlan.at(cell.x, cell.y), light.spill, KysChess::BattleShadowLayout::ClassicIsometric);
            classic_buildings_.push_back({.tex = beacon, .p = p, .scale = KysChess::kBiomeKitSpriteScale, .selfLit = true});
        }
    }
}

void BattleSceneClassicRenderer::draw(const Context& ctx, std::pmr::memory_resource* frameMemory)
{
    constexpr int kCullMargin = 96;

    auto* engine = Engine::getInstance();
    const int w = ctx.renderCenterX * 2;
    const int h = ctx.renderCenterY * 2;

    auto* scene = ctx.closeUpActive ? engine->closeUpTarget() : engine->getTexture("scene");
    engine->setRenderTarget(scene);
    engine->fillColor({ 0, 0, 0, 255 }, 0, 0, w, h, BLENDMODE_NONE);

    const Point cameraCell = ctx.battleMap.pos90To45(ctx.cameraPos.x, ctx.cameraPos.y);

    Rect baseRect0 = { int(ctx.cameraPos.x - ctx.renderCenterX - ctx.jitterX),
        int(ctx.cameraPos.y / 2 - ctx.renderCenterY - ctx.jitterY), w, h };
    Rect rect1 = { 0, 0, w, h };
    if (baseRect0.x < 0)
    {
        rect1.x = -baseRect0.x;
        baseRect0.x = 0;
        baseRect0.w = w - rect1.x;
    }
    if (baseRect0.y < 0)
    {
        rect1.y = -baseRect0.y;
        baseRect0.y = 0;
        baseRect0.h = h - rect1.y;
    }
    baseRect0.w = std::min(baseRect0.w, COORD_COUNT * TILE_W * 2 - baseRect0.x);
    baseRect0.h = std::min(baseRect0.h, COORD_COUNT * TILE_H * 2 - baseRect0.y);

    Rect rect0 = baseRect0;
    if (ctx.closeUpActive)
    {
        const int zoomedW = std::max(1, int(rect0.w * CAMERA_DEATH_ZOOM_SCALE + 0.5f));
        const int zoomedH = std::max(1, int(rect0.h * CAMERA_DEATH_ZOOM_SCALE + 0.5f));
        rect0.x += (rect0.w - zoomedW) / 2;
        rect0.y += (rect0.h - zoomedH) / 2 - 20;
        rect0.w = zoomedW;
        rect0.h = zoomedH;
        rect0.x = std::max(0, std::min(rect0.x, COORD_COUNT * TILE_W * 2 - rect0.w));
        rect0.y = std::max(0, std::min(rect0.y, COORD_COUNT * TILE_H * 2 - rect0.h));
    }

    Rect clear_rect = {
        baseRect0.x - kCullMargin,
        baseRect0.y - kCullMargin,
        baseRect0.w + kCullMargin * 2,
        baseRect0.h + kCullMargin * 2
    };
    clear_rect.x = std::max(0, clear_rect.x);
    clear_rect.y = std::max(0, clear_rect.y);
    clear_rect.w = std::min(clear_rect.w, COORD_COUNT * TILE_W * 2 - clear_rect.x);
    clear_rect.h = std::min(clear_rect.h, COORD_COUNT * TILE_H * 2 - clear_rect.y);

    auto is_visible_world = [&](double world_x, double world_y) -> bool
    {
        return world_x >= clear_rect.x && world_x <= clear_rect.x + clear_rect.w
            && world_y >= clear_rect.y && world_y <= clear_rect.y + clear_rect.h;
    };
    auto renderWorldX = [&](double world_x) -> int
    {
        return rect1.x + int(world_x - baseRect0.x);
    };
    auto renderWorldY = [&](double world_y) -> int
    {
        return rect1.y + int(world_y - baseRect0.y);
    };
    const auto& kitPlan = ctx.battleMap.biomeKitPlan();
    {
        // Render 2x HiDPI modular biome ground tiles directly for crisp supersampling without a 4608x2304 target.
        auto* textures = TextureManager::getInstance();
        TextureManager::RenderInfo info{};
        info.zoom_x = KysChess::kBiomeKitSpriteScale;
        info.zoom_y = KysChess::kBiomeKitSpriteScale;
        Texture* page{};
        auto flushGround = [&] {
            if (ground_indices_.empty()) return;
            engine->setColor(page, {255, 255, 255, 255});
            engine->renderTexturedGeometry(page, ground_vertices_, ground_indices_);
            ground_vertices_.clear();
            ground_indices_.clear();
        };
        // Cache successful lookups for this draw only. Full keys handle collisions and pack changes,
        // and a pending upload can still become ready later in the frame.
        struct GroundEntry
        {
            KysChess::BiomeKitSpriteRef ref;
            TextureWarpper* texture{};
        };
        std::array<GroundEntry, 256> ground{};
        auto drawKitGround = [&](KysChess::BiomeKitSpriteRef ref, int screenX, int screenY) {
            if (!ref.valid()) return;
            auto& entry = ground[(ref.spriteId + 31 * static_cast<unsigned>(ref.pack)) % ground.size()];
            if (!entry.texture || entry.ref != ref)
                entry = {ref, BattleSceneMapState::resolveBiomeKitTexture(ref)};
            auto* tex = entry.texture;
            if (!tex) return;
            if (tex->count > 1 || info.animationPhase)
            {
                flushGround();
                textures->renderTexture(tex, screenX, screenY, info);
                return;
            }
            const int left = screenX - tex->dx, top = screenY - tex->dy;
            const int tileWidth = int(tex->w * info.zoom_x), tileHeight = int(tex->h * info.zoom_y);
            if (left >= w || top >= h || left + tileWidth <= 0 || top + tileHeight <= 0) return;
            if (tex->getTexture() != page)
            {
                flushGround();
                page = tex->getTexture();
            }
            const auto src = tex->sourceRect();
            const float x = static_cast<float>(left);
            const float y = static_cast<float>(top);
            const float right = x + tileWidth;
            const float bottom = y + tileHeight;
            const float u = float(src.x) / page->w, v = float(src.y) / page->h;
            const float u1 = float(src.x + src.w) / page->w, v1 = float(src.y + src.h) / page->h;
            constexpr SDL_FColor white{1, 1, 1, 1};
            const int base = static_cast<int>(ground_vertices_.size());
            ground_vertices_.insert(ground_vertices_.end(), {
                {{x, y}, white, {u, v}}, {{right, y}, white, {u1, v}},
                {{right, bottom}, white, {u1, v1}}, {{x, bottom}, white, {u, v1}}
            });
            ground_indices_.insert(ground_indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        };
        for (int sum = -ctx.viewSumRegion - 4; sum <= ctx.viewSumRegion + 15; ++sum)
            for (int i = -ctx.viewWidthRegion - 2; i <= ctx.viewWidthRegion + 2; ++i)
            {
                const int ix = cameraCell.x + i + (sum / 2);
                const int iy = cameraCell.y - i + (sum - sum / 2);
                const auto p = ctx.battleMap.pos45To90(ix, iy);
                const int sx = renderWorldX(p.x);
                const int sy = renderWorldY(p.y / 2.0);
                if (ctx.battleMap.isOutLine(ix, iy))
                {
                    drawKitGround(kitPlan.extendedGround(ix, iy), sx, sy);
                    continue;
                }
                const auto& cell = kitPlan.at(ix, iy);
                if (!cell.ground.valid()) continue;
                drawKitGround(cell.ground, sx, sy);
                drawKitGround(cell.groundOverlay, sx, sy);
                drawKitGround(cell.groundSecondaryOverlay, sx, sy);
            }
        flushGround();
        info.animationPhase = 0;
        for (const auto& tile : kitPlan.groundAnimations)
        {
            const auto p = ctx.battleMap.pos45To90(tile.cell.x, tile.cell.y);
            if (is_visible_world(p.x, p.y / 2.0))
            {
                drawKitGround(tile.sprite, renderWorldX(p.x), renderWorldY(p.y / 2.0));
            }
        }
    }
    const double atmosphereTimeSec = Engine::atmosphereTicks() * 0.001;
    const double animTimeSec = static_cast<double>(engine->presentedTicks()) * 0.001;
    updateClassicBuildings(ctx, cameraCell);

    std::pmr::vector<BattlePreparedActorSprite> preparedActors(frameMemory);
    ctx.common.prepareActorSprites(
        preparedActors, kitPlan, ctx.sceneUnits, ctx.hurtFlashTimers, ctx.attackEffects, ctx.airTearing,
        ctx.groundSlams, ctx.areaEffects, ctx.isFormationPreview, ctx.battleEnded);

    classic_shadow_casters_.clear();
    auto appendClassicCaster = [&](TextureWarpper* tex, float footX, float footY, float scale, float opacity,
        std::optional<int> phase, bool animatedActor,
        float altitude = 0.0f, const BattleFootworkPose* motion = nullptr) {
        if (!tex || opacity <= 0.0f) return;
        tex->load();
        const int frameIdx = phase
            ? TextureManager::cyclicFrameIndex(*tex, animTimeSec, *phase)
            : 0;
        auto* rawTex = tex->getTexture(frameIdx);
        if (!rawTex) return;
        if (const auto* pose = animatedActor ? tex->fighterPose() : nullptr)
        {
            const auto shadow = BattleSceneRenderCommon::fighterShadow(*tex, *pose, altitude, motion);
            const auto& r = shadow.region;
            classic_shadow_casters_.push_back({
                .texture = shadow.texture, .srcRect = shadow.source,
                .footX = footX + shadow.ground[0].x, .footY = footY + shadow.ground[0].y,
                .dx = -r.x, .dy = -r.y, .scaledW = r.w, .scaledH = r.h,
                .opacity = opacity, .contact = shadow.contact, .clampRootToGround = !pose->footCount,
                .altitude = shadow.lift,
            });
            return;
        }
        const Rect src = tex->sourceRect(frameIdx);
        const auto& footprint = tex->shadowFootprint(frameIdx);
        const float texelScale = scale / tex->pixelsPerUnit;
        classic_shadow_casters_.push_back(KysChess::BattleAtmosphere::makeClassicSilhouetteCaster(
            rawTex,
            SDL_Rect{ src.x, src.y, src.w, src.h },
            static_cast<float>(src.w),
            static_cast<float>(src.h),
            static_cast<float>(tex->dx),
            static_cast<float>(tex->dy),
            footX,
            footY,
            texelScale,
            opacity,
            footprint,
            animatedActor ? KysChess::BattleAtmosphere::fighterContact(footprint, texelScale, float(tex->dx), altitude)
                          : KysChess::BattleFootContact{},
            altitude));
    };
    for (const auto& b : classic_buildings_)
    {
        if (b.silhouetteOpacity == 0 || !b.tex) continue;
        appendClassicCaster(
            b.tex,
            static_cast<float>(renderWorldX(b.p.x)),
            static_cast<float>(renderWorldY(b.p.y / 2.0)),
            b.scale,
            b.silhouetteOpacity * b.alpha / 255.0f,
            b.animationPhase,
            false);
    }
    for (const auto& actor : preparedActors)
    {
        if (!actor.castsShadow) continue;
        appendClassicCaster(
            actor.tex,
            static_cast<float>(renderWorldX(actor.position.x)),
            static_cast<float>(renderWorldY(actor.position.y / 2.0)),
            1.0f,
            1.0f,
            std::nullopt,
            true,
            actor.position.z, actor.motion());
    }
    ctx.atmosphere.updateCastShadows(
        kitPlan, cameraCell, ctx.viewWidthRegion, ctx.viewSumRegion);
    ctx.atmosphere.drawClassicGroundLighting(
        engine, baseRect0, rect1, w, h, atmosphereTimeSec, classic_shadow_casters_);

    for (const auto& area : ctx.areaEffects.areas)
    {
        auto* texture = battleCommonVfxTexture(battleAreaCommonVfx(area.style),
            std::max(0, ctx.areaEffects.frame - area.createdFrame));
        if (!texture)
        {
            continue;
        }
        const double diameter = 2.0 * area.radiusUnits;
        const double centerY = area.center.y / 2.0;
        const int left = renderWorldX(area.center.x - diameter / 2.0);
        const int right = renderWorldX(area.center.x + diameter / 2.0);
        const int top = renderWorldY(centerY - diameter / 4.0);
        const int bottom = renderWorldY(centerY + diameter / 4.0);
        TextureManager::getInstance()->renderTexture(
            texture,
            left,
            top,
            TextureManager::RenderInfo{
                { 255, 255, 255, 255 },
                KysChess::Battle::battleAreaVisualAlpha(area, ctx.areaEffects.frame),
            },
            std::max(1, right - left),
            std::max(1, bottom - top));
    }

    drawClassicFog(ctx, baseRect0, rect1);
    ctx.common.drawGroundSlams(
        ctx.sceneUnits,
        ctx.attackEffects,
        ctx.groundSlams,
        ctx.isFormationPreview,
        [&](Pointf p) -> std::optional<Pointf> {
            return Pointf{float(renderWorldX(p.x)), float(renderWorldY(BattleSceneRenderCommon::renderGroundY(p)))};
        },
        frameMemory);

    auto& draw_infos = classic_draw_infos_;
    draw_infos.clear();
    for (const auto& building : classic_buildings_)
    {
        auto* tex = building.tex;
        tex->load();
        const int left = renderWorldX(building.p.x) - tex->dx;
        const int top = renderWorldY(BattleSceneRenderCommon::renderGroundY(building.p)) - tex->dy;
        // Unphased multi-frame draws also advance the shared sprite animation state.
        if ((building.animationPhase || tex->count == 1) &&
            (left >= w || top >= h || left + tex->w * building.scale <= 0 || top + tex->h * building.scale <= 0))
            continue;
        draw_infos.push_back(building);
    }
    // Find the strongest contact once per fighter, then share it across tile boundaries.
    const auto feet = BattleSceneRenderCommon::fighterFeet(preparedActors);
    BattleSceneRenderMath::FighterWallFades fighters(frameMemory, feet.size());
    for (const auto& actor : preparedActors)
    {
        const auto& unit = *actor.unit;
        if (unit.alive && !actor.white)
        {
            const auto foot = actor.sortPosition;
            const float opacity = BattleSceneRenderMath::nearbyWallOpacity(kitPlan, foot, TILE_W, false);
            const FPoint screen{float(renderWorldX(foot.x)), float(renderWorldY(BattleSceneRenderCommon::renderGroundY(foot)))};
            fighters.add(unit.id, foot, WallFade::classic(screen, opacity));
        }
        ClassicDrawInfo info;
        info.unitId = actor.castsShadow ? unit.id : -1;
        info.tex = actor.tex;
        info.footwork = actor.motion();
        if (const auto* pose = actor.tex->fighterPose(); pose && actor.castsShadow) info.scale = pose->scale;
        info.p = actor.position;
        info.color = actor.color;
        info.alpha = ctx.common.fighterView && ctx.common.fighterView->shadowOnly ? 0 : 255;
        info.white = actor.white;
        if (!actor.castsShadow)
        {
            info.corpse = true;
            info.deadPose = actor.deadPose != nullptr;
            if (actor.deadPose)
            {
                info.rot = actor.deadPose->classicAngle;
                info.scale = BattleSceneRenderCommon::FallenScale;
            }
            else info.rot = actor.faceTowards >= 2 ? 90 : 270;
        }
        info.shadow = 1;
        draw_infos.emplace_back(std::move(info));
    }

    for (const auto& echo : ctx.roleEchoEffects)
    {
        const auto render = BattleSceneRenderCommon::roleEchoRenderState(ctx.sceneUnits, echo);
        if (!render || !(echo.FixedOrigin ? ctx.common.visibleInFog(render->position, ctx.isFormationPreview)
                : ctx.common.unitVisibleInFog(ctx.sceneUnits, echo.SourceUnitId, ctx.isFormationPreview)))
        {
            continue;
        }
        const auto& presentation = ctx.sceneUnits.requirePresentation(echo.SourceUnitId);
        ClassicDrawInfo info;
        info.p = render->position;
        info.tex = BattleSceneRenderCommon::fightGroupTexture(
            presentation.fightGroup,
            BattleSceneRenderMath::calRenderUnitPic(
                presentation.fightFrames,
                render->facing,
                echo.ActType,
                echo.Frame));
        if (!info.tex)
        {
            continue;
        }
        info.color = echo.tint();
        if (const auto* pose = info.tex->fighterPose()) info.scale = pose->scale;
        info.alpha = static_cast<uint8_t>(std::clamp(battleRoleEchoRenderAlpha(echo), 0, 255));
        draw_infos.emplace_back(std::move(info));
    }

    for (const auto& ae : ctx.attackEffects)
    {
        Pointf effect_pos = ae.Pos;
        if (ae.FollowUnitId >= 0)
        {
            effect_pos = ctx.sceneUnits.requireRuntimeUnit(ae.FollowUnitId).motion.position + ae.Pos;
        }
        if (!is_visible_world(effect_pos.x, effect_pos.y / 2.0)
            || !ctx.common.effectVisibleInFog(ctx.sceneUnits, ae, effect_pos, ctx.isFormationPreview))
        {
            continue;
        }
        int frame = 0;
        if (ae.TotalEffectFrame > 0)
        {
            frame = ae.Frame % ae.TotalEffectFrame;
        }
        if (battleAttackUsesDirectionalSprite(ae) || !ae.CommonVfx) continue;
        auto* texture = battleCommonVfxTexture(*ae.CommonVfx, frame);
        if (!texture)
        {
            continue;
        }
        for (const auto& sample : battleAttackSpriteSamples(ae, effect_pos))
        {
            if (!ctx.common.effectVisibleInFog(ctx.sceneUnits, ae, sample.position, ctx.isFormationPreview)) continue;
            ClassicDrawInfo info;
            info.tex = texture;
            info.p = sample.position;
            info.color = ae.Tint;
            info.alpha = sample.alpha;
            info.emissive = true;
            info.shadow = 0;
            draw_infos.push_back(std::move(info));
        }
    }

    for (size_t i = 0; i < draw_infos.size(); ++i) draw_infos[i].insertionOrder = i;
    auto sort_building = [](const ClassicDrawInfo& d1, const ClassicDrawInfo& d2)
    {
        const auto& p1 = d1.p;
        const auto& p2 = d2.p;
        if (p1.y != p2.y)
        {
            return p1.y < p2.y;
        }
        if (d1.corpse != d2.corpse) return d1.corpse;
        if (p1.x != p2.x) return p1.x < p2.x;
        return d1.insertionOrder < d2.insertionOrder;
    };
    std::sort(draw_infos.begin(), draw_infos.end(), sort_building);

    // Shadows (corpses and software-renderer fallback when the silhouette shadow buffer is unavailable)
    for (auto& d : draw_infos)
    {
        if (d.shadow && (d.corpse || !ctx.atmosphere.usesSilhouetteShadows()))
        {
            d.tex->load();
            if (d.tex->getTexture())
            {
                if (d.corpse && d.deadPose)
                {
                    const float altitude = std::max(0.0f, d.p.z);
                    const float airFade = std::clamp(1.0f - altitude / 95.0f, 0.2f, 1.0f);
                    const double spread = 1.04 + altitude / 180.0;
                    const double scale = spread * d.scale;
                    const int anchorX = renderWorldX(d.p.x);
                    const int anchorY = renderWorldY(d.p.y / 2.0) + 2;
                    const auto shadow = centeredFallenPosition(*d.tex, anchorX, anchorY, scale, scale);
                    const auto shadowAlpha = static_cast<uint8_t>(std::round(d.alpha * 0.55f * airFade));
                    TextureManager::getInstance()->renderTexture(d.tex, shadow.x, shadow.y,
                        TextureManager::RenderInfo{{18, 16, 14, 255}, shadowAlpha, scale, scale, double(d.rot)});
                    continue;
                }
                double scalex = 1, scaley = 0.3;
                int yd = static_cast<int>(d.tex->dy * 0.7);
                if (d.rot)
                {
                    scalex = 0.3;
                    scaley = 1;
                    yd = static_cast<int>(d.tex->dy * 0.1);
                }
                double shadowY = d.p.y / 2.0 + yd;
                if (d.corpse)
                {
                    shadowY = corpseShadowY(d.p, *d.tex);
                }
                Point shadowRenderPosition = rotatedAnchorRenderPosition(
                    *d.tex,
                    renderWorldX(d.p.x),
                    renderWorldY(shadowY),
                    scalex,
                    scaley,
                    static_cast<double>(d.rot));
                if (d.corpse)
                {
                    const Point bodyRenderPosition = rotatedAnchorRenderPosition(
                        *d.tex,
                        renderWorldX(d.p.x),
                        renderWorldY(BattleSceneRenderCommon::renderGroundY(d.p)),
                        CORPSE_BODY_SCALE_X,
                        CORPSE_BODY_SCALE_Y,
                        static_cast<double>(d.rot));
                    shadowRenderPosition = corpseShadowRenderPosition(
                        *d.tex,
                        bodyRenderPosition,
                        CORPSE_BODY_SCALE_X,
                        CORPSE_BODY_SCALE_Y,
                        scalex,
                        scaley);
                    shadowRenderPosition.y += static_cast<int>(d.tex->dy * CORPSE_SHADOW_Y_OFFSET_RATIO);
                }
                else if (const auto* pose = d.tex->fighterPose())
                {
                    const auto anchor = pose->anchor(d.tex->dx, d.tex->dy);
                    const auto foot = pose->feet[0];
                    shadowRenderPosition.x = renderWorldX(d.p.x) + d.tex->dx - int(std::round(anchor.x));
                    shadowRenderPosition.y = renderWorldY(d.p.y / 2.0) + d.tex->dy
                        + int(std::round(foot.y - scaley * (anchor.y + foot.y)));
                    scalex *= pose->scale;
                    scaley *= pose->scale;
                }
                TextureManager::getInstance()->renderTexture(d.tex, shadowRenderPosition.x, shadowRenderPosition.y,
                    TextureManager::RenderInfo{ { 32, 32, 32, 255 }, uint8_t(d.alpha / 2), scalex, scaley, double(d.rot) });
            }
        }
    }
    const bool fogActive = ctx.common.fogOfWarActive();
    const auto& fog = ctx.common.fog();
    std::array<Color, 2> basaltTints{};
    if (ctx.atmosphere.caveStyle() == KysChess::CaveStyle::Volcanic)
    {
        const auto corners = BattleSceneRenderMath::paperCaveCellCorners(0, 0, 0, TILE_W);
        for (int edge : {1, 2})
            basaltTints[edge - 1] = BattleSceneRenderMath::paperWallFaceTint(
                corners[edge], corners[edge + 1], ctx.atmosphere.sunLight().direction());
    }
    Texture* spriteBatchTex{};
    auto flushSpriteBatch = [&] {
        if (ground_indices_.empty()) return;
        engine->setColor(spriteBatchTex, {255, 255, 255, 255});
        engine->renderTexturedGeometry(spriteBatchTex, ground_vertices_, ground_indices_);
        ground_vertices_.clear();
        ground_indices_.clear();
        spriteBatchTex = nullptr;
    };
    auto bindSpriteBatch = [&](Texture* tex) {
        if (tex != spriteBatchTex)
        {
            flushSpriteBatch();
            spriteBatchTex = tex;
        }
    };
    auto pushSpriteBatch = [&](Texture* tex, std::span<const SDL_Vertex> verts, std::span<const int> idx) {
        if (!tex || verts.empty() || idx.empty()) return;
        bindSpriteBatch(tex);
        const int base = static_cast<int>(ground_vertices_.size());
        ground_vertices_.insert(ground_vertices_.end(), verts.begin(), verts.end());
        for (const int i : idx) ground_indices_.push_back(base + i);
    };
    const bool hasCombatLights = fog.hasLights();
    BattleSceneRenderMath::VisibleTorsos torsos(frameMemory, preparedActors.size());
    BattleSynergyVfx synergy(frameMemory, [&](Pointf p) {
        return Pointf{p.x + rect1.x - baseRect0.x,
            float(BattleSceneRenderCommon::renderGroundY(p)) + rect1.y - baseRect0.y, 1};
    }, [](Pointf p) { return p.y; }, {1, 0});
    synergy.prepare(ctx.common, ctx.sceneUnits, ctx.statusVfx, ctx.attackEffects, ctx.isFormationPreview);
    for (auto& d : draw_infos)
    {
        synergy.drawThrough(d.p.y, flushSpriteBatch);
        d.tex->load();
        if (!d.tex->getTexture())
        {
            continue;
        }

        const bool rock = d.caveMask >= 0;
        Color capTint = rock ? KysChess::BattleAtmosphere::caveCapLight(d.color) : Color{};
        if (d.basalt) d.color = {255, 255, 255, 255};
        if (rock && ctx.atmosphere.caveStyle() == KysChess::CaveStyle::Spring)
            d.color = KysChess::BattleAtmosphere::springReflection(d.color, d.p, kitPlan.caveChambers, atmosphereTimeSec);
        float leftShade = 1.f, rightShade = 1.f;
        if (fogActive && d.structuralWall && !rock)
        {
            // Both sides of a join use the mean of the same two visibility samples.
            const auto shade = [&](Pointf p) { return fog.spriteLight(p, {255, 255, 255, 255}).r / 255.f; };
            const float center = shade(d.p);
            auto edgeShade = [&](float dx, int step) {
                return step ? .5f * (center + shade(d.p + Pointf{dx, float(step * TILE_W)})) : center;
            };
            leftShade = edgeShade(-TILE_W, d.leftWallStep);
            rightShade = edgeShade(TILE_W, d.rightWallStep);
        }
        else if (fogActive && d.shadow == 0 && d.unitId < 0 && !d.emissive)
            d.color = fog.spriteLight(d.p, d.color);
        if (!d.emissive && !d.white && !d.selfLit)
            d.color = ctx.atmosphere.spriteLight(d.p, d.color,
                {.actor = d.unitId >= 0 || d.corpse, .meadowPlant = d.meadowPlant});
        const bool legacyCorpse = d.corpse && !d.deadPose;
        const double scalex = (legacyCorpse ? CORPSE_BODY_SCALE_X : 1.0) * d.scale;
        const double zoomY = (legacyCorpse ? CORPSE_BODY_SCALE_Y : 1.0) * d.scale;
        const int anchorX = renderWorldX(d.p.x);
        const int anchorY = renderWorldY(BattleSceneRenderCommon::renderGroundY(d.p));
        Point renderPosition = d.deadPose
            ? centeredFallenPosition(*d.tex, anchorX, anchorY, scalex, zoomY)
            : rotatedAnchorRenderPosition(*d.tex, anchorX, anchorY, scalex, zoomY, d.rot);
        if (const auto* pose = d.corpse ? nullptr : d.tex->fighterPose())
        {
            const auto anchor = pose->anchor(d.tex->dx, d.tex->dy);
            renderPosition.x += d.tex->dx - int(std::round(anchor.x));
            renderPosition.y += d.tex->dy - int(std::round(anchor.y));
        }
        if (d.emissive)
        {
            const auto anchored = BattleSceneRenderMath::directionalSpriteRenderPosition(
                {float(renderWorldX(d.p.x)), float(renderWorldY(BattleSceneRenderCommon::renderGroundY(d.p)))},
                {float(d.tex->w), float(d.tex->h)}, {float(d.tex->dx), float(d.tex->dy)},
                {float(scalex), float(zoomY)}, 0);
            renderPosition = {int(std::round(anchored.x)), int(std::round(anchored.y))};
        }
        std::span<const WallFade> nearby;
        if (d.unitId >= 0 && !d.white && ctx.sceneUnits.requireRuntimeUnit(d.unitId).alive
            && d.tex->shadowFootprint().valid)
        {
            fighters.markDrawn(d.unitId);
            const auto solid = d.tex->logicalBounds(d.tex->shadowFootprint().solidBounds);
            const auto r = BattleSceneRenderMath::fighterTorso(solid, float(d.tex->dx), float(d.tex->dy));
            SDL_FRect torso{renderPosition.x + r.x, renderPosition.y - r.y - r.h, r.w, r.h};
            if (const auto* pose = d.tex->fighterPose())
            {
                const auto body = pose->torso();
                Pointf center{body.x + body.w * .5f, -body.y - body.h * .5f};
                if (d.footwork) center = d.footwork->transform(center);
                torso = {renderWorldX(d.p.x) + center.x - body.w * .5f,
                    renderWorldY(BattleSceneRenderCommon::renderGroundY(d.p)) + center.y - body.h * .5f, body.w, body.h};
            }
            if (torso.x < w && torso.x + torso.w > 0 && torso.y < h && torso.y + torso.h > 0)
                torsos.add(torso);
        }
        else if (d.structuralWall)
        {
            const SDL_FRect wall{float(renderPosition.x - d.tex->dx), float(renderPosition.y - d.tex->dy),
                std::floor(d.tex->w * d.scale), std::floor(d.tex->h * d.scale)};
            if (rock)
            {
                float opacity = BattleSceneRenderMath::wallBaseOpacity(feet, d.p, TILE_W);
                if (!torsos.empty())
                    opacity = std::min(opacity, BattleSceneRenderMath::classicWallOpacity(torsos, wall, d.tex->kitSolidRows()));
                d.alpha = d.color.a = capTint.a = static_cast<uint8_t>(255 * opacity);
            }
            else nearby = fighters.forWall(wall, d.p, TILE_W);
        }
        if (rock && (d.curve.curved || (d.caveMask & 6) != 6))
        {
            const float intensity = d.wallLight.texture ? KysChess::BattleAtmosphere::lampFlicker(
                ctx.atmosphere.caveStyle(), d.wallLight.mount, atmosphereTimeSec) : 1.f;
            drawCliffMesh(ctx.lightingRenderer, fog, *d.tex, d.p, renderPosition, d.color, capTint,
                d.curve, d.caveMask, d.wallLight, intensity, d.basalt, d.caveCell, basaltTints,
                pushSpriteBatch, flushSpriteBatch);
            continue;
        }
        const bool canBatchSprite = d.rot == 0 && d.white == 0
            && (d.tex->count == 1 || d.animationPhase.has_value());
        if (canBatchSprite)
        {
            const int frameIdx = d.animationPhase
                ? TextureManager::cyclicFrameIndex(*d.tex, animTimeSec, *d.animationPhase)
                : 0;
            Texture* rawTex = d.tex->getTexture(frameIdx);
            if (!rawTex) rawTex = d.tex->getTexture(0);
            const Rect src = d.tex->sourceRect(frameIdx);
            const float left = static_cast<float>(renderPosition.x - d.tex->dx);
            const float top = static_cast<float>(renderPosition.y - d.tex->dy);
            const float right = left + static_cast<float>(int(d.tex->w * scalex));
            const float bottom = top + static_cast<float>(int(d.tex->h * zoomY));
            const float padding = d.footwork ? 64.f : 0.f;
            if (right <= -padding || bottom <= -padding || left >= w + padding || top >= h + padding) continue;
            if (d.footwork)
            {
                bindSpriteBatch(rawTex);
                auto color = d.color;
                color.a = d.alpha;
                ctx.lightingRenderer.drawFootwork(*d.tex, fog, *d.footwork, d.p,
                    {float(renderWorldX(d.p.x)), float(renderWorldY(BattleSceneRenderCommon::renderGroundY(d.p)))},
                    nullptr, {ground_vertices_, ground_indices_, flushSpriteBatch, color});
                continue;
            }
            const float invW = 1.0f / static_cast<float>(rawTex->w);
            const float invH = 1.0f / static_cast<float>(rawTex->h);
            const float u0 = static_cast<float>(src.x) * invW;
            const float v0 = static_cast<float>(src.y) * invH;
            const float u1 = static_cast<float>(src.x + src.w) * invW;
            const float v1 = static_cast<float>(src.y + src.h) * invH;
            const Color tint = rock ? capTint : d.color;
            const bool softContact = !nearby.empty();
            const float shade = softContact || leftShade != rightShade ? 1.f : leftShade;
            const SDL_FColor fc{tint.r * shade / 255.f, tint.g * shade / 255.f, tint.b * shade / 255.f, d.alpha / 255.f};
            const std::array<SDL_Vertex, 4> quad{{
                {{left, top}, fc, {u0, v0}},
                {{right, top}, fc, {u1, v0}},
                {{right, bottom}, fc, {u1, v1}},
                {{left, bottom}, fc, {u0, v1}},
            }};
            constexpr std::array<int, 6> quadIdx{0, 1, 2, 0, 2, 3};
            auto submit = [&](const auto& vertices, const auto& indices) { pushSpriteBatch(rawTex, vertices, indices); };
            if (softContact)
                drawShadedWall<10>(quad, nearby, float(renderPosition.x), leftShade, rightShade, submit);
            else if (leftShade != rightShade)
                drawShadedWall<1>(quad, {}, float(renderPosition.x), leftShade, rightShade, submit);
            else
                pushSpriteBatch(rawTex, quad, quadIdx);
            if (hasCombatLights && !rock && !d.emissive && !d.corpse)
            {
                ctx.lightingRenderer.drawClassicActor(*d.tex, fog, d.p,
                    {float(renderPosition.x), float(renderPosition.y)}, d.alpha, d.scale, frameIdx,
                    [&] { flushSpriteBatch(); }, nearby);
            }
            continue;
        }
        flushSpriteBatch();
        TextureManager::getInstance()->renderTexture(d.tex,
            renderPosition.x,
            renderPosition.y,
            TextureManager::RenderInfo{
                .c = rock ? capTint : d.color,
                .alpha = d.alpha,
                .zoom_x = scalex,
                .zoom_y = zoomY,
                .angle = static_cast<double>(d.rot),
                .white = d.white,
                .animationPhase = d.animationPhase,
            });
        if (hasCombatLights && !rock && !d.emissive && !d.corpse && d.white == 0)
        {
            const int litFrame = d.animationPhase
                ? TextureManager::cyclicFrameIndex(*d.tex, animTimeSec, *d.animationPhase)
                : 0;
            ctx.lightingRenderer.drawClassicActor(*d.tex, fog, d.p,
                {float(renderPosition.x), float(renderPosition.y)}, d.alpha, d.scale, litFrame);
        }
    }
    flushSpriteBatch();
    synergy.drawThrough(std::numeric_limits<float>::max());

    ctx.atmosphere.drawSceneOverlay(
        engine,
        w,
        h,
        static_cast<float>(baseRect0.x - rect1.x),
        static_cast<float>(baseRect0.y - rect1.y),
        atmosphereTimeSec,
        Rect{ rect1.x, rect1.y, baseRect0.w, baseRect0.h });

    std::pmr::vector<BattleSceneRenderMath::RoleBarAnchor> anchors(frameMemory);
    anchors.reserve(preparedActors.size());
    for (const auto& unit : ctx.sceneUnits.runtimeUnits())
    {
        const auto position = ctx.sceneUnits.presentationPosition(unit.id);
        if ((!unit.alive && unit.feignedDeathFrames == 0)
            || !ctx.common.unitVisibleInFog(ctx.sceneUnits, unit.id, ctx.isFormationPreview)
            || !is_visible_world(position.x, position.y / 2.0))
            continue;
        const auto& presentation = ctx.sceneUnits.requirePresentation(unit.id);
        if (ctx.isFormationPreview && !presentation.fightGroup) continue;
        const float height = presentation.classicRoleInfoAnchorZ > 0 ? presentation.classicRoleInfoAnchorZ : 94.0f;
        anchors.push_back({unit.id, {float(renderWorldX(position.x)),
            float(renderWorldY(BattleSceneRenderCommon::renderGroundY(position))) - height}});
    }
    const int ui_w = engine->getUIWidth();
    const int ui_h = engine->getUIHeight();
    const std::optional<Rect> zoomSource = ctx.closeUpActive
        ? std::optional{BattleSceneRenderMath::classicZoomSourceRect(baseRect0, rect0, rect1, w, h)}
        : std::nullopt;
    const Rect activeSceneSource = zoomSource.value_or(Rect{0, 0, w, h});
    if (ctx.showBars)
    {
        BattleSceneHud::collectRoleStatusBars(anchors, ctx.sceneUnits, ctx.activeRuntimeSession,
            ctx.inspectedUnitId, activeSceneSource, {ui_w, ui_h}, ctx.barHitTargets, ctx.statusBarDraws, frameMemory);
        engine->renderSquareTextures(ctx.statusBarDraws);
    }
    const auto overlay = BattleSceneRenderMath::makeClassicOverlayTransform(
        baseRect0, rect1, activeSceneSource, ui_w, ui_h);
    const float sizeScale = overlay.scale.x;

    std::pmr::vector<BattleAirTearingRing> rings(frameMemory);
    rings.reserve(ctx.airTearing.waves().size());
    for (const auto& wave : ctx.airTearing.waves())
    {
        if (!ctx.common.visibleInFog(wave.position, ctx.isFormationPreview)
            && (wave.targetUnitId < 0
                || !ctx.common.unitVisibleInFog(ctx.sceneUnits, wave.targetUnitId, ctx.isFormationPreview)))
        {
            continue;
        }
        const auto p = *wave.displayPosition;
        const auto center = overlay.worldToUi(p.x, BattleSceneRenderCommon::renderGroundY(p));
        rings.push_back(BattleAirTearing::project(wave, {center.x, center.y}, sizeScale));
    }
    BattleSceneRenderCommon::renderRefractedBattleScene(scene, rings, ctx.airTearingMesh, frameMemory, zoomSource);

    const auto projectUiPoint = [&](Pointf position) -> Pointf
    {
        const auto p = overlay.worldToUi(position.x, BattleSceneRenderCommon::renderGroundY(position));
        return {p.x, p.y};
    };
    ctx.common.drawWugongEffects(
        ctx.sceneUnits,
        ctx.statusVfx,
        ctx.attackEffects,
        ctx.isFormationPreview,
        [&](Pointf position, Pointf direction) -> std::optional<BattleVfxProjection>
        {
            return BattleVfxProjection{projectUiPoint(position),
                BattleSceneRenderMath::projectedProjectileAngle({0, 0}, {direction.x, direction.y * .5f}), sizeScale};
        },
        frameMemory);

    for (const auto& info : draw_infos)
    {
        if (info.unitId < 0) continue;
        const auto anchor = overlay.worldToUi(info.p.x, BattleSceneRenderCommon::renderGroundY(info.p));
        if (auto* view = ctx.common.fighterView)
            view->classic(anchor, overlay.scale, activeSceneSource, w, h, ctx.atmosphere.sunLight(),
                classic_shadow_casters_.back());
        // Action sprites contain large transparent margins and weapon VFX; hit bounds cover only the unit body.
        const auto box = BattleSceneRenderMath::fighterSelection(info.tex->fighterPose(), float(info.tex->dy));
        ctx.pieceHitTargets.push_back({info.unitId,
            {anchor.x + box.x * overlay.scale.x, anchor.y + box.y * overlay.scale.y,
                box.w * overlay.scale.x, box.h * overlay.scale.y}});
    }

    // Text effects (damage numbers etc.) - deferred for crisp rendering
    std::pmr::vector<BattleFloatingTextDraw> textLabels(frameMemory);
    textLabels.reserve(ctx.textEffects.size());
    for (auto it = ctx.textEffects.rbegin(); it != ctx.textEffects.rend(); ++it)
    {
        const auto& text = *it;
        const auto position = text.FollowUnitId >= 0 && ctx.sceneUnits.requireRuntimeUnit(text.FollowUnitId).alive
            ? ctx.sceneUnits.presentationPosition(text.FollowUnitId) : text.Pos;
        if (text.FollowUnitId >= 0
            ? !ctx.common.unitVisibleInFog(ctx.sceneUnits, text.FollowUnitId, ctx.isFormationPreview)
            : !ctx.common.visibleInFog(position, ctx.isFormationPreview))
        {
            continue;
        }
        const int rise = text.Type == 0 ? text.Frame : 0;
        const auto anchor = overlay.worldToUi(position.x,
            BattleSceneRenderCommon::renderGroundY(position) - BattleSceneRenderMath::paperFloatingTextAnchorZ());
        textLabels.push_back({&text, {anchor.x, anchor.y - float(rise)}, text.Size});
    }
    if (ctx.showText) BattleSceneRenderCommon::drawBattleFloatingTexts(textLabels);
}
