#include "BattleSceneHades.h"
#include "ChessBattleMapDefinition.h"
#include "battle/BattlePresentation.h"
#include "battle/BattleRuntimeRules.h"
#include "ChessAutomaticAdvanceResult.h"
#include "ChessProgressionPlan.h"
#include "GameUtil.h"
#include "Audio.h"
#include "BattleLogPresenter.h"
#include "BattleLogView.h"
#include "BattlePositionSwap.h"
#include "BattleReport.h"
#include "Button.h"
#include "ChessBattleOverview.h"
#include "BattleSceneHud.h"
#include "BattleScenePauseControl.h"
#include "BattleSetupFactory.h"
#include "ChessGameSession.h"
#include "ChessGuiBattleFlow.h"
#include "ChessPvp.h"
#include "ChessUiCommon.h"
#include "Engine.h"
#include "SystemSettings.h"
#include "TextureManager.h"
#include "UiFlow.h"
#include "Weather.h"
#include "battle/BattlePresentationVisuals.h"

#include <boost/cobalt/race.hpp>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory_resource>
#include <numbers>
#include <utility>

namespace
{
constexpr int BATTLE_COORD_COUNT = BATTLEMAP_COORD_COUNT;

bool supportsPaperBattleView()
{
    return KysChess::supportsFullMapEarthCanvas(Engine::getInstance()->getMaxTextureSize(), GameUtil::isLegacyBrowser());
}

class ReplayBattleLoading final : public UiScreen<bool>
{
public:
    explicit ReplayBattleLoading(const KysChess::BattleAssetPreparation& assets)
        : UiScreen(UiLayer::Overlay), assets_(assets)
    {
        auto* skip = addChild<Button>("跳過本戰", UiRect{758, 578, 148, 44}, 18);
        skip->onClick(resultAction(false));
        onShortcut(SDLK_S, resultAction(false));
    }

    void draw() override
    {
        using namespace KysChess::ChessUiStyle;
        popupSurface({352, 562, 576, 76});
        label(assets_.loading() ? "正在載入戰場 · " + assets_.activeLabel() : "正在準備戰鬥", 18, 376, 578, ink, 364);
        panel(376, 612, 356, 6, scrollRail);
        panel(376, 612, int(356 * assets_.fraction()), 6, gold);
    }

private:
    const KysChess::BattleAssetPreparation& assets_;
};

struct BattleSceneRuntimeFrameEffects final : BattleSceneFrameEffects
{
    void playEffectSound(int effectSoundId) override
    {
        Audio::getInstance()->playESound(effectSoundId);
    }

    void playAttackSound(int attackSoundId) override
    {
        Audio::getInstance()->playASound(attackSoundId);
    }

    void rumble(int lowFrequency, int highFrequency, int durationMs) override
    {
        Engine::getInstance()->gamepads.rumble(lowFrequency, highFrequency, durationMs);
    }
};
}    // namespace

BattleSceneHades::BattleSceneHades(
    KysChess::ChessGameSession& session, std::optional<int> playbackSpeed,
    std::optional<int> pauseAtFrame, bool pauseOnDeath) :
    UiScreen(UiLayer::World), session_transition_source_(&session),
    playback_speed_override_(playbackSpeed),
    pause_at_frame_(pauseAtFrame),
    pause_on_death_(pauseOnDeath),
    frame_applier_({
        scene_units_,
        attack_effects_,
        role_echo_effects_,
        text_effects_,
        area_effects_,
        hurt_flash_timers_,
        rand_,
        pos_,
        result_,
        playback_pacing_,
        camera_shake_updates_remaining_,
        jitter_.x,
        jitter_.y,
        camera_,
    })
{
    onShortcut(SDLK_O, [this]
        {
            toggleCameraMode();
        });
    onShortcut(SDLK_SPACE, [this]
        {
            if (!formation_preview_runtime_)
            {
                toggleBattlePause();
            }
        });
    onShortcut(SDLK_F, [this]
        {
            if (!formation_preview_runtime_)
            {
                cycleBattleSpeed();
            }
        });
    onShortcut(SDLK_L, [this](UiFlow ui) -> UiTask<void>
        {
            if (!formation_preview_runtime_)
            {
                co_await openBattleLog(std::move(ui));
            }
        });
    rand_.set_seed();
    onBack([this]
        {
            dismissPieceInspector();
        });
    previous_music_ = Audio::getInstance()->getCurrentMusic();
    battle_map_.initialize(COORD_COUNT);
    assert(session.state().preparedBattle);
    assert(session.state().preparedBattle->chosenMapId >= 0);
    setID(session.state().preparedBattle->chosenMapId);
}

const KysChess::Battle::BattleRuntimeSession* BattleSceneHades::activeRuntimeSession() const
{
    if (formation_preview_runtime_)
    {
        return &*formation_preview_runtime_;
    }
    return session_transition_source_->presentationBattleRuntime();
}
BattleSceneHades::~BattleSceneHades()
{
    Audio::getInstance()->playMusic(KysChess::isChessSceneMusic(previous_music_) ? KysChess::getRandomChessMusic() : previous_music_);
}

void BattleSceneHades::setID(int id)
{
    battle_id_ = id;
    const auto& content = session_transition_source_->content();
    const auto map = content.battleMaps().find(id);
    assert(map != content.battleMaps().end());
    const bool pvpArena = session_transition_source_->state().preparedBattle->layout
        == KysChess::PreparedChessBattleLayout::PvpArena;
    const int battlefieldId = pvpArena
        ? KysChess::ChessPvpMapLayout::BattlefieldId
        : map->second.battlefieldId;
    const auto battlefield = content.battlefields().find(battlefieldId);
    assert(battlefield != content.battlefields().end());
    const auto visualTheme = KysChess::chessBattleThemeForSession(
        session_transition_source_->state(), content);
    battle_map_.loadBattlefield(battlefield->second, visualTheme.biomeTheme);
    battle_atmosphere_.configure(battlefield->second, visualTheme.biomeTheme, visualTheme.milestone);
}

