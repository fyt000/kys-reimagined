#ifndef KYS_SRC_BATTLE_SCENE_RENDER_COMMON_H
#define KYS_SRC_BATTLE_SCENE_RENDER_COMMON_H

#include "BattleAirTearing.h"
#include "BattleAtmosphere.h"
#include "BattleFogOfWar.h"
#include "BattleGroundSlam.h"
#include "BattlePresentationEffects.h"
#include "BattleSceneMapState.h"
#include "BattleSceneUnitStore.h"
#include "BattleStatusVfx.h"
#include "BattleWugongVfx.h"
#include "Engine.h"
#include "Point.h"
#include "TextureManager.h"
#include "Types.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace ScenePreloader { class LoadQueue; }
namespace BattleSceneRenderMath { struct SpriteSurfaceMesh; }
class Camera;

// Optional feedback for a single fighter in the calibration screen. All
// positions are on the UI canvas before the editor pans or magnifies it.
struct BattleFighterView
{
    bool shadowOnly{};
    UiPoint origin, scale;
    float shear{}, depth{};
    std::vector<UiPoint> shadow;
    UiPoint project(UiPoint local) const;
    UiPoint unproject(UiPoint screen) const;
    void paper(const Camera& camera, Pointf anchor, const KysChess::BattleSunLight& sun,
        const KysChess::BattlePaperSilhouetteCaster& caster);
    void classic(FPoint anchor, FPoint factor, Rect source, int w, int h,
        const KysChess::BattleSunLight& sun, const KysChess::BattleSilhouetteCaster& caster);
};

struct BattleFloatingTextDraw
{
    const BattleTextEffect* effect{};
    UiPoint anchor;
    int size{};
};

struct BattleRoleEchoRenderState
{
    const KysChess::Battle::BattleRuntimeUnit* source = nullptr;
    Pointf position;
    Pointf facing;
};

struct BattlePreparedActorSprite
{
    const KysChess::Battle::BattleRuntimeUnit* unit{};
    TextureWarpper* tex{};
    Pointf position;
    Pointf sortPosition;
    Color color{255, 255, 255, 255};
    std::uint8_t white{};
    int faceTowards{};
    float roleInfoAnchorZ{};
    bool castsShadow{};
    const BattleFallenPose* deadPose{};
    std::optional<BattleFootworkPose> footwork;

    const BattleFootworkPose* motion() const { return footwork ? &*footwork : nullptr; }
};

struct BattleFighterShadow
{
    Texture* texture{};
    Rect source;
    // Source area in game units relative to the support point, y down.
    SDL_FRect region;
    std::array<FPoint, 2> ground{};
    float lift{};
    KysChess::BattleFootContact contact;
    KysChess::BattleSilhouetteCaster classic(Pointf foot, bool airborne, float opacity,
        float scale = 1.f, bool flip = false) const;
};

// Extents along the two wall normals, in ground pixels. Both games use
// 36-pixel diamond tiles, but supply walls as cells or continuous segments.
struct BattleFallenFootprint
{
    struct WallBlock { float left, top, right, bottom; };
    FPoint low{}, high{};
    static bool nearFloor(float altitude);
    static FPoint grid(Pointf ground);
    static BattleFallenFootprint measure(int width, int height, std::span<const KysChess::FighterRun> runs,
        Pointf dx, Pointf dy);
    static BattleFallenFootprint classic(int width, int height, std::span<const KysChess::FighterRun> runs,
        float angle, float scale, bool flip);
    WallBlock expand(FPoint start, FPoint end) const;
    Pointf resolve(std::span<WallBlock> blocks, float altitude, float baseShift) const;
};

// Classic is orthographic. Paper uses upright billboards facing the camera.
struct BattleFighterProjection
{
    std::optional<Pointf> eye;
    Pointf right{1, 0};
    Pointf forward() const { return {-right.y, right.x}; }
    Pointf fallenWallOffset(const KysChess::BiomeKitScenePlan& plan, Pointf center,
        const BattleFallenPose& pose, int width, int height, std::span<const KysChess::FighterRun> runs,
        std::pmr::vector<BattleFallenFootprint::WallBlock>& blocks) const;
    Pointf stepDirection(Pointf actor, Pointf heading) const;
    Pointf contactOffset(const KysChess::FighterPose& pose, std::span<const KysChess::FighterRun> runs,
        int dx, int dy, Pointf actor, Pointf contact, Pointf direction, const BattleFootworkPose* motion = nullptr) const;
};

