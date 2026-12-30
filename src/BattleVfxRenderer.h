#ifndef KYS_SRC_BATTLE_VFX_RENDERER_H
#define KYS_SRC_BATTLE_VFX_RENDERER_H

#include "BattleFogOfWar.h"
#include "BattleSceneRenderMath.h"
#include "BattleWugongVfx.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <functional>
#include <memory_resource>

struct TextureWarpper;
struct BattleGroundSlamWave;
struct BattleProjectileShadow;
struct BattleAttackEffect;
struct BattleFootworkPose;
class Camera;
class BattleSpriteBatch;

class BattleSceneRenderCommon;
class BattleSceneUnitStore;
class BattleStatusVfx;
struct BattleFrost;

// Merge short sections of each gust and individual ice clusters into the scene's
// painter order. Depth increases towards the camera in both views.
class BattleSynergyVfx
{
public:
    using Project = std::function<std::optional<Pointf>(Pointf)>;
    using Depth = std::function<float(Pointf)>;

    BattleSynergyVfx(std::pmr::memory_resource* memory, Project project, Depth depth, Pointf right);
    void prepare(const BattleSceneRenderCommon& common, const BattleSceneUnitStore& units,
        const BattleStatusVfx& status, const std::deque<BattleAttackEffect>& attacks, bool preview);
    template<class Flush>
    void drawThrough(float depth, Flush&& flush)
    {
        if (next_ == quads_.size() || quads_[next_].depth > depth) return;
        flush();
        drawThrough(depth);
    }
    void drawThrough(float depth);

private:
    struct Quad
    {
        float depth;
        Texture* texture;
        std::array<SDL_Vertex, 4> vertices;
    };
    struct Sample
    {
        Pointf point;
        float width;
        float alpha;
    };
    void stroke(std::span<const Sample> path, SDL_FColor color);
    Pointf towardCamera() const;
    void frost(const BattleFrost& ice, Pointf origin);
    void wind(const BattleAttackEffect& effect);
    void sword(const BattleAttackEffect& effect);

    Project project_;
    Depth depth_;
    Pointf right_;
    std::pmr::vector<Quad> quads_;
    std::pmr::vector<SDL_Vertex> vertices_;
    std::pmr::vector<int> indices_;
    size_t next_{};
};

enum class BattleVfxTextureScale { Native, Game };

class BattleWaveRenderer
{
public:
    explicit BattleWaveRenderer(std::pmr::memory_resource* frameMemory,
        BattleVfxTextureScale scale = BattleVfxTextureScale::Native)
        : destination_(frameMemory), source_(frameMemory), scale_(scale) {}

    void draw(const BattleAttackEffect& effect, const std::function<std::optional<Pointf>(Pointf)>& project,
        float widthScale = 1.f, std::optional<float> pulseAge = {});

private:
    std::pmr::vector<FPoint> destination_, source_;
    BattleVfxTextureScale scale_;
};

void drawBattleVfxSpriteTexture(TextureWarpper* texture, Pointf clipScale, float clipAlpha, Pointf anchor, float scale,
    float angle, float reveal, float alpha, BattleSpriteBatch* batch = nullptr);

void drawBattleConduction(const BattleAttackEffect& effect, const BattleVfxProjector& project,
    BattleVfxTextureScale textures = BattleVfxTextureScale::Native);
void drawBattleAttackEffect(const BattleAttackEffect& effect, Pointf position,
    const BattleVfxProjector& project);

void drawBattleGroundSlam(const BattleGroundSlamWave& wave,
    const std::function<std::optional<Pointf>(Pointf)>& project);

void drawBattleProjectileShadow(const BattleProjectileShadow& shadow,
    const std::function<std::optional<Pointf>(Pointf)>& project);

class BattleLightingRenderer
{
public:
    // A moving fighter and its additive lighting must use exactly the same
    // projected triangles, including Paper's near-plane intersections.
    struct ActorBatch
    {
        std::vector<SDL_Vertex>& vertices;
        std::vector<int>& indices;
        std::function<void()> flush;
        Color color;
    };
    bool drawFootwork(TextureWarpper& texture, const BattleFogOfWar& lighting, const BattleFootworkPose& motion,
        Pointf anchor, FPoint screenAnchor, const Camera* camera, ActorBatch batch);

