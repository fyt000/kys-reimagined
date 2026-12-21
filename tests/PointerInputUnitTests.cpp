#include "BattleSceneCamera.h"
#include "UiControls.h"
#include "WorldRenderSize.h"
#include "../ios/IOSPlatform.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using enum PointerPhase;

static_assert(!std::is_convertible_v<WindowPoint, UiPoint>);
static_assert(!std::is_convertible_v<SDL_FPoint, UiPoint>);
static_assert(!std::is_convertible_v<UiRect, SDL_Rect>);

namespace
{
constexpr PresentGeometrySnapshot layout{1, 1920, 1080, {160, 0, 1600, 900}, 1280, 720};

SDL_Event finger(SDL_EventType type, SDL_FingerID id = 1, float x = .5f, SDL_TouchID device = 1)
{
    return {.tfinger = {.type = type, .touchID = device, .fingerID = id, .x = x, .y = .5f}};
}

struct Route : Widget
{
    Route() { setFrame({0, 0, 100, 100}); }
    std::vector<PointerPhase> phases;
    std::function<PointerResult(const PointerEvent&)> handle;

    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        phases.push_back(event.phase);
        return handle ? handle(event) : PointerResult::Ignored;
    }
};
}

TEST_CASE("Window, pointer and text area conversions use the same letterbox", "[pointer_input]")
{
    const PresentGeometrySnapshot geometry{1, 1920, 1080, {160, 90, 1600, 900}, 1280, 720};
    CHECK(geometry.toUiPosition({160, 90}) == UiPoint{0, 0});
    CHECK(geometry.toUiPosition({960, 540}) == UiPoint{640, 360});
    CHECK(geometry.toUiDelta({40, 50}) == UiPoint{32, 40});
    const auto area = geometry.toWindowRect({640, 360, 240, 24});
    CHECK(UiRect{area.x, area.y, area.w, area.h} == UiRect{960, 540, 300, 30});
    CHECK_FALSE(geometry.insidePresent({159, 540}));
    CHECK(geometry.insidePresent({160, 90}));
    CHECK_FALSE(geometry.insidePresent({1760, 990}));
}

TEST_CASE("iOS waits for a usable UIKit layout before scaling the canvas", "[pointer_input][ios]")
{
    const auto empty = KysIOS::pixelRect({}, 2532, 1170);
    CHECK(empty.w == 0);
    CHECK(empty.h == 0);
    const auto small = KysIOS::layout({44, 44, 1280, 720, 1280, 720}, {0, 0, 44, 44}, 1);
    CHECK(small.presentRect.w == 44);
    CHECK(small.presentRect.h > 0);
}

TEST_CASE("iOS maps Retina pixels and touch to the same safe canvas beside Back", "[pointer_input][ios]")
{
    const auto verify = [](int width, int height, SDL_Rect safe, int scale) {
        const auto geometry = KysIOS::layout({width, height, 1280, 720, 1280, 720}, safe, 7);
        const auto rect = geometry.presentRect;
        CHECK(geometry.windowWidth == width);
        CHECK(geometry.windowHeight == height);
        CHECK(geometry.revision == 7);
        CHECK(rect.x >= safe.x);
        CHECK(rect.y >= safe.y);
        CHECK(rect.x + rect.w <= safe.x + safe.w);
        CHECK(rect.y + rect.h <= safe.y + safe.h);
        const SDL_Rect back{safe.x + safe.w - KysIOS::BackButtonSize, safe.y + safe.h - KysIOS::BackButtonSize,
            KysIOS::BackButtonSize, KysIOS::BackButtonSize};
        CHECK_FALSE(SDL_HasRectIntersection(&rect, &back));
        const auto pixels = KysIOS::pixelRect(geometry, width * scale, height * scale);
        CHECK(geometry.toUiPosition({float(pixels.x / scale), float(pixels.y / scale)}) == UiPoint{0, 0});
        const auto center = geometry.toUiPosition({(pixels.x + pixels.w * .5f) / scale, (pixels.y + pixels.h * .5f) / scale});
        CHECK(center.x == Approx(640));
        CHECK(center.y == Approx(360));
        return rect;
    };
    const auto letterbox = computePresentLayout({750, 369, 1280, 720, 1280, 720}, 0);
    CHECK(verify(844, 390, {47, 0, 750, 369}, 3).h == letterbox.presentRect.h);
    CHECK(verify(1024, 768, {0, 0, 1024, 748}, 2).w == 1024);
    CHECK(verify(667, 375, {0, 0, 667, 375}, 2).w == 667 - KysIOS::BackButtonSize);
}