bool BattleSceneHades::isManualCameraEnabled() const
{
    return battle_paused_
        || !focus_.autoCenter()
        || active_paper_battle_view_;
}

BattleSceneCameraBounds BattleSceneHades::makeCameraBounds() const
{
    return {
        static_cast<float>(COORD_COUNT * TILE_W * 2),
        static_cast<float>(COORD_COUNT * TILE_H * 2),
        static_cast<float>(render_center_x_),
        static_cast<float>(render_center_y_),
    };
}

Pointf BattleSceneHades::clampCameraCenterForActiveView(Pointf center) const
{
    return active_paper_battle_view_
        ? BattleScenePaperRenderer::clampCameraCenter(center)
        : BattleSceneCamera::clampCenter(center, makeCameraBounds());
}

std::vector<int> BattleSceneHades::initializeSceneRuntime(
    const KysChess::Battle::BattleRuntimeSession& runtime)
{
    dismissPieceInspector();
    piece_hit_targets_.clear();
    bar_hit_targets_.clear();
    auto added = scene_units_.initialize(runtime);
    render_common_.resetFogOfWar(battle_map_, COORD_COUNT, TILE_W);
    air_tearing_mesh_.reserve();
    air_tearing_.clear();
    ground_slams_.clear();
    status_vfx_.clear();
    status_vfx_units_.clear();
    for (const auto& record : runtime.runtime().units.all()) status_vfx_units_.push_back(snapshotBattleStatusVfx(record));
    status_vfx_.synchronize(runtime.runtime().movement.frame, status_vfx_units_, {}, {});

    const auto cameraCenter = KysChess::chessGuiInitialBattleCameraCenter(
        runtime.runtimeUnits(),
        [this](int x, int y) { return battle_map_.pos45To90(x, y); });
    pos_ = cameraCenter.world;
    playback_pacing_ = {};
    camera_shake_updates_remaining_ = 0;
    jitter_ = {};
    half_speed_step_on_next_render_ = true;
    battle_paused_ = false;
    camera_.reset(pos_);
    pos_ = clampCameraCenterForActiveView(pos_);
    return added;
}

void BattleSceneHades::initializeScenePresentationUnits(const std::vector<int>& unitIds)
{
    auto* textures = TextureManager::getInstance();
    for (const int unitId : unitIds)
    {
        const auto& unit = scene_units_.requireRuntimeUnit(unitId);
        auto* group = textures->getTextureGroup(std::format("fight/fight{:03}", unit.fighterId));
        auto& presentation = scene_units_.requirePresentation(unitId);
        presentation.fightGroup = group;
        scene_units_.setFightFrames(unitId, BattleSceneRenderCommon::readBattleFightLayout(group),
            group->getFileContent("melee-contact.txt"));
        for (const int pic : KysChess::battleFightIdleFrameIndices(presentation.fightLayout))
        {
            if (auto* idle = BattleSceneRenderCommon::fightGroupTexture(group, pic))
            {
                idle->load();
                const auto bounds = idle->alphaBounds();
                if (const auto* pose = idle->fighterPose())
                {
                    const float top = (BattleSceneRenderMath::classicRoleInfoAnchorZ(idle->dy, bounds)
                        + pose->root.y) * pose->scale;
                    presentation.classicRoleInfoAnchorZ = std::max(presentation.classicRoleInfoAnchorZ, top);
                    presentation.paperRoleInfoAnchorZ = presentation.classicRoleInfoAnchorZ;
                    continue;
                }
                presentation.classicRoleInfoAnchorZ = std::max(presentation.classicRoleInfoAnchorZ,
                    BattleSceneRenderMath::classicRoleInfoAnchorZ(idle->dy, bounds));
                presentation.paperRoleInfoAnchorZ = std::max(presentation.paperRoleInfoAnchorZ,
                    BattleSceneRenderMath::paperRoleInfoAnchorZ(idle->dy, bounds));
            }
        }
    }
}

void BattleSceneHades::initializeFormationPreviewRuntime()
{
    assert(session_transition_source_);
    assert(session_transition_source_->state().phase == KysChess::ChessSessionPhase::BattlePreparation);
    assert(session_transition_source_->state().preparedBattle);
    auto input = KysChess::BattleSetupFactory::build(
        *session_transition_source_->state().preparedBattle,
        session_transition_source_->content(),
        session_transition_source_->state().options.battleFrameLimit);
    auto creation = KysChess::Battle::BattleRuntimeSession::createInitialized(std::move(input));
    formation_preview_runtime_.emplace(std::move(creation.session));
    initializeSceneRuntime(*formation_preview_runtime_);
}

void BattleSceneHades::initializeSessionBattleRuntime()
{
    assert(session_transition_source_);
    const auto* runtime = session_transition_source_->pendingBattleRuntime();
    const auto* initialization = session_transition_source_->pendingBattleInitialization();
    assert(runtime);
    assert(initialization);
    initializeScenePresentationUnits(initializeSceneRuntime(*runtime));

    KysChess::Battle::BattlePresentationFrame frame;
    frame.visualEvents = initialization->visualEvents;
    frame.logEvents = initialization->logEvents;
    mapBattleWugongVisuals(frame, session_transition_source_->content());
    if (!frame.logEvents.empty() || !frame.visualEvents.empty())
    {
        BattleSceneRuntimeFrameEffects effects;
        frame_applier_.apply(frame, effects, makeCameraBounds(), isManualCameraEnabled() || focus_.following());
    }

}

std::pmr::monotonic_buffer_resource BattleSceneHades::frameMemory()
{
    // The background and inspector draw sequentially. Each pass releases all
    // scratch before the next one reuses the scene's backing store.
    constexpr std::size_t bytes = 128 * 1024;
    if (frame_memory_storage_.empty()) frame_memory_storage_.resize(bytes);
    return std::pmr::monotonic_buffer_resource(frame_memory_storage_.data(), frame_memory_storage_.size());
}