class BattleSceneRenderCommon
{
public:
    static constexpr float FallenScale = 0.84f;
    struct FallenShadow { float scale; int offsetY; Color tint; };
    static FallenShadow fallenShadow(float altitude, float scale, uint8_t alpha);
    static std::array<Pointf, 4> fallenGroundCorners(const BattleFallenPose& pose, Pointf center,
        float width, float height);
    BattleFighterView* fighterView{};
    static void buildFootworkMesh(BattleSceneRenderMath::SpriteSurfaceMesh& mesh, const TextureWarpper& texture,
        const BattleFootworkPose& motion, float cellSize, Pointf anchor = {}, Pointf right = {1, 0});
    static BattleFighterShadow fighterShadow(const TextureWarpper& tex, const KysChess::FighterPose& pose,
        float altitude, const BattleFootworkPose* motion);
    static std::pmr::vector<Pointf> fighterFeet(const std::pmr::vector<BattlePreparedActorSprite>& actors);
    void resetFogOfWar(BattleSceneMapState& map, int coordCount, int tileW);
    void updateFogOfWar(const BattleSceneUnitStore& units);

    bool fogOfWarActive() const;
    bool visibleInFog(Pointf position, bool isFormationPreview) const;
    bool unitVisibleInFog(const BattleSceneUnitStore& units, int unitId, bool isFormationPreview) const;
    bool effectVisibleInFog(
        const BattleSceneUnitStore& units,
        const BattleAttackEffect& effect,
        Pointf position,
        bool isFormationPreview) const;

    const BattleFogOfWar& fog() const { return fog_; }
    Texture* fogTexture() const { return fog_texture_.get(); }

    void prepareActorSprites(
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
        BattleFighterProjection view = {});

    static void resolveContacts(std::span<const BattlePreparedActorSprite> actors,
        std::deque<BattleAttackEffect>& effects, BattleAirTearing& airTearing, BattleFighterProjection view);

    void drawGroundSlams(
        const BattleSceneUnitStore& units,
        const std::deque<BattleAttackEffect>& attackEffects,
        const BattleGroundSlam& groundSlams,
        bool isFormationPreview,
        const std::function<std::optional<Pointf>(Pointf)>& project,
        std::pmr::memory_resource* frameMemory) const;

    void drawWugongEffects(
        const BattleSceneUnitStore& units,
        const BattleStatusVfx& statusVfx,
        const std::deque<BattleAttackEffect>& attackEffects,
        bool isFormationPreview,
        const BattleVfxProjector& project,
        std::pmr::memory_resource* frameMemory) const;

    static void renderRefractedBattleScene(
        Texture* scene,
        std::span<const BattleAirTearingRing> rings,
        BattleAirTearingMesh& mesh,
        std::pmr::memory_resource* frameMemory,
        std::optional<Rect> sceneSource = std::nullopt);

    static void queueFloatingTextGlyphs(ScenePreloader::LoadQueue& loads, const std::string& skillNames);
    static void drawBattleFloatingTexts(std::span<BattleFloatingTextDraw> labels);

    static std::optional<BattleRoleEchoRenderState> roleEchoRenderState(
        const BattleSceneUnitStore& units,
        const BattleRoleEchoEffect& effect);

    static TextureWarpper* fightGroupTexture(TextureGroup* group, int index);
    static BattleFightLayout readBattleFightLayout(TextureGroup* group);
    static double renderGroundY(const Pointf& position);
    static Color calculateHurtFlashColor(
        const std::unordered_map<int, int>& hurtFlashTimers,
        int unitId,
        const Color& baseColor);

private:
    void prepareLights(const BattleSceneUnitStore& units, const std::deque<BattleAttackEffect>& attackEffects,
        const BattleGroundSlam& groundSlams, const BattleAreaEffectSnapshot& areaEffects, bool isFormationPreview);
    BattleFogOfWar fog_;
    std::unique_ptr<Texture, decltype(&SDL_DestroyTexture)> fog_texture_{nullptr, SDL_DestroyTexture};
    std::vector<Pointf> fog_allies_;
    std::vector<BattleFogLight> battle_lights_;
    std::vector<Color> fog_shades_;
};

#endif // KYS_SRC_BATTLE_SCENE_RENDER_COMMON_H
