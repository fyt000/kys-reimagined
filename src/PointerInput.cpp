#include "PointerInput.h"

#include <algorithm>
#include <cassert>

std::optional<QueuedSdlEvent> QueuedSdlEvent::copy(const SDL_Event& event)
{
    const auto type = event.type;
    if (type == SDL_EVENT_TEXT_EDITING_CANDIDATES || type == SDL_EVENT_CLIPBOARD_UPDATE
        || (type >= SDL_EVENT_DROP_FILE && type <= SDL_EVENT_DROP_POSITION)) return {};
    QueuedSdlEvent queued(event);
    if (type == SDL_EVENT_TEXT_EDITING || type == SDL_EVENT_TEXT_INPUT)
    {
        auto& text = type == SDL_EVENT_TEXT_EDITING ? queued.event_.edit.text : queued.event_.text.text;
        queued.text_ = std::make_unique<std::string>(text);
        text = queued.text_->c_str();
    }
    return queued;
}

PresentGeometrySnapshot computePresentLayout(const PresentLayoutInput& input, std::uint64_t revision)
{
    assert(input.windowWidth > 0 && input.windowHeight > 0);
    assert(input.textureWidth > 0 && input.textureHeight > 0);
    assert(input.uiWidth > 0 && input.uiHeight > 0);
    assert(input.ratioX > 0.0 && input.ratioY > 0.0);

    const bool rotated = input.rotation == 90.0 || input.rotation == 270.0;
    int w = rotated ? input.windowHeight : input.windowWidth;
    int h = rotated ? input.windowWidth : input.windowHeight;
    if (input.keepRatio)
    {
        const double width = input.textureWidth * input.ratioX, height = input.textureHeight * input.ratioY;
        const double scale = std::min(w / width, h / height);
        w = static_cast<int>(width * scale);
        h = static_cast<int>(height * scale);
    }
    return {revision, input.windowWidth, input.windowHeight,
        {(input.windowWidth - w) / 2, (input.windowHeight - h) / 2, w, h}, input.uiWidth, input.uiHeight};
}

bool applyWindowResizeToPresentLayout(PresentLayoutInput& input, const SDL_Event& event)
{
    if (event.type != SDL_EVENT_WINDOW_RESIZED) return false;
    input.windowWidth = event.window.data1;
    input.windowHeight = event.window.data2;
    return true;
}

UiPoint PresentGeometrySnapshot::toUiPosition(WindowPoint point) const
{
    return toUiDelta({point.x - presentRect.x, point.y - presentRect.y});
}

UiPoint PresentGeometrySnapshot::toUiDelta(WindowPoint delta) const
{
    assert(presentRect.w > 0 && presentRect.h > 0);
    return {delta.x * uiWidth / presentRect.w, delta.y * uiHeight / presentRect.h};
}

bool PresentGeometrySnapshot::insidePresent(WindowPoint point) const
{
    return point.x >= presentRect.x && point.x < presentRect.x + presentRect.w
        && point.y >= presentRect.y && point.y < presentRect.y + presentRect.h;
}

SDL_Rect PresentGeometrySnapshot::toWindowRect(UiRect frame) const
{
    assert(uiWidth > 0 && uiHeight > 0);
    return {presentRect.x + frame.x * presentRect.w / uiWidth, presentRect.y + frame.y * presentRect.h / uiHeight,
        frame.w * presentRect.w / uiWidth, frame.h * presentRect.h / uiHeight};
}

PointerInput& PointerInput::instance()
{
    static PointerInput input;
    return input;
}

bool PointerInput::initializeActions()
{
    if (!contextMenu_) contextMenu_ = SDL_RegisterEvents(1);
    return contextMenu_ != 0;
}

bool PointerInput::enqueueApplicationContextMenuAction() const
{
    SDL_Event event{};
    event.type = contextMenu_;
    return contextMenu_ && SDL_PushEvent(&event);
}

