#include "BattleVfxRenderer.h"
#include "BattleAtmosphere.h"
#include "BattleSceneRenderCommon.h"
#include "Engine.h"
#include "TextureManager.h"
#include "ChessVfxIds.h"
#include "BattleGroundSlam.h"
#include "BattlePresentationEffects.h"
#include "Camera.h"

#include <boost/container/static_vector.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace
{
void drawAdditiveTextureMesh(Texture* texture, std::span<const FPoint> destination,
    std::span<const FPoint> source, std::span<const Color> colors, std::span<const int> indices,
    std::vector<int>& litIndices)
{
    BattleSceneRenderMath::collectLitTriangles(colors, indices, litIndices);
    if (litIndices.empty()) return;
    SDL_BlendMode previousBlend{};
    SDL_GetTextureBlendMode(texture, &previousBlend);
    // SDL geometry rendering already uses vertex colors, so texture color and alpha modulation are unnecessary.
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_ADD);
    Engine::getInstance()->renderTextureMesh(texture, destination, source, colors, litIndices);
    SDL_SetTextureBlendMode(texture, previousBlend);
}

void drawBattleVfxSpriteTexture(TextureWarpper* texture, Pointf clipScale, float clipAlpha, Pointf anchor, float scale,
    float angle, float reveal, float alpha);

void drawBattleWugongSprite(const TextureGroup& group, const BattleVfxProfile& profile, BattleVfxPhase phase,
    int frame, int duration, Pointf anchor, float scale, float angle, float reveal, float alpha, bool piercing);

// Keep the small loose fragments in one geometry submission per ribbon.
template<int Capacity>
struct Flecks
{
    boost::container::static_vector<SDL_Vertex, Capacity * 4> vertices;
    static constexpr auto indices = [] {
        std::array<int, Capacity * 6> result{};
        for (int i = 0; i < Capacity; ++i)
            for (int j = 0; j < 6; ++j)
                result[6 * i + j] = 4 * i + std::array{0, 1, 2, 0, 2, 3}[j];
        return result;
    }();

    void add(Pointf center, float angle, float length, float width, Color color, float alpha)
    {
        const Pointf axis{std::cos(angle), std::sin(angle)};
        const Pointf normal{-axis.y, axis.x};
        for (const auto p : {center + axis * length, center + normal * width,
                             center - axis * length, center - normal * width})
            vertices.push_back({{p.x, p.y}, {color.r / 255.f, color.g / 255.f, color.b / 255.f, alpha}, {}});
    }

    void draw() const
    {
        if (!vertices.empty()) Engine::getInstance()->renderColoredMesh({vertices.data(), vertices.size()},
            std::span(indices).first(vertices.size() / 4 * 6));
    }
};

void drawChainFlecks(const BattleAttackEffect& effect, const BattleSceneRenderMath::ConductionMesh& mesh,
    float width, float alpha)
{
    const bool jade = effect.VisualEffectId == KysChess::VFX_JADE_FLUTE;
    if (!jade && effect.VisualEffectId != KysChess::VFX_DARK_ICE_PALM) return;
    const auto a = mesh.destination[0], b = mesh.destination[1];
    const Pointf start{(a.x + b.x) / 2, (a.y + b.y) / 2};
    const auto span = mesh.tip.anchor - start;
    const auto normal = Pointf{-span.y, span.x}.normXYTo(1);
    const float scale = mesh.tip.scale * std::min(1.f, span.norm() / 75);
    const float fade = battleLinkFade(effect);
    // The painted motion covers 260 ms of drift per native hop.
    const float time = effect.Frame * (.26f / KysChess::Battle::BattleChainTravelFrames);
    Flecks<10> flecks;
    for (int i = 0; i < 10; ++i)
    {
        const float t = std::fmod(i * .618f + time * (jade ? 1.6f : .7f), 1.f);
        const float size = std::sin(std::numbers::pi_v<float> * t) * scale;
        const float side = i % 2 ? 1.f : -1.f;
        const float offset = side * size * (width * .28f + 24 * fade + 9 * std::sin(time * 9 + i));
        const float roll = jade ? std::sin(7 * t + i) + time * 4 : side * .52f + fade * 2;
        const Color color = jade ? (i % 2 ? Color{155, 236, 118} : Color{50, 197, 134}) : Color{193, 250, 255};
        flecks.add(start + span * t + normal * offset, mesh.tip.angle + roll, 7 * size,
            size * (jade ? 2 + std::cos(time * 14 + i) : 1.6f), color, alpha);
    }
    flecks.draw();
}

}

void drawBattleConduction(const BattleAttackEffect& effect, const BattleVfxProjector& project,
    BattleVfxTextureScale textures)
{
    const auto alpha = battleAttackRenderAlpha(effect);
    if (!alpha) return;
    const auto& profile = effect.WugongVfx;
    if (!profile) return;
    const auto frameTexture = [&](const auto& clip) {
        auto* texture = TextureManager::getInstance()->getTexture(battleVfxGroupPath(profile->id),
            clip.start + effect.Frame % clip.count);
        return texture && textures == BattleVfxTextureScale::Game ? texture->atGameScale() : texture;
    };
    const auto& clip = profile->link ? *profile->link : profile->flight;
    auto* texture = frameTexture(clip);
    if (!texture) return;
    texture->load();
    if (!texture->getTexture()) return;
    const auto path = battleConductionPath(effect);
    if (path.head <= path.tail) return;
    const bool material = hasBattleChainBurst(effect);
    const float width = (effect.UltimateCast || material ? 28.f : 23.f) * clip.scale.y
        * (1 - (material ? .56f : .45f) * battleLinkFade(effect));
    BattleSceneRenderMath::ConductionMesh mesh;
    const auto src = texture->sourceRect();
    if (!mesh.build(path, project, texture->sourceOrigin(), {float(src.w), float(src.h)},
        width, alpha * std::clamp(clip.alpha, 0.f, 1.f))) return;
    Engine::getInstance()->renderTextureMesh(texture->getTexture(), mesh.destination, mesh.source,
        mesh.colors, mesh.indices);
    if (material) drawChainFlecks(effect, mesh, width, alpha / 255.f);

    if (!profile->spark) return;
    const auto& spark = *profile->spark;
    // Transfer the head to the next hop as it leaves the previous target.
    if (!effect.ImpactFrames && !effect.HasLaunchPose && path.head < .25f) return;
    const float burst = material ? (effect.ImpactFrames ? 1.f - battleConductionAfterglow(effect) / 3.f : .81f)
                                 : (effect.ImpactFrames ? 1.f - path.tail : .70f);
    if (burst <= 0) return;
    const float scale = mesh.tip.scale * burst * (effect.UltimateCast ? 1.15f : 1.f);
    const float angle = profile->sparkTurns
        ? *profile->sparkTurns * 2 * std::numbers::pi_v<float> * path.head : mesh.tip.angle;
    drawBattleVfxSpriteTexture(frameTexture(spark), spark.scale, spark.alpha, mesh.tip.anchor,
        scale, angle, 1, alpha / 255.f);
}