TEST_CASE("Direct touch includes all real contacts, normalized to the last pixel", "[pointer_input]")
{
    PointerInput input;
    input.commitPresentGeometry(layout);
    const auto direct = TouchPolicy::DirectTouch;
    for (auto device : {SDL_MOUSE_TOUCHID, SDL_PEN_TOUCHID})
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_DOWN, 1, .5f, device), direct));
    auto first = input.process(finger(SDL_EVENT_FINGER_DOWN, 2, 0), direct);
    REQUIRE(first);
    CHECK_FALSE(first->insidePresent);
    CHECK(first->uiPosition.x == -128);
    auto event = finger(SDL_EVENT_FINGER_MOTION, 2, 1);
    event.tfinger.y = 1;
    event.tfinger.dx = .25f;
    event.tfinger.dy = -.5f;
    auto last = input.process(event, direct);
    REQUIRE(last);
    CHECK(last->uiPosition.x == Approx(1407.2f));
    CHECK(last->uiPosition.y == Approx(863.2f));
    CHECK(last->uiDelta == layout.toUiDelta({479.75f, -539.5f}));
    REQUIRE(input.process(finger(SDL_EVENT_FINGER_DOWN, 3), direct));
    CHECK(input.logicalPointerUiPosition() == last->uiPosition);
    CHECK(input.process(finger(SDL_EVENT_FINGER_CANCELED, 3), direct).value().phase == Cancel);
}

TEST_CASE("Only a fresh first contact starting inside can activate the UI", "[pointer_input][loading]")
{
    PointerInput input;
    input.commitPresentGeometry(layout);
    SECTION("never promote a secondary finger")
    {
        CHECK(input.process(finger(SDL_EVENT_FINGER_DOWN)));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_DOWN, 2)));
        CHECK(input.process(finger(SDL_EVENT_FINGER_UP)));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_MOTION, 2)));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_UP, 2)));
    }
    SECTION("moving out of a letterbox cannot start a press")
    {
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_DOWN, 1, 0)));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_MOTION)));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_UP)));
    }
    SECTION("loading rejects a held contact through its release")
    {
        REQUIRE(input.process(finger(SDL_EVENT_FINGER_DOWN)));
        input.rejectActiveTouchContacts();
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_MOTION), TouchPolicy::DirectTouch));
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_UP)));
    }
    SECTION("focus loss abandons a lost contact")
    {
        CHECK(input.process(finger(SDL_EVENT_FINGER_DOWN)));
        input.resetTouchState();
        CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_MOTION)));
    }
    REQUIRE(input.process(finger(SDL_EVENT_FINGER_DOWN, 3)));
    CHECK_FALSE(input.process(finger(SDL_EVENT_FINGER_UP)));
    CHECK(input.process(finger(SDL_EVENT_FINGER_UP, 3)));
}

TEST_CASE("Mouse conversion uses event coordinates and suppresses emulated touch clicks", "[pointer_input]")
{
    PointerInput input;
    input.commitPresentGeometry(layout);
    SDL_Event event{.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .timestamp = 10, .which = SDL_TOUCH_MOUSEID,
        .button = SDL_BUTTON_LEFT, .clicks = 2, .x = 960, .y = 450}};
    CHECK_FALSE(input.process(event));
    event.button.which = 4;
    auto press = input.process(event).value();
    CHECK(press.phase == ButtonDown);
    CHECK(press.identity() == PointerIdentity{PointerSource::Mouse, 4, SDL_BUTTON_LEFT});
    CHECK(press.timestamp == 10);
    CHECK(press.clicks == 2);
    CHECK(press.uiPosition == UiPoint{640, 360});
    CHECK(press.insidePresent);
    auto scroll = input.process({.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .x = -1, .y = 2,
        .mouse_x = 560, .mouse_y = 225}}).value();
    CHECK(scroll.wheel == UiPoint{-1, 2});
    CHECK(scroll.uiPosition == UiPoint{320, 180});
    CHECK(input.hasMouseHover());
    input.process(finger(SDL_EVENT_FINGER_DOWN));
    CHECK_FALSE(input.hasMouseHover());
}

