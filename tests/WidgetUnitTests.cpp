#include "TextInputState.h"
#include "UiRegion.h"
#include "UiScrollArea.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace UiTests;

TEST_CASE("Focus follows the widget through vector growth and removal", "[ui][interactions][lifetime]")
{
    Widget group;
    auto* first = group.addChild<UiRegion>();
    auto* selected = group.addChild<UiRegion>();
    selected->focus();
    const auto capacity = group.children().capacity();
    while (group.getChildCount() <= capacity) group.addChild<UiRegion>();
    CHECK(group.focusedChild() == selected);
    CHECK(selected->parent() == &group);
    group.removeChild(*first);
    CHECK(group.focusedChild() == selected);
    CHECK(group.focusedIndex() == 0);
    group.removeChild(*selected);
    CHECK_FALSE(group.focusedChild());
    group.getChild(0)->focus();
    group.clearChildren();
    CHECK_FALSE(group.focusedChild());
}

TEST_CASE("Preview follows nested keyboard focus through hiding and removal", "[ui][interactions][focus]")
{
    struct Root : Widget { using Widget::drawHoverPreview; } root;
    struct Link : UiRegion { bool drawPreview() const override { return true; } };
    auto* group = root.addChild<Widget>();
    auto* link = group->addChild<Link>();
    key(root, SDLK_TAB, SDL_EVENT_KEY_DOWN);
    link->focus();
    CHECK(root.drawHoverPreview());
    group->setVisible(false);
    CHECK_FALSE(root.drawHoverPreview());
    group->setVisible(true);
    link->focus();
    CHECK(root.drawHoverPreview());
    group->removeChild(*link);
    CHECK_FALSE(root.drawHoverPreview());
}

TEST_CASE("A child consuming input stops dispatch to its parent", "[ui][interactions]")
{
    struct Parent : Widget
    {
        bool onNavigate(UiNavigation) override { FAIL("Event escaped the scroll area"); return true; }
    } parent;
    auto* area = parent.addChild<UiScrollArea>();
    area->layout({0, 0, 100, 100}, {100, 1000});
    area->focus();
    key(parent, SDLK_PAGEDOWN, SDL_EVENT_KEY_DOWN);
    CHECK(area->offset().y > 0);
}

TEST_CASE_METHOD(MemoryUi, "Keyboard and gamepad shortcuts are distinct and run on release", "[ui][coroutine][interactions]")
{
    TestView screen(*this);
    bool pad{};
    SECTION("keyboard") {}
    SECTION("gamepad") { pad = true; }
    screen.onShortcut(static_cast<SDL_GamepadButton>(SDLK_TAB), screen.resultAction(99));
    screen.onShortcut(static_cast<SDL_Keycode>(SDL_GAMEPAD_BUTTON_START), screen.resultAction(99));
    screen.onShortcut(SDLK_TAB, screen.resultAction(99));
    screen.onShortcut(SDLK_TAB, screen.resultAction(1));
    screen.onShortcut(SDL_GAMEPAD_BUTTON_START, screen.resultAction(2));
    onInput = [&](Widget& view) {
        if (pad) gamepad(view, SDL_GAMEPAD_BUTTON_START, frames == 1);
        else view.dispatchInput(keyEvent(SDLK_TAB, frames == 1));
    };
    CHECK(show(screen) == (pad ? 2 : 1));
    CHECK(frames == 2);
}

TEST_CASE_METHOD(MemoryUi, "A real-time button press preserves an active steering drag", "[ui][pointer][swarm]")
{
    struct Screen : TestView
    {
        using TestView::TestView;
        int presses{};
        bool onButtonInput(ShortcutKey code, bool pressed, bool repeated) override
        {
            if (code != ShortcutKey(SDLK_SPACE) && code != ShortcutKey(SDL_GAMEPAD_BUTTON_SOUTH)) return false;
            if (pressed && !repeated) ++presses;
            return true;
        }
    } screen(*this);
    screen.setFrame({0, 0, 200, 100});
    auto presentation = ui.open(screen);
    pointer(screen, PointerPhase::ButtonDown, {70, 35});
    REQUIRE(screen.hasPointerCapture());
    key(screen, SDLK_SPACE, SDL_EVENT_KEY_DOWN);
    auto again = keyEvent(SDLK_SPACE, true);
    again.key.repeat = true;
    screen.dispatchInput(again);
    key(screen, SDLK_SPACE);
    gamepad(screen, SDL_GAMEPAD_BUTTON_SOUTH, true);
    gamepad(screen, SDL_GAMEPAD_BUTTON_SOUTH, false);
    CHECK(screen.presses == 2);
    CHECK(screen.confirms == 0);
    CHECK(screen.pointerCancels == 0);
    CHECK(screen.hasPointerCapture());
}