bool PointerInput::isApplicationContextMenuEvent(const SDL_Event& event) const
{
    return contextMenu_ && event.type == contextMenu_;
}

std::optional<PointerEvent> PointerInput::process(const SDL_Event& event, TouchPolicy policy)
{
    using enum PointerPhase;
    PointerEvent pointer{.timestamp = event.common.timestamp};
    WindowPoint point{};
    switch (event.type)
    {
    case SDL_EVENT_MOUSE_MOTION:
        pointer.phase = Motion;
        pointer.pointerId = event.motion.which;
        point = {event.motion.x, event.motion.y};
        pointer.uiDelta = geometry_.toUiDelta({event.motion.xrel, event.motion.yrel});
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        pointer.phase = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? ButtonDown : ButtonUp;
        pointer.pointerId = event.button.which;
        pointer.button = event.button.button;
        pointer.clicks = event.button.clicks;
        point = {event.button.x, event.button.y};
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        pointer.phase = Wheel;
        pointer.pointerId = event.wheel.which;
        pointer.wheel = {event.wheel.x, event.wheel.y};
        point = {event.wheel.mouse_x, event.wheel.mouse_y};
        break;
    default:
    {
        assert(isFingerEvent(event.type));
        const auto& finger = event.tfinger;
        if (finger.touchID == SDL_MOUSE_TOUCHID || finger.touchID == SDL_PEN_TOUCHID) return {};
        pointer.source = PointerSource::Touch;
        pointer.pointerId = finger.fingerID;
        pointer.touchId = finger.touchID;
        pointer.button = SDL_BUTTON_LEFT;
#ifdef __ANDROID__
        pointer.cancelScope = TouchCancelScope::All;
#endif
        const int w = geometry_.windowWidth - 1, h = geometry_.windowHeight - 1;
        point = {finger.x * w, finger.y * h};
        pointer.uiDelta = geometry_.toUiDelta({finger.dx * w, finger.dy * h});
        switch (event.type)
        {
        case SDL_EVENT_FINGER_DOWN: pointer.phase = ButtonDown; break;
        case SDL_EVENT_FINGER_MOTION: pointer.phase = Motion; break;
        case SDL_EVENT_FINGER_UP: pointer.phase = ButtonUp; break;
        case SDL_EVENT_FINGER_CANCELED: pointer.phase = Cancel; break;
        }
    }
    }
    pointer.uiPosition = geometry_.toUiPosition(point);
    pointer.insidePresent = geometry_.insidePresent(point);
    if (pointer.source == PointerSource::Mouse)
    {
        if (pointer.pointerId == SDL_TOUCH_MOUSEID) return {};
        mouseHover_ = pointer.insidePresent;
        position_ = pointer.uiPosition;
        return pointer;
    }

    // A secondary contact never becomes primary, even after the first finger lifts.
    const auto key = pointer.contact();
    auto it = contacts_.find(key);
    if (pointer.phase == ButtonDown && it == contacts_.end())
    {
        auto first = pointer.insidePresent ? Contact::Primary : Contact::Outside;
        it = contacts_.emplace(key, contacts_.empty() ? first : Contact::Secondary).first;
    }
    if (it == contacts_.end()) return {};
    const auto contact = it->second;
    if (pointer.phase == Cancel && pointer.cancelScope == TouchCancelScope::All)
    {
        // Android may report a secondary finger first. The whole gesture is over.
        contacts_.clear();
        return pointer;
    }
    if (pointer.phase == ButtonUp || pointer.phase == Cancel) contacts_.erase(it);
    if (contact == Contact::Rejected) return {};
    if (contact != Contact::Secondary)
    {
        clearMouseHover();
        position_ = pointer.uiPosition;
    }
    if (policy == TouchPolicy::PrimaryPointer && contact != Contact::Primary) return {};
    return pointer;
}

void PointerInput::rejectActiveTouchContacts()
{
    for (auto& [key, contact] : contacts_) contact = Contact::Rejected;
}
