#include "BattlePositionSwap.h"

#include "BattleSceneHades.h"
#include "Button.h"
#include "ChessGameSession.h"
#include "ChessUiStyle.h"
#include "UiGeometry.h"

#include <algorithm>
#include <cassert>
#include <format>

namespace Ui = KysChess::ChessUiStyle;

namespace
{
UiRect markerFrame(UiFloatRect frame)
{
    return {int(frame.x + frame.w / 2) - 11, int(frame.y + frame.h) - 7, 22, 7};
}
}

BattlePositionSwap::BattlePositionSwap(BattleSceneHades& scene) : scene_(scene)
{
    const auto actions = scene_.session_transition_source_->legalActions();
    const auto swap = std::ranges::find(actions, KysChess::ChessActionType::SwapPositions,
        &KysChess::ChessLegalActionDescriptor::type);
    assert(swap != actions.end());
    allies_ = swap->candidateIds;
    setBackgroundPolicy(UiBackground::PreviousScreen);
    auto* back = addChild<Button>();
    back->setText("返回戰前總覽")
        .setFontSize(Ui::Type::body)
        .setFlatStyle(188, 40)
        .setFlatIcon(Ui::Icon::Left)
        .setPosition(guideFrame_.x + guideFrame_.w - 196, guideFrame_.y + 4);
    auto close = resultAction(true);
    back->onClick(close);
    onBack(std::move(close));
    back->focus();
}

BattlePositionSwap::~BattlePositionSwap()
{
    scene_.camera_.cancelDrag();
    scene_.battle_control_capture_.reset();
    scene_.dismissPieceInspector();
    scene_.inspector_durations_.clear();
}

BattleControlLayout BattlePositionSwap::controls() const
{
    BattleControlLayout layout;
    if (scene_.focus_.unitId() >= 0) addBattleInspectorControls(layout, scene_.inspector_layout_);
    return layout;
}

int BattlePositionSwap::pieceAt(UiPoint point) const
{
    if (guideFrame_.contains(point) || controls().hitTest(point) != BattleControlId::None) return -1;
    // A marker sits at its piece's feet and can overlap a different piece's body.
    for (const auto& target : scene_.piece_hit_targets_)
        if (markerFrame(target.frame).contains(point) && std::ranges::contains(allies_, target.unitId))
            return target.unitId;
    return battleScenePieceAtPoint(scene_.piece_hit_targets_, point, scene_.bar_hit_targets_);
}

void BattlePositionSwap::inspect(int id)
{
    scene_.inspector_layout_.page = 0;
    scene_.focus_.inspect(id);
    lastSwap_.clear();
}

void BattlePositionSwap::release(int target)
{
    const int selected = scene_.focus_.unitId();
    const int first = gesture_->swapSource(selected, target, allies_);
    if (first >= 0)
    {
        scene_.swapFormationPositions(first, target);
        inspect(-1);
        lastSwap_ = std::format("已交換 {} 與 {} 的位置", scene_.scene_units_.requireRuntimeUnit(first).name,
            scene_.scene_units_.requireRuntimeUnit(target).name);
    }
    else if (!gesture_->dragging && gesture_->source == target)
    {
        inspect(selected == target ? -1 : target);
    }
}

Widget::PointerResult BattlePositionSwap::onPointerEvent(const PointerEvent& event)
{
    if (event.phase == PointerPhase::Cancel)
    {
        gesture_.reset();
        dropTarget_ = -1;
        scene_.camera_.cancelDrag();
        scene_.battle_control_capture_.reset();
        return PointerResult::Handled;
    }
    const auto result = scene_.handleControlInput(*this, event, controls());
    if (result != PointerResult::Ignored) return result;

    pointer_ = event.uiPosition;
    if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT && event.insidePresent)
    {
        if (guideFrame_.contains(pointer_)) return PointerResult::Handled;
        gesture_ = FormationGesture{pieceAt(pointer_), pointer_};
        if (gesture_->source < 0)
            scene_.camera_.handleManualInput(event, scene_.pos_, scene_.makeCameraBounds(), true);
        return PointerResult::Captured;
    }
    if (!gesture_ || (event.phase != PointerPhase::Motion && event.phase != PointerPhase::ButtonUp))
        return PointerResult::Ignored;

    const bool wasDragging = gesture_->dragging;
    gesture_->move(pointer_);
    if (gesture_->source < 0 && (gesture_->dragging || event.phase == PointerPhase::ButtonUp))
    {
        // Keep taps still, then apply the full movement once the pan threshold is crossed.
        auto pan = event;
        if (!wasDragging && event.phase == PointerPhase::Motion)
            pan.uiDelta = {pointer_.x - gesture_->start.x, pointer_.y - gesture_->start.y};
        if (auto center = scene_.camera_.handleManualInput(pan, scene_.pos_, scene_.makeCameraBounds(), true))
            scene_.pos_ = *center;
    }
    const int target = event.insidePresent ? pieceAt(pointer_) : -1;
    dropTarget_ = gesture_->dragging && gesture_->swapSource(-1, target, allies_) >= 0 ? target : -1;
    if (event.phase == PointerPhase::ButtonUp)
    {
        if (event.insidePresent) release(target);
        gesture_.reset();
        dropTarget_ = -1;
    }
    return PointerResult::Handled;
}

