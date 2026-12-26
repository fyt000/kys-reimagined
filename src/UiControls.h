#pragma once

#include "UiFocus.h"
#include "UiRegion.h"
#include <functional>

struct UiFocusGroup : Widget
{
    explicit UiFocusGroup(UiFocusDirection direction = UiFocusDirection::Spatial) { setFocusNavigation(direction); }
};

// Reorder by key so a moving control keeps its focus, hover timer and captured press.
template<class Control>
class UiKeyedControls
{
public:
    using Key = typename Control::Key;
    explicit UiKeyedControls(Widget& owner, int first = 0) : owner_(owner), first_(first) {}

    void beginLayout() { next_ = first_; }

    template<class... Args>
    Control& place(Key key, UiRect frame, UiAction action, bool enabled, Args&&... args)
    {
        const int i = index(key);
        assert(i >= next_ && "Duplicate control key");
        if (i == owner_.getChildCount()) owner_.addChild<Control>(std::move(key), std::forward<Args>(args)...);
        owner_.moveChildTo(i, next_);
        auto& control = child(next_++);
        control.setFrame(frame).setEnabled(enabled);
        control.onClick(std::move(action));
        return control;
    }

    void endLayout()
    {
        while (owner_.getChildCount() > next_) owner_.removeChild(*owner_.children().back());
    }

    Control* find(const Key& key) const
    {
        int i = index(key);
        return i == owner_.getChildCount() ? nullptr : &child(i);
    }

private:
    Control& child(int i) const { return static_cast<Control&>(*owner_.getChild(i)); }
    int index(const Key& key) const
    {
        int i = first_;
        while (i < owner_.getChildCount() && child(i).key != key) ++i;
        return i;
    }
    Widget& owner_;
    int first_, next_{};
};

class UiChoice : public UiFocusGroup
{
public:
    UiChoice(int count, int selected, std::function<void(int)> changed) :
        UiFocusGroup(UiFocusDirection::Horizontal), selected_(selected), changed_(std::move(changed))
    {
        assert(selected >= 0 && selected < count);
        for (int i = 0; i < count; ++i) addChild<UiRegion>()->onClick([this, i] { select(i); });
        focusChild(selected);
    }

    UiRegion& option(int i) const { return static_cast<UiRegion&>(*getChild(i)); }
    int selected() const { return selected_; }

private:
    void select(int index)
    {
        focusChild(index);
        if (std::exchange(selected_, index) != index) changed_(index);
    }
    bool onNavigate(UiNavigation nav) override
    {
        // Treat the entire choice as one stop for Tab and the gamepad shoulders.
        if (nav.action == UiNavigation::Next || nav.action == UiNavigation::Previous)
            return parent() && parent()->navigateFocus(nav);
        if (!nav.dx()) return false;
        select(nextUiFocus(selected_, getChildCount(), nav.dx()));
        return true;
    }
    int selected_;
    std::function<void(int)> changed_;
};

class UiSlider : public UiRegion
{
public:
    UiSlider(UiRect row, int inset, int width, int& value, std::function<void()> changed) :
        UiRegion(row), inset_(inset), width_(width), value_(value), changed_(std::move(changed))
    {
        assert(width > 0);
        setPointerBehavior(PointerBehavior::Gesture);
    }

    int value() const { return value_; }

private:
    void edit(int value)
    {
        value = std::clamp(value, 0, 100);
        if (std::exchange(value_, value) != value) changed_();
    }
    bool onNavigate(UiNavigation nav) override
    {
        if (!nav.dx()) return false;
        edit(value_ + nav.dx() * 5);
        return true;
    }
    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        using enum PointerPhase;
        const bool press = event.phase == ButtonDown && event.button == SDL_BUTTON_LEFT;
        if (!press && event.phase != ButtonUp && !(event.phase == Motion && hasPointerCapture()))
            return PointerResult::Ignored;
        if (press) focus();
        edit(int(std::lround((event.uiPosition.x - bounds().x - inset_) * 100 / width_)));
        return press ? PointerResult::Captured : PointerResult::Handled;
    }
    int inset_, width_;
    int& value_;
    std::function<void()> changed_;
};
