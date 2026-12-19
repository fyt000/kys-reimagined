#include "Engine.h"
#include "UiActivationGate.h"
#include "UiFocus.h"
#include "UiTestSupport.h"
#include <boost/asio/io_context.hpp>
#include <boost/cobalt/promise.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Navigation maps device inputs, repeats only while held and skips disabled targets", "[ui][interactions]")
{
    UiActivationGate gate;
    SDL_Event pad{.gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .which = 7, .button = SDL_GAMEPAD_BUTTON_DPAD_LEFT}};
    CHECK(uiNavigation(UiTests::keyEvent(SDLK_LEFT, true))->action == uiNavigation(pad)->action);
    auto key = UiTests::keyEvent(SDLK_TAB, true);
    key.key.mod = SDL_KMOD_SHIFT;
    CHECK(uiNavigation(key)->action == UiNavigation::Previous);
    for (int step : {-1, 1}) CHECK(nextUiFocus(0, 4, step, [](int i) { return !i || i == 3; }) == 3);
    CHECK(nextUiFocus(-1, 0) == -1);

    REQUIRE(gate.observe(pad, true, 100));
    gate.removeGamepad(2);
    CHECK_FALSE(gate.repeat(349));
    CHECK(gate.repeat(350)->gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    CHECK_FALSE(gate.repeat(449));
    CHECK(gate.repeat(450));
    SECTION("release") { pad.type = SDL_EVENT_GAMEPAD_BUTTON_UP; CHECK(gate.observe(pad, true, 451)); }
    SECTION("disconnect") { gate.removeGamepad(7); }
    SECTION("screen transition") { gate.rejectHeld(); }
    CHECK_FALSE(gate.repeat(900));
}

TEST_CASE("Gamepad hotplug tracks the SDL instance ID and releases it once", "[ui][interactions][gamepad]")
{
    REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
    boost::scope::scope_exit quit([] { SDL_QuitSubSystem(SDL_INIT_GAMEPAD); });
    SDL_VirtualJoystickDesc desc{.version = sizeof(SDL_VirtualJoystickDesc), .type = SDL_JOYSTICK_TYPE_GAMEPAD,
        .naxes = SDL_GAMEPAD_AXIS_COUNT, .nbuttons = SDL_GAMEPAD_BUTTON_COUNT};
    const auto id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(id);
    boost::scope::scope_exit cleanup([&] { SDL_DetachVirtualJoystick(id); });
    Engine::Gamepads pads;
    pads.connect(id);
    pads.connect(id);
    auto* pad = SDL_GetGamepadFromID(id);
    REQUIRE(pad);
    auto* stick = SDL_GetGamepadJoystick(pad);
    REQUIRE(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 16000));
    REQUIRE(SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true));
    SDL_UpdateGamepads();
    CHECK(pads.input(SDL_GAMEPAD_AXIS_LEFTX) == 16000);
    CHECK(pads.input(SDL_GAMEPAD_BUTTON_DPAD_LEFT));
    pads.disconnect(id);
    CHECK_FALSE(SDL_GetGamepadFromID(id));
}

TEST_CASE("A screen transition rejects held and ineligible presses until released", "[ui][coroutine][input]")
{
    UiActivationGate gate;
    auto send = [&](SDL_EventType type, SDL_Keycode key, bool eligible = true) {
        return gate.observe(UiTests::keyEvent(key, type == SDL_EVENT_KEY_DOWN), eligible, 0);
    };
    CHECK(send(SDL_EVENT_KEY_DOWN, SDLK_RETURN));
    gate.rejectHeld();
    CHECK_FALSE(send(SDL_EVENT_KEY_DOWN, SDLK_RETURN));
    CHECK(send(SDL_EVENT_KEY_DOWN, SDLK_SPACE));
    CHECK(send(SDL_EVENT_KEY_UP, SDLK_SPACE));
    CHECK_FALSE(send(SDL_EVENT_KEY_UP, SDLK_RETURN));
    CHECK_FALSE(send(SDL_EVENT_KEY_DOWN, SDLK_RETURN, false));
    CHECK_FALSE(send(SDL_EVENT_KEY_UP, SDLK_RETURN));
    CHECK(send(SDL_EVENT_KEY_DOWN, SDLK_RETURN));
    CHECK(send(SDL_EVENT_KEY_UP, SDLK_RETURN));
}

TEST_CASE("Posted input detaches before delivery and cancellation preserves completed operations", "[ui][coroutine][cancellation]")
{
    bool queued{ };
    SECTION("cancel a waiting receiver") { }
    SECTION("cancel after a value was posted") { queued = true; }
    boost::asio::io_context context;
    UiInput<int> input;
    int result{ };
    bool cleaned{ };
    auto start = [&](boost::asio::executor_arg_t, boost::asio::any_io_executor) -> boost::cobalt::promise<void>
    {
        boost::scope::scope_exit cleanup([&] { cleaned = true; });
        result = co_await input;
    };
    auto running = start(boost::asio::executor_arg, context.get_executor());
    context.poll();
    REQUIRE(input.waiting());
    if (queued)
    {
        CHECK(input.offer(17));
        CHECK_FALSE(input.waiting());
        CHECK_FALSE(input.offer(18));
        CHECK_FALSE(cleaned);
    }
    running.cancel();
    CHECK_FALSE(input.waiting());
    context.restart();
    context.run();
    CHECK(running.ready());
    CHECK(cleaned);
    if (queued)
    {
        CHECK_NOTHROW(running.get());
        CHECK(result == 17);
    }
    else
    {
        CHECK_THROWS_AS(running.get(), boost::system::system_error);
    }
}

TEST_CASE("UI results retain early completions and deliver late move-only values", "[ui][coroutine]")
{
    boost::asio::io_context context;
    UiResult<std::unique_ptr<int>> result;
    SECTION("early") { result.complete(std::make_unique<int>(42)); }
    SECTION("late") { boost::asio::post(context, [&] { result.complete(std::make_unique<int>(42)); }); }
    auto consume = [&](boost::asio::executor_arg_t, boost::asio::any_io_executor) -> boost::cobalt::promise<int> {
        auto value = co_await result.take();
        co_return *value;
    };
    auto running = consume(boost::asio::executor_arg, context.get_executor());
    context.run();
    REQUIRE(running.ready());
    CHECK(running.get() == 42);
}