namespace
{
void drawSunCrest(Pointf p, float size, float alpha)
{
    constexpr int steps = 24;
    constexpr float tau = 2 * std::numbers::pi_v<float>;
    std::array<SDL_Vertex, 5 * (steps + 1)> vertices;
    std::array<int, 5 * steps * 3> indices;
    int v{}, n{};
    const auto disc = [&](float offset, float r, SDL_FColor color, bool halo = false) {
        const int base = v;
        const float x = p.x - offset * size, y = p.y - offset * size * .5f;
        color.a *= alpha;
        vertices[v++] = {{x, y}, color, {}};
        if (halo) color.a = 0;
        for (int i = 0; i < steps; ++i)
        {
            const float angle = tau * i / steps;
            vertices[v++] = {{x + size * r * std::cos(angle), y + size * r * std::sin(angle)}, color, {}};
            indices[n++] = base;
            indices[n++] = base + 1 + i;
            indices[n++] = base + 1 + (i + 1) % steps;
        }
    };
    disc(0, 4.6f, {1, .33f, .05f, .65f}, true);
    disc(0, 1.02f, {1, .87f, .45f, 1});
    disc(0, .91f, {.64f, .21f, .07f, 1});
    disc(.18f, .78f, {1, .52f, .12f, 1});
    disc(.26f, .62f, {1, .98f, .83f, 1});
    Engine::getInstance()->renderColoredMesh(vertices, indices);
}

void drawTransferTrail(const BattleAttackEffect& effect, const BattleVfxProjector& project)
{
    const auto& profile = *effect.WugongVfx;
    const auto& link = *profile.link;
    const auto& spark = *profile.spark;
    const auto path = battleTransferPath(effect);
    const float widthScale = path.inheritance ? 1.3f : 1.f;
    const float alpha = path.alpha;
    if (alpha <= 0) return;
    const auto group = battleVfxGroupPath(profile.id);
    auto* textures = TextureManager::getInstance();
    auto* texture = textures->getTexture(group, link.start + effect.Frame % link.count);
    if (!texture) return;
    texture->load();
    if (!texture->getTexture()) return;
    const auto src = texture->sourceRect();
    BattleSceneRenderMath::ConductionMesh trail;
    const auto sample = [&](float u) {
        return project(path.at(u), {1, 0});
    };
    if (!trail.buildRibbon(sample, texture->sourceOrigin(), {float(src.w), float(src.h)},
        28 * link.scale.y * widthScale, 255 * alpha * std::clamp(link.alpha, 0.f, 1.f), {.curved = true})) return;
    Engine::getInstance()->renderTextureMesh(texture->getTexture(), trail.destination, trail.source,
        trail.colors, trail.indices);
    drawBattleVfxSpriteTexture(textures->getTexture(group, spark.start + effect.Frame % spark.count),
        {spark.scale.x * widthScale, spark.scale.y * widthScale}, spark.alpha, trail.tip.anchor, trail.tip.scale, 0, 1, alpha);
}

void drawRingDetails(const BattleAttackEffect& effect, BattleWaveSample wave, Pointf origin,
    float radius, float alpha, const std::function<std::optional<Pointf>(Pointf)>& project)
{
    using namespace KysChess;
    const auto center = project(origin), up = project(origin + Pointf{0, 0, 32});
    if (!center || !up) return;
    const float scale = (*up - *center).norm() / 32;
    const int id = effect.VisualEffectId;
    const bool ink = id == VFX_TAI_CHI, sun = id == VFX_NINE_SUNS, dust = id == VFX_LION_ROAR;
    const bool sixYang = id == VFX_SIX_YANG_PALM, beiming = id == VFX_BEIMING;
    const bool petals = id == VFX_DIVINE_LIGHT || id == VFX_WANDERING;
    constexpr int maxFlecks = 190;
    // Distribute seeds around the ring once, independently of the simulation RNG.
    static const auto seeds = [] {
        struct Seed { Pointf axis; float angle, spread, size, lift; };
        std::array<Seed, maxFlecks> result{};
        for (int i = 0; i < maxFlecks; ++i)
        {
            const float a = i * 2.39996f;
            result[i] = {{std::cos(a), std::sin(a)}, a, std::sin(87.f * i),
                1 + .8f * std::sin(45.f * i), 15 + 26 * std::cos(51.f * i)};
        }
        return result;
    }();
    const bool bamboo = id == VFX_YUE_SWORD;
    const int count = ink ? maxFlecks : sun ? 46 : (sixYang || beiming) ? 32 : dust ? 28 : id == VFX_DIVINE_LIGHT ? 25 : 18;
    const float length = bamboo ? 5.f : petals ? 3.6f : (ink || sun || dust || sixYang || beiming) ? 2.f : 1.f;
    const float width = petals ? 1.7f : dust ? .74f : 1.f;
    const auto baseColor = battleAttackLightColor(effect);
    Flecks<maxFlecks> flecks;
    const float t = wave.progress;
    for (int i = 0; i < count; ++i)
    {
        const auto& seed = seeds[i];
        const float age = std::fmod(t * 3.2f + i * .618f, 1.f);
        const float drift = ink ? 67 + 31 * seed.spread : sun ? 45 + 23 * seed.spread
            : dust ? 20 : 32 + 24 * seed.spread;
        const float r = radius - age * drift;
        if (r < 20) continue;
        const float pulse = std::sin(std::numbers::pi_v<float> * age);
        const float lift = ink ? pulse * seed.lift
            : sun ? age * (20 + 15 * std::sin(float(i))) : (dust ? 5 : 22) * pulse;
        const auto p = project(origin + seed.axis * r + Pointf{0, 0, lift});
        if (!p) continue;
        const float size = scale * pulse * seed.size;
        Color color = baseColor;
        if (ink && i % 2) color = {14, 28, 52};
        else if ((ink || sun) && i % 3 == 0) color = {255, 246, 200};
        else if (sixYang) color = i % 2 ? Color{118, 240, 255} : Color{255, 206, 112};
        else if (beiming) color = i % 3 == 0 ? Color{255, 248, 208} : Color{116, 246, 242};
        else if (dust) color = {234, 210, 164};
        else if (petals) color = id == VFX_DIVINE_LIGHT ? Color{255, 180, 196} : Color{161, 255, 227};
        const float roll = sun ? 1.32f + .55f * std::sin(i + age) : seed.angle + 1.57f + (dust ? 0 : age * 4);
        flecks.add(*p, roll, size * length, size * width, color, alpha * (dust ? .63f : 1.f));
    }
    flecks.draw();
    if (sun)
    {
        const float a = wave.sunAngle();
        const auto p = project(origin + Pointf{radius * std::cos(a), radius * std::sin(a)});
        const float beat = .5f + .5f * std::cos(18 * std::numbers::pi_v<float> * t);
        if (p) drawSunCrest(*p, scale * std::min(1.f, radius / 115) * (9 + 2.8f * beat * beat), alpha);
    }
}
}

void BattleWaveRenderer::draw(const BattleAttackEffect& effect,
    const std::function<std::optional<Pointf>(Pointf)>& project, float widthScale, std::optional<float> pulseAge)
{
    using namespace KysChess::Battle;
    if (!effect.WugongVfx || !isBattleWave(effect.AttackForm) || effect.WugongPhase != BattleVfxPhase::Flight) return;
    const float radius = (effect.Pos - effect.TravelOrigin).norm();
    const bool ownWave = effect.WugongVfx->wave.has_value();
    const BattleVfxClip clip = ownWave ? *effect.WugongVfx->wave : battleCommonVfxClip(BattleCommonVfx::DefaultWave);
    if (clip.count <= 0 || clip.alpha <= 0.0f) return;
    const bool ring = effect.AttackForm == BattleAttackForm::Ring;
    const auto wave = battleWaveSample(effect, clip, radius, pulseAge);
    const bool painted = ring && effect.WugongVfx->ring;
    const float envelope = pulseAge ? std::min(1.f, (1 - *pulseAge) * 1.6f)
        : painted ? std::min({1.f, wave.progress * 9, (1 - wave.progress) * 9}) : 1.f;
    const auto waveAlpha = static_cast<uint8_t>(std::round((painted || pulseAge ? effect.Tint.a : battleAttackRenderAlpha(effect))
        * envelope * std::clamp(clip.alpha, 0.0f, 1.0f)));
    if (waveAlpha == 0) return;
    auto* textures = TextureManager::getInstance();
    const int frameIndex = clip.start + wave.frame;
    auto* texture = ownWave ? textures->getTexture(battleVfxGroupPath(effect.WugongVfx->id), frameIndex)
                            : textures->getTexture(BattleCommonVfxGroup, frameIndex);
    if (!texture) return;
    if (scale_ == BattleVfxTextureScale::Game) texture = texture->atGameScale();
    texture->load();
    if (!texture->getTexture()) return;
    // The ribbon texture's bright ridge sits at u=0.5; the world mesh center matches the authoritative arc wavefront.
    constexpr int Columns = 4;
    constexpr int RingRows = 96;
    // A volley can detonate dozens of small seals together. Subsample the
    // same circle for pulses, keeping chord error below 0.35 world units.
    const int stride = ring && pulseAge ? (radius <= 72 ? 3 : radius <= 160 ? 2 : 1) : 1;
    const int rows = ring ? RingRows / stride : 24;
    static constexpr auto indices = [] {
        std::array<int, RingRows * Columns * 6> result{};
        BattleSceneRenderMath::writeGridIndices(Columns, RingRows, result);
        return result;
    }();
    static const auto ringDirections = [] {
        std::array<Pointf, RingRows + 1> directions;
        for (int row = 0; row <= RingRows; ++row)
            directions[row] = battleWaveFrontDirection(BattleAttackForm::Ring, {}, float(row) / RingRows, 0);
        return directions;
    }();
    const auto src = texture->sourceRect();
    std::array<float, Columns + 1> radii, sourceX;
    for (int column = 0; column <= Columns; ++column)
    {
        const float u = float(column) / Columns;
        radii[column] = std::max(0.0f, radius + (u - .5f) * wave.width * widthScale);
        // Give the painted crest more pixels while keeping its center on the collision radius.
        const float sample = column == 1 ? .36f : column == 3 ? .64f : u;
        sourceX[column] = src.x + sample * src.w;
    }
    const int vertexCount = (rows + 1) * (Columns + 1);
    destination_.resize(vertexCount);
    source_.resize(vertexCount);
    const auto origin = effect.TravelOrigin + Pointf{0, 0, 2};
    // Rotate the geometry so UVs stay continuous across the texture seam in either direction.
    const float c = std::cos(wave.rotation), s = std::sin(wave.rotation);
    // A straight ribbon wrapped around an instant hit would look like a target
    // outline. Taper the two strokes at the seam without moving the contact ridge.
    const bool taper = ring && pulseAge && !painted;
    for (int row = 0; row <= rows; ++row)
    {
        const float v = float(row) / rows;
        const auto d = ringDirections[row * stride];
        const auto direction = ring ? Pointf{c * d.x - s * d.y, s * d.x + c * d.y}
            : battleWaveFrontDirection(effect.AttackForm, effect.RenderDirection, v, effect.FanSlope);
        const float width = .1f + 1.24f * d.y * d.y;
        const float sourceY = src.y + v * src.h;
        for (int column = 0; column <= Columns; ++column)
        {
            const float radial = taper ? std::max(0.f, radius + (radii[column] - radius) * width) : radii[column];
            const auto point = project(origin + Pointf{direction.x * radial, direction.y * radial});
            if (!point) return;
            const int index = row * (Columns + 1) + column;
            destination_[index] = {point->x, point->y};
            source_[index] = {sourceX[column], sourceY};
        }
    }
    const auto indexCount = static_cast<std::size_t>(rows * Columns * 6);
    Color tint = pulseAge && !ownWave ? effect.Tint : Color{255, 255, 255};
    tint.a = waveAlpha;
    Engine::getInstance()->renderTextureMesh(texture->getTexture(), destination_, source_,
        tint, std::span{indices}.first(indexCount));
    if (painted) drawRingDetails(effect, wave, origin, radius, waveAlpha / 255.f, project);
}