void BattleSceneHades::drawBackground()
{
    // The fighter can move out from under a stationary mouse between input events.
    if (focus_.unitId() >= 0 && !focus_.pinned() && !piece_press_ && isInputOwner())
    {
        const auto& pointer = PointerInput::instance();
        const auto point = pointer.logicalPointerUiPosition();
        if (!pointer.hasMouseHover() || (battleControlLayout().hitTest(point) == BattleControlId::None
            && battleScenePieceAtPoint(piece_hit_targets_, point, bar_hit_targets_) != focus_.unitId()))
            dismissPieceInspector();
    }
    piece_hit_targets_.clear();
    bar_hit_targets_.clear();
    status_bar_draws_.clear();
    const bool isFormationPreview = formation_preview_runtime_.has_value();
    render_common_.updateFogOfWar(scene_units_);
    if (focus_.unitId() >= 0 && !render_common_.unitVisibleInFog(scene_units_, focus_.unitId(), isFormationPreview))
        dismissPieceInspector();
    if (const auto position = focus_.followPosition(scene_units_))
        pos_ = clampCameraCenterForActiveView(*position);

    auto memory = frameMemory();
    auto& center = framing_.center ? *framing_.center : pos_;
    if (active_paper_battle_view_)
    {
        if (framing_.lens) paper_renderer_.setLens(*framing_.lens);
        paper_renderer_.draw(
            {
                .common = render_common_,
                .battleMap = battle_map_,
                .sceneUnits = scene_units_,
                .lightingRenderer = battle_lighting_renderer_,
                .atmosphere = battle_atmosphere_,
                .areaEffects = area_effects_,
                .groundSlams = ground_slams_,
                .airTearing = air_tearing_,
                .airTearingMesh = air_tearing_mesh_,
                .statusVfx = status_vfx_,
                .attackEffects = attack_effects_,
                .roleEchoEffects = role_echo_effects_,
                .textEffects = text_effects_,
                .hurtFlashTimers = hurt_flash_timers_,
                .activeRuntimeSession = activeRuntimeSession(),
                .cameraPos = center,
                .jitterX = jitter_.x,
                .jitterY = jitter_.y,
                .renderCenterX = render_center_x_,
                .renderCenterY = render_center_y_,
                .viewWidthRegion = view_width_region_,
                .viewSumRegion = view_sum_region_,
                .cameraShakeUpdatesRemaining = camera_shake_updates_remaining_,
                .cameraAutoCenter = !framing_.center && focus_.autoCenter() && !focus_.following(),
                .battlePaused = battle_paused_,
                .isFormationPreview = isFormationPreview,
                .battleEnded = result_ >= 0,
                .inspectedUnitId = focus_.unitId(),
                .pieceHitTargets = piece_hit_targets_,
                .barHitTargets = bar_hit_targets_,
                .statusBarDraws = status_bar_draws_,
                .showBars = framing_.hud != Framing::Hud::None,
                .showText = framing_.hud == Framing::Hud::Full,
            },
            &memory);
    }
    else
    {
        classic_renderer_.draw(
            {
                .common = render_common_,
                .battleMap = battle_map_,
                .sceneUnits = scene_units_,
                .lightingRenderer = battle_lighting_renderer_,
                .atmosphere = battle_atmosphere_,
                .areaEffects = area_effects_,
                .groundSlams = ground_slams_,
                .airTearing = air_tearing_,
                .airTearingMesh = air_tearing_mesh_,
                .statusVfx = status_vfx_,
                .attackEffects = attack_effects_,
                .roleEchoEffects = role_echo_effects_,
                .textEffects = text_effects_,
                .hurtFlashTimers = hurt_flash_timers_,
                .activeRuntimeSession = activeRuntimeSession(),
                .cameraPos = center,
                .jitterX = jitter_.x,
                .jitterY = jitter_.y,
                .renderCenterX = render_center_x_,
                .renderCenterY = render_center_y_,
                .viewWidthRegion = view_width_region_,
                .viewSumRegion = view_sum_region_,
                .closeUpActive = camera_.closeUpActive(),
                .isFormationPreview = isFormationPreview,
                .battleEnded = result_ >= 0,
                .inspectedUnitId = focus_.unitId(),
                .pieceHitTargets = piece_hit_targets_,
                .barHitTargets = bar_hit_targets_,
                .statusBarDraws = status_bar_draws_,
                .showBars = framing_.hud != Framing::Hud::None,
                .showText = framing_.hud == Framing::Hud::Full,
            },
            &memory);
    }
    Weather::getInstance()->draw();
}

void BattleSceneHades::draw()
{
    if (framing_.hud != Framing::Hud::Full) return;
    if (!formation_preview_runtime_)
    {
        BattleSceneHud::drawBattleClockPanel(
            activeRuntimeSession()->runtime().movement.frame,
            Engine::getInstance()->presentedFps());
    }
    BattleSceneHud::drawBattleControls({
        .isFormationPreview = formation_preview_runtime_.has_value(),
        .playbackSpeed = playback_speed_override_.value_or(SystemSettings::getInstance()->data().battleSpeed),
        .paperView = active_paper_battle_view_,
        .canPaperView = supportsPaperBattleView(),
        .cameraAutoCenter = focus_.autoCenter(),
        .followingUnit = focus_.following(),
        .paused = battle_paused_,
        .canPause = canToggleBattlePause(),
        .battleEnded = result_ >= 0,
        .replay = replaying(),
    });
    if (!formation_preview_runtime_) drawPieceInspector();
}