TEST_CASE("World targets follow the fitted pixel area and respect texture limits", "[pointer_input]")
{
    auto steps = [](int w, int h, int limit = 0, bool software = false) {
        const auto layout = computePresentLayout({w, h, 1280, 720, 1280, 720}, 1);
        return WorldRender::scaleSteps(1280, 720, layout.presentRect, limit, software);
    };
    CHECK(steps(640, 360) == 8);
    CHECK(steps(1280, 720) == 8);
    CHECK(steps(1920, 1080) == 12);
    CHECK(steps(3440, 1080) == 12);
    CHECK(steps(1920, 1440) == 12);
    CHECK(steps(2560, 1440) == 16);
    CHECK(steps(3200, 1800) == 16);
    CHECK(steps(3840, 2160) == 16);
    CHECK(steps(5120, 2880) == 16);
    CHECK(steps(3840, 2160, 2048) == 12);
    CHECK(steps(3840, 2160, 16384, true) == 8);
}

TEST_CASE("World zoom crops use texels without changing pointer geometry", "[pointer_input]")
{
    const auto rect = WorldRender::pixelRect({101, 25, 950, 511}, 1920, 1080, 1280, 720);
    CHECK(rect.x == 152);
    CHECK(rect.y == 38);
    CHECK(rect.x + rect.w == 1577);
    CHECK(rect.y + rect.h == 804);
    const auto window = computePresentLayout({1920, 1200, 1280, 720, 1280, 720}, 1);
    const auto output = computePresentLayout({3840, 2400, 1280, 720, 1280, 720}, 1);
    CHECK(window.toUiPosition({960, 600}) == UiPoint{640, 360});
    CHECK(output.toUiPosition({1920, 1200}) == window.toUiPosition({960, 600}));
    CHECK_FALSE(window.insidePresent({960, 59}));
}

TEST_CASE("Queued motion uses the geometry preceding its resize", "[pointer_input][present_geometry]")
{
    PointerInput input;
    PresentLayoutInput dimensions{1280, 720, 1280, 720, 1280, 720};
    input.commitPresentGeometry(computePresentLayout(dimensions, 1));
    const SDL_Event motion{.motion = {.type = SDL_EVENT_MOUSE_MOTION, .x = 640, .y = 360}};
    const auto before = QueuedSdlEvent::copy(motion), after = QueuedSdlEvent::copy(motion);
    const auto changed = QueuedSdlEvent::copy({.window = {.type = SDL_EVENT_WINDOW_RESIZED, .data1 = 2000, .data2 = 1080}});
    CHECK(input.process(before->event()).value().uiPosition == UiPoint{640, 360});
    REQUIRE(applyWindowResizeToPresentLayout(dimensions, changed->event()));
    input.commitPresentGeometry(computePresentLayout(dimensions, 2));
    const auto& frame = input.presentGeometry().presentRect;
    CHECK(input.presentGeometry().revision == 2);
    CHECK(UiRect{frame.x, frame.y, frame.w, frame.h} == UiRect{40, 0, 1920, 1080});
    CHECK(input.process(after->event()).value().uiPosition == UiPoint{400, 240});
}

TEST_CASE("Only game text survives the SDL callback and queue moves", "[pointer_input][event_lifetime]")
{
    char source[] = "候選";
    auto text = QueuedSdlEvent::copy({.text = {.type = SDL_EVENT_TEXT_INPUT, .text = source}}).value();
    auto edit = QueuedSdlEvent::copy({.edit = {.type = SDL_EVENT_TEXT_EDITING, .text = source}}).value();
    source[0] = 'X';
    CHECK(std::string(text.event().text.text) == "候選");
    CHECK(std::string(edit.event().edit.text) == "候選");
    for (auto type : {SDL_EVENT_DROP_FILE, SDL_EVENT_DROP_TEXT, SDL_EVENT_DROP_BEGIN, SDL_EVENT_DROP_COMPLETE,
                      SDL_EVENT_DROP_POSITION, SDL_EVENT_CLIPBOARD_UPDATE, SDL_EVENT_TEXT_EDITING_CANDIDATES})
        CHECK_FALSE(QueuedSdlEvent::copy({.type = Uint32(type)}));
}

TEST_CASE("Wheel bubbles up to the dispatch root, even behind a disabled control", "[pointer_routing]")
{
    Route outside;
    auto* root = outside.addChild<Route>();
    auto* child = root->addChild<Route>();
    root->dispatchPointerEvent({.phase = Wheel});
    CHECK(child->phases == std::vector{Wheel});
    CHECK(root->phases == std::vector{Wheel});
    CHECK(outside.phases.empty());
    child->setEnabled(false);
    for (auto phase : {Wheel, ButtonDown, ButtonUp}) root->dispatchPointerEvent({.phase = phase, .button = SDL_BUTTON_LEFT});
    CHECK(child->phases.size() == 1);
    CHECK(root->phases == std::vector{Wheel, Wheel});
    CHECK(root->focusedChild() == nullptr);
}

