#ifndef KYS_SRC_BATTLE_SCENE_HADES_H
#define KYS_SRC_BATTLE_SCENE_HADES_H

#include "BattleAirTearing.h"
#include "BattleAtmosphereRenderer.h"
#include "BattleGroundSlam.h"
#include "BattleLogViewModel.h"
#include "BattleMap.h"
#include "BattlePlaybackPacing.h"
#include "BattlePostBattleSummary.h"
#include "BattlePresentationEffects.h"
#include "BattleSceneCamera.h"
#include "BattleSceneClassicRenderer.h"
#include "BattleSceneControls.h"
#include "BattleSceneFrameApplier.h"
#include "BattleSceneInspector.h"
#include "BattleSceneMapState.h"
#include "BattleScenePaperRenderer.h"
#include "BattleSceneRenderCommon.h"
#include "BattleSceneUnitStore.h"
#include "BattleStatusVfx.h"
#include "BattleVfxRenderer.h"
#include "ChessSessionTypes.h"
#include "VisualRandom.h"
#include "UiFlow.h"
#include "battle/BattleRuntimeSession.h"
#include <cstddef>
#include <deque>
#include <memory_resource>
#include <optional>
#include <unordered_map>
#include <vector>

namespace KysChess
{
class BattleAssetPreparation;
class ChessGameSession;
struct ChessAutomaticAdvanceResult;
}

class BattleLogView;

class BattleSceneHades final : public UiScreen<int>
{
public:
    explicit BattleSceneHades(
        KysChess::ChessGameSession& session, std::optional<int> playbackSpeed = {},
        std::optional<int> pauseAtFrame = {}, bool pauseOnDeath = false);
    ~BattleSceneHades() override;

    struct Framing
    {
        enum class Hud { Full, Bars, None };
        Hud hud = Hud::Full;
        std::optional<Pointf> center;
        std::optional<BattleScenePaperRenderer::Lens> lens;
    };
    void setFraming(const Framing& frame) { framing_ = frame; }
    bool paperView() const { return active_paper_battle_view_; }
    struct PreviewFighter
    {
        int fighterId, facing, style, frame;
        float x{}, y{};
        std::optional<float> impactFrom;
        bool rawImpact{};
        int impactStep = 2;
    };
    void previewFighters(const Framing& frame, std::span<const PreviewFighter> poses, BattleFighterView* view = nullptr);
    const auto& pieceHitTargets() const { return piece_hit_targets_; }

    enum class ReplayExit { Finished, Skip, AutoSkip, Restart, Timeline };
    ReplayExit replayExit() const { return replayExit_; }
    [[nodiscard]] UiTask<int> run(UiFlow& ui, KysChess::BattleAssetPreparation& preparation,
        const KysChess::ChessAction* recorded = nullptr, bool autoSkip = false);

    void beginPreview();
    void revealFighters(int fighterId);
    UiTask<void> editFormation(UiFlow& ui);
    void swapFormationPositions(int first, int second);

    bool completedSceneRun() const { return completed_scene_run_; }

    const std::optional<KysChess::ChessActionResult>& completedActionResult() const
    {
        return completed_action_result_;
    }

    BattlePostBattleSummary makePostBattleSummary() const;

private:
    BattleReplayToolbar replayToolbar_ = BattleReplayToolbar::Hidden;
    bool replaying() const { return replayToolbar_ != BattleReplayToolbar::Hidden; }
    ReplayExit replayExit_ = ReplayExit::Finished;
    void leaveReplayBattle(ReplayExit action);
    friend class BattlePositionSwap;
    PointerResult handleControlInput(Widget& owner, const PointerEvent& event, const BattleControlLayout& controls);
    void setID(int id);
    void drawBackground() override;
    void draw() override;
    void drawTopmostOverlay() override;
    PointerResult onPointerEvent(const PointerEvent& event) override;
    void onDirectTouch(const PointerEvent& sample) override;
    TouchPolicy touchPolicy() const override;