void BattleSceneHades::switchBattleViewMode(bool paperView)
{
    scene_units_.resetPaperFacing();
    paper_touch_.reset();
    control_press_.reset();
    invalidatePointerOwnership();
    active_paper_battle_view_ = paperView;
    pos_ = clampCameraCenterForActiveView(pos_);
    jitter_ = {};
    if (paperView)
    {
        if (battle_map_.ensurePaperEarthTexture(render_center_x_, render_center_y_))
        {
            paper_renderer_.invalidateGroundCache();
        }
        if (!Engine::getInstance()->getTexture("earth_base"))
        {
            active_paper_battle_view_ = false;
        }
    }
    if (active_paper_battle_view_)
    {
        paper_renderer_.onViewActivated();
    }
    else
    {
        if (battle_map_.ensureClassicEarthTexture(render_center_x_, render_center_y_))
        {
            classic_renderer_.invalidateBuildings();
        }
        camera_.reset(pos_);
    }
}

Widget::PointerResult BattleSceneHades::handleControlInput(
    Widget& owner, const PointerEvent& event, const BattleControlLayout& controls)
{
    using enum BattleControlId;
    const auto hit = controls.hitTest(event.uiPosition);
    if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT && hit != None)
    {
        control_press_ = {hit, event.uiPosition};
        return PointerResult::Captured;
    }
    if (control_press_ && event.phase != PointerPhase::Wheel)
    {
        if (event.phase == PointerPhase::ButtonUp)
        {
            auto press = *std::exchange(control_press_, std::nullopt);
            if (press.matches(controls, event.uiPosition)) owner.activate(battleControlAction(press, event.uiPosition));
        }
        return PointerResult::Handled;
    }
    if (event.phase == PointerPhase::Wheel && (hit == InspectorEffects || hit == InspectorPrevious || hit == InspectorNext))
    {
        inspector_layout_.page = std::clamp(inspector_layout_.page - int(event.wheel.y),
            0, std::max(0, int(inspector_layout_.pages.size()) - 1));
        return PointerResult::Handled;
    }
    return PointerResult::Ignored;
}

Widget::PointerResult BattleSceneHades::onPointerEvent(const PointerEvent& event)
{
    if (event.phase == PointerPhase::Cancel)
    {
        piece_press_.reset();
        paper_touch_.reset();
        control_press_.reset();
        camera_.cancelDrag();
        return PointerResult::Handled;
    }
    const auto controls = battleControlLayout();

    const auto result = handleControlInput(*this, event, controls);
    if (result != PointerResult::Ignored) return result;

    if (piece_press_ && event.phase != PointerPhase::Wheel)
    {
        if (event.uiPosition.distanceTo(*piece_press_) > 10) pressed_unit_id_ = -1;
        if (event.phase == PointerPhase::ButtonUp)
        {
            if (event.insidePresent && pressed_unit_id_ >= 0) selectPiece(pressed_unit_id_);
            piece_press_.reset();
        }
        return PointerResult::Handled;
    }
    if (event.phase == PointerPhase::Motion && !focus_.pinned() && !camera_.manualDragging()
        && !Engine::checkMouseButtonPress(SDL_BUTTON_RIGHT)
        && controls.hitTest(event.uiPosition) == BattleControlId::None)
    {
        const int hovered = event.insidePresent ? battleScenePieceAtPoint(piece_hit_targets_, event.uiPosition, bar_hit_targets_) : -1;
        if (hovered != focus_.unitId()) inspector_layout_.page = 0;
        focus_.hover(hovered);
    }
    if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT && event.insidePresent)
    {
        pressed_unit_id_ = battleScenePieceAtPoint(piece_hit_targets_, event.uiPosition, bar_hit_targets_);
        if (pressed_unit_id_ >= 0)
        {
            piece_press_ = event.uiPosition;
            return PointerResult::Captured;
        }
        dismissPieceInspector();
    }

    // Drags started on the battlefield must still receive mouse-up events so moving into a panel does not stick the camera.
    if (controls.hitTest(event.uiPosition) != BattleControlId::None && !camera_.manualDragging())
        return PointerResult::Handled;

    if (active_paper_battle_view_)
    {
        if (event.phase == PointerPhase::Motion && Engine::checkMouseButtonPress(SDL_BUTTON_RIGHT))
        {
            auto* engine = Engine::getInstance();
            paper_renderer_.handleOrbitDrag(event.uiDelta.x, event.uiDelta.y, engine->getUIWidth(), engine->getUIHeight());
        }
        else if (event.phase == PointerPhase::Wheel) paper_renderer_.handleMouseWheel(event.wheel.y);
        else return PointerResult::Ignored;
        return PointerResult::Handled;
    }

    if (auto center = camera_.handleManualInput(event, pos_, makeCameraBounds(), isManualCameraEnabled())) pos_ = *center;
    if (event.phase == PointerPhase::ButtonDown && camera_.manualDragging()) return PointerResult::Captured;
    return camera_.manualDragging() || event.phase == PointerPhase::ButtonUp ? PointerResult::Handled : PointerResult::Ignored;
}

TouchPolicy BattleSceneHades::touchPolicy() const
{
    return active_paper_battle_view_ ? TouchPolicy::DirectTouch : TouchPolicy::PrimaryPointer;
}

void BattleSceneHades::onDirectTouch(const PointerEvent& sample)
{
    // Resolve at press time, as with a mouse. A dash can move the unit before touch-up.
    if (sample.phase == PointerPhase::ButtonDown)
        touch_unit_id_ = battleScenePieceAtPoint(piece_hit_targets_, sample.uiPosition, bar_hit_targets_);
    const auto action = paper_touch_.process(sample, battleControlLayout());
    using enum PaperCameraTouchAction::Type;
    switch (action.type)
    {
    case Tap: selectPiece(touch_unit_id_); break;
    case ControlActivated: activate(battleControlAction(action.press, sample.uiPosition)); break;
    case PanActivated:
        focus_.setAutoCenter(false);
        [[fallthrough]];
    case Pan:
    case Pair:
        paper_renderer_.applyCameraGesture(action, pos_);
        break;
    case None: break;
    }
}

bool BattleSceneHades::canToggleBattlePause() const
{
    return pause_on_death_ || battleSceneCanTogglePause(result_);
}

void BattleSceneHades::toggleBattlePause()
{
    setBattlePaused(!battle_paused_);
}

