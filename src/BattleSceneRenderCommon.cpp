#include "BattleSceneRenderCommon.h"
#include "ScenePreloader.h"

#include "BattleSceneRenderMath.h"
#include "Camera.h"
#include "Scene.h"
#include "BattleVfxRenderer.h"
#include "FileUtil.h"
#include "Font.h"
#include "SystemSettings.h"
#include "WorldRenderSize.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

UiPoint BattleFighterView::project(UiPoint local) const
{
    const float w = 1 + depth * local.y;
    return origin + UiPoint{(scale.x * local.x + shear * local.y) / w, scale.y * local.y / w};
}

UiPoint BattleFighterView::unproject(UiPoint screen) const
{
    const auto delta = screen - origin;
    const float y = delta.y / (scale.y - depth * delta.y);
    return {(delta.x * (1 + depth * y) - shear * y) / scale.x, y};
}

void BattleFighterView::paper(const Camera& camera, Pointf anchor, const KysChess::BattleSunLight& sun,
    const KysChess::BattlePaperSilhouetteCaster& caster)
{
    // On an upright billboard only the vertical coordinate changes depth.
    // Sample the actual camera so drags undo perspective even off-center.
    const auto p = camera.project(anchor);
    const auto x = camera.project(anchor + camera.right() * 64);
    const auto y = camera.project(anchor - Pointf{0, 0, 64});
    origin = {p.x, p.y};
    depth = (y.z / p.z - 1) / 64;
    shear = (y.x - p.x) * y.z / p.z / 64;
    scale = {(x.x - p.x) / 64, (y.y - p.y) * y.z / p.z / 64};
    shadow.clear();
    std::vector<KysChess::BattleGroundQuad> quads;
    for (bool radial : {false, true})
        KysChess::BattleAtmosphere::appendPaperSilhouette(sun, caster, radial, float(caster.texture->w),
            float(caster.texture->h), quads);
    for (const auto& q : quads)
        for (int i = 0; i < 4; ++i)
        {
            const auto v = camera.project({q.wx[i], q.wy90[i], 0});
            shadow.push_back({v.x, v.y});
        }
}

void BattleFighterView::classic(FPoint anchor, FPoint factor, Rect source, int w, int h,
    const KysChess::BattleSunLight& sun, const KysChess::BattleSilhouetteCaster& caster)
{
    origin = {anchor.x, anchor.y};
    scale = {factor.x, factor.y};
    shear = depth = 0;
    shadow.clear();
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    for (bool radial : {false, true})
        KysChess::BattleAtmosphere::appendClassicSilhouetteQuad(sun, caster, radial, float(caster.texture->w),
            float(caster.texture->h), float(w), float(h), vertices, indices);
    for (const auto& v : vertices)
        shadow.push_back({(v.position.x - source.x) * scale.x, (v.position.y - source.y) * scale.y});
}

KysChess::BattleSilhouetteCaster BattleFighterShadow::classic(
    Pointf foot, bool airborne, float opacity, float scale, bool flip) const
{
    // Mirror the support and both sole contacts about the fighter pivot. The sun stays fixed.
    const float sx = flip ? -scale : scale;
    auto soles = contact;
    soles.offset *= sx;
    soles.halfWidth *= scale;
    soles.otherSole = {contact.otherSole.x * sx, contact.otherSole.y * scale};
    soles.otherGround = {contact.otherGround.x * sx, contact.otherGround.y * scale};
    return {
        .texture = texture, .srcRect = source,
        .footX = foot.x + ground[0].x * sx, .footY = foot.y + ground[0].y * scale,
        .dx = (flip ? region.x + region.w : -region.x) * scale, .dy = -region.y * scale,
        .scaledW = region.w * scale, .scaledH = region.h * scale, .opacity = opacity,
        .contact = soles, .clampRootToGround = airborne, .altitude = lift * scale, .flip = flip,
    };
}

void BattleSceneRenderCommon::buildFootworkMesh(BattleSceneRenderMath::SpriteSurfaceMesh& mesh,
    const TextureWarpper& texture, const BattleFootworkPose& motion, float cellSize, Pointf anchor, Pointf right)
{
    const auto& pose = *texture.fighterPose();
    const auto pivot = pose.anchor(texture.dx, texture.dy);
    mesh.build({float(texture.w), float(texture.h)}, {pivot.x / pose.scale, pivot.y / pose.scale},
        cellSize / pose.scale, texture.alphaBounds());
    for (auto& p : mesh.local)
    {
        const auto local = motion.transform({p.x * pose.scale, -p.z * pose.scale});
        p = anchor + right * local.x - Pointf{0, 0, local.y};
    }
}

