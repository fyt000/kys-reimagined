#include "Widget.h"
#include "TextInputState.h"
#include "UiFocus.h"
#include "UiSession.h"
#include <ranges>

Widget::~Widget()
{
    invalidateInteractions();
}

void Widget::removeChild(Widget& child)
{
    assert(!dispatching_ && child.parent_ == this);
    if (focused_child_ == &child) focused_child_ = nullptr;
    child.invalidateInteractions();
    children_.erase(std::ranges::find(children_, &child, &std::unique_ptr<Widget>::get));
}

void Widget::clearChildren()
{
    assert(!dispatching_);
    focused_child_ = nullptr;
    for (const auto& child : children_) child->invalidateInteractions();
    children_.clear();
}

void Widget::moveChildTo(int from, int to)
{
    // Keyed layouts consume the next slot in order, so only the unplaced suffix can move.
    assert(!dispatching_ && from >= to && from < getChildCount());
    if (from != to) std::rotate(children_.begin() + to, children_.begin() + from, children_.begin() + from + 1);
}

Widget& Widget::setVisible(bool visible)
{
    if (visible_ && !visible) invalidateInteractions();
    visible_ = visible;
    return *this;
}

Widget& Widget::setEnabled(bool enabled)
{
    if (enabled_ && !enabled) invalidateInteractions();
    enabled_ = enabled;
    return *this;
}

void Widget::layoutTree()
{
    if (!visible_) return;
    layout();
    for (const auto& child : children_) child->layoutTree();
    if (focus_direction_ && (!focused_child_ || !focused_child_->available()))
    {
        focused_child_ = nullptr;
        navigateFocus({UiNavigation::Next});
    }
}

void Widget::drawTree()
{
    if (!visible_) return;
    draw();
    for (const auto& child : children_) child->drawTree();
}

void Widget::onClick(UiAction action)
{
    click_action_ = std::move(action);
    if (pointer_behavior_ == PointerBehavior::Passive) pointer_behavior_ = PointerBehavior::Click;
}

bool Widget::activate(const UiAction& action)
{
    auto* root = this;
    while (root->parent_) root = root->parent_;
    return action && root->presentation_ && root->presentation_->accept(action);
}

bool Widget::actionRunning() const
{
    return presentation_ && (!awaitingResult() || !presentation_->input_.waiting());
}

void Widget::confirm(Widget* target, const PointerEvent* tap)
{
    // A tap and a keyboard confirmation bubble to the same first binding. Custom gestures own their taps.
    while (target != this && !target->click_action_ && target->pointer_behavior_ != PointerBehavior::Gesture)
        target = target->parent_;
    if (!target->enabled_) return;
    if (tap) target->activateTap(*tap);
    else target->activate();
}

bool Widget::pointerOver() const
{
    const auto& pointer = PointerInput::instance();
    return input_root_ && !input_root_->keyboard_ && input_root_->contains(this)
        && (captured_ ? captured_->contains(this) : pointer.hasMouseHover()) && inSideUi(pointer.logicalPointerUiPosition());
}

void Widget::focus()
{
    for (auto* node = this; node->parent_; node = node->parent_) node->parent_->focused_child_ = node;
}

void Widget::focusChild(int index)
{
    focused_child_ = index >= 0 && index < getChildCount() ? getChild(index) : nullptr;
}

int Widget::focusedIndex() const
{
    if (!focused_child_) return -1;
    return int(std::ranges::find(children_, focused_child_, &std::unique_ptr<Widget>::get) - children_.begin());
}

bool Widget::hasKeyboardFocus() const
{
    if (!input_root_ || !input_root_->keyboard_) return false;
    for (auto* node = input_root_; node && node->available(); node = node->focused_child_)
        if (node == this) return true;
    return false;
}