TEST_CASE("Capture belongs to one device, finger and button until release or cancellation", "[pointer_routing]")
{
    Route root;
    auto* child = root.addChild<Route>();
    child->handle = [](const auto&) { return Widget::PointerResult::Captured; };
    auto send = [&](PointerPhase phase, Uint64 id = 1, Uint64 device = 1, Uint8 button = SDL_BUTTON_LEFT) {
        root.dispatchPointerEvent({.phase = phase, .source = PointerSource::Touch, .pointerId = id,
            .button = button, .touchId = device});
    };
    send(ButtonDown);
    send(ButtonDown, 2);
    send(ButtonUp, 2);
    send(ButtonUp, 1, 2);
    send(ButtonUp, 1, 1, SDL_BUTTON_RIGHT);
    send(Motion);
    send(ButtonUp);
    CHECK(child->phases == std::vector{ButtonDown, Motion, ButtonUp});
    CHECK_FALSE(child->hasPointerCapture());
    send(ButtonDown);
    SECTION("explicit cancellation") { send(Cancel); }
    SECTION("Android cancels the gesture through a secondary finger")
    {
        root.dispatchPointerEvent({.phase = Cancel, .source = PointerSource::Touch, .pointerId = 2,
            .button = SDL_BUTTON_LEFT, .touchId = 1, .cancelScope = TouchCancelScope::All});
    }
    SECTION("ancestor hidden") { root.setVisible(false); }
    SECTION("target disabled") { child->setEnabled(false); }
    send(ButtonUp);
    CHECK(child->phases == std::vector{ButtonDown, Motion, ButtonUp, ButtonDown, Cancel});
    CHECK_FALSE(child->hasPointerCapture());
    CHECK(root.phases.empty());
}

TEST_CASE("An ignored child lets the 2D camera capture and drag", "[pointer_routing][battle_camera]")
{
    BattleSceneCamera camera;
    Pointf center{1000, 1000, 0};
    Route root;
    auto* child = root.addChild<Route>();
    root.handle = [&](const PointerEvent& event) {
        if (auto moved = camera.handleManualInput(event, center, {6400, 6400, 320, 240}, true)) center = *moved;
        return event.phase == ButtonDown ? Widget::PointerResult::Captured : Widget::PointerResult::Handled;
    };
    for (auto phase : {ButtonDown, Motion, ButtonUp})
        root.dispatchPointerEvent({.phase = phase, .button = SDL_BUTTON_LEFT, .uiPosition = {10, 10},
            .uiDelta = {10, 5}, .insidePresent = true});
    CHECK(child->phases == std::vector{ButtonDown});
    CHECK(root.phases == std::vector{ButtonDown, Motion, ButtonUp});
    CHECK(center.x < 1000);
    CHECK(center.y < 1000);
    CHECK_FALSE(camera.manualDragging());
}

TEST_CASE("Focus groups skip disabled controls and retain touch focus on cancel", "[pointer_routing][focus]")
{
    UiFocusGroup menu;
    menu.addChild<UiRegion>(UiRect{0, 0, 100, 30});
    auto* second = menu.addChild<UiRegion>(UiRect{0, 40, 100, 30});
    menu.focusChild(0);
    CHECK(menu.navigateFocus({UiNavigation::Down}));
    CHECK(menu.focusedIndex() == 1);
    second->setEnabled(false);
    CHECK(menu.navigateFocus({UiNavigation::Next}));
    CHECK(menu.focusedIndex() == 0);
    second->setEnabled(true);
    PointerEvent event{.phase = ButtonDown, .source = PointerSource::Touch, .button = SDL_BUTTON_LEFT, .uiPosition = {30, 50}};
    menu.dispatchPointerEvent(event);
    CHECK(menu.focusedIndex() == 1);
    CHECK(second->hasPointerCapture());
    CHECK_FALSE(menu.hasPointerCapture());
    event.phase = Cancel;
    menu.dispatchPointerEvent(event);
    CHECK(menu.focusedIndex() == 1);
    CHECK_FALSE(second->hasPointerCapture());
}