TEST_CASE_METHOD(MemoryUi, "Only a complete tap reaches the first bound ancestor once", "[ui][coroutine][pointer][popup_text]")
{
    TestView popup(*this);
    popup.addChild<UiRegion>(UiRect{0, 0, 1280, 720});
    int childConfirms{}, expected = 42;
    SECTION("unbound background") {}
    SECTION("bound child") {
        expected = 9;
        popup.addChild<UiRegion>(UiRect{10, 10, 100, 40})->onClick([&] { ++childConfirms; popup.complete(9); });
    }
    onInput = [&](Widget& view) {
        using enum PointerPhase;
        auto send = [&](PointerPhase phase, UiPoint at = {30, 30}) {
            view.dispatchPointerEvent({.phase = phase, .source = PointerSource::Touch, .button = SDL_BUTTON_LEFT, .uiPosition = at});
        };
        if (frames == 1)
        {
            for (auto phase : {ButtonUp, ButtonDown, Cancel, ButtonUp, ButtonDown}) send(phase);
            send(ButtonUp, {1300, 600});
        }
        else for (auto phase : {ButtonDown, ButtonUp, ButtonUp}) send(phase);
        CHECK(popup.confirms == 0);
        CHECK(childConfirms == 0);
    };
    CHECK(show(popup) == expected);
    CHECK(frames == 2);
    CHECK(popup.confirms == (expected == 42));
    CHECK(childConfirms == (expected == 9));
}

TEST_CASE_METHOD(MemoryUi, "Text input and activation follow focus through hiding and removal", "[ui][text-input][lifetime]")
{
    TestView root(*this);
    auto* first = root.addChild<Widget>();
    auto* second = root.addChild<Widget>();
    auto& a = first->enableTextInput({0, 0, 100, 20});
    auto& b = second->enableTextInput({0, 20, 100, 20});
    second->focus();
    first->onClick([&] { root.removeChild(*first); root.complete(7); });
    second->onClick([&] { first->focus(); });
    onInput = [&](Widget& view) {
        if (frames == 1)
        {
            CHECK(b.active);
            CHECK_FALSE(a.active);
            view.dispatchInput({.edit = {.type = SDL_EVENT_TEXT_EDITING, .text = "你好"}});
            CHECK(b.composition == "你好");
            second->setVisible(false);
            return;
        }
        CHECK_FALSE(b.active);
        CHECK(b.composition.empty());
        if (frames == 2) second->setVisible(true).focus();
        else CHECK(a.active);
        key(view);
    };
    CHECK(show(root) == 7);
    CHECK(root.getChildCount() == 1);
    CHECK(root.confirms == 0);
}

TEST_CASE_METHOD(MemoryUi, "Pointer invalidation cancels the screen once with or without capture", "[ui][pointer]")
{
    struct Screen : TestView
    {
        using TestView::TestView;
        using Widget::invalidatePointerOwnership;
    } screen(*this);
    screen.setFrame({0, 0, 200, 100});
    auto* child = screen.addChild<UiRegion>(UiRect{0, 0, 100, 100});
    auto presentation = ui.open(screen);
    SECTION("child capture") { pointer(screen, PointerPhase::ButtonDown, {30, 30}); }
    SECTION("screen capture") { pointer(screen, PointerPhase::ButtonDown, {150, 30}); }
    for (int count : {1, 2})
    {
        screen.invalidatePointerOwnership();
        CHECK(screen.pointerCancels == count);
        CHECK_FALSE(child->hasPointerCapture());
        CHECK_FALSE(screen.hasPointerCapture());
    }
}

TEST_CASE_METHOD(MemoryUi, "Right click, Escape and gamepad Back share one action", "[ui][coroutine][actions]")
{
    TestView view(*this);
    view.onBack(view.resultAction(3));
    SECTION("pointer") { onInput = [](Widget& v) { pointer(v, PointerPhase::ButtonUp, {}, SDL_BUTTON_RIGHT); }; }
    SECTION("keyboard") { onInput = [](Widget& v) { key(v, SDLK_ESCAPE); }; }
    SECTION("gamepad") { onInput = [](Widget& v) { gamepad(v, SDL_GAMEPAD_BUTTON_EAST); }; }
    CHECK(show(view) == 3);
    CHECK(frames == 1);
}

TEST_CASE_METHOD(MemoryUi, "A queued confirm skips a control disabled by Back before layout", "[ui][coroutine][actions][focus]")
{
    TestView view(*this);
    auto* outgoing = view.addChild<UiRegion>();
    outgoing->focus();
    outgoing->onClick(view.resultAction(99));
    view.onBack([&] { outgoing->setEnabled(false); });
    int inputs{};
    pending = [&] { return inputs == 1; };
    onInput = [&](Widget& target) {
        if (++inputs == 1) return key(target, SDLK_ESCAPE);
        CHECK(frames == 1);
        CHECK(target.focusedChild() == outgoing);
        CHECK_FALSE(outgoing->enabled());
        key(target);
    };
    CHECK(show(view) == 42);
    CHECK(inputs == 2);
}
