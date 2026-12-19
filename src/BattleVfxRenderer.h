#ifndef KYS_SRC_BATTLE_VFX_RENDERER_H
#define KYS_SRC_BATTLE_VFX_RENDERER_H

#include "BattleFogOfWar.h"
#include "BattleSceneRenderMath.h"
#include "BattleWugongVfx.h"

#include <functional>
#include <memory_resource>

struct TextureWarpper;
struct BattleGroundSlamWave;
struct BattleProjectileShadow;
struct BattleAttackEffect;
class Camera;

class BattleWaveRenderer
{
public:
    explicit BattleWaveRenderer(std::pmr::memory_resource* frameMemory)
        : destination_(frameMemory), source_(frameMemory) {}

    void draw(const BattleAttackEffect& effect, const std::function<std::optional<Pointf>(Pointf)>& project);

private:
    std::pmr::vector<FPoint> destination_, source_;
};

void drawBattleAttackEffect(const BattleAttackEffect& effect, Pointf position,
    const BattleVfxProjector& project);

void drawBattleGroundSlam(const BattleGroundSlamWave& wave,
    const std::function<std::optional<Pointf>(Pointf)>& project);

void drawBattleProjectileShadow(const BattleProjectileShadow& shadow,
    const std::function<std::optional<Pointf>(Pointf)>& project);

class BattleLightingRenderer
{
public:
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
    void drawActor(TextureWarpper& texture, const BattleFogOfWar& lighting, Pointf anchor, Pointf right,
        const Project& project, std::uint8_t alpha, float cellSize,
        const std::function<void()>& beforeDraw = {}, float spriteScale = 1.0f,
        const Camera* nearClipCamera = nullptr, int frameIndex = 0,
        std::span<const BattleSceneRenderMath::WallFade> fades = {});

    BattleSceneRenderMath::SpriteSurfaceMesh actor_mesh_;
    BattleFogOfWar::ActorLightColumn actor_light_column_;
    std::vector<Pointf> actor_world_;
    std::vector<float> actor_depths_;
    std::vector<FPoint> actor_destination_;
    std::vector<FPoint> actor_source_;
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
void drawBattleVfxSprites(std::span<const BattleVfxSprite> sprites, Pointf anchor, float scale = 1.0f);

#endif // KYS_SRC_BATTLE_VFX_RENDERER_H