void BattleSceneHades::setBattlePaused(bool paused)
{
    if (paused && !canToggleBattlePause())
    {
        return;
    }
    battle_paused_ = paused;
}

BattleLogViewModel BattleSceneHades::makeInBattleLogModel() const
{
    auto model = BattleLogPresenter().present(makePostBattleSummary(), session_transition_source_->presentationBattleReport());
    model.title = "即時戰鬥日誌";
    model.live = true;
    model.paused = battle_paused_;
    model.finished = result_ >= 0;
    if (!model.finished) model.resultText = battle_paused_ ? "已暫停" : "戰鬥中";
    if (!model.finished) model.totalFrames = activeRuntimeSession()->runtime().movement.frame;
    return model;
}

UiTask<void> BattleSceneHades::confirmBattleSurrender(UiFlow& ui)
{
    if (result_ >= 0)
    {
        co_return;
    }

    const bool wasPaused = battle_paused_;
    setBattlePaused(true);
    invalidatePointerOwnership();
    const bool surrender = co_await KysChess::confirmChessAction(ui,
        {.title = "是否結束本場戰鬥？", .accept = "確認投降（本場判負）", .cancel = "繼續戰鬥", .destructive = true});
    invalidatePointerOwnership();
    if (!surrender)
    {
        setBattlePaused(wasPaused);
        co_return;
    }

    applyBattleAdvance(session_transition_source_->surrenderBattle());
    playback_pacing_ = {};
    camera_shake_updates_remaining_ = 0;
    jitter_ = {};
    camera_.reset(pos_);
    setBattlePaused(false);
}

void BattleSceneHades::cycleBattleSpeed()
{
    if (playback_speed_override_)
        playback_speed_override_ = nextBattleSpeedSetting(*playback_speed_override_);
    else
    {
        auto* settings = SystemSettings::getInstance();
        auto updated = settings->snapshot();
        updated.battleSpeed = nextBattleSpeedSetting(updated.battleSpeed);
        settings->update(updated);
    }
    half_speed_step_on_next_render_ = true;
}

void BattleSceneHades::togglePaperBattleView()
{
    if (!supportsPaperBattleView()) return;
    const bool nextPaperView = !active_paper_battle_view_;
    switchBattleViewMode(nextPaperView);
    if (replaying()) return;
    auto* settings = SystemSettings::getInstance();
    auto updated = settings->snapshot();
    if (updated.paperBattleView != active_paper_battle_view_)
    {
        updated.paperBattleView = active_paper_battle_view_;
        settings->update(updated);
    }
}

UiTask<void> BattleSceneHades::openBattleLog(UiFlow ui)
{
    BattleLogView log(makeInBattleLogModel(), [this, &log] {
        toggleBattlePause();
        log.update(makeInBattleLogModel());
    });
    co_await ui.run(log, refreshLog(ui, log));
}

void BattleSceneHades::toggleCameraMode()
{
    focus_.setAutoCenter(!focus_.autoCenter());
    camera_.reset(pos_);
    if (focus_.autoCenter() && active_paper_battle_view_)
    {
        paper_renderer_.updateAutoCenter(pos_, scene_units_, true);
    }
    else if (focus_.autoCenter())
    {
        pos_ = camera_.updateAuto(pos_, scene_units_, makeCameraBounds());
    }
}

UiAction BattleSceneHades::battleControlAction(BattleControlPress press, UiPoint release)
{
    return [this, press, release](UiFlow ui) -> UiTask<> {
        switch (press.control)
        {
        case BattleControlId::InspectorPrevious:
            inspector_layout_.page = std::max(0, inspector_layout_.page - 1);
            break;
        case BattleControlId::InspectorNext:
            inspector_layout_.page = std::min(std::max(0, int(inspector_layout_.pages.size()) - 1), inspector_layout_.page + 1);
            break;
        case BattleControlId::InspectorBody:
        case BattleControlId::InspectorEffects:
            focus_.pinInspector();
            if (const auto* mark = inspectorDurationAt(release); mark && mark->frame.contains(press.start))
                co_await KysChess::chessGlossaryAction(mark->frame, mark->topic)(ui);
            break;
        case BattleControlId::Pause:
            toggleBattlePause();
            break;
        case BattleControlId::Speed:
            cycleBattleSpeed();
            break;
        case BattleControlId::PaperView:
            togglePaperBattleView();
            break;
        case BattleControlId::CameraMode:
            toggleCameraMode();
            break;
        case BattleControlId::Log:
            co_await openBattleLog(std::move(ui));
            break;
        case BattleControlId::Surrender:
            if (replaying()) leaveReplayBattle(ReplayExit::Skip);
            else co_await confirmBattleSurrender(ui);
            break;
        case BattleControlId::ReplayTimeline: leaveReplayBattle(ReplayExit::Timeline); break;
        case BattleControlId::ReplayRestart: leaveReplayBattle(ReplayExit::Restart); break;
        case BattleControlId::ReplayAutoSkip: leaveReplayBattle(ReplayExit::AutoSkip); break;
        default: std::unreachable();
        }
    };
}

int BattleSceneHades::getPlaybackUpdatesThisRender()
{
    switch (playback_speed_override_.value_or(SystemSettings::getInstance()->data().battleSpeed))
    {
    case 0:
        half_speed_step_on_next_render_ = true;
        return 2;
    case 2:
    {
        const int steps = half_speed_step_on_next_render_ ? 1 : 0;
        half_speed_step_on_next_render_ = !half_speed_step_on_next_render_;
        return steps;
    }
    default:
        half_speed_step_on_next_render_ = true;
        return 1;
    }
}

UiTask<void> BattleSceneHades::advanceBattlePlayback(UiFlow& ui)
{
    const int steps = battle_paused_ ? 0 : getPlaybackUpdatesThisRender();
    for (int step = 0; step < steps && !battle_paused_ && (result_ < 0 || playback_pacing_.active()); ++step)
    {
        co_await advanceBattleStep(ui, step > 0 && !playback_pacing_.active());
    }
}