bool Widget::navigateFocus(UiNavigation nav)
{
    if (children_.empty()) return false;
    const auto available = [this](int i) { return getChild(i)->available(); };
    if (nav.action == UiNavigation::Next || nav.action == UiNavigation::Previous
        || (focus_direction_ == UiFocusDirection::Vertical && nav.dy())
        || (focus_direction_ == UiFocusDirection::Horizontal && nav.dx()))
        focusChild(nextUiFocus(focusedIndex(), getChildCount(), nav.step(), available));
    else if ((!focus_direction_ || *focus_direction_ == UiFocusDirection::Spatial) && (nav.dx() || nav.dy()))
        focusChild(spatialUiFocus(focusedIndex(), getChildCount(), nav,
            [this](int i) { return getChild(i)->bounds(); }, available));
    else return false;
    return true;
}

void Widget::dispatchInput(const SDL_Event& event, bool repeated)
{
    if (!available()) return;
    // A composing field gets first refusal, even when one of its buttons has focus.
    if (auto editor = textInputTarget(); editor && editor->handle(event)) return;
    const bool key = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP;
    if (!key && event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.type != SDL_EVENT_GAMEPAD_BUTTON_UP)
    {
        if (PointerInput::instance().isApplicationContextMenuEvent(event)) activate(back_action_);
        return;
    }
    const ShortcutKey shortcut = key ? ShortcutKey(event.key.key) : ShortcutKey(SDL_GamepadButton(event.gbutton.button));
    const bool pressed = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    if (onButtonInput(shortcut, pressed, repeated || (key && event.key.repeat))) return;
    keyboard_ = true;
    auto* target = focusedLeaf();
    if (pressed)
    {
        for (;; target = target->parent_)
        {
            if (auto nav = uiNavigation(event, target->focus_direction_.has_value()))
            {
                nav->repeated |= repeated;
                if (target->onNavigate(*nav) || (target->focus_direction_ && target->navigateFocus(*nav))) return;
            }
            if (target == this) return;
        }
    }
    if (auto it = shortcuts_.find(shortcut); it != shortcuts_.end()) activate(it->second);
    else if (key ? event.key.key == SDLK_ESCAPE : event.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) activate(back_action_);
    else if (key ? event.key.key == SDLK_RETURN || event.key.key == SDLK_SPACE : event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH)
        confirm(target);
}

TextInputState& Widget::enableTextInput(UiRect area)
{
    assert(!editor_);
    editor_ = std::make_shared<TextInputState>(area);
    return *editor_;
}

std::shared_ptr<TextInputState> Widget::textInputTarget() const
{
    for (auto* node = this; node && node->available(); node = node->focused_child_)
        if (node->editor_) return node->editor_;
    return nullptr;
}

bool Widget::contains(const Widget* target) const
{
    for (; target; target = target->parent_)
        if (target == this) return true;
    return false;
}

Widget* Widget::findPointerTarget(UiPoint point)
{
    if (!visible_) return nullptr;
    if (enabled_)
        for (const auto& child : children_ | std::views::reverse)
            if (auto* target = child->findPointerTarget(point)) return target;
    return inSideUi(point) ? this : nullptr;
}

Widget* Widget::focusedLeaf()
{
    auto* target = this;
    while (target->focused_child_ && target->focused_child_->available()) target = target->focused_child_;
    return target;
}

void Widget::onHover(std::function<void()> preview, std::chrono::milliseconds delay)
{
    if (hovered_ == this) hovered_ = nullptr;
    preview_ = std::move(preview);
    hover_delay_ = delay;
}

Widget* Widget::hoverTarget()
{
    if (keyboard_) return focusedLeaf();
    const auto& pointer = PointerInput::instance();
    return pointer.hasMouseHover() ? findPointerTarget(pointer.logicalPointerUiPosition()) : nullptr;
}

bool Widget::drawHoverPreview()
{
    const auto* target = hoverTarget();
    return target && target->drawPreview();
}