    // Sample the same floor texels as the base pass. The reflected light then
    // retains the material's color and grain even under a dense volley.
    void drawGround(Texture* floor, const BattleFogOfWar& lighting, Pointf low, Pointf high,
        const auto& project, const auto& texel)
    {
        if (!lighting.hasLightInBounds(low, high, true)) return;
        const int columns = std::max(1, int(std::ceil((high.x - low.x) / 32)));
        const int rows = std::max(1, int(std::ceil((high.y - low.y) / 32)));
        const int vertexCount = (columns + 1) * (rows + 1);
        world_.resize(vertexCount);
        destination_.resize(vertexCount);
        source_.resize(vertexCount);
        const std::array gridSize{columns, rows};
        if (ground_grid_size_ != gridSize)
        {
            ground_indices_.resize(columns * rows * 6);
            BattleSceneRenderMath::writeGridIndices(columns, rows, ground_indices_);
            ground_grid_size_ = gridSize;
        }
        for (int row = 0; row <= rows; ++row)
        {
            const float y = std::lerp(low.y, high.y, float(row) / rows);
            for (int column = 0; column <= columns; ++column)
            {
                const int index = row * (columns + 1) + column;
                const float x = std::lerp(low.x, high.x, float(column) / columns);
                world_[index] = {x, y, 0};
                destination_[index] = project(x, y);
                source_[index] = texel(x, y);
            }
        }
        drawSurface(floor, lighting, world_, destination_, source_, ground_indices_, true);
    }

    void drawSurface(Texture* texture, const BattleFogOfWar& lighting,
        std::span<const Pointf> world, std::span<const FPoint> destination,
        std::span<const FPoint> source, std::span<const int> indices,
        bool ground = false, std::uint8_t alpha = 255,
        const std::function<void()>& beforeDraw = {});

    void drawSampledSurface(Texture* texture, std::span<const FPoint> destination, std::span<const FPoint> source,
        std::span<const Color> samples, std::span<const int> indices);

    void drawClassicActor(TextureWarpper& texture, const BattleFogOfWar& lighting,
        Pointf anchor, FPoint screenAnchor, std::uint8_t alpha, float spriteScale, int frameIndex,
        const std::function<void()>& beforeDraw = {}, std::span<const BattleSceneRenderMath::WallFade> fades = {});
    void drawPaperActor(TextureWarpper& texture, const BattleFogOfWar& lighting,
        Pointf anchor, Pointf right, const Camera& camera, std::uint8_t alpha,
        const std::function<void()>& beforeDraw = {});

private:
    template <typename Project>
    bool submitActor(TextureWarpper& texture, int frameIndex, const Project& project, float clipDepth,
        bool clip, bool anyDiffuse, bool anyScatter, const std::function<void()>& beforeDraw,
        const ActorBatch* batch = nullptr);

    template <typename Project>
    void drawActor(TextureWarpper& texture, const BattleFogOfWar& lighting, Pointf anchor, Pointf right,
        const Project& project, std::uint8_t alpha, float cellSize,
        const std::function<void()>& beforeDraw = {}, float spriteScale = 1.0f,
        const Camera* nearClipCamera = nullptr, int frameIndex = 0,
        std::span<const BattleSceneRenderMath::WallFade> fades = {});

    BattleSceneRenderMath::SpriteSurfaceMesh actor_mesh_;
    BattleFogOfWar::ActorLightColumn actor_light_column_;
    std::vector<Pointf> world_;
    std::vector<float> actor_depths_;
    std::vector<FPoint> destination_, source_;
    std::vector<int> ground_indices_;
    std::array<int, 2> ground_grid_size_{};
    std::vector<Color> diffuse_, scatter_;
    std::vector<FPoint> clipped_destination_;
    std::vector<FPoint> clipped_source_;
    std::vector<Color> clipped_diffuse_, clipped_scatter_;
    std::vector<int> clipped_indices_;
    std::vector<int> lit_indices_;
};

TextureWarpper* battleCommonVfxTexture(BattleCommonVfx clip, int frame);

void drawBattleVfxSprite(BattleCommonVfx clip, int frame, Pointf anchor, float scale = 1.0f,
    float angle = 0.0f, float reveal = 1.0f, float alpha = 1.0f);
void drawBattleVfxSprites(std::span<const BattleVfxSprite> sprites, Pointf anchor, float scale = 1.0f,
    BattleVfxTextureScale textures = BattleVfxTextureScale::Native);

#endif // KYS_SRC_BATTLE_VFX_RENDERER_H