UiTask<void> BattleSceneHades::advanceBattleStep(UiFlow& ui, bool extraPlaybackStep)
{
    auto* engine = Engine::getInstance();
    const auto step = playback_pacing_.advance();
    // Settle advances corpses, numbers, impacts, and camera on the same presentation frame; everything freezes on the final hold.
    if (result_ >= 0 && step != BattlePlaybackStep::AdvanceCombat) co_return;
    if (camera_shake_updates_remaining_ > 0)
    {
        jitter_.x = rand_.rand_int(3) - rand_.rand_int(3);
        jitter_.y = rand_.rand_int(3) - rand_.rand_int(3);
        --camera_shake_updates_remaining_;
    }
    else
    {
        jitter_ = {};
    }
    if (step == BattlePlaybackStep::HitStop)
    {
        engine->gamepads.rumble(100, 100, 50);
        co_return;
    }
    camera_.decreaseCloseUp();
    if (!focus_.following() && !camera_.closeUpActive())
    {
        if (isManualCameraEnabled())
        {
            pos_ = clampCameraCenterForActiveView(pos_);
        }
        else
        {
            pos_ = camera_.updateAuto(pos_, scene_units_, makeCameraBounds());
        }
    }

    if (step == BattlePlaybackStep::AdvanceCombat)
    {
        ageHurtFlashTimers();
        co_await advanceBattleSimulation(ui, extraPlaybackStep);
    }
}

BattlePostBattleSummary BattleSceneHades::makePostBattleSummary() const
{
    return scene_units_.makePostBattleSummary(result_);
}

UiTask<void> BattleSceneHades::advanceBattleSimulation(UiFlow& ui, bool extraPlaybackStep)
{
    advanceBattlePresentationEffects(attack_effects_, true, extraPlaybackStep);
    advanceBattleRoleEchoEffects(role_echo_effects_, true);
    air_tearing_.advance();
    ground_slams_.advance();
    if (result_ < 0)
    {
        applyBattleAdvance(session_transition_source_->advanceAutomatic(1));
    }
    else
    {
        // Only impacts, knockdowns, and damage numbers continue settling; feigned-death timers, ground, and battle state stay frozen.
        scene_units_.advancePostBattleMotion();
    }
    advanceScenePresentationFrame();
    co_return;
}

void BattleSceneHades::applyBattleAdvance(KysChess::ChessAutomaticAdvanceResult advance)
{
    KysChess::Battle::BattlePresentationFrame frame;
    assert(advance.frames.size() <= 1);
    initializeScenePresentationUnits(scene_units_.synchronizeRuntimeUnits());
    if (!advance.frames.empty())
    {
        frame = std::move(advance.frames.front());
    }
    const auto* runtime = activeRuntimeSession();
    assert(runtime);
    mapBattleWugongVisuals(frame, session_transition_source_->content());
    if (!advance.frames.empty())
    {
        status_vfx_units_.clear();
        for (const auto& record : runtime->runtime().units.all()) status_vfx_units_.push_back(snapshotBattleStatusVfx(record));
        status_vfx_.synchronize(frame.frame, status_vfx_units_, frame.logEvents, frame.visualEvents);
    }
    BattleSceneRuntimeFrameEffects effects;
    frame_applier_.apply(frame, effects, makeCameraBounds(), isManualCameraEnabled() || focus_.following());
    if (result_ >= 0) status_vfx_.clear();
    if (pause_at_frame_ && frame.frame >= *pause_at_frame_)
    {
        setBattlePaused(true);
        pause_at_frame_.reset();
    }
    if (pause_on_death_ && std::ranges::any_of(frame.gameplayEvents, [](const auto& event)
        { return event.type == KysChess::Battle::BattleGameplayEventType::UnitDied; }))
    {
        setBattlePaused(true);
    }
    for (const auto& event : frame.visualEvents)
    {
        if (event.type == KysChess::Battle::BattleVisualEventType::ProjectileHit)
        {
            const auto contact = BattleSceneFrameApplierDetail::impactPosition(event, scene_units_);
            air_tearing_.addImpact(event, contact);
            ground_slams_.addImpact(event, contact);
        }
    }
    if (active_paper_battle_view_)
    {
        for (const auto& event : frame.gameplayEvents)
        {
            if (event.type == KysChess::Battle::BattleGameplayEventType::UnitDied)
            {
                constexpr int PAPER_DEATH_SHAKE_FRAMES = 60;
                camera_shake_updates_remaining_ = std::max(camera_shake_updates_remaining_, PAPER_DEATH_SHAKE_FRAMES);
                break;
            }
        }
    }
    KysChess::captureChessGuiBattleCompletion(
        completed_action_result_,
        advance.completedAction,
        session_transition_source_->state().lastBattleOutcome,
        result_);
}

