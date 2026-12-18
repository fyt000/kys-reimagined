#pragma once

#include "ChessUiStyle.h"
#include "UiFocus.h"
#include "Widget.h"
#include <algorithm>
#include <cmath>

// The widget owns the viewport, both scrollbars and the one captured gesture.
class UiScrollArea : public Widget
{
public:
    enum class Keys { All, Vertical, Pages };

    explicit UiScrollArea(Keys keys = Keys::All) : keys_(keys) { setPointerBehavior(PointerBehavior::Gesture); }

    void layout(UiRect frame, UiSize content)
    {
        setFrame({frame.x, frame.y, frame.w + gutter, frame.h + gutter});
        maximum_ = {float(std::max(0, content.w - frame.w)), float(std::max(0, content.h - frame.h))};
        if (following_) offset_.y = maximum_.y;
        scrollBy({});
    }

    UiRect viewport() const { return {bounds().x, bounds().y, bounds().w - gutter, bounds().h - gutter}; }
    UiPoint offset() const { return offset_; }
    UiPoint maximum() const { return maximum_; }
    bool followingLatest() const { return following_; }

    void setFollowLatest(bool follow)
    {
        following_ = follow;
        if (follow) offset_.y = maximum_.y;
    }

    void scrollBy(UiPoint delta)
    {
        offset_.x = std::clamp(offset_.x + delta.x, 0.f, maximum_.x);
        offset_.y = std::clamp(offset_.y + delta.y, 0.f, maximum_.y);
    }

    bool scroll(UiNavigation nav)
    {
        using enum UiNavigation::Action;
        UiPoint delta{};
        if (nav.dx() && keys_ == Keys::All) delta.x = nav.dx() * 30.f;
        else if (nav.dy() && keys_ != Keys::Pages) delta.y = nav.dy() * 30.f;
        else if (nav.action == PageUp || nav.action == PageDown) delta.y = float(nav.step() * std::max(1, viewport().h - 30));
        else if (nav.action == First) delta.y = -offset_.y;
        else if (nav.action == Last) delta.y = maximum_.y - offset_.y;
        else return false;
        following_ = false;
        scrollBy(delta);
        return true;
    }

    [[nodiscard]] auto clipContent() const
    {
        UIRenderer::getInstance()->pushClip(viewport());
        return UiScopeExit([this] {
            UIRenderer::getInstance()->popClip();
            drawScrollbars();
        });
    }

    void drawScrollbars() const
    {
        using namespace KysChess::ChessUiStyle;
        auto fill = [](UiFloatRect area, Color color) {
            panel(int(area.x), int(area.y), int(area.w), int(area.h), color);
        };
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        for (auto axis : {Vertical, Horizontal})
            if (auto bar = scrollbar(axis))
            {
                fill(bar->track, quietFill);
                fill(bar->thumb, drag_ == axis ? gold : pointerOver() && bar->track.contains(pointer) ? context : muted);
            }
    }

protected:
    Keys keys_;
    bool onNavigate(UiNavigation nav) override
    {
        if (scroll(nav)) return true;
        if (!nav.dy() && nav.action != UiNavigation::Next && nav.action != UiNavigation::Previous) return false;
        // Let focus leave the scroll area at either end.
        focusChild(nextUiFocus(focusedIndex(), getChildCount(), nav.step(),
            [this](int i) { return getChild(i)->available(); }, false));
        return focusedChild() != nullptr;
    }
    // Both endpoints are in content coordinates, even if the list scrolls during a press.
    virtual bool onTap(UiPoint start, UiPoint end, const PointerEvent&)
    {
        const auto origin = contentOrigin();
        for (int i = getChildCount() - 1; i >= 0; --i)
        {
            auto* link = getChild(i);
            if (!link->enabled() || !link->inSideUi(start + origin) || !link->inSideUi(end + origin)) continue;
            link->focus();
            link->activate();
            return false;
        }
        return true;
    }
    UiPoint contentOrigin() const { return UiPoint{float(bounds().x), float(bounds().y)} - offset_; }
    UiPoint contentPoint(UiPoint point) const { return point - contentOrigin(); }

private:
    static constexpr int gutter = 20;
    enum Drag { Pending, Content, Vertical, Horizontal };
    struct Bar
    {
        UiFloatRect track, thumb;
        float scale;
    };

    std::optional<Bar> scrollbar(Drag axis) const
    {
        const bool vertical = axis == Vertical;
        const auto view = viewport();
        const float extent = float(vertical ? view.h : view.w);
        const float max = vertical ? maximum_.y : maximum_.x;
        if (max <= 0 || extent <= 0) return {};
        const float length = std::min(extent, std::max(32.f, extent * extent / (extent + max)));
        const float start = (extent - length) * (vertical ? offset_.y : offset_.x) / max;
        const float scale = extent > length ? max / (extent - length) : 0.f;
        const float x = float(bounds().x), y = float(bounds().y);
        if (vertical)
            return Bar{{x + view.w + 4, y, 16, extent}, {x + view.w + 4, y + start, 16, length}, scale};
        return Bar{{x, y + view.h + 4, extent, 16}, {x + start, y + view.h + 4, length, 16}, scale};
    }

    void dragTo(UiPoint point)
    {
        // Relative movement keeps the thumb anchored when the live log grows during a drag.
        const auto [dx, dy] = point - previous_;
        if (drag_ == Pending)
        {
            if (std::hypot(dx, dy) < 8) return;
            drag_ = Content;
        }
        following_ = false;
        if (drag_ == Content) scrollBy({-dx, -dy});
        else if (auto bar = scrollbar(drag_))
            scrollBy(drag_ == Vertical ? UiPoint{0, dy * bar->scale} : UiPoint{dx * bar->scale, 0});
        previous_ = point;
    }

    PointerResult onPointerEvent(const PointerEvent& event) final
    {
        using enum PointerResult;
        const auto point = event.uiPosition;
        switch (event.phase)
        {
        case PointerPhase::Wheel:
        {
            const auto before = offset_;
            following_ = false;
            scrollBy({-event.wheel.x * 36, -event.wheel.y * 36});
            return before == offset_ ? Ignored : Handled;
        }
        case PointerPhase::ButtonDown:
            if (event.button != SDL_BUTTON_LEFT) return Ignored;
            focus();
            previous_ = point;
            contentStart_ = contentPoint(point);
            for (auto axis : {Vertical, Horizontal})
            {
                auto bar = scrollbar(axis);
                if (!bar || !bar->track.contains(point)) continue;
                drag_ = axis;
                const auto& thumb = bar->thumb;
                if (!thumb.contains(point)) previous_ = thumb.center();
                dragTo(point);
                break;
            }
            return Captured;
        case PointerPhase::Motion:
            if (!hasPointerCapture()) return Ignored;
            dragTo(point);
            return Handled;
        case PointerPhase::ButtonUp:
            if (std::exchange(drag_, Pending) == Pending && viewport().contains(previous_) && viewport().contains(point)
                && onTap(contentStart_, contentPoint(point), event)) return Clicked;
            return Handled;
        case PointerPhase::Cancel:
            drag_ = Pending;
            return Handled;
        }
        return Ignored;
    }

    Drag drag_ = Pending;
    UiPoint offset_{}, maximum_{}, previous_{}, contentStart_{};
    bool following_{};
};