BattleSynergyVfx::BattleSynergyVfx(std::pmr::memory_resource* memory, Project project, Depth depth, Pointf right)
    : project_(std::move(project)), depth_(std::move(depth)), right_(right),
      quads_(memory), vertices_(memory), indices_(memory)
{
}

void BattleSynergyVfx::prepare(const BattleSceneRenderCommon& common, const BattleSceneUnitStore& units,
    const BattleStatusVfx& status, const std::deque<BattleAttackEffect>& attacks, bool preview)
{
    for (const auto& unit : units.runtimeUnits())
    {
        const auto* ice = status.frost(unit.id);
        if (!ice) continue;
        const auto origin = ice->released < 0 ? units.presentationPosition(unit.id) : ice->origin;
        if (ice->released < 0 ? common.unitVisibleInFog(units, unit.id, preview) : common.visibleInFog(origin, preview))
            frost(*ice, origin);
    }
    for (const auto& attack : attacks)
    {
        if (attack.ReturnWind && common.effectVisibleInFog(units, attack, attack.Pos, preview))
            wind(attack);
        if (attack.SwordCue != BattleSwordCue::None && common.visibleInFog(attack.Pos, preview))
            sword(attack);
    }
    std::ranges::stable_sort(quads_, {}, &Quad::depth);
}

void BattleSynergyVfx::drawThrough(float depth)
{
    auto* engine = Engine::getInstance();
    while (next_ < quads_.size() && quads_[next_].depth <= depth)
    {
        const auto texture = quads_[next_].texture;
        vertices_.clear();
        indices_.clear();
        do
        {
            const auto& quad = quads_[next_++];
            const int base = static_cast<int>(vertices_.size());
            vertices_.insert(vertices_.end(), quad.vertices.begin(), quad.vertices.end());
            for (int i : {0, 1, 2, 0, 2, 3}) indices_.push_back(base + i);
        } while (next_ < quads_.size() && quads_[next_].depth <= depth && quads_[next_].texture == texture);
        if (texture) engine->renderTexturedGeometry(texture, vertices_, indices_);
        else engine->renderColoredMesh(vertices_, indices_);
    }
}

void BattleSynergyVfx::stroke(std::span<const Sample> path, SDL_FColor color)
{
    // Share projected cross sections so adjacent translucent segments meet without bright seams.
    auto here = project_(path.front().point);
    auto prev = here;
    std::array<SDL_Vertex, 3> last{};
    for (size_t i = 0; i < path.size(); ++i)
    {
        const auto next = i + 1 == path.size() ? here : project_(path[i + 1].point);
        if (!here || !next) return;
        auto normal = Pointf{prev->y - next->y, next->x - prev->x};
        normal.normTo(path[i].width * here->z);
        std::array<SDL_Vertex, 3> row;
        for (int j = 0; j < 3; ++j)
        {
            const auto p = *here + normal * (j - 1);
            row[j] = {{p.x, p.y}, {color.r, color.g, color.b, j == 1 ? path[i].alpha : 0.f}, {}};
        }
        if (i)
        {
            auto foot = (path[i - 1].point + path[i].point) * .5f;
            foot.z = 0;
            for (int j : {0, 1})
                quads_.push_back({depth_(foot), nullptr, {last[j], last[j + 1], row[j + 1], row[j]}});
        }
        last = row;
        prev = here;
        here = next;
    }
}

Pointf BattleSynergyVfx::towardCamera() const
{
    const Pointf axis{-right_.y, right_.x};
    return depth_(axis) < 0 ? -axis : axis;
}