    static constexpr int TILE_W = 36;
    static constexpr int TILE_H = 18;
    static constexpr int COORD_COUNT = BATTLEMAP_COORD_COUNT;
    VisualRandom rand_;
    int result_ = -1;
    int battle_id_{ };
    int previous_music_{ };
    int render_center_x_{ }, render_center_y_{ };
    int view_width_region_{ }, view_sum_region_{ };
    [[nodiscard]] UiTask<void> advanceBattleSimulation(UiFlow& ui, bool extraPlaybackStep);
    void ageHurtFlashTimers();
    void advanceScenePresentationFrame();
    UiAction battleControlAction(BattleControlPress press, UiPoint release);
    UiTask<void> playback(UiFlow ui);
    UiTask<void> refreshLog(UiFlow ui, BattleLogView& log);
    void drawPieceInspector();
    void drawInspectorTooltip() const;
    const KysChess::ChessTermMark* inspectorDurationAt(UiPoint position) const;
    BattleControlLayout battleControlLayout() const;
    void selectPiece(int unitId);
    void dismissPieceInspector();
    bool canToggleBattlePause() const;
    void toggleBattlePause();
    void setBattlePaused(bool paused);
    void updateCameraControls();
    BattleLogViewModel makeInBattleLogModel() const;
    [[nodiscard]] UiTask<void> confirmBattleSurrender(UiFlow& ui);
    [[nodiscard]] UiTask<void> openBattleLog(UiFlow ui);
    void applyBattleAdvance(KysChess::ChessAutomaticAdvanceResult advance);
    void cycleBattleSpeed();
    void togglePaperBattleView();
    void toggleCameraMode();

    std::vector<int> initializeSceneRuntime(const KysChess::Battle::BattleRuntimeSession& runtime);
    void initializeScenePresentationUnits(const std::vector<int>& unitIds);
    void initializeFormationPreviewRuntime();
    void initializeSessionBattleRuntime();
    const KysChess::Battle::BattleRuntimeSession* activeRuntimeSession() const;
    bool isManualCameraEnabled() const;
    void switchBattleViewMode(bool paperView);
    int getPlaybackUpdatesThisRender();
    [[nodiscard]] UiTask<void> advanceBattlePlayback(UiFlow& ui);
    [[nodiscard]] UiTask<void> advanceBattleStep(UiFlow& ui, bool extraPlaybackStep);
    BattleSceneCameraBounds makeCameraBounds() const;
    Pointf clampCameraCenterForActiveView(Pointf center) const;

    std::pmr::monotonic_buffer_resource frameMemory();
    std::vector<std::byte> frame_memory_storage_;
    std::vector<BattleStatusVfxUnit> status_vfx_units_;
    KysChess::ChessGameSession* session_transition_source_ = nullptr;
    std::optional<KysChess::ChessActionResult> completed_action_result_;
    std::optional<KysChess::Battle::BattleRuntimeSession> formation_preview_runtime_;
    std::unordered_map<int, int> hurt_flash_timers_;
    BattleSceneUnitStore scene_units_;
    std::deque<BattleAttackEffect> attack_effects_;
    std::deque<BattleRoleEchoEffect> role_echo_effects_;
    std::deque<BattleTextEffect> text_effects_;
    BattleAreaEffectSnapshot area_effects_;
    BattleSceneMapState battle_map_;
    BattleSceneRenderCommon render_common_;
    BattleSceneClassicRenderer classic_renderer_;
    BattleScenePaperRenderer paper_renderer_;
    BattleLightingRenderer battle_lighting_renderer_;
    BattleAtmosphereRenderer battle_atmosphere_;
    BattleAirTearing air_tearing_;
    BattleAirTearingMesh air_tearing_mesh_;
    BattleGroundSlam ground_slams_;
    BattleStatusVfx status_vfx_;
    Pointf pos_;
    Framing framing_;
    BattlePlaybackPacing playback_pacing_;
    Point jitter_{};
    int camera_shake_updates_remaining_{ };
    bool completed_scene_run_{ };
    bool half_speed_step_on_next_render_ = true;
    std::optional<int> playback_speed_override_;
    std::optional<int> pause_at_frame_;
    bool pause_on_death_{};
    bool battle_paused_ = false;
    bool active_paper_battle_view_ = false;
    BattleViewFocus focus_;
    BattleSceneCamera camera_;
    BattleSceneFrameApplier frame_applier_;
    BattleScenePaperCameraTouch paper_touch_;
    std::optional<BattleControlPress> control_press_;

    std::vector<BattleScenePieceHitTarget> piece_hit_targets_;
    std::vector<Engine::SquareTextureDraw> status_bar_draws_;
    std::vector<BattleScenePieceHitTarget> bar_hit_targets_;
    bool inspector_hint_seen_ = false;
    BattleInspectorLayout inspector_layout_{ };
    std::vector<KysChess::ChessTermMark> inspector_durations_;
    std::optional<UiPoint> piece_press_;
    int pressed_unit_id_ = -1;
    int touch_unit_id_ = -1;
};

#endif // KYS_SRC_BATTLE_SCENE_HADES_H