void Widget::updateHover(Clock::time_point now)
{
    auto* target = hoverTarget();
    if (!target) target = captured_ ? captured_ : this;
    while (target && !target->preview_) target = target->parent_;
    if (std::exchange(hovered_, target) != target && target) hover_due_ = now + target->hover_delay_;
    if (!target || now < hover_due_) return;
    hover_due_ = Clock::time_point::max();
    auto preview = target->preview_; // The callback may replace the target.
    preview();
}

void Widget::cancelPointerCapture()
{
    auto* target = std::exchange(captured_, nullptr);
    if (!target) return;
    PointerEvent cancel{.phase = PointerPhase::Cancel, .source = capture_id_.source,
        .pointerId = capture_id_.pointerId, .button = capture_id_.button,
        .uiPosition = PointerInput::instance().logicalPointerUiPosition(), .touchId = capture_id_.touchId};
    target->handlePointerEvent(cancel);
    if (input_root_ && input_root_ != target) input_root_->handlePointerEvent(cancel);
}

void Widget::invalidatePointerOwnership()
{
    hovered_ = nullptr;
    PointerInput::instance().rejectActiveTouchContacts();
    if (captured_) cancelPointerCapture();
    else if (input_root_) input_root_->handlePointerEvent({.phase = PointerPhase::Cancel});
}

void Widget::invalidateInteractions()
{
    if (contains(hovered_)) hovered_ = nullptr;
    if (!contains(captured_)) return;
    if (capture_id_.source == PointerSource::Touch) PointerInput::instance().rejectActiveTouchContacts();
    cancelPointerCapture();
}

Widget::PointerResult Widget::handlePointerEvent(const PointerEvent& event)
{
    using enum PointerResult;
    if (!enabled_) return event.phase == PointerPhase::Wheel ? Ignored : Handled;
    const bool inside = inSideUi(event.uiPosition);
    auto result = onPointerEvent(event);
    if (result != Ignored || pointer_behavior_ != PointerBehavior::Click || !inside) return result;
    if (event.phase == PointerPhase::Motion) return Handled;
    if (event.button != SDL_BUTTON_LEFT) return Ignored;
    if (event.phase == PointerPhase::ButtonUp) return Clicked;
    if (event.phase != PointerPhase::ButtonDown) return Ignored;
    focus();
    return Captured;
}

void Widget::dispatchPointerEvent(const PointerEvent& event)
{
    using enum PointerPhase;
    const auto phase = event.phase;
    if (phase == Motion || phase == ButtonDown) keyboard_ = false;
    if (right_click_back_ && phase == ButtonUp && event.source == PointerSource::Mouse && event.button == SDL_BUTTON_RIGHT)
    {
        activate(back_action_);
        return;
    }

    if (auto* target = captured_; target && phase != Wheel)
    {
        if (!contains(target)) return cancelPointerCapture();
        if (phase == Cancel && event.cancelScope == TouchCancelScope::All && capture_id_.source == PointerSource::Touch)
            return cancelPointerCapture();
        if (!right_click_back_ && event.source == PointerSource::Mouse && event.button == SDL_BUTTON_RIGHT)
        {
            if (phase == ButtonDown) handlePointerEvent(event);
            return;
        }
        if (phase == ButtonDown || event.identity(capture_id_.button) != capture_id_) return;
        if (phase == Cancel) return cancelPointerCapture();
        if (phase == ButtonUp) captured_ = nullptr;
        if (target->handlePointerEvent(event) == PointerResult::Clicked && phase == ButtonUp)
            confirm(target, &event);
        return;
    }
    if (phase == ButtonUp || phase == Cancel) return;
    auto* target = findPointerTarget(event.uiPosition);
    if (!target) target = this;
    for (;; target = target->parent_)
    {
        auto result = target->handlePointerEvent(event);
        if (result == PointerResult::Captured)
        {
            assert(phase == ButtonDown);
            captured_ = target;
            capture_id_ = event.identity();
            if (!target->available()) cancelPointerCapture();
        }
        if (result != PointerResult::Ignored || target == this) return;
    }
}