void BattleSynergyVfx::frost(const BattleFrost& ice, Pointf origin)
{
    auto* cluster = TextureManager::getInstance()->getTexture(BattleSynergyVfxGroup, 0);
    if (!cluster) return;
    cluster->load();
    auto* texture = cluster->getTexture();
    if (!texture) return;
    const auto src = cluster->sourceRect();
    const float u0 = float(src.x) / texture->w, u1 = float(src.x + src.w) / texture->w;
    const float v0 = float(src.y) / texture->h, v1 = float(src.y + src.h) / texture->h;
    const auto nearAxis = towardCamera();
    const auto saturate = [](float t) { return std::clamp(t, 0.f, 1.f); };
    const float age = float(ice.age + 1);
    const float release = float(std::max(0, ice.released));
    const float fade = saturate(release / (ice.shattered ? 9.f : BattleFrost::MeltFrames));
    const float growth = saturate(age / 9);
    const float open = 1 - (1 - growth) * (1 - growth);

    // A soft patch of rime holds the bases together. It stays underneath the feet.
    std::array<Sample, 9> base;
    for (int i = 0; i <= 8; ++i)
    {
        const float x = (i - 4) * .25f;
        base[i] = {origin + right_ * (x * 44 * open) - nearAxis, 17 * open,
            .55f * (1 - x * x) * (1 - fade) * open};
    }
    stroke(base, {.36f, .86f, 1.f, 1.f});

    // Uneven shoulders behind the figure, with low outcrops on the camera side.
    struct Cluster { float x, y, height, width, delay; };
    constexpr Cluster clusters[]{{-21, -10, 43, 36, 0}, {12, -19, 31, 27, 3},
        {27, -3, 36, 28, 1}, {-26, 10, 19, 24, 3}, {13, 17, 14, 21, 5}};
    for (const auto& c : clusters)
    {
        const float t = saturate((age - c.delay) / 9);
        const float rise = 1 - (1 - t) * (1 - t) * (1 - t);
        const float collapse = ice.shattered ? saturate((release - c.delay * .4f) / 7) : fade;
        const float size = rise * (1 - collapse);
        if (size <= 0) continue;
        const float kick = ice.shattered ? collapse * 12 : 0;
        const float side = c.x < 0 ? -1.f : 1.f;
        const auto foot = origin + right_ * (c.x + side * kick) + nearAxis * c.y;
        const auto p = project_(foot);
        if (!p) continue;
        const float width = c.width * p->z * (.35f + .65f * size);
        const float height = c.height * p->z * size;
        const float tip = p->x + side * kick * p->z;
        const float left = side < 0 ? u0 : u1, right = side < 0 ? u1 : u0;
        const SDL_FColor tint{1, 1, 1, (.92f + .08f * (1 - growth)) * (1 - fade * fade) * rise};
        const float y = p->y + height * .09f;
        quads_.push_back({depth_(foot), texture, {{
            {{tip - width / 2, y - height}, tint, {left, v0}},
            {{tip + width / 2, y - height}, tint, {right, v0}},
            {{p->x + width / 2, y}, tint, {right, v1}},
            {{p->x - width / 2, y}, tint, {left, v1}}}}});
    }
    if (!ice.shattered) return;

    // Short ballistic chips separate from the bases, then fall and disappear.
    for (int i = 0; i < 8; ++i)
    {
        const float t = saturate((release - i % 3) / (13 + i % 4));
        if (t <= 0 || t >= 1) continue;
        const float a = i * 2.4f;
        const Pointf radial{std::cos(a), std::sin(a)};
        const auto foot = origin + radial * (19 + t * (17 + i * 3));
        const auto center = foot + Pointf{0, 0, (1 - t) * (9 + t * (50 + (i % 3) * 19))};
        const auto p = project_(center);
        if (!p) continue;
        const float angle = a + t * (i % 2 ? -3.f : 3.f);
        const auto axis = Pointf{std::cos(angle), std::sin(angle)} * (p->z * (7 + i % 3) * (1 - t * t));
        const auto edge = Pointf{-axis.y, axis.x} * (.32f + .08f * (i % 3));
        // Sample the painted spire so the fragments retain the parent's facets.
        const auto vertex = [&](Pointf offset, float u, float v) -> SDL_Vertex {
            return {{p->x + offset.x, p->y + offset.y}, {1, 1, 1, 1 - t * t},
                {std::lerp(u0, u1, u), std::lerp(v0, v1, v)}};
        };
        quads_.push_back({depth_(foot), texture, {
            vertex(axis, .12f, .04f), vertex(edge, .47f, .40f),
            vertex(-axis * .67f, .49f, .68f), vertex(-edge * .8f, .26f, .47f)}});
    }
    if (!ice.spreadRadius) return;
    const float t = saturate(release / BattleFrost::BreakFrames);
    const float travel = 1 - (1 - t) * (1 - t);
    const float radius = std::lerp(20.f, ice.spreadRadius, travel);
    // A few uneven fronts follow the gameplay radius and feather out across the ground.
    for (int i = 0; i < 4; ++i)
    {
        std::array<Sample, 25> arc;
        for (int j = 0; j <= 24; ++j)
        {
            const float f = j / 24.f;
            const float a = i * std::numbers::pi_v<float> / 2 + f * 1.82f + .26f * t;
            const float taper = 4 * f * (1 - f);
            const auto p = origin + Pointf{std::cos(a), std::sin(a)} * (radius - (4 + 6 * std::sin(i + f * 5)) * (1 - t));
            const float alpha = .59f * taper * saturate(release / 4) * (1 - t * t);
            arc[j] = {p, (5 + 10 * t) * (.5f + .5f * taper), alpha};
        }
        stroke(arc, {.42f, .87f, 1, 1});
        for (auto& sample : arc)
        {
            sample.width *= .24f;
            sample.alpha *= .71f;
        }
        stroke(arc, {.88f, .99f, 1, 1});
    }
}

void BattleSynergyVfx::sword(const BattleAttackEffect& effect)
{
    constexpr SDL_FColor jade{.29f, .95f, .67f, 1}, ivory{1, 1, .86f, 1};
    constexpr SDL_FColor gold{1, .76f, .34f, 1}, steel{.74f, .93f, 1, 1};
    const float t = float(effect.Frame) / effect.TotalFrame;
    const float fade = std::min(1.f, (1 - t) * 3);
    const auto origin = effect.Pos;
    const Pointf up{0, 0, 1};
    const auto line = [&](Pointf from, Pointf to, float width, SDL_FColor color, float alpha)
    {
        stroke(std::array{Sample{from, width, alpha}, Sample{to, width, alpha}}, color);
    };
    const auto leaf = [&](Pointf p, float angle, float length)
    {
        const auto axis = right_ * std::cos(angle) + up * std::sin(angle);
        const auto bend = up * std::cos(angle) - right_ * std::sin(angle);
        const auto mid = p + bend * (length * .10f);
        stroke(std::array{Sample{p - axis * (.5f * length), .2f, fade},
            Sample{mid, length * .21f, fade}, Sample{p + axis * (.5f * length), .2f, fade}}, jade);
        line(mid - axis * (.41f * length), mid + axis * (.35f * length), 1.4f, ivory, fade);
    };
    const auto blade = [&](Pointf p, Pointf shaft, Pointf cross, bool curved)
    {
        const auto tip = p + shaft * 36 + cross * (curved ? 10 : 0);
        const auto mid = p + shaft * 21;
        stroke(std::array{Sample{p, 4, fade}, Sample{mid, curved ? 7.f : 4.f, fade}, Sample{tip, .2f, fade}}, steel);
        line(p, mid, 1.7f, ivory, fade);
        line(mid, tip, 1.7f, ivory, fade);
        line(p - cross * 8, p + cross * 8, 3, gold, fade);
        line(p, p - shaft * 11, 3, gold, fade);
    };
    if (effect.SwordCue == BattleSwordCue::Parry)
    {
        // Meet the projectile just outside the impact flash. Keep melee parries centered.
        auto incoming = effect.RenderDirection;
        incoming.normXYTo(1);
        const float across = incoming.x * right_.x + incoming.y * right_.y;
        const auto center = origin + towardCamera() * 10 + up * BattleChainHeight - right_ * (32 * across);
        const float angle = .76f + .22f * std::sin(t * std::numbers::pi_v<float>);
        for (float side : {-1.f, 1.f})
        {
            const auto axis = up * std::cos(angle) + right_ * (side * std::sin(angle));
            const auto guard = right_ * std::cos(angle) - up * (side * std::sin(angle));
            blade(center - axis * 15 - right_ * (side * 21 * t * t), axis * 1.3f, guard, false);
        }
        for (int i = 0; i < 8; ++i)
        {
            const float a = i * std::numbers::pi_v<float> / 4;
            const auto ray = right_ * std::cos(a) + up * std::sin(a);
            const auto start = center + ray * (t * (40 - 13 * t));
            line(start, start + ray * ((i % 2 ? 7 : 17) * (1 - t)), 2.8f, gold, 1 - t);
        }
        return;
    }
    if (effect.SwordCue == BattleSwordCue::Intercept)
    {
        const auto p = origin + up * BattleQiHeight;
        const auto cut = right_ * 18 + up * 15;
        line(p - cut, p + cut, 3 * (1 - t), ivory, 1 - t);
        for (int i = 0; i < 5; ++i)
        {
            const auto axis = right_ * std::cos(i * 2.4f) + up * std::sin(i * 2.4f);
            line(p + axis * (21 * t), p + axis * (21 * t + 6), 1.8f, gold, 1 - t);
        }
        return;
    }
    if (effect.SwordCue == BattleSwordCue::Miss)
    {
        leaf(origin + right_ * (54 * t - 27) + up * (62 - 21 * t), .7f - 2 * t, 27);
        return;
    }
    if (effect.SwordCue != BattleSwordCue::Disarm)
    {
        const bool home = effect.SwordCue == BattleSwordCue::FallingLeaf;
        const float radius = home ? 33 : 17 + 22 * t;
        for (int i = 0; i < 4; ++i)
        {
            const auto point = [&](int k) {
                const float a = k * std::numbers::pi_v<float> * .5f;
                return origin + Pointf{std::cos(a) * radius, std::sin(a) * radius, 2};
            };
            line(point(i), point(i + 1), 2.4f, gold, home ? .84f : 1 - t);
            line(origin + (point(i) - origin) * .72f, origin + (point(i + 1) - origin) * .72f,
                2, jade, home ? .95f : 1 - t);
        }
        if (home)
            leaf(origin + up * (104 - 59 * t) + right_ * (16 * std::sin(t * 5)), .82f * std::sin(t * 8), 30);
        else
            for (int i = 0; i < 5; ++i)
            {
                const float a = i * 2.4f + t;
                leaf(origin + right_ * (radius * std::cos(a)) + up * (28 + 25 * std::sin(a) + 31 * t), a, 16);
            }
        return;
    }

    // Toss the silhouette sideways so the weapon stays clear of the fighter's face.
    const float side = effect.TargetUnitId % 2 ? -1.f : 1.f;
    const float angle = side * (.4f + 4.5f * t);
    const auto shaft = up * std::cos(angle) + right_ * std::sin(angle);
    const auto cross = right_ * std::cos(angle) - up * std::sin(angle);
    const auto p = origin + right_ * (side * (17 + 47 * t)) + up * (55 + 188 * t - 235 * t * t);
    switch (effect.WeaponType)
    {
    case 2: // Straight sword
    case 3: // Sabre
        blade(p, shaft, cross, effect.WeaponType == 3);
        break;
    case 4:
        line(p - shaft * 28, p + shaft * 28, 4, gold, fade);
        for (int sign : {-1, 1}) line(p + shaft * (sign * 23), p + shaft * (sign * 29), 4, ivory, fade);
        break;
    case 5:
        for (int i = -1; i <= 1; ++i)
        {
            const auto base = p + cross * (i * (4 + 16 * t));
            line(base, base + shaft * 22 + cross * (i * 6), 2, steel, fade);
        }
        break;
    default: // An unarmed strike breaks into five streaks.
        for (int i = -2; i <= 2; ++i)
        {
            const auto base = p + cross * (i * (3 + 7 * t));
            line(base, base + shaft * (23 - 4 * std::abs(i)) + cross * (i * 2), 3.5f, gold, fade);
            line(base - shaft * 2, base - shaft * 11, 5, gold, fade * (1 - t));
        }
    }
}

