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
    static constexpr int gutter = 20;

    explicit UiScrollArea(Keys keys = Keys::All) : keys_(keys) { setPointerBehavior(PointerBehavior::Gesture); }

    void layout(UiRect frame, UiSize content)
    {
        maximum_ = {float(std::max(0, content.w - frame.w)), float(std::max(0, content.h - frame.h))};
        // A missing scrollbar must not intercept the buttons alongside the viewport.
        setFrame({frame.x, frame.y, frame.w + (maximum_.y > 0 ? gutter : 0), frame.h + (maximum_.x > 0 ? gutter : 0)});
        if (following_) offset_.y = maximum_.y;
        scrollBy({});
    }

    UiRect viewport() const
    {
        auto view = bounds();
        if (maximum_.y > 0) view.w -= gutter;
        if (maximum_.x > 0) view.h -= gutter;
        return view;
    }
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

    bool wheel(UiPoint delta)
    {
        const auto before = offset_;
        following_ = false;
        scrollBy({-delta.x * 36, -delta.y * 36});
        return before != offset_;
    }

    // A sibling can forward Home/End and Page keys without taking focus away from a button.
    bool routeScrollKey(UiNavigation nav)
    {
        assert(nav.isScrollKey());
        return onNavigate(nav);
    }

    bool scroll(UiNavigation nav)
    {
        using enum UiNavigation::Action;
        UiPoint delta{};
        if (nav.dx() && keys_ == Keys::All) delta.x = nav.dx() * 30.f;
        else if (nav.dy() && keys_ != Keys::Pages) delta.y = nav.dy() * 30.f;
        else if (nav.isPage()) delta.y = float(nav.step() * std::max(1, viewport().h - 30));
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
        return boost::scope::scope_exit([this] {
            UIRenderer::getInstance()->popClip();
            drawScrollbars();
        });
    }

    void drawScrollbars() const
    {
        using namespace KysChess::ChessUiStyle;
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        for (auto axis : {Vertical, Horizontal})
        {
            const auto bar = scrollbar(axis);
            if (!bar) continue;
            const bool vertical = axis == Vertical;
            const bool active = drag_ == axis;
            const bool hover = pointerOver() && bar->track.contains(pointer);
            // Keep the whole gutter draggable. Only the centered rail and handle are painted.
            const int center = int(vertical ? bar->track.center().x : bar->track.center().y);
            const auto strip = [=](int start, int length, int width, Color color) {
                const int edge = center - width / 2;
                UIRenderer::getInstance()->fillRoundedRect(color, vertical ? edge : start, vertical ? start : edge,
                    vertical ? width : length, vertical ? length : width, std::min(width, length) / 2);
            };
            const int origin = int(vertical ? bar->track.y : bar->track.x);
            const int extent = int(vertical ? bar->track.h : bar->track.w);
            strip(origin, extent, 6, panelFill);
            strip(origin, extent, 2, scrollRail);
            const float start = vertical ? bar->thumb.y : bar->thumb.x;
            const int first = int(std::round(start));
            const int last = int(std::round(start + (vertical ? bar->thumb.h : bar->thumb.w)));
            const int width = active ? 12 : hover ? 10 : 8;
            strip(first, last - first, width, active ? gold : hover ? context : muted);
            if (last - first >= 24)
            {
                for (int offset : {-3, 0, 3})
                    strip((first + last) / 2 + offset, 1, width - 4, panelFill);
            }
        }
    }

protected:
    Keys keys_;
    bool onNavigate(UiNavigation nav) override
    {
        if (nav.isScrollKey() && maximum_.y == 0) return false;
        const auto before = offset_;
        if (scroll(nav) && (!nav.dy() || offset_ != before)) return true;
        if (!nav.dy() && nav.action != UiNavigation::Next && nav.action != UiNavigation::Previous) return false;
        // Let focus leave the scroll area at either end.
        focusChild(nextUiFocus(focusedIndex(), getChildCount(), nav.step(),
            [this](int i) { return getChild(i)->available(); }, false));
        return focusedChild() != nullptr;
    }
    // Both endpoints are in content coordinates, even if the list scrolls during a press.
    virtual bool onTap(UiPoint start, UiPoint end, const PointerEvent& event)
    {
        const auto origin = contentOrigin();
        for (int i = getChildCount() - 1; i >= 0; --i)
        {
            auto* link = getChild(i);
            if (!link->enabled() || !link->inSideUi(start + origin) || !link->inSideUi(end + origin)) continue;
            link->focus();
            link->activateTap(event);
            return false;
        }
        return true;
    }
    UiPoint contentOrigin() const { return UiPoint{float(bounds().x), float(bounds().y)} - offset_; }
    UiPoint contentPoint(UiPoint point) const { return point - contentOrigin(); }

private:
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
            return Bar{{x + view.w, y, gutter, extent}, {x + view.w, y + start, gutter, length}, scale};
        return Bar{{x, y + view.h, extent, gutter}, {x + start, y + view.h, length, gutter}, scale};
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
            return wheel(event.wheel) ? Handled : Ignored;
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
            dragTo(point);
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
