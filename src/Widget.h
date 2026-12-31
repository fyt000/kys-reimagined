#pragma once

#include "Engine.h"
#include "UiActions.h"
#include "UiNavigation.h"
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

class UiPresentation;
class UiSession;
struct TextInputState;

// Screens replace the previous controls, keeping the map. Dialogs dim their parent, overlays leave it unchanged.
enum class UiLayer { World, Screen, Dialog, Overlay };
enum class UiFocusDirection { Vertical, Horizontal, Spatial };

class Widget
{
    friend class UiSession;
    friend class UiSdlDriver;
    friend class UiPresentation;

public:
    using ShortcutKey = std::variant<SDL_Keycode, SDL_GamepadButton>;
    enum class PointerResult { Ignored, Handled, Captured, Clicked };

    explicit Widget(UiLayer layer = UiLayer::Screen) : layer_(layer) {}
    Widget(const Widget&) = delete;
    Widget& operator=(const Widget&) = delete;
    virtual ~Widget();

    template<class T, class... Args>
    T* addChild(Args&&... args)
    {
        assert(!dispatching_);
        auto child = std::make_unique<T>(std::forward<Args>(args)...);
        auto* result = child.get();
        child->Widget::parent_ = this;
        children_.push_back(std::move(child));
        return result;
    }

    Widget* parent() const { return parent_; }
    Widget* getChild(int i) const { return children_[i].get(); }
    const auto& children() const { return children_; }
    int getChildCount() const { return static_cast<int>(children_.size()); }
    void removeChild(Widget& child);
    void moveChildTo(int from, int to);
    void clearChildren();

    // Layout supplies absolute canvas coordinates for each widget, including children.
    Widget& setFrame(UiRect frame) { bounds_ = frame; return *this; }
    UiRect bounds() const { return bounds_; }
    bool inSideUi(UiPoint point) const { return visible_ && bounds_.contains(point); }
    Widget& setVisible(bool visible);
    Widget& setEnabled(bool enabled);
    bool getVisible() const { return visible_; }
    bool enabled() const { return enabled_; }
    bool available() const { return visible_ && enabled_; }

    // Screen actions are deferred until input dispatch returns. Previews run once on the frame clock.
    void onClick(UiAction action);
    void onOpen(UiAction action) { open_action_ = std::move(action); }
    void onBack(UiAction action) { back_action_ = std::move(action); }
    const UiAction& backAction() const { return back_action_; }
    void onShortcut(ShortcutKey key, UiAction action) { shortcuts_[key] = std::move(action); }
    void onHover(std::function<void()> preview, std::chrono::milliseconds delay = {});
    bool activate(const UiAction& action);
    bool activate() { return activate(click_action_); }
    // Called only after a click or a scrolling parent has accepted a tap.
    virtual bool activateTap(const PointerEvent&) { return activate(); }
    bool actionRunning() const;
    bool hasPointerCapture() const { return captured_ == this; }
    bool isInputOwner() const { return input_root_ == this; }

    void setFocusNavigation(UiFocusDirection direction) { focus_direction_ = direction; }
    bool navigateFocus(UiNavigation navigation);
    bool hasKeyboardFocus() const;
    void focus();
    Widget* focusedChild() const { return focused_child_; }
    int focusedIndex() const;
    void focusChild(int index);

    void dispatchInput(const SDL_Event& event, bool repeated = false);
    void dispatchPointerEvent(const PointerEvent& event);
    TextInputState& enableTextInput(UiRect area);

protected:
    enum class PointerBehavior { Passive, Click, Gesture };
    void setPointerBehavior(PointerBehavior behavior) { pointer_behavior_ = behavior; }
    void setRightClickBack(bool enabled) { right_click_back_ = enabled; }
    bool usesKeyboardFocus() const { return keyboard_; }
    bool hasShortcut(ShortcutKey key) const { return shortcuts_.contains(key); }
    const UiAction& clickAction() const { return click_action_; }
    bool pointerOver() const;
    bool drawHoverPreview();
    static void invalidatePointerOwnership();
    void invalidateInteractions();

    virtual void layout() {}
    virtual void drawBackground() {}
    virtual void draw() {}
    virtual void drawTopmostOverlay() {}
    virtual bool drawPreview() const { return false; }
    // Real-time controls can consume a button edge without dismissing an active drag.
    virtual bool onButtonInput(ShortcutKey, bool pressed, bool repeated) { return false; }
    virtual bool onNavigate(UiNavigation) { return false; }
    virtual PointerResult onPointerEvent(const PointerEvent&) { return PointerResult::Ignored; }
    virtual void onDirectTouch(const PointerEvent&) {}
    virtual TouchPolicy touchPolicy() const { return TouchPolicy::PrimaryPointer; }

private:
    UiRect bounds_{};
    using Clock = std::chrono::steady_clock;
    std::vector<std::unique_ptr<Widget>> children_;
    Widget* parent_{};
    Widget* focused_child_{};
    UiPresentation* presentation_{};
    std::shared_ptr<TextInputState> editor_;
    const UiLayer layer_;
    std::optional<UiFocusDirection> focus_direction_;
    PointerBehavior pointer_behavior_ = PointerBehavior::Passive;
    bool visible_ = true;
    bool enabled_ = true;
    bool right_click_back_ = true;
    bool keyboard_{};
    UiAction click_action_, back_action_, open_action_;
    std::map<ShortcutKey, UiAction> shortcuts_;
    std::function<void()> preview_;
    std::chrono::milliseconds hover_delay_{};

    // One active screen owns all physical pointer sequences, even when a modal interrupts dispatch.
    static inline Widget* input_root_{};
    static inline Widget* captured_{};
    static inline PointerIdentity capture_id_{};
    static inline Widget* hovered_{};
    static inline Clock::time_point hover_due_{};
    static inline bool dispatching_{};
    void layoutTree();
    void drawTree();
    std::shared_ptr<TextInputState> textInputTarget() const;
    virtual bool awaitingResult() const { return false; }
    void confirm(Widget* target, const PointerEvent* tap = nullptr);
    void updateHover(Clock::time_point now);
    Widget* hoverTarget();
    Widget* focusedLeaf();
    Widget* findPointerTarget(UiPoint point);
    bool contains(const Widget* target) const;
    PointerResult handlePointerEvent(const PointerEvent& event);
    static void cancelPointerCapture();
};