void BattleSynergyVfx::wind(const BattleAttackEffect& effect)
{
    const auto path = effect.TravelTarget - effect.TravelOrigin;
    Pointf across{-path.y, path.x};
    const float length = across.norm();
    across.normTo(1);
    const float bend = std::min(1.f, length / 135);
    const float clock = float(effect.Frame + 1) / effect.TotalFrame;
    const auto ease = [](float t) {
        t = std::clamp(t, 0.f, 1.f);
        return t * t * (3 - 2 * t);
    };
    // The leading curl turns in at the far end. Thinner eddies trail at different
    // speeds and lift as they arrive back at the original release point.
    struct Wisp { float delay, duration, tail, width, side, phase, opacity; };
    constexpr Wisp wisps[]{{0, .58f, .42f, 10, 1, .3f, .72f},
        {.06f, .66f, .27f, 4.5f, -1, -.6f, .68f}, {.19f, .57f, .22f, 2.5f, 1, 1.8f, .60f}};
    for (size_t lane = 0; lane < std::size(wisps); ++lane)
    {
        const auto& w = wisps[lane];
        const float t = clock - w.delay;
        if (t <= 0 || t >= w.duration + w.tail) continue;
        const float head = ease(t / w.duration);
        const float tail = ease((t - w.tail) / w.duration);
        const float fade = ease(t / .16f) * ease((w.duration + w.tail - t) / .24f);
        std::array<Sample, 25> ribbon;
        for (int i = 0; i <= 24; ++i)
        {
            const float f = i / 24.f;
            const float u = std::lerp(tail, head, f);
            const float sweep = std::sin(std::numbers::pi_v<float> * u);
            const float phase = 6.1f * u + w.phase + .95f * f;
            const float offset = bend * w.side * (26 * std::cos(phase) + 7 * sweep)
                * std::sqrt(std::max(0.f, sweep));
            auto center = effect.TravelOrigin + path * u + across * offset;
            center.z += 15 + 13 * sweep + 15 * std::sin(phase) * bend + 24 * u * u;
            const float taper = f * f * (1 - f) * 6.75f;
            ribbon[i] = {center, w.width * (.12f + taper), fade * w.opacity * std::sqrt(taper)};
        }
        stroke(ribbon, {.65f, .95f, .91f, 1.f});
        if (lane == 0)
        {
            for (auto& sample : ribbon)
            {
                sample.point.z += sample.width * .3f;
                sample.width *= .24f;
            }
            stroke(ribbon, {.95f, 1, 1, 1});
        }
    }
}

void drawBattleAttackEffect(const BattleAttackEffect& effect, Pointf position,
    const BattleVfxProjector& project)
{
    using KysChess::Battle::BattleAttackForm;
    if (effect.TransferTrail)
    {
        if (effect.WugongVfx && effect.WugongVfx->link && effect.WugongVfx->spark)
            drawTransferTrail(effect, project);
        return;
    }
    if (isBattleConductionLink(effect))
    {
        drawBattleConduction(effect, project);
        return;
    }
    float spriteScale = battleFormVfxScale(effect.AttackForm);
    if (effect.WugongPhase == BattleVfxPhase::Cast) spriteScale *= .87f;
    if (effect.WugongPhase == BattleVfxPhase::Impact)
    {
        if (effect.VisualEffectId == KysChess::VFX_STAR_SIPHON && effect.AttackForm == BattleAttackForm::Ring
            && effect.WugongVfx && effect.WugongVfx->link && effect.WugongVfx->spark)
            drawTransferTrail(effect, project);
        if (usesOrdinaryRangedArt(effect)) spriteScale *= effect.UltimateCast ? .86f : .76f;
        else if (effect.AttackForm == BattleAttackForm::Chain)
        {
            if (!hasBattleChainBurst(effect)) spriteScale *= effect.UltimateCast ? .90f : .78f;
        }
        else if (effect.AttackForm == BattleAttackForm::Melee) spriteScale *= effect.UltimateCast ? .90f : .67f;
        else if (effect.UltimateCast) spriteScale *= 1.20f;
    }
    TextureGroup* group{};
    for (const auto& sample : battleAttackSpriteSamples(effect, position))
    {
        if (!sample.alpha || sample.reveal <= 0) continue;
        auto direction = sample.direction;
        direction.normXYTo(1);
        const auto point = project(sample.position, direction);
        if (!point) continue;
        if (effect.WugongVfx)
        {
            const auto phase = effect.WugongPhase;
            const auto draw = [&](int frame, float angle, float scale, float opacity) {
                if (!group) group = TextureManager::getInstance()->getTextureGroup(battleVfxGroupPath(effect.WugongVfx->id));
                drawBattleWugongSprite(*group, *effect.WugongVfx, phase, frame - sample.frameLag, effect.TotalFrame,
                    point->anchor, point->scale * spriteScale * scale, angle, sample.reveal,
                    sample.alpha / 255.0f * opacity, effect.Through != 0);
            };
            if (isBattleLionCast(effect) || (phase == BattleVfxPhase::Impact && hasBattleChainBurst(effect)))
            {
                draw(effect.Frame, 0, 1, 1);
            }
            else if (phase == BattleVfxPhase::Strike && !effect.WugongVfx->strike)
            {
                draw(effect.Frame, point->angle, effect.UltimateCast ? .77f : .65f, 1);
            }
            else if (phase == BattleVfxPhase::Flight && effect.Through && usesOrdinaryRangedArt(effect))
            {
                const float contact = std::clamp((effect.ImpactFrames - (BattleImpactLightFrames - 3)) / 3.f, 0.f, 1.f);
                draw(effect.Frame, point->angle, 1 - .2f * contact, 1 - .4f * contact);
            }
            else if (phase == BattleVfxPhase::Impact && effect.CrossCutDirection)
            {
                auto casterDirection = *effect.CrossCutDirection;
                casterDirection.normXYTo(1);
                const auto caster = project(sample.position, casterDirection);
                const float firstAngle = caster ? caster->angle : point->angle;
                // Keep two distinct blade arcs for same-side pincers; use actual projected angles when arriving from opposite sides.
                const float cant = std::abs(std::sin(firstAngle - point->angle)) < .5f ? .55f : 0.0f;
                draw(effect.Frame + 2, firstAngle - cant, .78f, .72f);
                draw(effect.Frame, point->angle + cant, .84f, 1);
            }
            else draw(effect.Frame, point->angle, 1, 1);
        }
        else if (effect.CommonVfx && effect.TotalEffectFrame > 0)
            drawBattleVfxSprite(*effect.CommonVfx,
                effect.FollowUnitId >= 0 ? std::min(effect.Frame, effect.TotalEffectFrame - 1) : effect.Frame % effect.TotalEffectFrame,
                point->anchor, point->scale, point->angle, sample.reveal, sample.alpha / 255.0f);
    }
}

