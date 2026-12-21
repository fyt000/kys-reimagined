#pragma once

#include "GameUtil.h"
#include "UiGestures.h"
#include "UiScrollArea.h"
#include <functional>

// Fixed-height rows and multi-column cards share clipping, hit testing and keyboard reveal.
class UiGrid : public UiScrollArea
{
public:
    explicit UiGrid(std::function<void(int)> pick, Keys keys = Keys::All) : UiScrollArea(keys), pick_(std::move(pick)) {}
    void onDoubleClick(std::function<UiAction(int)> shortcut) { shortcut_ = std::move(shortcut); }
    void resetClicks() { clicks_.reset(); }

    void layoutChoices(UiRect frame, int count, int rowStep, int columns = 1, UiSize gap = {})
    {
        if (count_ != count || columns_ != columns) resetClicks();
        count_ = count;
        columns_ = columns;
        gap_ = gap;
        step_ = {(frame.w + gap.w) / columns, rowStep};
        const int rows = (count + columns - 1) / columns;
        layout(frame, {frame.w, rows * rowStep - gap.h});
    }

    int firstVisible() const { return int(offset().y) / step_.h * columns_; }
    int endVisible() const
    {
        int bottom = int(offset().y) + viewport().h;
        return std::min(count_, (bottom + step_.h - 1) / step_.h * columns_);
    }
    UiRect itemFrame(int i) const
    {
        return {bounds().x + i % columns_ * step_.w, bounds().y + i / columns_ * step_.h - int(offset().y),
            step_.w - gap_.w, step_.h - gap_.h};
    }
    int indexAt(UiPoint point) const { return viewport().contains(point) ? itemAt(contentPoint(point)) : -1; }

    void drawItems(int selected, auto drawItem) const
    {
        const auto clip = clipContent();
        const int hover = pointerOver() && !hasPointerCapture() ? indexAt(PointerInput::instance().logicalPointerUiPosition()) : -1;
        for (int i = firstVisible(); i < endVisible(); ++i)
            drawItem(i, itemFrame(i), KysChess::ChessUiStyle::ControlState{
                .hovered = hover == i, .selected = selected == i, .focused = selected == i && hasKeyboardFocus()});
    }

    void reveal(int i)
    {
        const float top = float(i / columns_ * step_.h) - offset().y;
        scrollBy({0, top < 0 ? top : std::max(0.f, top + step_.h - gap_.h - viewport().h)});
    }

protected:
    virtual void onItemTap(int index, const PointerEvent&) { pick_(index); }
    int count_{}, columns_ = 1;
    UiSize step_{1, 1}, gap_{};

    int itemAt(UiPoint point) const
    {
        const int x = int(point.x), y = int(point.y), column = x / step_.w;
        const int index = y / step_.h * columns_ + column;
        return column < columns_ && index < count_ && x % step_.w < step_.w - gap_.w
            && y % step_.h < step_.h - gap_.h ? index : -1;
    }

private:
    // The containing screen routes navigation when the grid shares focus with a detail panel.
    bool onNavigate(UiNavigation) override { return false; }
    bool onTap(UiPoint start, UiPoint end, const PointerEvent& event) final
    {
        const int index = itemAt(start);
        if (index < 0 || index != itemAt(end))
        {
            resetClicks();
            return false;
        }
        onItemTap(index, event);
        if (!shortcut_) return false;
        auto action = shortcut_(index);
        const bool touch = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
        if (!action) resetClicks();
        else if (clicks_.releaseInGrid(std::to_string(index), offset().y, event.clicks, event.timestamp, touch)) activate(action);
        return false;
    }

    std::function<void(int)> pick_;
    std::function<UiAction(int)> shortcut_;
    UiClickSequence clicks_;
};

class UiChoiceList : public UiGrid
{
public:
    explicit UiChoiceList(Keys keys = Keys::All) : UiGrid([this](int i) { select(i); activate(); }, keys) {}
    int selected() const { return selected_; }
    void select(int i)
    {
        assert(i >= 0 && i < count_);
        selected_ = i;
        reveal(i);
    }

protected:
    bool onNavigate(UiNavigation nav) override
    {
        using enum UiNavigation::Action;
        if (!count_) return false;
        int step = nav.step(columns_);
        // A forwarded shortcut moves the selection. Return should activate that choice.
        if (nav.isScrollKey()) focus();
        if (nav.action == First || nav.action == Last) step *= count_;
        else if (nav.isPage()) step *= columns_ * std::max(1, viewport().h / step_.h);
        else if (keys_ == Keys::Vertical && !nav.dy()) return false;
        select(std::clamp(selected_ + step, 0, count_ - 1));
        return true;
    }

private:
    int selected_{};
};
