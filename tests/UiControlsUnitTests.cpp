#include "UiControls.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace UiTests;
using enum PointerPhase;

TEST_CASE_METHOD(MemoryUi, "Keyed rows keep capture and focus on reorder, and drop both on removal",
    "[ui][coroutine][interactions][focus]")
{
    struct Row : UiRegion
    {
        using Key = char;
        explicit Row(char key) : key(key) {}
        const char key;
    };
    struct Screen : TestView
    {
        using TestView::TestView;
        UiKeyedControls<Row> controls{*this};
        std::string rows = "AB", activated;

        void layout() override
        {
            controls.beginLayout();
            int x{};
            for (char id : rows)
            {
                controls.place(id, {x, 0, 80, 40}, [this, id] { activated += id; }, true);
                x += 100;
            }
            controls.endLayout();
        }
    } screen(*this);

    bool removed{}, follow{};
    SECTION("release over replacement") {}
    SECTION("follow the pressed row") { follow = true; }
    SECTION("pressed row removed") { removed = true; }
    Row* pressed{};
    onInput = [&](Widget& view) {
        switch (frames)
        {
        case 1:
            pressed = screen.controls.find('A');
            REQUIRE(pressed);
            pointer(view, ButtonDown, {20, 20});
            CHECK(view.focusedChild() == pressed);
            screen.rows = removed ? "B" : "BA";
            break;
        case 2:
            CHECK(view.getChild(0) == screen.controls.find('B'));
            CHECK(screen.controls.find('A') == (removed ? nullptr : pressed));
            CHECK(view.focusedChild() == screen.controls.find('A'));
            pointer(view, ButtonUp, {follow ? 120.f : 20.f, 20});
            break;
        case 3:
            CHECK(screen.activated == (follow ? "A" : ""));
            if (removed) screen.answer(0);
            else
            {
                key(view);
                CHECK(pressed->hasKeyboardFocus());
            }
            break;
        default:
            CHECK(screen.activated == (follow ? "AA" : "A"));
            screen.answer(0);
        }
    };
    CHECK(show(screen) == 0);
}

TEST_CASE_METHOD(MemoryUi, "Segment clicks defer once, wrap with arrows, and notify only on change",
    "[ui][interactions][actions]")
{
    TestView screen(*this);
    std::vector<int> edits;
    auto* choice = screen.addChild<UiChoice>(3, 2, [&](int value) { edits.push_back(value); });
    for (int i = 0; i < 3; ++i) choice->option(i).setFrame({40 * i, 0, 40, 30});
    choice->focus();
    CHECK(choice->focusedIndex() == 2);
    onInput = [&](Widget& view) {
        if (frames == 1)
        {
            click(view, {10, 10});
            click(view, {50, 10});
            CHECK(edits.empty());
            return;
        }
        if (frames == 3) { screen.answer(9); return; }
        REQUIRE(edits == std::vector{0});
        key(view, SDLK_LEFT, SDL_EVENT_KEY_DOWN);
        CHECK(choice->focusedIndex() == 2);
        key(view, SDLK_RIGHT, SDL_EVENT_KEY_DOWN);
        CHECK(choice->selected() == 0);
        key(view);
    };
    CHECK(show(screen) == 9);
    CHECK(edits == std::vector{0, 2, 0});
    CHECK(screen.confirms == 0);
}

TEST_CASE("A segmented choice is one tab stop and skips disabled sliders", "[ui][interactions][focus]")
{
    Widget screen;
    screen.setFocusNavigation(UiFocusDirection::Spatial);
    auto* choice = screen.addChild<UiChoice>(2, 1, [](int) {});
    int value{};
    auto* slider = screen.addChild<UiSlider>(UiRect{0, 0, 140, 30}, 20, 100, value, [] {});
    auto* next = screen.addChild<UiRegion>();
    choice->focus();
    key(screen, SDLK_TAB, SDL_EVENT_KEY_DOWN);
    CHECK(screen.focusedChild() == slider);
    gamepad(screen, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    CHECK(screen.focusedChild() == choice);
    slider->setEnabled(false);
    key(screen, SDLK_TAB, SDL_EVENT_KEY_DOWN);
    CHECK(screen.focusedChild() == next);
    CHECK(choice->focusedIndex() == 1);
    CHECK(choice->selected() == 1);
}

TEST_CASE("Slider keys clamp the bound value and skip redundant previews", "[ui][interactions]")
{
    int volume = 98, changes{};
    UiSlider slider({0, 0, 140, 30}, 20, 100, volume, [&] { ++changes; });
    for (int i = 0; i < 2; ++i) key(slider, SDLK_RIGHT, SDL_EVENT_KEY_DOWN);
    CHECK(volume == 100);
    CHECK(changes == 1);
    volume = 2;
    key(slider, SDLK_LEFT, SDL_EVENT_KEY_DOWN);
    CHECK(volume == 0);
    CHECK(changes == 2);
}

TEST_CASE_METHOD(MemoryUi, "Slider capture survives finite screen work and ends on cancel", "[ui][coroutine][lifetime]")
{
    TestView screen(*this);
    int volume{}, changes{};
    screen.addChild<UiSlider>(UiRect{0, 0, 140, 30}, 20, 100, volume, [&] {
        CHECK_FALSE(screen.actionRunning());
        ++changes;
    });
    bool finished{};
    auto work = [&]() -> UiTask<> { co_await ui.nextAnimationTick(); finished = true; };
    onInput = [&](Widget& view) {
        switch (frames)
        {
        case 1: pointer(view, ButtonDown, {45, 15}); break;
        case 2: pointer(view, Motion, {110, 60}); break;
        case 3: pointer(view, Motion, {110, 15}); break;
        default:
            CHECK(finished);
            pointer(view, Cancel, {110, 15});
            pointer(view, Motion, {120, 15});
            screen.answer(volume);
        }
    };
    CHECK(show(screen, work()) == 90);
    CHECK(changes == 2);
}