BattleFighterShadow BattleSceneRenderCommon::fighterShadow(
    const TextureWarpper& tex, const KysChess::FighterPose& pose, float altitude, const BattleFootworkPose* motion)
{
    const auto crop = pose.shadowBounds(tex.logicalBounds(tex.shadowFootprint().solidBounds), tex.dx, tex.dy);
    const auto anchor = pose.anchor(tex.dx, tex.dy);
    const auto foot = pose.feet[0];
    // A painted leap already has clearance in the frame. Separate that distance
    // from the local silhouette, including when the light uses its radial proxy.
    const float lift = pose.footCount ? 0.f : std::max(0.f, anchor.y - (crop.y + crop.h) * pose.scale);
    // Each calibrated mark belongs to one sole. Keep the crease narrower
    // than the estimated footprint so it reads clearly under a single boot.
    KysChess::BattleFootContact contact{0, 12.f,
        pose.footCount ? std::clamp(1.f - altitude / 40.f, 0.f, 1.f) : 0.f, .72f};
    auto ground = pose.feet;
    if (motion)
    {
        for (int i = 0; i < pose.footCount; ++i)
        {
            ground[i] = motion->ground(i);
            contact.pressure[i] = 1 - std::clamp(motion->lift(i) / 9.f, 0.f, .8f);
        }
    }
    if (pose.footCount) contact.groundDown = {0, 1};
    if (pose.footCount == 2)
    {
        contact.otherSole = {pose.feet[1].x - foot.x, pose.feet[1].y - foot.y};
        contact.otherGround = {ground[1].x - ground[0].x, ground[1].y - ground[0].y};
    }
    // The color frame can contain an extra painted arc. Only the physical
    // plane includes the weapon without also casting that arc on the floor.
    const auto atlas = tex.tex_white ? tex.whiteSourceRect() : tex.sourceRect();
    return {
        .texture = tex.tex_white ? tex.tex_white : tex.tex[0],
        .source = tex.atlasCrop(atlas, crop),
        .region = {crop.x * pose.scale - anchor.x - foot.x, crop.y * pose.scale - anchor.y - foot.y + lift,
            crop.w * pose.scale, crop.h * pose.scale},
        .ground = ground,
        .lift = altitude + lift + (motion && !motion->articulation ? std::max(0.f, motion->rise) : 0.f),
        .contact = contact,
    };
}

bool BattleSceneRenderCommon::fogOfWarActive() const
{
    return SystemSettings::getInstance()->data().battleFogOfWar;
}

bool BattleSceneRenderCommon::visibleInFog(Pointf position, bool isFormationPreview) const
{
    // Keep enemy positions visible during deployment while shading them with fog-of-war lighting.
    return isFormationPreview || !fogOfWarActive() || fog_.visible(position);
}

bool BattleSceneRenderCommon::unitVisibleInFog(
    const BattleSceneUnitStore& units,
    int unitId,
    bool isFormationPreview) const
{
    const auto& unit = units.requireRuntimeUnit(unitId);
    return unit.team == 0 || unit.feignedDeathFrames > 0
        || visibleInFog(units.presentationPosition(unitId), isFormationPreview)
        || units.combatVisible(unitId);
}

bool BattleSceneRenderCommon::effectVisibleInFog(
    const BattleSceneUnitStore& units,
    const BattleAttackEffect& effect,
    Pointf position,
    bool isFormationPreview) const
{
    return visibleInFog(position, isFormationPreview)
        || (effect.SourceUnitId >= 0 && unitVisibleInFog(units, effect.SourceUnitId, isFormationPreview))
        || (effect.TargetUnitId >= 0 && unitVisibleInFog(units, effect.TargetUnitId, isFormationPreview))
        || (effect.FollowUnitId >= 0 && unitVisibleInFog(units, effect.FollowUnitId, isFormationPreview));
}

void BattleSceneRenderCommon::resetFogOfWar(BattleSceneMapState& map, int coordCount, int tileW)
{
    const int cells = coordCount * 2;
    std::vector<std::uint8_t> blockers((cells + 1) * (cells + 1));
    for (int y = 0; y <= cells; ++y)
    {
        for (int x = 0; x <= cells; ++x)
        {
            const auto cell = map.pos90To45(x * tileW, y * tileW);
            blockers[y * (cells + 1) + x] = !map.isOutLine(cell.x, cell.y)
                && map.isBuilding(cell.x, cell.y);
        }
    }
    fog_.reset(cells, static_cast<float>(tileW), std::move(blockers));
}

void BattleSceneRenderCommon::prepareLights(
    const BattleSceneUnitStore& units,
    const std::deque<BattleAttackEffect>& attackEffects,
    const BattleGroundSlam& groundSlams,
    const BattleAreaEffectSnapshot& areaEffects,
    bool isFormationPreview)
{
    battle_lights_.clear();
    for (const auto& effect : attackEffects)
    {
        Pointf position = effect.Pos;
        if (effect.FollowUnitId >= 0)
            position += units.requireRuntimeUnit(effect.FollowUnitId).motion.position;
        if (!effectVisibleInFog(units, effect, position, isFormationPreview)) continue;
        appendBattleAttackLights(battle_lights_, effect, position);
    }
    for (const auto& wave : groundSlams.waves())
    {
        if (!visibleInFog(wave.position, isFormationPreview)) continue;
        const float fade = 1 - float(wave.ageFrames) / wave.durationFrames;
        battle_lights_.push_back({wave.position + Pointf{0, 0, 20}, wave.ultimate ? 150.0f : 115.0f,
            {wave.color.r, wave.color.g, wave.color.b, 255}, (wave.ultimate ? .35f : .20f) * fade, .65f * fade});
    }
    for (const auto& area : areaEffects.areas)
    {
        if (area.style == KysChess::Battle::BattleAreaVisualStyle::Fire && visibleInFog(area.center, isFormationPreview))
            battle_lights_.push_back({area.center, static_cast<float>(area.radiusUnits + 2 * area.tileWidth),
                {255, 148, 58, 255}, 0.35f, .55f});
    }
    fog_.setLights(battle_lights_);
}

