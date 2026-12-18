#pragma once

#include <SDL3/SDL.h>
#include "UiTypes.h"
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <memory>

struct WindowPoint { float x{}, y{}; };

enum class PointerPhase { Motion, ButtonDown, ButtonUp, Cancel, Wheel };
enum class PointerSource { Mouse, Touch };
enum class TouchCancelScope { Contact, All };
enum class TouchPolicy { PrimaryPointer, DirectTouch };

struct TouchFingerKey
{
    SDL_TouchID device{};
    SDL_FingerID finger{};
    auto operator<=>(const TouchFingerKey&) const = default;
};

struct PointerIdentity
{
    PointerSource source{};
    std::uint64_t pointerId{};
    std::uint8_t button{};
    SDL_TouchID touchId{};
    auto operator<=>(const PointerIdentity&) const = default;
};

struct PointerEvent
{
    std::uint8_t clicks{};
    PointerPhase phase{};
    PointerSource source{};
    std::uint64_t pointerId{};
    std::uint8_t button{};
    UiPoint uiPosition{}, uiDelta{};
    bool insidePresent{};
    UiPoint wheel{};
    std::uint64_t timestamp{};
    SDL_TouchID touchId{};
    TouchCancelScope cancelScope = TouchCancelScope::Contact;

    TouchFingerKey contact() const { return {touchId, pointerId}; }
    PointerIdentity identity(std::uint8_t motionButton = SDL_BUTTON_LEFT) const
    {
        return {source, pointerId, phase == PointerPhase::Motion ? motionButton : button, touchId};
    }
};

struct PresentLayoutInput
{
    int windowWidth{}, windowHeight{};
    int textureWidth{}, textureHeight{};
    int uiWidth{}, uiHeight{};
    bool keepRatio = true;
    double rotation{};
    double ratioX = 1.0, ratioY = 1.0;
    auto operator<=>(const PresentLayoutInput&) const = default;
};

struct PresentGeometrySnapshot
{
    std::uint64_t revision{};
    int windowWidth{}, windowHeight{};
    SDL_Rect presentRect{};
    int uiWidth{}, uiHeight{};

    UiPoint toUiPosition(WindowPoint point) const;
    UiPoint toUiDelta(WindowPoint delta) const;
    bool insidePresent(WindowPoint point) const;
    SDL_Rect toWindowRect(UiRect frame) const;
};

PresentGeometrySnapshot computePresentLayout(const PresentLayoutInput& input, std::uint64_t revision);
bool applyWindowResizeToPresentLayout(PresentLayoutInput& input, const SDL_Event& event);
inline bool isFingerEvent(std::uint32_t type) { return type >= SDL_EVENT_FINGER_DOWN && type <= SDL_EVENT_FINGER_CANCELED; }
inline bool isMouseEvent(std::uint32_t type) { return type >= SDL_EVENT_MOUSE_MOTION && type <= SDL_EVENT_MOUSE_WHEEL; }

// Only committed text and preedit have borrowed payloads that the game consumes.
class QueuedSdlEvent
{
public:
    static std::optional<QueuedSdlEvent> copy(const SDL_Event& event);
    const SDL_Event& event() const { return event_; }

private:
    explicit QueuedSdlEvent(SDL_Event event) : event_(event) {}
    SDL_Event event_;
    std::unique_ptr<std::string> text_;
};

class PointerInput
{
public:
    static PointerInput& instance();
    bool initializeActions();
    bool enqueueApplicationContextMenuAction() const;
    bool isApplicationContextMenuEvent(const SDL_Event& event) const;

    void commitPresentGeometry(PresentGeometrySnapshot geometry) { geometry_ = geometry; }
    const PresentGeometrySnapshot& presentGeometry() const { return geometry_; }

    std::optional<PointerEvent> process(const SDL_Event& event, TouchPolicy policy = TouchPolicy::PrimaryPointer);
    UiPoint logicalPointerUiPosition() const { return position_; }
    bool hasMouseHover() const { return mouseHover_; }
    void clearMouseHover() { mouseHover_ = false; }
    void resetTouchState() { contacts_.clear(); }
    void rejectActiveTouchContacts();

private:
    enum class Contact { Primary, Outside, Secondary, Rejected };
    std::map<TouchFingerKey, Contact> contacts_;
    PresentGeometrySnapshot geometry_{};
    UiPoint position_{};
    bool mouseHover_{};
    std::uint32_t contextMenu_{};
};