void drawBattleProjectileShadow(const BattleProjectileShadow& shadow,
    const std::function<std::optional<Pointf>(Pointf)>& project)
{
    const auto center = project(shadow.center);
    const auto front = project(shadow.center + shadow.along);
    const auto side = project(shadow.center + shadow.across);
    if (!center || !front || !side) return;
    // A small feathered footprint on the floor, under actors and props in both cameras.
    constexpr int steps = 16;
    static const auto rim = [] {
        std::array<Pointf, steps> points{};
        for (int i = 0; i < steps; ++i)
        {
            const float angle = 2 * std::numbers::pi_v<float> * i / steps;
            points[i] = {std::cos(angle), std::sin(angle)};
        }
        return points;
    }();
    static constexpr auto indices = [] {
        std::array<int, steps * 3> result{};
        for (int i = 0; i < steps; ++i)
        {
            result[i * 3 + 1] = i + 1;
            result[i * 3 + 2] = (i + 1) % steps + 1;
        }
        return result;
    }();
    std::array<SDL_Vertex, steps + 1> vertices{};
    vertices[0] = {{center->x, center->y}, {.035f, .05f, .10f, shadow.opacity}, {}};
    for (int i = 0; i < steps; ++i)
    {
        const auto p = *center + (*front - *center) * rim[i].x + (*side - *center) * rim[i].y;
        vertices[i + 1].position = {p.x, p.y};
    }
    Engine::getInstance()->renderColoredMesh(vertices, indices);
}

void drawBattleGroundSlam(const BattleGroundSlamWave& wave,
    const std::function<std::optional<Pointf>(Pointf)>& project)
{
    const auto anchor = project(wave.position);
    const auto x = project(wave.position + Pointf{96, 0, 0});
    const auto y = project(wave.position + Pointf{0, 96, 0});
    if (!anchor || !x || !y) return;
    const float scale = std::max((*x - *anchor).norm(), (*y - *anchor).norm()) / 96;
    const std::array sprites{BattleGroundSlam::sprite(wave)};
    drawBattleVfxSprites(sprites, *anchor, scale);
}

void BattleLightingRenderer::drawSurface(Texture* texture, const BattleFogOfWar& lighting,
    std::span<const Pointf> world, std::span<const FPoint> destination,
    std::span<const FPoint> source, std::span<const int> indices, bool ground, std::uint8_t alpha,
    const std::function<void()>& beforeDraw)
{
    if (alpha == 0 || world.empty() || !lighting.hasLights()) return;
    Pointf minimum = world.front(), maximum = world.front();
    for (const auto& point : world)
    {
        minimum.x = std::min(minimum.x, point.x);
        minimum.y = std::min(minimum.y, point.y);
        minimum.z = std::min(minimum.z, point.z);
        maximum.x = std::max(maximum.x, point.x);
        maximum.y = std::max(maximum.y, point.y);
        maximum.z = std::max(maximum.z, point.z);
    }
    if (!lighting.hasLightInBounds(minimum, maximum, ground)) return;
    diffuse_.resize(world.size());
    bool anyDiffuse{};
    for (std::size_t i = 0; i < world.size(); ++i)
    {
        auto color = lighting.surfaceLight(world[i], ground).diffuse;
        color.a = alpha;
        diffuse_[i] = color;
        if (BattleSceneRenderMath::hasLightColor(color)) anyDiffuse = true;
    }
    if (!anyDiffuse) return;
    if (beforeDraw) beforeDraw();
    drawSampledSurface(texture, destination, source, diffuse_, indices);
}

void BattleLightingRenderer::drawSampledSurface(Texture* texture, std::span<const FPoint> destination,
    std::span<const FPoint> source, std::span<const Color> samples, std::span<const int> indices)
{
    drawAdditiveTextureMesh(texture, destination, source, samples, indices, lit_indices_);
}

template <typename Project>
void BattleLightingRenderer::drawActor(TextureWarpper& texture, const BattleFogOfWar& lighting,
    Pointf anchor, Pointf right, const Project& project, std::uint8_t alpha, float cellSize,
    const std::function<void()>& beforeDraw, float spriteScale, const Camera* nearClipCamera, int frameIndex,
    std::span<const BattleSceneRenderMath::WallFade> fades)
{
    if (alpha == 0 || !lighting.hasLights()) return;
    const float logicalW = float(texture.w) * spriteScale;
    const float logicalH = float(texture.h) * spriteScale;
    float minLocalX = -float(texture.dx), maxLocalX = logicalW - float(texture.dx);
    // The additive layer must share the base billboard's pivot, including trimmed fight frames.
    const float top = nearClipCamera
        ? BattleSceneRenderMath::groundedSilhouetteTop(float(texture.dy), spriteScale, texture.alphaBounds())
        : float(texture.dy);
    float minLocalZ = top - logicalH, maxLocalZ = top;
    if (const auto& bounds = texture.alphaBounds())
    {
        if (bounds->w == 0 || bounds->h == 0) return;
        const float pad = cellSize + 1.0f;
        minLocalX = std::max(minLocalX, float(bounds->x) * spriteScale - float(texture.dx) - pad);
        maxLocalX = std::min(maxLocalX, float(bounds->x + bounds->w) * spriteScale - float(texture.dx) + pad);
        minLocalZ = std::max(minLocalZ, top - float(bounds->y + bounds->h) * spriteScale - pad);
        maxLocalZ = std::min(maxLocalZ, top - float(bounds->y) * spriteScale + pad);
    }
    const auto left = anchor + right * minLocalX;
    const auto edge = anchor + right * maxLocalX;
    const Pointf minimum{std::min(left.x, edge.x), std::min(left.y, edge.y),
        std::min(left.z, edge.z) + minLocalZ};
    const Pointf maximum{std::max(left.x, edge.x), std::max(left.y, edge.y),
        std::max(left.z, edge.z) + maxLocalZ};
    if (!lighting.hasLightInBounds(minimum, maximum)) return;
    // Keep arms, sleeves, and weapons inside the lit mesh, skipping only fully transparent padding.
    actor_mesh_.build(
        {float(texture.w), float(texture.h)},
        {float(texture.dx) / spriteScale, top / spriteScale},
        cellSize / spriteScale,
        texture.alphaBounds());
    const auto& mesh = actor_mesh_;
    const auto size = mesh.local.size();
    if (size == 0) return;
    destination_.resize(size);
    diffuse_.resize(size);
    scatter_.resize(size);
    if (nearClipCamera)
    {
        world_.resize(size);
        actor_depths_.resize(size);
    }
    const float clipDepth = nearClipCamera ? (nearClipCamera->getNearPlane() + 1e-3f) : 0.0f;
    bool anyDiffuse{}, anyScatter{};
    bool anyInFront = !nearClipCamera;
    bool anyBehind{};
    for (std::size_t column = 0; column < mesh.stride; ++column)
    {
        const auto base = anchor + right * (mesh.local[column].x * spriteScale);
        lighting.prepareActorLightColumn(base.x, base.y, base.z + mesh.local.back().z * spriteScale,
            base.z + mesh.local.front().z * spriteScale, actor_light_column_);
        if (actor_light_column_.empty())
        {
            const Color dark{0, 0, 0, alpha};
            for (std::size_t i = column; i < size; i += mesh.stride)
            {
                const auto position = base + Pointf{0, 0, mesh.local[i].z * spriteScale};
                if (nearClipCamera)
                {
                    world_[i] = position;
                    const float d = nearClipCamera->getDepth(position);
                    actor_depths_[i] = d;
                    if (d >= clipDepth)
                    {
                        anyInFront = true;
                        destination_[i] = project(position);
                    }
                    else
                    {
                        anyBehind = true;
                    }
                }
                else
                {
                    destination_[i] = project(position);
                }
                diffuse_[i] = dark;
                scatter_[i] = dark;
            }
            continue;
        }
        for (std::size_t i = column; i < size; i += mesh.stride)
        {
            const auto position = base + Pointf{0, 0, mesh.local[i].z * spriteScale};
            if (nearClipCamera)
            {
                world_[i] = position;
                const float d = nearClipCamera->getDepth(position);
                actor_depths_[i] = d;
                if (d >= clipDepth)
                {
                    anyInFront = true;
                    destination_[i] = project(position);
                }
                else
                {
                    anyBehind = true;
                }
            }
            else
            {
                destination_[i] = project(position);
            }
            auto light = actor_light_column_.sample(position.z);
            light.diffuse.a = light.scatter.a = alpha;
            diffuse_[i] = light.diffuse;
            scatter_[i] = light.scatter;
            if (BattleSceneRenderMath::hasLightColor(light.diffuse)) anyDiffuse = true;
            if (BattleSceneRenderMath::hasLightColor(light.scatter)) anyScatter = true;
        }
    }
    if (!anyDiffuse || !anyInFront) return;
    if (!fades.empty())
        for (std::size_t i = 0; i < size; ++i)
            diffuse_[i].a = scatter_[i].a = static_cast<uint8_t>(
                alpha * BattleSceneRenderMath::wallOpacityAt(fades, destination_[i]));
    submitActor(texture, frameIndex, project, clipDepth, anyBehind, anyDiffuse, anyScatter, beforeDraw);
}

