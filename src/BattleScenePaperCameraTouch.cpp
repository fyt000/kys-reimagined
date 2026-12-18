#include "BattleScenePaperCameraTouch.h"
#include <algorithm>
#include <utility>

namespace
{
constexpr float panThreshold = 10;
using Action = PaperCameraTouchAction;
}

// A change in the finger set starts a new camera gesture. A former pinch finger can never become a tap.
void BattleScenePaperCameraTouch::rebase()
{
    panning_ = false;
    for (auto& [key, finger] : contacts_)
        if (finger.camera)
        {
            finger.press.start = finger.position;
            finger.armed = false;
        }
}

PaperCameraTouchAction BattleScenePaperCameraTouch::process(const PointerEvent& event, const BattleControlLayout& controls)
{
    using enum PointerPhase;
    const auto point = event.uiPosition;
    const auto key = event.contact();
    if (event.phase == Cancel && event.cancelScope == TouchCancelScope::All)
    {
        reset();
        return {};
    }
    if (event.phase == ButtonDown)
    {
        if (contacts_.contains(key)) return {};
        rebase();
        const auto hit = event.insidePresent ? controls.hitTest(point) : BattleControlId::None;
        const bool camera = event.insidePresent && hit == BattleControlId::None;
        // Only the first held HUD button is armed. Other buttons still suspend camera motion.
        const bool armed = camera ? contacts_.empty() : hit != BattleControlId::None
            && std::ranges::none_of(contacts_, [](const auto& pair) { return pair.second.press.control != BattleControlId::None; });
        contacts_.emplace(key, Contact{{hit, point}, point, camera, armed});
        return {};
    }
    const auto it = contacts_.find(key);
    if (it == contacts_.end() || event.phase == Wheel) return {};
    if (event.phase == Motion) return move(it->second, point);

    const auto finger = it->second;
    contacts_.erase(it);
    rebase();
    if (event.phase == Cancel || !event.insidePresent || !finger.armed) return {};
    if (finger.press.matches(controls, point)) return {.type = Action::ControlActivated, .press = finger.press};
    if (finger.camera && point.distanceTo(finger.press.start) < panThreshold) return {.type = Action::Tap};
    return {};
}

PaperCameraTouchAction BattleScenePaperCameraTouch::move(Contact& finger, UiPoint point)
{
    const auto previous = std::exchange(finger.position, point);
    if (!finger.camera) return {};
    const Contact* other{};
    for (const auto& [key, contact] : contacts_)
    {
        if (contact.press.control != BattleControlId::None) return {};
        if (!contact.camera || &contact == &finger) continue;
        if (other) return {}; // More than two camera fingers.
        other = &contact;
    }
    if (other)
    {
        // Only one end of the pair moves in an SDL event.
        const auto delta = point - previous;
        return {Action::Pair, {delta.x / 2, delta.y / 2},
            previous.distanceTo(other->position), point.distanceTo(other->position)};
    }
    if (panning_) return {Action::Pan, point - previous};
    if (point.distanceTo(finger.press.start) < panThreshold) return {};
    finger.armed = false;
    panning_ = true;
    return {Action::PanActivated, point - finger.press.start};
}