void BattlePositionSwap::drawGuide(bool draggingAlly)
{
    const auto [x, y, w, h] = guideFrame_;
    Ui::panel(x, y, w, h);
    Ui::asset("chess-preparation", Ui::iconId(Ui::Icon::Map), {x + 12, y + 12, 24, 24});
    Ui::label("地圖預覽", Ui::Type::sectionTitle, x + 44, y + 13, Ui::gold, 116);
    const int selected = scene_.focus_.unitId();
    std::string prompt = "拖曳空地移動鏡頭 · 點選棋子查看狀態";
    Color color = Ui::context;
    if (draggingAlly)
    {
        prompt = dropTarget_ < 0 ? "拖到另一枚我方棋子上交換陣位，移至空地放開取消"
            : std::format("放開與 {} 交換陣位", scene_.scene_units_.requireRuntimeUnit(dropTarget_).name);
        color = Ui::gold;
    }
    else if (selected >= 0)
    {
        prompt = std::format("已選 {} · 拖曳空地移動鏡頭 · 點空地取消", scene_.scene_units_.requireRuntimeUnit(selected).name);
        if (allies_.size() > 1 && std::ranges::contains(allies_, selected)) prompt += " · 點另一枚我方棋子交換陣位";
        color = Ui::gold;
    }
    else if (!lastSwap_.empty())
    {
        prompt = lastSwap_ + " · 拖曳空地移動鏡頭";
        color = Ui::positive;
    }
    else if (allies_.size() > 1) prompt += " · 拖曳或依序點選兩枚我方棋子交換陣位";
    Ui::label(prompt, Ui::Type::body, x + 164, y + 15, color, w - 372);
}

void BattlePositionSwap::draw()
{
    const auto& pointer = PointerInput::instance();
    const int hovered = pointer.hasMouseHover() && !gesture_ ? pieceAt(pointer.logicalPointerUiPosition()) : -1;
    const int dragged = gesture_ && gesture_->dragging && allies_.size() > 1
        && std::ranges::contains(allies_, gesture_->source) ? gesture_->source : -1;
    for (const auto& target : scene_.piece_hit_targets_)
    {
        const bool highlighted = target.unitId == dropTarget_ || target.unitId == dragged;
        const auto color = highlighted || scene_.focus_.unitId() == target.unitId ? Ui::gold : Ui::context;
        if (std::ranges::contains(allies_, target.unitId))
        {
            const auto [x, y, w, h] = markerFrame(target.frame);
            auto* renderer = UIRenderer::getInstance();
            renderer->fillRoundedRect(Ui::darkLabel, x, y, w, h, 3);
            renderer->fillRoundedRect(color, x + 2, y + 2, w - 4, h - 4, 1);
        }
        if (highlighted || target.unitId == hovered) drawBattleScenePieceOutline(target.frame, color);
    }
    scene_.drawPieceInspector();
    drawGuide(dragged >= 0);
    if (dragged >= 0)
    {
        const UiRect ghost{std::clamp(int(pointer_.x) - 22, 0, 1236), std::clamp(int(pointer_.y) - 54, 0, 676), 44, 44};
        Ui::panel(ghost.x, ghost.y, ghost.w, ghost.h, Ui::darkLabel);
        Ui::loadedAsset("head", scene_.scene_units_.requireRuntimeUnit(dragged).headId, UiGeometry::inset(ghost, 2));
    }
}

void BattlePositionSwap::drawTopmostOverlay()
{
    if (isInputOwner() && !gesture_) scene_.drawInspectorTooltip();
}
