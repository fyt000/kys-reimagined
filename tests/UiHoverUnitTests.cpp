#include "ChessGameSessionTestHelpers.h"
#include "ChessGuiSessionAdapter.h"
#include "ChessPreparationScreen.h"
#include "UiRegion.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace std::chrono_literals;
using namespace UiTests;

namespace
{
struct HoverUi : MemoryUi
{
    PointerInput& mouse = PointerInput::instance();
    PointerInput saved = mouse;

    explicit HoverUi(std::chrono::milliseconds interval = 1ms) : MemoryUi(interval)
    {
        mouse.commitPresentGeometry({.windowWidth = 1280, .windowHeight = 720,
            .presentRect = {0, 0, 1280, 720}, .uiWidth = 1280, .uiHeight = 720});
        move({20, 20});
    }
    ~HoverUi() { mouse = std::move(saved); }
    void move(UiPoint point)
    {
        mouse.process({.motion = {.type = SDL_EVENT_MOUSE_MOTION, .x = point.x, .y = point.y}});
    }
};

struct PreparationUi : HoverUi
{
    UiTestDrawing drawing;
    PreparationUi() : HoverUi(100ms) {}
};
}

TEST_CASE_METHOD(PreparationUi, "Preparation hover respects the active decision", "[ui][hover][preparation]")
{
    using namespace KysChess;
    ChessGameSession game(Test::managementContent(), 123);
    REQUIRE(game.beginAction(Test::buySlot(0)).accepted);
    REQUIRE(game.beginAction(Test::buySlot(1, ChessPurchaseDestination::Bench)).accepted);
    ChessGuiSessionAdapter adapter(game);
    const SystemSettingsData preferences{.preparationGuideSeen = true};
    ChessPreparationScreen screen(game, adapter, preferences);
    const int gold = game.state().money;

    SECTION("Back cancels a sale even after its tooltip appears")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) click(view, {68, 244});
            if (frames == 2)
            {
                move({1180, 609});
                click(view, mouse.logicalPointerUiPosition());
            }
            if (frames == 7) key(view, SDLK_ESCAPE);
            if (frames == 8) key(view, SDLK_RETURN);
            if (frames == 9) screen.complete();
        };
        show(screen);
        CHECK(game.state().roster.size() == 2);
        CHECK(game.state().money == gold);
    }
    SECTION("A disabled level control cannot offer EXP during replacement")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) click(view, {75, 421});
            if (frames == 2) click(view, {1070, 609});
            if (frames == 3) move({635, 36});
            if (frames == 8) click(view, {635, 225});
            if (frames == 9) screen.complete();
        };
        show(screen);
        CHECK(game.state().money == gold);
    }
    SECTION("The level card remains usable after a purchase")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) move({635, 36});
            if (frames == 6 || frames == 7)
            {
                move({635, 225});
                click(view, mouse.logicalPointerUiPosition());
            }
            if (frames == 8) screen.complete();
        };
        show(screen);
        CHECK(game.state().money == gold - 2 * game.content().balance().buyExpCost);
    }
    SECTION("Reopening level details returns focus to preparation")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) click(view, {635, 36});
            if (frames == 2) move({635, 36});
            if (frames == 7) click(view, {635, 278});
            if (frames == 8)
            {
                REQUIRE(view.focusedChild());
                CHECK(view.focusedChild()->available());
                screen.complete();
            }
        };
        show(screen);
    }
}

TEST_CASE_METHOD(HoverUi, "Only the current hover fires once after its delay", "[ui][interactions][hover]")
{
    TestView root(*this);
    auto* group = root.addChild<Widget>();
    auto* first = group->addChild<UiRegion>(UiRect{0, 0, 50, 50});
    auto* second = root.addChild<UiRegion>(UiRect{60, 0, 50, 50});
    int stale{}, shown{};
    auto preview = [&] { ++shown; };
    first->onHover([&] { ++stale; }, 3ms);
    second->onHover(preview, 2ms);

    std::function<void()> change;
    SECTION("pointer retarget") { change = [&] { move({80, 20}); }; }
    SECTION("keyboard retarget") {
        change = [&] {
            second->focus();
            key(root, SDLK_RIGHT, SDL_EVENT_KEY_DOWN);
        };
    }
    SECTION("rebind") { change = [&] { first->onHover(preview, 2ms); }; }
    SECTION("replace ancestor") {
        change = [&] {
            root.removeChild(*group);
            root.addChild<UiRegion>(UiRect{0, 0, 50, 50})->onHover(preview, 2ms);
        };
    }
    onPresent = [&] {
        if (frames == 2) change();
        CHECK(shown == (frames >= 5 ? 1 : 0));
    };
    onInput = [&](Widget&) {
        CHECK_FALSE(root.actionRunning());
        if (frames == 7) CHECK(root.answer(3));
    };
    CHECK(show(root) == 3);
    CHECK(stale == 0);
}

TEST_CASE_METHOD(HoverUi, "A modal suppresses the underlying highlight and restarts the preview delay", "[ui][interactions][hover]")
{
    TestView root(*this), modal(*this);
    int shown{};
    auto* stat = root.addChild<UiRegion>(UiRect{0, 0, 50, 50});
    stat->onHover([&] { ++shown; }, 2ms);
    stat->onClick([&]() -> UiTask<> { co_await ui.run(modal); });
    onInput = [&](Widget& view) {
        CHECK(stat->interaction().hovered == (&view == &root));
        if (frames == 2) click(view, {20, 20});
        if (&view == &modal && frames == 5) modal.answer(1);
        if (frames < 8) CHECK(shown == 0);
        if (frames == 8) root.answer(shown);
    };
    CHECK(show(root) == 1);
}