bool BattleLightingRenderer::drawFootwork(TextureWarpper& texture, const BattleFogOfWar& lighting,
    const BattleFootworkPose& motion, Pointf anchor, FPoint screenAnchor, const Camera* camera, ActorBatch batch)
{
    const auto right = camera ? camera->right() : Pointf{1, 0};
    const float clipDepth = camera ? camera->getNearPlane() + 1e-3f : 0.f;
    const auto project = [&](Pointf point) -> FPoint {
        if (!camera) return {screenAnchor.x + (point.x - anchor.x), screenAnchor.y - (point.z - anchor.z)};
        const auto screen = camera->project(point);
        return {screen.x, screen.y};
    };

    // Reuse the actor lighting grid and its scratch storage. Subdivide a
    // rigid dash more coarsely than the two independently moving boots.
    const float cell = motion.articulation ? 9.f : 16.f;
    BattleSceneRenderCommon::buildFootworkMesh(actor_mesh_, texture, motion, cell, anchor, right);
    const auto size = actor_mesh_.local.size();
    destination_.resize(size);
    world_.resize(size);
    actor_depths_.resize(size);
    diffuse_.resize(size);
    scatter_.resize(size);
    bool visible = false;
    const auto alpha = batch.color.a;
    for (int pass = motion.echo > .006f ? 2 : 0; pass >= 0; --pass)
    {
        const auto trail = (right * motion.direction.x - Pointf{0, 0, motion.direction.y}) * (15.f * pass);
        const bool lit = pass == 0 && lighting.hasLights();
        bool anyInFront{}, anyBehind{}, anyDiffuse{}, anyScatter{};
        for (std::size_t i = 0; i < size; ++i)
        {
            const auto p = world_[i] = actor_mesh_.local[i] - trail;
            if (camera) actor_depths_[i] = camera->getDepth(p);
            if (camera && actor_depths_[i] < clipDepth) anyBehind = true;
            else
            {
                anyInFront = true;
                destination_[i] = project(p);
            }
            if (lit)
            {
                const auto light = lighting.surfaceLight(p);
                diffuse_[i] = light.diffuse;
                scatter_[i] = light.scatter;
                diffuse_[i].a = scatter_[i].a = alpha;
                anyDiffuse |= BattleSceneRenderMath::hasLightColor(light.diffuse);
                anyScatter |= BattleSceneRenderMath::hasLightColor(light.scatter);
            }
        }
        if (!anyInFront) continue;
        batch.color.a = pass ? std::uint8_t(alpha * motion.echo * (pass == 1 ? 1.f : .4f)) : alpha;
        visible |= submitActor(texture, 0, project, clipDepth, anyBehind, anyDiffuse, anyScatter, batch.flush, &batch);
    }
    return visible;
}

template <typename Project>
bool BattleLightingRenderer::submitActor(TextureWarpper& texture, int frameIndex, const Project& project,
    float clipDepth, bool clip, bool anyDiffuse, bool anyScatter, const std::function<void()>& beforeDraw,
    const ActorBatch* batch)
{
    const auto& mesh = actor_mesh_;
    std::span<const FPoint> drawDest = destination_;
    std::span<const FPoint> baseSource = mesh.source;
    std::span<const Color> drawDiffuse = diffuse_;
    std::span<const Color> drawScatter = scatter_;
    std::span<const int> drawIndices = mesh.indices;

    if (clip)
    {
        KysChess::clipLitMeshToNearPlane(
            world_, actor_depths_, mesh.source, diffuse_, scatter_, mesh.indices,
            clipDepth, project,
            clipped_destination_, clipped_source_, clipped_diffuse_, clipped_scatter_, clipped_indices_);
        if (clipped_indices_.empty()) return false;
        bool clippedHasDiffuse = false;
        bool clippedHasScatter = false;
        for (std::size_t i = 0; i < clipped_diffuse_.size(); ++i)
        {
            if (BattleSceneRenderMath::hasLightColor(clipped_diffuse_[i])) clippedHasDiffuse = true;
            if (BattleSceneRenderMath::hasLightColor(clipped_scatter_[i])) clippedHasScatter = true;
        }
        anyDiffuse &= clippedHasDiffuse;
        anyScatter &= clippedHasScatter;
        drawDest = clipped_destination_;
        baseSource = clipped_source_;
        drawDiffuse = clipped_diffuse_;
        drawScatter = clipped_scatter_;
        drawIndices = clipped_indices_;
    }

    const auto offsetSource = [&](FPoint origin) -> std::span<const FPoint> {
        const float density = static_cast<float>(texture.pixelsPerUnit);
        if (density == 1.0f && origin.x == 0.0f && origin.y == 0.0f) return baseSource;
        source_.resize(baseSource.size());
        for (std::size_t i = 0; i < baseSource.size(); ++i)
            source_[i] = {baseSource[i].x * density + origin.x, baseSource[i].y * density + origin.y};
        return source_;
    };
    const int resolvedFrame = (frameIndex >= 0 && frameIndex < texture.count && texture.getTexture(frameIndex))
        ? frameIndex : 0;
    auto* raw = texture.getTexture(resolvedFrame);
    const auto source = offsetSource(texture.sourceOrigin(resolvedFrame));
    if (batch)
    {
        const auto c = batch->color;
        const SDL_FColor tint{c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f};
        const float invW = 1.f / raw->w, invH = 1.f / raw->h;
        const int base = static_cast<int>(batch->vertices.size());
        batch->vertices.resize(base + drawDest.size());
        for (std::size_t i = 0; i < drawDest.size(); ++i)
            batch->vertices[base + i] = {drawDest[i], tint, {source[i].x * invW, source[i].y * invH}};
        for (int index : drawIndices) batch->indices.push_back(base + index);
    }
    if (!anyDiffuse) return true;
    if (beforeDraw) beforeDraw();
    drawAdditiveTextureMesh(raw, drawDest, source, drawDiffuse, drawIndices, lit_indices_);
    if (!anyScatter || texture.count > 1) return true;
    texture.createWhiteTexture();
    if (auto* mask = texture.tex_white)
        drawAdditiveTextureMesh(mask, drawDest, offsetSource(texture.whiteSourceOrigin()),
            drawScatter, drawIndices, lit_indices_);
    return true;
}

void BattleLightingRenderer::drawClassicActor(TextureWarpper& texture, const BattleFogOfWar& lighting,
    Pointf anchor, FPoint screenAnchor, std::uint8_t alpha, float spriteScale, int frameIndex,
    const std::function<void()>& beforeDraw, std::span<const BattleSceneRenderMath::WallFade> fades)
{
    drawActor(texture, lighting, anchor, {1, 0, 0}, [=](Pointf point) -> FPoint {
        return {screenAnchor.x + point.x - anchor.x, screenAnchor.y - point.z + anchor.z};
    }, alpha, BattleSceneRenderMath::ClassicActorLightCellSize, beforeDraw, spriteScale, nullptr, frameIndex, fades);
}

void BattleLightingRenderer::drawPaperActor(TextureWarpper& texture, const BattleFogOfWar& lighting,
    Pointf anchor, Pointf right, const Camera& camera, std::uint8_t alpha,
    const std::function<void()>& beforeDraw)
{
    drawActor(texture, lighting, anchor, right, [&](Pointf point) -> FPoint {
        const auto screen = camera.project(point);
        return {screen.x, screen.y};
    }, alpha, BattleSceneRenderMath::PaperActorLightCellSize, beforeDraw, 1.0f, &camera);
}

namespace
{
void drawBattleVfxSpriteTexture(TextureWarpper* texture, Pointf clipScale, float clipAlpha, Pointf anchor, float scale,
    float angle, float reveal, float alpha)
{
    if (!texture || reveal <= 0 || alpha <= 0) return;
    texture->load();
    if (!texture->getTexture()) return;
    alpha *= clipAlpha;
    const auto mesh = BattleSceneRenderMath::revealedDirectionalSprite(
        {anchor.x, anchor.y}, {float(texture->w), float(texture->h)},
        {float(texture->dx), float(texture->dy)},
        {scale * clipScale.x, scale * clipScale.y}, angle, reveal, texture->sourceOrigin(), texture->pixelsPerUnit,
        float(texture->cropLeft()));
    auto* engine = Engine::getInstance();
    if (!BattleSceneRenderMath::spriteIntersectsCanvas(mesh, engine->getUIWidth(), engine->getUIHeight())) return;
    constexpr std::array indices{0, 1, 2, 1, 3, 2, 2, 3, 4, 3, 5, 4};
    std::array<Color, 6> colors;
    const float opacityScale = 255 * std::clamp(alpha, 0.0f, 1.0f);
    for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = {255, 255, 255, static_cast<uint8_t>(mesh.opacity[i] * opacityScale)};
    engine->renderTextureMesh(texture->getTexture(), mesh.positions, mesh.source, colors, indices);
}
}

