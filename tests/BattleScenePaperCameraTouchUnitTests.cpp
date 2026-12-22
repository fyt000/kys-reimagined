#include "BattleScenePaperCameraTouch.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
using enum PointerPhase;
using enum PaperCameraTouchAction::Type;

struct CameraInput
{
    BattleScenePaperCameraTouch camera;
    BattleControlLayout layout = makeBattleControlLayout(1280);

    PaperCameraTouchAction send(PointerPhase phase, Uint64 id, float x, float y = 300, bool inside = true,
        TouchCancelScope scope = TouchCancelScope::Contact)
    {
        return camera.process({.phase = phase, .source = PointerSource::Touch, .pointerId = id,
            .button = SDL_BUTTON_LEFT, .uiPosition = {x, y}, .insidePresent = inside, .touchId = 1, .cancelScope = scope}, layout);
    }
};
}

TEST_CASE_METHOD(CameraInput, "Only a single uninterrupted camera tap selects a fighter", "[paper_camera_touch]")
{
    send(ButtonDown, 1, 400);
    SECTION("slight movement") { CHECK(send(ButtonUp, 1, 404).type == Tap); return; }
    SECTION("ends past threshold") { CHECK(send(ButtonUp, 1, 410).type == None); return; }
    SECTION("leaves and returns") { send(Motion, 1, 420); send(Motion, 1, 400); }
    SECTION("pinch") {
        send(ButtonDown, 2, 500);
        CHECK(send(ButtonUp, 2, 500).type == None);
    }
    SECTION("cancel") { CHECK(send(Cancel, 1, 400).type == None); }
    CHECK(send(ButtonUp, 1, 400).type == None);
}

TEST_CASE_METHOD(CameraInput, "Replay toolbar taps use HUD gestures in paper view", "[paper_camera_touch][replay]")
{
    using enum BattleControlId;
    CHECK(layout.hitTest({480, 32}) == BattleControlId::None);
    layout = makeBattleControlLayout(1280, BattleReplayToolbar::Manual);
    for (const auto [x, expected] : {std::pair{480.f, ReplayTimeline}, {630.f, ReplayRestart}, {780.f, ReplayAutoSkip}})
    {
        send(ButtonDown, 1, x, 32);
        const auto tap = send(ButtonUp, 1, x, 32);
        REQUIRE(tap.type == ControlActivated);
        CHECK(tap.press.control == expected);
    }
    send(ButtonDown, 1, 480, 32);
    CHECK(send(ButtonUp, 1, 630, 32).type == PaperCameraTouchAction::Type::None);
    layout = makeBattleControlLayout(1280, BattleReplayToolbar::AutoSkip);
    CHECK(layout.hitTest({780, 32}) == BattleControlId::None);
    CHECK(layout.hitTest({630, 32}) == ReplayRestart);
    CHECK(layout.hitTest({480, 32}) == ReplayTimeline);
}

TEST_CASE_METHOD(CameraInput, "Pan accumulates to threshold, then uses incremental movement", "[paper_camera_touch]")
{
    CHECK(send(ButtonDown, 1, 400).type == None);
    CHECK(send(Motion, 1, 406, 306).type == None);
    auto start = send(Motion, 1, 412, 306);
    CHECK(start.type == PanActivated);
    CHECK(start.delta == UiPoint{12, 6});
    auto next = send(Motion, 1, 415, 310);
    CHECK(next.type == Pan);
    CHECK(next.delta == UiPoint{3, 4});
}

TEST_CASE_METHOD(CameraInput, "Pinching, canceling or using a HUD button resets the pan origin", "[paper_camera_touch]")
{
    send(ButtonDown, 1, 300);
    SECTION("two fingers") {
        send(ButtonDown, 2, 500);
        auto pair = send(Motion, 1, 280);
        CHECK(pair.type == Pair);
        CHECK(pair.delta == UiPoint{-10, 0});
        CHECK(pair.previousSpan == 200);
        CHECK(pair.currentSpan == 220);
        send(Motion, 1, 300);
        CHECK(send(ButtonUp, 2, 500).type == None);
    }
    SECTION("browser cancels one finger") {
        send(ButtonDown, 2, 500);
        CHECK(send(Cancel, 2, 500).type == None);
    }
    SECTION("HUD blocks the camera until the last control releases") {
        send(ButtonDown, 2, 1236, 20);
        send(ButtonDown, 3, 1092, 20);
        CHECK(send(ButtonUp, 2, 1236, 20).press.control == BattleControlId::Pause);
        CHECK(send(Motion, 1, 350).type == None);
        CHECK(send(Motion, 1, 300).type == None);
        CHECK(send(ButtonUp, 3, 1092, 20).type == None);
    }
    CHECK(camera.activeContactCount() == 1);
    CHECK(send(Motion, 1, 305).type == None);
    auto pan = send(Motion, 1, 312);
    CHECK(pan.type == PanActivated);
    CHECK(pan.delta.x == 12);
}

TEST_CASE_METHOD(CameraInput, "A third finger suspends motion and global cancellation clears all contacts", "[paper_camera_touch]")
{
    for (int i = 1; i <= 3; ++i) send(ButtonDown, i, 100.f + 200 * i);
    CHECK(send(Motion, 1, 250, 250).type == None);
    CHECK(send(Cancel, 2, 500, 300, true, TouchCancelScope::All).type == None);
    CHECK(camera.activeContactCount() == 0);
    send(ButtonDown, 4, 400);
    CHECK(send(Motion, 4, 405).type == None);
}

TEST_CASE_METHOD(CameraInput, "A HUD tap must start and end on the same live control", "[paper_camera_touch][surrender]")
{
    send(ButtonDown, 1, 500, 300, false);
    CHECK(send(Motion, 1, 800, 600).type == None);
    send(ButtonDown, 2, 1236, 20);
    CHECK(send(ButtonUp, 2, 1092, 20).type == None);
    send(ButtonDown, 3, 1236, 92);
    CHECK(send(Motion, 3, 1238, 96).type == None);
    SECTION("release") {
        auto action = send(ButtonUp, 3, 1238, 96);
        CHECK(action.type == ControlActivated);
        CHECK(action.press.control == BattleControlId::Surrender);
        CHECK(action.press.start == UiPoint{1236, 92});
    }
    SECTION("cancel") {
        CHECK(send(Cancel, 3, 1238, 96).type == None);
        CHECK(send(ButtonUp, 3, 1238, 96).type == None);
    }
}
