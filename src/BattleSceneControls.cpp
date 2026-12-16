#include "BattleSceneControls.h"
#include "BattleSceneUnitStore.h"

#include <cassert>
#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

namespace
{
constexpr int ButtonSize = 64;
constexpr int ButtonGap = 8;
constexpr int ButtonMargin = 12;

}

std::optional<UiRect> BattleControlLayout::rect(BattleControlId id) const
{
    return rects_[static_cast<size_t>(id)];
}

BattleControlId BattleControlLayout::hitTest(UiPoint point) const
{
    for (size_t i = 0; i < rects_.size(); ++i)
    {
        if (rects_[i] && rects_[i]->contains(point))
        {
            return static_cast<BattleControlId>(i);
        }
    }
    return BattleControlId::None;
}

BattleControlLayout makeBattleControlLayout(int uiWidth)
{
    assert(uiWidth > 0);
    BattleControlLayout layout;
    const int right = uiWidth - ButtonMargin - ButtonSize;
    const int step = ButtonSize + ButtonGap;
    auto button = [&](int column, int row)
    {
        return UiRect{ right - column * step, ButtonMargin + row * step, ButtonSize, ButtonSize };
    };
    layout.set(BattleControlId::Pause, button(0, 0));
    layout.set(BattleControlId::Log, button(1, 0));
    layout.set(BattleControlId::Speed, button(2, 0));
    layout.set(BattleControlId::Surrender, button(0, 1));
    layout.set(BattleControlId::CameraMode, button(1, 1));
    layout.set(BattleControlId::PaperView, button(2, 1));
    return layout;
}

BattleInspectorLayout makeBattleInspectorLayout(std::span<const int> cardHeights, int page)
{
    BattleInspectorLayout layout;
    layout.pages.emplace_back();
    for (int row = 0; row < int(cardHeights.size()); ++row)
    {
        const int height = cardHeights[row];
        assert(height > 0 && height <= BattleInspectorLayout::effectCapacity);
        auto* current = &layout.pages.back();
        const int gap = current->rowCount > 0 ? BattleInspectorLayout::effectGap : 0;
        if (current->height + gap + height > BattleInspectorLayout::effectCapacity)
        {
            layout.pages.push_back({.firstRow = row});
            current = &layout.pages.back();
        }
        current->height += (current->rowCount > 0 ? BattleInspectorLayout::effectGap : 0) + height;
        ++current->rowCount;
    }
    layout.page = std::clamp(page, 0, int(layout.pages.size()) - 1);
    // Keep column height fixed across pages so paging does not shift controls under the cursor.
    const int height = layout.pages.size() > 1 ? BattleInspectorLayout::effectMaxHeight
        : BattleInspectorLayout::effectHeader + std::max(28, layout.pages.front().height) + 12;
    layout.effects = {16, BattleInspectorLayout::effectBottom - height, 276, height};
    return layout;
}

void addBattleInspectorControls(BattleControlLayout& controls, const BattleInspectorLayout& inspector)
{
    controls.set(BattleControlId::InspectorBody, BattleInspectorLayout::summary);
    controls.set(BattleControlId::InspectorEffects, inspector.effects);
    if (inspector.pages.size() > 1)
    {
        controls.set(BattleControlId::InspectorPrevious, BattleInspectorLayout::previous);
        controls.set(BattleControlId::InspectorNext, BattleInspectorLayout::next);
    }
}

int battleScenePieceAtPoint(std::span<const BattleScenePieceHitTarget> bodies, UiPoint point,
    std::span<const BattleScenePieceHitTarget> bars)
{
    // Bars are drawn above bodies. Pick the visible row when two bars overlap.
    for (const auto& bar : bars | std::views::reverse)
        if (bar.frame.contains(point)) return bar.unitId;

    int selected = -1;
    float nearest = std::numeric_limits<float>::max();
    for (const auto& target : bodies)
    {
        const auto& rect = target.frame;
        if (!rect.contains(point)) continue;
        const float distance = std::hypot(point.x - rect.x - rect.w / 2, point.y - rect.y - rect.h / 2);
        if (distance < nearest)
        {
            selected = target.unitId;
            nearest = distance;
        }
    }
    return selected;
}

void FormationGesture::move(UiPoint point)
{
    dragging = dragging || std::hypot(point.x - start.x, point.y - start.y) >= 8.0f;
}

int FormationGesture::swapSource(int selected, int target, std::span<const int> allies) const
{
    const int first = dragging ? source : selected;
    if ((!dragging && source != target) || first == target) return -1;
    return std::ranges::contains(allies, first) && std::ranges::contains(allies, target) ? first : -1;
}

std::optional<Pointf> BattleViewFocus::followPosition(const BattleSceneUnitStore& units) const
{
    if (!following()) return std::nullopt;
    const auto& unit = units.requireRuntimeUnit(unitId_);
    // Stay at the last living position while the player inspects a fallen fighter.
    if (!unit.alive && unit.feignedDeathFrames == 0) return std::nullopt;
    return units.presentationPosition(unitId_);
}

void BattleViewFocus::hover(int unitId)
{
    if (!pinned()) unitId_ = unitId;
}

void BattleViewFocus::inspect(int unitId)
{
    unitId_ = unitId;
    mode_ = unitId < 0 ? Mode::Hover : Mode::Inspect;
}

void BattleViewFocus::select(int unitId)
{
    unitId_ = unitId;
    mode_ = unitId < 0 ? Mode::Hover : Mode::Follow;
}

void BattleViewFocus::pinInspector()
{
    if (!pinned()) inspect(unitId_);
}

void BattleViewFocus::setAutoCenter(bool enabled)
{
    autoCenter_ = enabled;
    if (following()) mode_ = Mode::Inspect;
}

BattleControlId BattleControlCapture::onDown(PointerIdentity pointer, UiPoint point, const BattleControlLayout& layout)
{
    if (pointer_) return BattleControlId::None;
    const auto hit = layout.hitTest(point);
    if (hit != BattleControlId::None)
    {
        pointer_ = pointer;
        armed_ = hit;
    }
    return hit;
}

BattleControlId BattleControlCapture::onUp(PointerIdentity pointer, UiPoint point, const BattleControlLayout& layout)
{
    if (!pointer_ || *pointer_ != pointer) return BattleControlId::None;
    const auto armed = armed_;
    reset();
    return layout.hitTest(point) == armed ? armed : BattleControlId::None;
}

void BattleControlCapture::cancel(PointerIdentity pointer)
{
    if (pointer_ && *pointer_ == pointer) reset();
}

void BattleControlCapture::reset()
{
    pointer_.reset();
    armed_ = BattleControlId::None;
}