void BattleSceneHades::ageHurtFlashTimers()
{
    // Update hit flash timers
    for (auto it = hurt_flash_timers_.begin(); it != hurt_flash_timers_.end();)
    {
        it->second--;
        if (it->second <= 0)
        {
            it = hurt_flash_timers_.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void BattleSceneHades::advanceScenePresentationFrame()
{
    scene_units_.decreaseTransientPresentationState();

    // Update floating text
    {
        for (auto& te : text_effects_)
        {
            te.Frame++;
        }
        for (auto it = text_effects_.begin(); it != text_effects_.end();)
        {
            if (it->Frame >= BattleTextLifetimeFrames)
            {
                it = text_effects_.erase(it);
            }
            else
            {
                it++;
            }
        }
    }
}

void BattleSceneHades::updateCameraControls()
{
    if (active_paper_battle_view_)
    {
        paper_renderer_.handleKeyboardControls(pos_, focus_);
    }
}

void BattleSceneHades::beginPreview()
{
    battle_paused_ = false;
    active_paper_battle_view_ = battleSceneInitialPaperView(
        SystemSettings::getInstance()->data().paperBattleView,
        session_transition_source_->state().options.positionSwapEnabled);
    focus_.setAutoCenter(!SystemSettings::getInstance()->data().manualCamera);

    Engine::getInstance()->getUISize(render_center_x_, render_center_y_);
    render_center_x_ /= 2;
    render_center_y_ /= 2;
    view_width_region_ = render_center_x_ / TILE_W / 2 + 3;
    view_sum_region_ = render_center_y_ / TILE_H + 2;
    battle_map_.makeEarthTexture(render_center_x_, render_center_y_, active_paper_battle_view_);
    if (active_paper_battle_view_ && !Engine::getInstance()->getTexture("earth_base"))
    {
        active_paper_battle_view_ = false;
    }

    initializeFormationPreviewRuntime();
    setVisible(true);
}

// Studio and the interactive calibration screen both use the formation scene.
// Keep the same on-screen facing while orbiting the stage.
void BattleSceneHades::previewFighters(const Framing& frame, std::span<const PreviewFighter> poses, BattleFighterView* view)
{
    using namespace KysChess::Battle;
    assert(frame.center);
    if (paperView() != frame.lens.has_value()) switchBattleViewMode(frame.lens.has_value());
    const float angle = frame.lens ? frame.lens->radians : 0;
    const Pointf right = paperView() ? Pointf{-std::sin(angle), std::cos(angle)} : Pointf{1, 0};
    const Pointf toward = paperView() ? Pointf{std::cos(angle), std::sin(angle)} : Pointf{0, 1};
    BattleRuntimeState state;
    const auto rules = makeHadesBattleRuntimeRules(TILE_W, COORD_COUNT);
    constexpr int fallenStyle = -2;
    for (const auto& pose : poses)
    {
        auto* group = TextureManager::getInstance()->getTextureGroup(std::format("fight/fight{:03}", pose.fighterId));
        const auto counts = BattleSceneRenderCommon::readBattleFightLayout(group).counts;
        if (pose.facing < 0 || pose.facing >= Towards_None || !group->getTextureCount()
            || pose.style < fallenStyle || pose.style >= int(counts.size())
            || pose.frame < 0 || pose.frame >= (pose.style < 0 ? 1 : counts[pose.style]))
            throw std::runtime_error("Invalid fighter preview animation");
        BattleRuntimeUnitRecord unit;
        unit.id = int(state.units.size());
        unit.fighterId = pose.fighterId;
        unit.alive = pose.style != fallenStyle;
        const auto dir = KysChess::Battle::realTowardsFromFaceTowards(pose.facing);
        unit.motion.facing = right * dir.x + toward * dir.y;
        unit.motion.position = *frame.center + right * pose.x + toward * pose.y;
        unit.animation.actType = unit.alive ? pose.style : -1;
        unit.animation.actFrame = pose.frame;
        state.units.append(std::move(unit));
    }
    render_common_.fighterView = view;
    formation_preview_runtime_.emplace(std::move(state));
    initializeScenePresentationUnits(initializeSceneRuntime(*formation_preview_runtime_));
    attack_effects_.clear();
    for (const auto& unit : scene_units_.runtimeUnits())
    {
        const auto& pose = poses[unit.id];
        if (!pose.impactFrom) continue;
        const float from = *pose.impactFrom * std::numbers::pi_v<float> / 180;
        // Reproduce a radial approach at the match's standard speed and hit
        // radius. Feed the same events as combat, with a fixed target pose.
        const auto towardTarget = right * -std::cos(from) + toward * -std::sin(from);
        BattleVisualEvent shot;
        shot.type = pose.impactStep < 0 ? BattleVisualEventType::ProjectileMoved : BattleVisualEventType::ProjectileHit;
        shot.attackForm = BattleAttackForm::Ranged;
        shot.visualEffectId = KysChess::VFX_DEFAULT_WUGONG;
        shot.targetUnitId = shot.effectId = unit.id;
        shot.velocity = towardTarget * rules.castGeometry.projectileSpeed;
        shot.position = unit.motion.position - towardTarget * rules.meleeAttackHitRadius
            + shot.velocity * std::min(pose.impactStep, 0);
        shot.durationFrames = 48;
        const auto first = attack_effects_.size();
        frame_applier_.applyVisualEvent(shot);
        for (size_t i = first; i < attack_effects_.size(); ++i)
        {
            auto& effect = attack_effects_[i];
            if (pose.impactStep < 0) effect.Frame = 32 + pose.impactStep;
            else
            {
                effect.Frame += pose.impactStep;
                effect.ImpactFrames = std::max(0, effect.ImpactFrames - pose.impactStep);
            }
            if (pose.rawImpact) effect.ContactOffset = Pointf{};
        }
    }
    std::erase_if(attack_effects_, [](const BattleAttackEffect& effect) { return effect.Frame >= effect.TotalFrame; });
    setFraming(frame);
}

void BattleSceneHades::revealFighters(int fighterId)
{
    std::vector<int> ids;
    for (const auto& unit : scene_units_.runtimeUnits())
        if (unit.fighterId == fighterId) ids.push_back(unit.id);
    initializeScenePresentationUnits(ids);
}

UiTask<void> BattleSceneHades::editFormation(UiFlow& ui)
{
    BattlePositionSwap preview(*this);
    co_await ui.run(preview);
}

void BattleSceneHades::swapFormationPositions(int first, int second)
{
    const auto result = session_transition_source_->beginAction({
        .type = KysChess::ChessActionType::SwapPositions,
        .chessInstanceId = first,
        .targetChessInstanceId = second,
    });
    assert(result.accepted);
    // Early list drags are already included when the preview is created.
    if (formation_preview_runtime_) formation_preview_runtime_->swapSetupUnitPositions(first, second);
}

void BattleSceneHades::leaveReplayBattle(ReplayExit action)
{
    // The viewer owns a disposable session. Leaving it must never issue a surrender.
    replayExit_ = action;
    complete(-1);
}

UiTask<int> BattleSceneHades::run(UiFlow& ui, KysChess::BattleAssetPreparation& preparation,
    const KysChess::ChessAction* recorded, bool autoSkip)
{
    auto& view = *this;
    boost::scope::scope_exit cleanup([&]
        {
            Engine::getInstance()->destroyTexture("earth_base");
        });

    assert(view.session_transition_source_);
    {
        // Keep drawing the hub until the battlefield is ready to be previewed.
        auto preview = ui.openWithoutInput(view);
        view.setVisible(false);
        if (recorded)
        {
            ReplayBattleLoading progress(preparation);
            auto load = [&]() -> UiTask<> {
                co_await preparation.run(ui, *view.session_transition_source_, view);
                progress.complete(true);
            };
            if (!co_await ui.run(progress, load()))
            {
                replayExit_ = ReplayExit::Skip;
                co_return -1;
            }
        }
        else co_await preparation.run(ui, *view.session_transition_source_, view);
    }

    if (recorded)
    {
        replayToolbar_ = autoSkip ? BattleReplayToolbar::AutoSkip : BattleReplayToolbar::Manual;
        // Direct touch uses the HUD layout instead of the widget tree.
        const auto layout = battleControlLayout();
        auto command = [&](BattleControlId id, const char* text) {
            if (auto rect = layout.rect(id))
                addChild<Button>(text, *rect, 17)->onClick(battleControlAction({id, {}}, {}));
        };
        command(BattleControlId::ReplayTimeline, "重播 · 時間軸");
        command(BattleControlId::ReplayRestart, "重播本戰");
        command(BattleControlId::ReplayAutoSkip, "自動跳戰");
        onShortcut(SDLK_S, [this] { leaveReplayBattle(ReplayExit::Skip); });
    }
    const auto started = view.session_transition_source_->beginAction(
        recorded ? *recorded : KysChess::ChessAction{.type = KysChess::ChessActionType::StartBattle});
    assert(started.accepted && started.transitionPending);
    view.initializeSessionBattleRuntime();
    view.formation_preview_runtime_.reset();
    // Cloud assets finish loading with combat preparation, so defer sky setup until combat begins.
    view.paper_renderer_.resetSky();
    if (SystemSettings::getInstance()->data().paperBattleView && !view.active_paper_battle_view_)
    {
        view.switchBattleViewMode(true);
    }
    else
    {
        view.paper_renderer_.onViewActivated();
    }
    if (view.active_paper_battle_view_)
    {
        // Preserve the classic-view center selected during runtime initialization.
        view.focus_.setAutoCenter(battlePaperCameraAutoCenterAfterEntry());
    }
    Audio::getInstance()->playMusic(preparation.battleMusicId());
    co_return co_await ui.run(view, playback(ui));
}

UiTask<void> BattleSceneHades::playback(UiFlow ui)
{
    // Arena death-pause also holds on the final fallen unit and finishes only after resuming.
    while (result_ < 0 || playback_pacing_.active() || battle_paused_)
    {
        co_await ui.nextAnimationTick();
        if (ui.ownsInput(*this) && !actionRunning())
        {
            updateCameraControls();
        }
        co_await advanceBattlePlayback(ui);
    }
    // Keep any open battle log or dialog after combat ends; exit the battlefield once it closes.
    while (!ui.ownsInput(*this) || actionRunning())
    {
        co_await ui.nextAnimationTick();
    }
    completed_scene_run_ = true;
    complete(result_);
}

UiTask<void> BattleSceneHades::refreshLog(UiFlow ui, BattleLogView& log)
{
    for (;;)
    {
        co_await ui.nextAnimationTick();
        log.update(makeInBattleLogModel());
    }
}

BattleControlLayout BattleSceneHades::battleControlLayout() const
{
    auto layout = makeBattleControlLayout(Engine::getInstance()->getUIWidth(), replayToolbar_);
    if (focus_.unitId() >= 0 && !formation_preview_runtime_)
        addBattleInspectorControls(layout, inspector_layout_);
    return layout;
}

void BattleSceneHades::selectPiece(int unitId)
{
    if (unitId != focus_.unitId()) inspector_layout_.page = 0;
    focus_.select(unitId);
    if (focus_.following()) camera_.reset(pos_);
}

void BattleSceneHades::dismissPieceInspector()
{
    selectPiece(-1);
}

void BattleSceneHades::drawPieceInspector()
{
    if (focus_.unitId() >= 0 && !formation_preview_runtime_) inspector_hint_seen_ = true;
    const auto* session = activeRuntimeSession();
    if (!session)
    {
        inspector_durations_.clear();
        return;
    }
    static const BattleReport previewReport;
    const auto& report = formation_preview_runtime_ ? previewReport : session_transition_source_->presentationBattleReport();
    auto memory = frameMemory();
    inspector_durations_ = drawBattleSceneInspector(session->runtime(), session_transition_source_->content(),
        report, piece_hit_targets_, focus_.unitId(), inspector_layout_,
        Engine::getInstance()->getUIWidth(), !formation_preview_runtime_ && !inspector_hint_seen_, &memory);
}

const KysChess::ChessTermMark* BattleSceneHades::inspectorDurationAt(UiPoint position) const
{
    const auto found = std::ranges::find_if(inspector_durations_, [position](const auto& mark)
    {
        return mark.frame.contains(position);
    });
    return found == inspector_durations_.end() ? nullptr : &*found;
}

void BattleSceneHades::drawTopmostOverlay()
{
    if (framing_.hud == Framing::Hud::Full) drawInspectorTooltip();
}

void BattleSceneHades::drawInspectorTooltip() const
{
    const auto& pointer = PointerInput::instance();
    if (!pointer.hasMouseHover()) return;
    if (const auto* mark = inspectorDurationAt(pointer.logicalPointerUiPosition()))
        KysChess::drawChessGlossaryPreview(mark->topic, mark->frame);
}