TextureWarpper* battleCommonVfxTexture(BattleCommonVfx clip, int frame)
{
    const auto info = battleCommonVfxClip(clip);
    if (info.count <= 0) return nullptr;
    const int localFrame = frame < 0 ? 0 : frame % info.count;
    return TextureManager::getInstance()->getTexture(BattleCommonVfxGroup, info.start + localFrame);
}

void drawBattleVfxSprite(BattleCommonVfx clip, int frame, Pointf anchor, float scale,
    float angle, float reveal, float alpha)
{
    if (reveal <= 0 || alpha <= 0) return;
    const auto info = battleCommonVfxClip(clip);
    if (info.count <= 0) return;
    const int localFrame = std::clamp(frame, 0, info.count - 1);
    drawBattleVfxSpriteTexture(
        TextureManager::getInstance()->getTexture(BattleCommonVfxGroup, info.start + localFrame),
        info.scale, info.alpha, anchor, scale, angle, reveal, alpha);
}

void drawHealRisingPlusOverlay(Pointf anchor, float scale, int frame, int durationFrames, float alpha)
{
    if (alpha <= 0.0f || scale <= 0.0f || durationFrames <= 0) return;
    const float t = std::clamp(static_cast<float>(frame) / static_cast<float>(std::max(1, durationFrames - 1)), 0.0f, 1.0f);

    boost::container::static_vector<SDL_Vertex, 32> vertices;
    boost::container::static_vector<int, 48> indices;
    auto pushQuad = [&](float x0, float y0, float x1, float y1, SDL_FColor c0, SDL_FColor c1) {
        const int base = static_cast<int>(vertices.size());
        vertices.push_back({{x0, y0}, c0, {}});
        vertices.push_back({{x1, y0}, c0, {}});
        vertices.push_back({{x1, y1}, c1, {}});
        vertices.push_back({{x0, y1}, c1, {}});
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };

    // Let the authored swirl carry the motion. Two offset crosses stay legible
    // beside the torso without a second wash over simultaneous status cues.
    struct PlusSpec
    {
        float xOffset;
        float startY;
        float rise;
        float delay;
        float size;
    };
    constexpr std::array<PlusSpec, 2> pluses{{
        { 14.0f, -12.0f, 54.0f, 0.00f, 5.2f},
        {-14.0f, -12.0f, 50.0f, 0.25f, 5.2f},
    }};
    for (const auto& p : pluses)
    {
        const float localT = (t - p.delay) / std::max(0.15f, 1.0f - p.delay);
        if (localT <= 0.0f || localT >= 1.0f) continue;
        const float ease = 1.0f - (1.0f - localT) * (1.0f - localT);
        const float fadeIn = std::clamp(localT / 0.18f, 0.0f, 1.0f);
        const float fadeOut = std::clamp((1.0f - localT) / 0.30f, 0.0f, 1.0f);
        const float env = fadeIn * fadeOut * alpha;
        if (env <= 0.01f) continue;

        const float cx = anchor.x + p.xOffset * scale;
        const float cy = anchor.y + (p.startY - p.rise * ease) * scale;
        const float arm = p.size * scale;
        const float thick = std::max(1.6f, p.size * 0.34f * scale);
        const float haloPad = std::max(1.2f, p.size * 0.24f * scale);

        const SDL_FColor halo{0.00f, 0.32f, 0.20f, 0.89f * env};
        const SDL_FColor core{0.86f, 1.00f, 0.90f, 0.95f * env};
        // Outer emerald halo cross
        pushQuad(cx - arm - haloPad, cy - thick * 0.5f - haloPad, cx + arm + haloPad, cy + thick * 0.5f + haloPad, halo, halo);
        pushQuad(cx - thick * 0.5f - haloPad, cy - arm - haloPad, cx + thick * 0.5f + haloPad, cy + arm + haloPad, halo, halo);
        // Inner luminous mint-white '+' core
        pushQuad(cx - arm, cy - thick * 0.5f, cx + arm, cy + thick * 0.5f, core, core);
        pushQuad(cx - thick * 0.5f, cy - arm, cx + thick * 0.5f, cy + arm, core, core);
    }

    if (!indices.empty())
    {
        Engine::getInstance()->renderColoredMesh(
            {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
    }
}

void drawBattleVfxSprites(std::span<const BattleVfxSprite> sprites, Pointf anchor, float scale,
    BattleVfxTextureScale textures)
{
    auto* group = TextureManager::getInstance()->getTextureGroup(BattleCommonVfxGroup);
    for (const auto& sprite : sprites)
    {
        const auto info = battleCommonVfxClip(sprite.clip);
        if (info.count <= 0) continue;
        // Skip the completely empty final baked frame on CueHeal (frame 15 has zero alpha).
        const int usableCount = sprite.clip == BattleCommonVfx::CueHeal && info.count > 1
            ? info.count - 1 : info.count;
        int localFrame = sprite.frame;
        if (sprite.durationFrames > 0)
            localFrame = std::min(localFrame * usableCount / sprite.durationFrames, usableCount - 1);
        if (localFrame >= 0 && localFrame < usableCount)
        {
            const int index = info.start + localFrame;
            if (index >= 0 && index < group->getTextureCount())
            {
                auto* texture = group->group_[index];
                if (textures == BattleVfxTextureScale::Game) texture = texture->atGameScale();
                drawBattleVfxSpriteTexture(texture, info.scale, info.alpha,
                    anchor + sprite.offset * scale, sprite.scale * scale, 0, 1,
                    sprite.clip == BattleCommonVfx::CueHeal ? sprite.alpha * .52f : sprite.alpha);
            }
        }
        if (sprite.clip == BattleCommonVfx::CueHeal)
        {
            drawHealRisingPlusOverlay(anchor, scale, sprite.frame, sprite.durationFrames, sprite.alpha);
        }
    }
}

namespace
{
void drawBattleWugongSprite(const TextureGroup& group, const BattleVfxProfile& profile, BattleVfxPhase phase,
    int frame, int duration, Pointf anchor, float scale, float angle, float reveal,
    float alpha, bool piercing)
{
    const auto& clip = battleWugongClip(profile, phase);
    if (phase == BattleVfxPhase::Strike)
    {
        if (frame >= BattleMeleeStrikeFrames) return;
        duration = BattleMeleeStrikeFrames;
    }
    if (clip.count <= 0 || duration <= 0) return;
    const int localFrame = phase == BattleVfxPhase::Flight
        ? (frame < 0 ? 0 : frame % clip.count)
        : std::clamp(frame * clip.count / duration, 0, clip.count - 1);
    const int index = clip.start + localFrame;
    if (index < 0 || index >= group.getTextureCount()) return;
    const float contactScale = piercing && phase == BattleVfxPhase::Impact && !profile.signature ? .72f : 1.0f;
    if (phase == BattleVfxPhase::Strike && profile.strikeSubject)
    {
        const float windup = std::clamp(frame * .25f, 0.f, 1.f);
        const float size = scale * (.68f + .32f * windup);
        // The contact stays on the target. Keep the hand just behind it and
        // rotate only the energy brush, including the thin pressure front.
        const Pointf direction{std::cos(angle), std::sin(angle)};
        const Pointf center = anchor - direction * (size * 12.f);
        const auto view = battleStrikeView(profile, direction, frame, duration);
        if (view.index < 0 || view.index >= group.getTextureCount()) return;
        drawBattleVfxSpriteTexture(group.group_[index], clip.scale, clip.alpha, center, size, angle, reveal, alpha);
        drawBattleVfxSpriteTexture(group.group_[view.index], view.scale, profile.strikeSubject->alpha,
            center, size, view.angle, 1.f, alpha);
        return;
    }
    drawBattleVfxSpriteTexture(group.group_[index], clip.scale, clip.alpha,
        anchor, scale * contactScale, angle, reveal, alpha);
}
}
