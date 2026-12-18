#include "UiChoiceList.h"
#include "UiControls.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace UiTests;
using enum PointerPhase;

namespace
{
constexpr UiRect frame{10, 20, 200, 100};
}

TEST_CASE("List drags, cancellations and scrolling between press and release never select a row", "[ui][interactions]")
{
    UiChoiceList list;
    list.layoutChoices(frame, 20, 25);
    pointer(list, ButtonDown, {30, 60});
    pointer(list, Motion, {30, 30});
    pointer(list, ButtonUp, {30, 30});
    CHECK(list.offset().y == 30);
    CHECK(list.selected() == 0);
    pointer(list, ButtonDown, {30, 30});
    pointer(list, Cancel, {30, 30});
    pointer(list, Motion, {30, -100});
    CHECK(list.offset().y == 30);
    click(list, {30, 60});
    CHECK(list.selected() == 2);
    pointer(list, ButtonDown, {30, 60});
    list.scrollBy({0, 25});
    pointer(list, ButtonUp, {30, 60});
    CHECK(list.selected() == 2);
    key(list, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(list.selected() == 3);
    key(list, SDLK_END, SDL_EVENT_KEY_DOWN);
    CHECK(list.selected() == 19);
    CHECK(list.offset() == list.maximum());
    key(list, SDLK_PAGEUP, SDL_EVENT_KEY_DOWN);
    CHECK(list.selected() == 15);
    CHECK(list.firstVisible() == 15);
    key(list, SDLK_HOME, SDL_EVENT_KEY_DOWN);
    CHECK(list.selected() == 0);
    CHECK(list.offset() == UiPoint{});
}

TEST_CASE("Card grid gaps and the partial final row are not clickable", "[ui][interactions]")
{
    UiGrid grid;
    grid.layoutChoices(frame, 5, 60, 2, {10, 10});
    CHECK(grid.indexAt({15, 25}) == 0);
    CHECK(grid.indexAt({110, 25}) == -1);
    CHECK(grid.indexAt({120, 25}) == 1);
    CHECK(grid.indexAt({15, 75}) == -1);
    CHECK(grid.endVisible() == 4);
    grid.reveal(4);
    CHECK(grid.firstVisible() == 2);
    CHECK(grid.endVisible() == 5);
    CHECK(grid.itemFrame(4) == UiRect{10, 70, 95, 50});
    CHECK(grid.indexAt({15, 105}) == 4);
    CHECK(grid.indexAt({120, 105}) == -1);
}

TEST_CASE("A live log keeps its reading position until follow is re-enabled", "[ui][interactions]")
{
    UiScrollArea area(UiScrollArea::Keys::Vertical);
    area.setFollowLatest(true);
    area.layout(frame, {600, 1000});
    CHECK(area.offset().y == 900);
    CHECK_FALSE(area.scroll({UiNavigation::Left}));
    CHECK_FALSE(area.scroll({UiNavigation::Right}));
    key(area, SDLK_PAGEUP, SDL_EVENT_KEY_DOWN);
    CHECK_FALSE(area.followingLatest());
    area.layout(frame, {600, 2000});
    CHECK(area.offset().y == 830);
    CHECK(area.scroll({UiNavigation::Down}));
    CHECK(area.offset().y == 860);
    area.setFollowLatest(true);
    CHECK(area.offset().y == 1900);
}

TEST_CASE_METHOD(MemoryUi, "Inline links share a tap and keyboard action and allow dragging", "[ui][interactions][focus]")
{
    TestView screen(*this);
    auto* area = screen.addChild<UiScrollArea>(UiScrollArea::Keys::Pages);
    area->layout(frame, {200, 500});
    auto* row = area->addChild<UiRegion>(UiRect{20, 30, 100, 60});
    area->addChild<UiRegion>()->setVisible(false);
    row->onClick(screen.resultAction(9));
    row->deferTapToParent();
    bool keyboard{};
    SECTION("tap") {}
    SECTION("keyboard") { keyboard = true; }
    onInput = [&](Widget& view) {
        view.dispatchPointerEvent({.phase = Wheel, .uiPosition = {30, 40}, .wheel = {0, -1}});
        pointer(view, ButtonDown, {30, 80});
        pointer(view, Motion, {30, 40});
        pointer(view, ButtonUp, {30, 40});
        CHECK(area->offset().y == 76);
        CHECK_FALSE(view.actionRunning());
        REQUIRE(view.focusedChild() == area);
        if (keyboard)
        {
            key(view, SDLK_TAB, SDL_EVENT_KEY_DOWN);
            key(view);
        }
        else click(view, {30, 40});
        CHECK(area->focusedChild() == row);
    };
    CHECK(show(screen) == 9);
}

TEST_CASE("Scrollbars clamp, re-anchor on resize and tolerate a track shorter than the thumb", "[ui][scrollbar]")
{
    UiScrollArea area;
    area.layout(frame, {600, 1000});
    pointer(area, ButtonDown, {222, 24});
    REQUIRE(area.hasPointerCapture());
    pointer(area, Motion, {222, 1000});
    CHECK(area.offset().y == 900);
    area.layout(frame, {600, 2000});
    pointer(area, Motion, {222, 1000});
    CHECK(area.offset().y == 900);
    pointer(area, ButtonUp, {222, 1000});
    pointer(area, ButtonDown, {14, 132});
    pointer(area, Motion, {1000, 132});
    CHECK(area.offset().x == area.maximum().x);
    pointer(area, Cancel, {1000, 132});
    pointer(area, Motion, {0, 0});
    CHECK(area.offset().x == 400);
    area.layout({10, 20, 200, 25}, {200, 1000});
    pointer(area, ButtonDown, {222, 28});
    pointer(area, Motion, {222, 40});
    pointer(area, ButtonUp, {222, 40});
    CHECK(area.offset() == UiPoint{0, 900});
}

TEST_CASE_METHOD(MemoryUi, "An outside click restores focus without activating the background", "[ui][coroutine][focus][pointer]")
{
    TestView screen(*this);
    auto* controls = screen.addChild<UiFocusGroup>();
    auto* button = controls->addChild<UiRegion>(UiRect{20, 20, 60, 40});
    button->focus();
    auto* shield = screen.addChild<UiRegion>(UiRect{0, 0, 320, 260});
    auto* popup = screen.addChild<UiFocusGroup>();
    auto* body = popup->addChild<UiScrollArea>();
    body->layout({110, 100, 130, 100}, {130, 1000});
    button->onClick([] { FAIL("Background clicked"); });
    shield->onClick([&] {
        popup->setVisible(false);
        shield->setVisible(false);
        controls->focus();
        screen.complete(9);
    });
    onInput = [&](Widget& target) {
        if (frames > 1) return click(target, {40, 40});
        pointer(target, PointerPhase::ButtonDown, {120, 150});
        CHECK(screen.focusedChild() == popup);
        CHECK(popup->focusedChild() == body);
        pointer(target, PointerPhase::Motion, {120, 110});
        pointer(target, PointerPhase::ButtonUp, {120, 110});
        CHECK(body->offset().y > 0);
        key(target);
        CHECK(screen.confirms == 0);
    };
    CHECK(show(screen) == 9);
    CHECK(screen.focusedChild() == controls);
    CHECK(controls->focusedChild() == button);
}
