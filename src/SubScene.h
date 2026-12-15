#ifndef KYS_SRC_SUB_SCENE_H
#define KYS_SRC_SUB_SCENE_H

#include "BattleAtmosphereRenderer.h"
#include "BiomeKit.h"
#include "ChessProgressionPlan.h"
#include "ScenePreloader.h"
#include "SubMapData.h"
#include "Scene.h"
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace KysChess
{
class ChessMod;
struct ChessHubSceneLayout;
}

class SubScene final : public Scene
{
public:
    SubScene();
    ~SubScene() override;
    [[nodiscard]] UiTask<int> run(UiFlow& ui);

    int getMapId() const { return submap_id_; }

    void setViewPosition(int x, int y)
    {
        view_x_ = x;
        view_y_ = y;
    }

    void setManViewPosition(int x, int y)
    {
        setManPosition(x, y);
        setViewPosition(x, y);
    }

    void tryWalk(int x, int y);

    static constexpr int kIntroPortraitHeadId = 115;

    static std::map<KysChess::BiomeKitPack, std::set<int>> collectSceneSprites(
        const KysChess::BiomeKitScenePlan& plan,
        const SubMapInfo* submapInfo);
    static std::set<int> walkFrameIds();
    static std::optional<KysChess::BiomeKitScenePlan> buildOpeningCourtyardPlan(const SubMapInfo& leiguMap);
    static void enqueueScenePreload(
        ScenePreloader::LoadQueue& loads,
        const KysChess::BiomeKitScenePlan& plan,
        const SubMapInfo* submapInfo,
        ScenePreloader::LoadPolicy policy = ScenePreloader::LoadPolicy::Required,
        bool includeIntroPortrait = false);
    static void enqueueOpeningCourtyardPreload(
        ScenePreloader::LoadQueue& loads,
        const SubMapInfo& leiguMap,
        ScenePreloader::LoadPolicy policy = ScenePreloader::LoadPolicy::Optional);
    static void prefetchOpeningCourtyardAssets(
        const ScenePreloader::AssetPrefetch& prefetch,
        const SubMapInfo& leiguMap);

    void restoreFromSave();
    [[nodiscard]] UiTask<void> preloadAssets(UiFlow& ui);
    [[nodiscard]] UiTask<void> advanceChessHub(UiFlow& ui);

private:
    int view_x_{ }, view_y_{ };
    static constexpr auto walkGroup = "chess-walk";
    static constexpr int MAN_PIC_COUNT = 7;
    int submap_id_{ };
    const SubMapInfo* submap_info_{ };
    int applied_hub_fight_ = -1;
    bool applied_hub_complete_{ };
    KysChess::ChessStageThemeId applied_hub_theme_{ };
    std::unique_ptr<KysChess::ChessMod> chess_mod_;
    KysChess::BiomeKitScenePlan biome_kit_plan_;
    BattleAtmosphereRenderer atmosphere_;
    std::vector<KysChess::BattleSilhouetteCaster> shadow_casters_;
    std::vector<SDL_Vertex> ground_vertices_;
    std::vector<int> ground_indices_;
    UiRect preparation_button_{ 1032, 20, 216, 60 };
    std::optional<Point> walk_target_;
    std::optional<UiPoint> last_motion_pointer_;

    Point resolvePointerTile(UiPoint uiPosition, int refX, int refY);
    void updateHoverCursor(UiPoint uiPosition);
    void approachGoTable(const KysChess::ChessHubSceneLayout& hub);
    bool walkingToEvent() const { return !way_que_.empty() && mouse_event_x_ >= 0 && mouse_event_y_ >= 0; }
    void syncChessHubScene();
    void drawBackground() override;
    PointerResult onPointerEvent(const PointerEvent& event) override;
    UiTask<void> checkEvent(UiFlow& ui, int x, int y, int facing = Towards_None);
    bool isBuilding(int x, int y);
    bool isWater(int x, int y);
    bool hasPassableInteraction(int x, int y);
    bool isCannotPassEvent(int x, int y);
    bool canWalk(int x, int y) override;

    int calManPic() const { return towards_ * MAN_PIC_COUNT + step_; }
    UiTask<void> openQuickChessMenu(UiFlow& ui);
    UiTask<void> initialize(UiFlow ui);
    UiTask<void> advance(UiFlow ui) override;
    UiTask<void> animate(UiFlow ui);
    UiTask<void> interact(UiFlow ui);
};

#endif // KYS_SRC_SUB_SCENE_H