void BattleSceneRenderCommon::updateFogOfWar(const BattleSceneUnitStore& units)
{
    if (!fogOfWarActive()) return;
    constexpr float sightRadius = 36.0f * 10.0f;
    constexpr float FogPositionTolerance = 4.0f;
    fog_allies_.clear();
    for (const auto& unit : units.runtimeUnits())
        if (unit.team == 0 && unit.alive) fog_allies_.push_back(unit.motion.position);
    if (!fog_.updateVisibility(fog_allies_, sightRadius, FogPositionTolerance)) return;
    const int size = fog_.textureSize();
    auto* engine = Engine::getInstance();
    if (!fog_texture_)
    {
        fog_texture_.reset(SDL_CreateTexture(engine->getRenderer(), SDL_PIXELFORMAT_RGBA32,
            SDL_TEXTUREACCESS_STREAMING, size, size));
        if (!fog_texture_) throw std::runtime_error(SDL_GetError());
        SDL_SetTextureBlendMode(fog_texture_.get(), SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(fog_texture_.get(), SDL_SCALEMODE_LINEAR);
    }
    fog_.writeTerrainShades(fog_shades_);
    static_assert(sizeof(Color) == 4);
    void* lockedPixels{};
    int lockedPitch{};
    if (SDL_LockTexture(fog_texture_.get(), nullptr, &lockedPixels, &lockedPitch))
    {
        const auto rowBytes = static_cast<std::size_t>(size) * sizeof(Color);
        auto* dst = static_cast<std::uint8_t*>(lockedPixels);
        const auto* src = reinterpret_cast<const std::uint8_t*>(fog_shades_.data());
        for (int row = 0; row < size; ++row)
            std::memcpy(dst + row * lockedPitch, src + row * rowBytes, rowBytes);
        SDL_UnlockTexture(fog_texture_.get());
    }
    else if (!SDL_UpdateTexture(fog_texture_.get(), nullptr, fog_shades_.data(), size * sizeof(Color)))
    {
        throw std::runtime_error(SDL_GetError());
    }
}

std::pmr::vector<Pointf> BattleSceneRenderCommon::fighterFeet(const std::pmr::vector<BattlePreparedActorSprite>& actors)
{
    std::pmr::vector<Pointf> feet(actors.get_allocator().resource());
    feet.reserve(actors.size());
    for (const auto& actor : actors)
        if (actor.unit->alive && !actor.white) feet.push_back(actor.sortPosition);
    return feet;
}

std::array<Pointf, 4> BattleSceneRenderCommon::fallenGroundCorners(
    const BattleFallenPose& pose, Pointf center, float width, float height)
{
    // Undo part of the painted foreshortening, then align the painted feet-to-head
    // diagonal (roughly 4:3 after expansion) with the flight on the arena floor.
    constexpr float depthScale = 1.25f;
    const float side = pose.impact.headOnRight ? 0.8f : -0.8f;
    const auto along = pose.direction;
    const Pointf across{-along.y, along.x};
    const auto x = (along * side - across * 0.6f) * (width * FallenScale * 0.5f);
    const auto y = (along * 0.6f + across * side) * (height * FallenScale * depthScale * 0.5f);
    return {center - x + y, center + x + y, center + x - y, center - x - y};
}

BattleSceneRenderCommon::FallenShadow BattleSceneRenderCommon::fallenShadow(float altitude, float scale, uint8_t alpha)
{
    altitude = std::max(0.f, altitude);
    const float airFade = std::clamp(1.f - altitude / 95.f, .2f, 1.f);
    const auto opacity = static_cast<uint8_t>(std::round(alpha * .55f * airFade));
    return {scale * (1.04f + altitude / 180.f), 2, {18, 16, 14, opacity}};
}

bool BattleFallenFootprint::nearFloor(float altitude)
{
    return altitude < Scene::TILE_W;
}

FPoint BattleFallenFootprint::grid(Pointf ground)
{
    return {(ground.x + ground.y) * .5f, (ground.y - ground.x) * .5f};
}

BattleFallenFootprint BattleFallenFootprint::classic(int width, int height,
    std::span<const KysChess::FighterRun> runs, float angle, float scale, bool flip)
{
    const float c = std::cos(angle) * scale;
    const float s = std::sin(angle) * scale;
    // Mirror in texture space before turning the body. Ground Y is twice screen Y.
    return measure(width, height, runs, Pointf{c, 2 * s} * (flip ? -1.f : 1.f), {-s, 2 * c});
}

BattleFallenFootprint BattleFallenFootprint::measure(int width, int height,
    std::span<const KysChess::FighterRun> runs, Pointf dx, Pointf dy)
{
    // A span's extrema are at its ends even after rotation and projection.
    const auto u = grid(dx), v = grid(dy);
    BattleFallenFootprint bounds;
    for (auto run : runs)
    {
        const float y = run.y + .5f - height * .5f;
        for (float x : {run.left + .5f - width * .5f, run.right - .5f - width * .5f})
        {
            const FPoint p{x * u.x + y * v.x, x * u.y + y * v.y};
            bounds.low = {std::min(bounds.low.x, p.x), std::min(bounds.low.y, p.y)};
            bounds.high = {std::max(bounds.high.x, p.x), std::max(bounds.high.y, p.y)};
        }
    }
    return bounds;
}

namespace
{
constexpr float FallenPadding = 2.f;
constexpr float WallHalf = Scene::TILE_W * .5f + FallenPadding;
}

BattleFallenFootprint::WallBlock BattleFallenFootprint::expand(FPoint start, FPoint end) const
{
    return {std::min(start.x, end.x) - WallHalf - high.x, std::min(start.y, end.y) - WallHalf - high.y,
        std::max(start.x, end.x) + WallHalf - low.x, std::max(start.y, end.y) + WallHalf - low.y};
}

Pointf BattleFighterProjection::fallenWallOffset(const KysChess::BiomeKitScenePlan& plan, Pointf center,
    const BattleFallenPose& pose, int width, int height, std::span<const KysChess::FighterRun> runs,
    std::pmr::vector<BattleFallenFootprint::WallBlock>& blocks) const
{
    blocks.clear();
    constexpr float tile = Scene::TILE_W;
    constexpr int size = KysChess::BiomeKitScenePlan::kGridSize;
    if (runs.empty() || !BattleFallenFootprint::nearFloor(center.z)) return {};

    BattleFallenFootprint bounds;
    if (eye)
    {
        const auto quad = BattleSceneRenderCommon::fallenGroundCorners(pose, {}, 1, 1);
        bounds = BattleFallenFootprint::measure(width, height, runs, quad[1] - quad[0], quad[3] - quad[0]);
    }
    else
        bounds = BattleFallenFootprint::classic(width, height, runs, pose.impact.radians(),
            BattleSceneRenderCommon::FallenScale, false);

    // Painted Classic bases sit above their anchors. Paper masonry starts at the grid corner.
    const auto at = BattleFallenFootprint::grid(center - Pointf{size * tile, 0});
    const float baseShift = eye ? tile * .5f : -KysChess::kClassicTileCenterOffsetPx;
    const auto [low, high] = bounds;
    const float reach = std::max({-low.x, -low.y, high.x, high.y}) + WallHalf;
    const int radius = int(std::ceil(2 * reach / tile)) + 1;
    const int cx = int(std::round(at.x / tile)), cy = int(std::round(at.y / tile));
    for (int y = std::max(0, cy - radius); y <= std::min(size - 1, cy + radius); ++y)
        for (int x = std::max(0, cx - radius); x <= std::min(size - 1, cx + radius); ++x)
        {
            const auto& cell = plan.at(x, y);
            if (cell.paperWallHeight <= 0 && !cell.paperRail.valid()) continue;
            const float shift = eye && BattleSceneRenderMath::isBiomeKitCaveRock(cell) ? 0.f : baseShift;
            const FPoint cellCenter{x * tile + shift - at.x, y * tile + shift - at.y};
            blocks.push_back(bounds.expand(cellCenter, cellCenter));
        }
    return bounds.resolve(blocks, center.z, baseShift);
}

Pointf BattleFallenFootprint::resolve(std::span<WallBlock> blocks, float altitude, float baseShift) const
{
    // Allow the base offset only towards the floor side of the simulated contact.
    const float minMove = std::min(0.f, baseShift) - FallenPadding;
    const float maxMove = std::max(0.f, baseShift) + FallenPadding;
    if (std::ranges::none_of(blocks, [](const WallBlock& b) {
        return b.left < 0 && b.right > 0 && b.top < 0 && b.bottom > 0;
    })) return {};

    // The nearest free point lies on an expanded face or a corner. At each
    // candidate X merge the blocked Y intervals and try their nearest ends.
    std::ranges::sort(blocks, {}, &WallBlock::top);
    float best = std::numeric_limits<float>::max();
    Pointf offset{};
    const auto tryMove = [&](float x, float y) {
        if (y < minMove - high.y || y > maxMove - low.y) return;
        const float distance = x * x + y * y;
        if (distance >= best) return;
        best = distance;
        offset = {x - y, x + y};
    };
    const auto tryColumn = [&](float x) {
        if (x < minMove - high.x || x > maxMove - low.x || x * x >= best) return;
        float top = 0, bottom = std::numeric_limits<float>::lowest();
        for (const auto& b : blocks)
        {
            if (x <= b.left || x >= b.right) continue;
            if (b.top >= bottom)
            {
                if (bottom > 0 || b.top >= 0) break;
                top = b.top;
            }
            bottom = std::max(bottom, b.bottom);
        }
        if (top < 0 && bottom > 0)
        {
            tryMove(x, top);
            tryMove(x, bottom);
        }
        else tryMove(x, 0);
    };
    tryColumn(0);
    for (const auto& b : blocks)
    {
        tryColumn(b.left);
        tryColumn(b.right);
    }
    return offset * (1.f - altitude / Scene::TILE_W);
}

Pointf BattleFighterProjection::stepDirection(Pointf actor, Pointf heading) const
{
    heading.normXYTo(1);
    if (!eye) return {heading.x, heading.y * .5f};
    // Project the ground tangent onto the upright billboard. Bound the
    // foreshortening when orbiting close to or directly above a fighter.
    const auto dot = [](Pointf a, Pointf b) { return a.x * b.x + a.y * b.y; };
    const auto ray = actor - *eye;
    const float depth = std::max(1.f, dot(ray, forward()));
    const float along = dot(heading, forward()) / depth;
    Pointf local{dot(heading, right) - dot(ray, right) * along, ray.z * along};
    if (local.norm() > 1.2f) local.normTo(1.2f);
    return local;
}

Pointf BattleFighterProjection::contactOffset(const KysChess::FighterPose& pose,
    std::span<const KysChess::FighterRun> runs, int dx, int dy, Pointf actor, Pointf contact, Pointf direction,
    const BattleFootworkPose* motion) const
{
    const auto dot = [](Pointf a, Pointf b) { return a.x * b.x + a.y * b.y; };
    auto relative = contact - actor;
    float depthRatio = 1;
    if (eye)
    {
        // Intersect the camera ray with the actual billboard, including the
        // fighter's lift and shake. Project the tangent onto the same plane.
        const auto ray = contact - *eye;
        const auto normal = forward();
        const float distance = dot(ray, normal);
        const float depth = dot(actor - *eye, normal);
        if (distance <= 0 || depth <= 0) return {};
        depthRatio = depth / distance;
        relative = *eye + ray * depthRatio - actor;
        direction = direction - ray * (dot(direction, normal) / distance);
    }
    const auto local = [&](Pointf p) -> SDL_FPoint {
        return {dot(p, right), (eye ? 0.f : p.y * .5f) - p.z};
    };
    auto hit = local(relative);
    auto tangent = local(direction);
    if (motion)
    {
        // Test against the original opaque runs in guard space. Most hits
        // are on the rigid upper body, for which this inverse is exact.
        const auto origin = motion->upper({});
        const auto unrotate = [&](float x, float y) {
            return FPoint{x * motion->cosine + y * motion->sine, y * motion->cosine - x * motion->sine};
        };
        hit = unrotate(hit.x - origin.x, hit.y - origin.y);
        tangent = unrotate(tangent.x, tangent.y);
    }
    auto shift = KysChess::fighterContactOffset(pose, runs, dx, dy, hit, tangent);
    if (motion && (shift.x || shift.y))
    {
        const auto point = motion->transform({hit.x + shift.x, hit.y + shift.y});
        const auto from = local(relative);
        shift = {point.x - from.x, point.y - from.y};
    }
    // Keep the effect at its own depth and scale when applying the correction.
    return (right * shift.x - Pointf{0, 0, shift.y}) * (1.f / depthRatio);
}

void BattleSceneRenderCommon::resolveContacts(std::span<const BattlePreparedActorSprite> actors,
    std::deque<BattleAttackEffect>& effects, BattleAirTearing& airTearing, BattleFighterProjection view)
{
    const auto offset = [&](int id, Pointf contact, Pointf direction) -> Pointf {
        const auto actor = std::ranges::find_if(actors, [=](const auto& a) { return a.unit->id == id && a.castsShadow; });
        if (actor == actors.end()) return {};
        const auto& tex = *actor->tex;
        const auto* pose = tex.fighterPose();
        if (!pose) return {};
        return view.contactOffset(*pose, tex.fighterRuns(), tex.dx, tex.dy, actor->position, contact, direction, actor->motion());
    };
    for (auto& effect : effects)
    {
        if (effect.WugongPhase != BattleVfxPhase::Impact || effect.ContactOffset || effect.TransferTrail) continue;
        effect.ContactOffset = offset(effect.TargetUnitId,
            effect.ImpactPosition + Pointf{0, 0, battleAttackHeight(effect)}, effect.RenderDirection);
    }
    for (auto& wave : airTearing.waves())
        if (!wave.displayPosition)
            wave.displayPosition = wave.position + offset(wave.targetUnitId, wave.position, wave.direction);
}

void BattleSceneRenderCommon::prepareActorSprites(
    std::pmr::vector<BattlePreparedActorSprite>& out,
    const KysChess::BiomeKitScenePlan& plan,
    const BattleSceneUnitStore& units,
    const std::unordered_map<int, int>& hurtFlashTimers,
    std::deque<BattleAttackEffect>& attackEffects,
    BattleAirTearing& airTearing,
    const BattleGroundSlam& groundSlams,
    const BattleAreaEffectSnapshot& areaEffects,
    bool isFormationPreview,
    bool battleEnded,
    BattleFighterProjection view)
{
    out.clear();
    out.reserve(units.runtimeUnits().size());
    const bool isPaper = view.eye.has_value();
    // Reuse the largest query within this draw. The arena only releases storage at frame end.
    std::pmr::vector<BattleFallenFootprint::WallBlock> blocks(out.get_allocator().resource());

    for (const auto& unit : units.runtimeUnits())
    {
        if (!unitVisibleInFog(units, unit.id, isFormationPreview)) continue;
        const auto& presentation = units.requirePresentation(unit.id);
        const auto facing = unit.spriteFacing();
        const int faceTowards = isPaper
            ? presentation.paperFacing.update(facing, view.forward(), view.right,
                unit.alive ? unit.animation.actType : -1, unit.animation.actFrame)
            : realTowardsToFaceTowards(facing);
        const bool isCorpse = !unit.alive && unit.feignedDeathFrames == 0;
        TextureWarpper* tex{};
        const BattleFallenPose* deadPose = nullptr;
        if (isCorpse && presentation.fightGroup)
        {
            const auto& pose = *presentation.fallenPose;
            if (auto* deadTex = presentation.fightGroup->deadSprite(pose.impact.headOnRight))
            {
                tex = deadTex;
                deadPose = &pose;
            }
        }
        if (!tex)
        {
            const int renderActType = unit.alive ? unit.animation.actType : -1;
            const int renderActFrame = unit.alive ? presentation.fightFrame(unit) : 0;
            const Pointf picFacing = isPaper
                ? BattleSceneRenderMath::realTowardsFromFaceTowards(faceTowards)
                : facing;
            tex = fightGroupTexture(
                presentation.fightGroup,
                BattleSceneRenderMath::calRenderUnitPic(
                    presentation.fightLayout,
                    picFacing,
                    renderActType,
                    renderActFrame));
        }
        if (!tex) continue;
        if (isPaper || deadPose || tex->fighterPose())
        {
            tex->load();
            if (!tex->getTexture()) continue;
        }

        Pointf sortPos = units.presentationPosition(unit.id);
        if (deadPose)
        {
            auto& cached = deadPose->placement;
            if (!cached || cached->paper != isPaper || (cached->center - sortPos).norm() > 0)
                cached = BattleFallenPose::Placement{sortPos, isPaper,
                    view.fallenWallOffset(plan, sortPos, *deadPose, tex->w, tex->h, tex->fighterRuns(), blocks)};
            sortPos += cached->offset;
        }
        Pointf pos = sortPos;
        if (!battleEnded && presentation.shake)
        {
            pos.x += BattleSceneRenderMath::unitShakeOffset(presentation.shake, unit.id);
        }

        out.push_back({
            .unit = &unit,
            .tex = tex,
            .position = pos,
            .sortPosition = sortPos,
            .color = calculateHurtFlashColor(hurtFlashTimers, unit.id, {255, 255, 255, 255}),
            .white = static_cast<std::uint8_t>(unit.feignedDeathFrames > 0 ? 255 : 0),
            .faceTowards = faceTowards,
            .roleInfoAnchorZ = isPaper ? presentation.paperRoleInfoAnchorZ : presentation.classicRoleInfoAnchorZ,
            .castsShadow = !isCorpse,
            .deadPose = deadPose,
        });
        const auto& motion = presentation.footwork;
        if (!isFormationPreview && !battleEnded && motion.weight > 0 && tex->fighterPose())
        {
            const bool facesRight = faceTowards == Towards_RightUp || faceTowards == Towards_RightDown;
            out.back().footwork = BattleFootworkPose::sample(motion, view.stepDirection(sortPos, facing),
                facesRight, *tex->fighterPose(), tex->fighterRuns(), tex->dx, tex->dy);
        }
    }
    resolveContacts(out, attackEffects, airTearing, view);
    prepareLights(units, attackEffects, groundSlams, areaEffects, isFormationPreview);
    if (fogOfWarActive())
        for (auto& actor : out)
            actor.color = fog_.spriteLight(isPaper ? actor.sortPosition : actor.position,
                actor.color, units.combatVisible(actor.unit->id));
}

void BattleSceneRenderCommon::drawGroundSlams(
    const BattleSceneUnitStore& units,
    const std::deque<BattleAttackEffect>& attackEffects,
    const BattleGroundSlam& groundSlams,
    bool isFormationPreview,
    const std::function<std::optional<Pointf>(Pointf)>& project,
    std::pmr::memory_resource* frameMemory) const
{
    BattleWaveRenderer waveRenderer(frameMemory);
    for (const auto& effect : attackEffects)
    {
        if (!effect.WugongVfx || effect.WugongPhase != BattleVfxPhase::Flight) continue;
        if (const auto shadow = battleProjectileShadow(effect))
        {
            if (effectVisibleInFog(units, effect, effect.Pos, isFormationPreview))
                drawBattleProjectileShadow(*shadow, project);
        }
        else if (KysChess::Battle::isBattleWave(effect.AttackForm)
            && effectVisibleInFog(units, effect, effect.Pos, isFormationPreview))
            waveRenderer.draw(effect, project);
    }
    for (const auto& wave : groundSlams.waves())
    {
        if (!visibleInFog(wave.position, isFormationPreview)
            && (wave.sourceUnitId < 0 || !unitVisibleInFog(units, wave.sourceUnitId, isFormationPreview))
            && (wave.targetUnitId < 0 || !unitVisibleInFog(units, wave.targetUnitId, isFormationPreview))) continue;
        drawBattleGroundSlam(wave, project);
    }
}

void BattleSceneRenderCommon::drawWugongEffects(
    const BattleSceneUnitStore& units,
    const BattleStatusVfx& statusVfx,
    const std::deque<BattleAttackEffect>& attackEffects,
    bool isFormationPreview,
    const BattleVfxProjector& project,
    std::pmr::memory_resource* frameMemory) const
{
    for (const auto& unit : units.runtimeUnits())
    {
        if (!unit.alive || !unitVisibleInFog(units, unit.id, isFormationPreview)) continue;
        const auto sprites = statusVfx.sprites(unit.id, frameMemory);
        if (sprites.empty()) continue;
        if (const auto projected = project(unit.motion.position, {1, 0}))
            drawBattleVfxSprites(sprites, projected->anchor, projected->scale);
    }
    for (const auto& effect : attackEffects)
    {
        if (effect.ReturnWind || !battleAttackUsesDirectionalSprite(effect)) continue;
        if (KysChess::Battle::isBattleWave(effect.AttackForm) && effect.WugongPhase == BattleVfxPhase::Flight) continue;
        Pointf position = effect.Pos;
        if (effect.FollowUnitId >= 0)
            position += units.requireRuntimeUnit(effect.FollowUnitId).motion.position;
        if (effectVisibleInFog(units, effect, position, isFormationPreview))
            drawBattleAttackEffect(effect, position, project);
    }
}

void BattleSceneRenderCommon::renderRefractedBattleScene(
    Texture* scene,
    std::span<const BattleAirTearingRing> rings,
    BattleAirTearingMesh& mesh,
    std::pmr::memory_resource* frameMemory,
    std::optional<Rect> sceneSource)
{
    auto* engine = Engine::getInstance();
    if (sceneSource)
        sceneSource = WorldRender::pixelRect(*sceneSource, scene->w, scene->h, engine->getUIWidth(), engine->getUIHeight());
    const auto blitSceneToMain = [&] {
        engine->setRenderMainTexture();
        engine->renderTexture(scene, sceneSource ? &*sceneSource : nullptr, nullptr);
    };
    if (rings.empty())
    {
        blitSceneToMain();
        return;
    }
    const FPoint canvas{float(engine->getUIWidth()), float(engine->getUIHeight())};
    if (!mesh.build(canvas, rings, frameMemory))
    {
        blitSceneToMain();
        return;
    }
    if (sceneSource)
    {
        int sceneW{}, sceneH{};
        Engine::getTextureSize(scene, sceneW, sceneH);
        if (sceneW > 0 && sceneH > 0)
        {
            const float u0 = float(sceneSource->x) / sceneW;
            const float v0 = float(sceneSource->y) / sceneH;
            const float uScale = float(sceneSource->w) / sceneW;
            const float vScale = float(sceneSource->h) / sceneH;
            for (auto& uv : mesh.uv)
            {
                uv.x = u0 + uv.x * uScale;
                uv.y = v0 + uv.y * vScale;
            }
        }
    }
    engine->setRenderMainTexture();
    engine->renderNormalizedTextureMesh(scene, mesh.destination, mesh.uv, mesh.indices);
    // Refraction lacks visual cues on flat ground; add two brief optical highlight arcs while keeping the center transparent.
    static const auto arcDirections = [] {
        std::array<std::array<FPoint, 21>, 2> directions;
        const std::array starts{-2.6f, .45f};
        for (std::size_t arc = 0; arc < starts.size(); ++arc)
            for (std::size_t i = 0; i < directions[arc].size(); ++i)
            {
                const float angle = starts[arc] + i * .065f;
                directions[arc][i] = {std::cos(angle), std::sin(angle)};
            }
        return directions;
    }();
    auto* renderer = engine->getRenderer();
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (const auto& ring : rings)
    {
        const auto alpha = static_cast<uint8_t>(std::clamp(ring.strength * 10.0f, 0.0f, 95.0f));
        if (alpha == 0) continue;
        SDL_SetRenderDrawColor(renderer, 225, 255, 250, alpha);
        for (const auto& directions : arcDirections)
        {
            auto points = directions;
            for (auto& point : points)
                point = {ring.center.x + point.x * ring.radius, ring.center.y + point.y * ring.radius};
            SDL_RenderLines(renderer, points.data(), static_cast<int>(points.size()));
        }
    }
}

namespace
{
constexpr int MinFloatingSize = 14;
constexpr int MaxFloatingSize = 26;

int floatingTextSize(int size)
{
    return std::clamp((size * 2 + 1) / 3, MinFloatingSize, MaxFloatingSize);
}
}

void BattleSceneRenderCommon::queueFloatingTextGlyphs(ScenePreloader::LoadQueue& loads, const std::string& skillNames)
{
    for (int size = MinFloatingSize; size <= MaxFloatingSize; ++size)
    {
        std::string text = "0123456789+-%!./×x()暴擊閃避格擋治療回復中毒流血灼燒眩暈護盾挪移處決！";
        if (size == floatingTextSize(36)) text += skillNames;
        loads.add("戰鬥文字", [size, text = Font::getInstance()->localize(text)](ScenePreloader::LoadQueue& queue) -> UiTask<void> {
            for (std::size_t offset{}; offset < text.size();)
            {
                co_await queue.checkpoint();
                offset = Font::getInstance()->warmNextGlyph(text, offset, size);
                queue.report(offset, text.size());
            }
        });
    }
}

void BattleSceneRenderCommon::drawBattleFloatingTexts(std::span<BattleFloatingTextDraw> labels)
{
    const auto* engine = Engine::getInstance();
    const UiSize canvas{engine->getUIWidth(), engine->getUIHeight()};
    std::stable_sort(labels.begin(), labels.end(), [](const auto& a, const auto& b) {
        return std::pair{a.size, a.effect->DamageAmount} < std::pair{b.size, b.effect->DamageAmount};
    });
    auto* font = Font::getInstance();
    for (const auto& label : labels)
    {
        if (label.anchor.x < -80 || label.anchor.x > canvas.w + 80
            || label.anchor.y < -80 || label.anchor.y > canvas.h + 80) continue;
        const auto& text = *label.effect;
        const int size = floatingTextSize(label.size);
        const int width = (size / 2) * Font::getTextDrawSize(text.Text);
        const auto rect = BattleSceneRenderMath::placeFloatingText(
            {static_cast<int>(label.anchor.x) - width / 2, static_cast<int>(label.anchor.y), width, size + 2}, canvas);
        const auto alpha = battleTextRenderAlpha(text);
        font->draw(text.Text, size, rect.x + 1, rect.y + 1, {12, 17, 26, 255}, alpha);
        font->draw(text.Text, size, rect.x, rect.y, text.color, alpha);
    }
}

std::optional<BattleRoleEchoRenderState> BattleSceneRenderCommon::roleEchoRenderState(
    const BattleSceneUnitStore& units,
    const BattleRoleEchoEffect& effect)
{
    assert(effect.SourceUnitId >= 0);

    const auto& source = units.requireRuntimeUnit(effect.SourceUnitId);
    if (!source.alive)
    {
        return std::nullopt;
    }
    if (effect.FixedOrigin) return BattleRoleEchoRenderState{&source, *effect.FixedOrigin, effect.Facing};
    const auto& target = units.requireRuntimeUnit(effect.TargetUnitId);
    auto facing = target.motion.position - source.motion.position;
    if (facing.norm() <= 0.01)
    {
        facing = source.motion.facing;
    }
    facing.z = 0.0f;
    facing.normTo(1.0f);

    Pointf offset{ -facing.y, facing.x, 0.0f };
    if ((effect.SourceUnitId & 1) != 0)
    {
        offset.x = -offset.x;
        offset.y = -offset.y;
    }
    offset.normTo(effect.Offset);
    return BattleRoleEchoRenderState{
        &source,
        source.motion.position + offset,
        facing,
    };
}

TextureWarpper* BattleSceneRenderCommon::fightGroupTexture(TextureGroup* group, int index)
{
    if (!group || index < 0 || index >= group->getTextureCount()) return nullptr;
    return group->group_[index];
}

BattleFightLayout BattleSceneRenderCommon::readBattleFightLayout(TextureGroup* group)
{
    BattleFightLayout layout;
    if (!group) return layout;
    const auto frameText = group->getFileContent("fightframe.txt");
    const auto frames = FileUtil::findIntegers(frameText);
    for (int index = 0; index < static_cast<int>(frames.size()) / 2; ++index)
    {
        layout.counts.at(frames[index * 2]) = frames[index * 2 + 1];
    }
    layout.readIdleStyle(group->getFileContent("idle-style.txt"));
    return layout;
}

double BattleSceneRenderCommon::renderGroundY(const Pointf& position)
{
    return position.y / 2.0 - position.z;
}

Color BattleSceneRenderCommon::calculateHurtFlashColor(
    const std::unordered_map<int, int>& hurtFlashTimers,
    int unitId,
    const Color& baseColor)
{
    auto it = hurtFlashTimers.find(unitId);
    const int timer = it != hurtFlashTimers.end() ? it->second : 0;
    return BattleSceneRenderMath::hurtFlashColor(timer, baseColor);
}
