#include "ChessGlossaryUi.h"
#include "ChessSelectionScreen.h"
#include "UiChoiceList.h"
#include "UiControls.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace UiTests;
using enum PointerPhase;

namespace
{
constexpr UiRect frame{10, 20, 200, 100};

void touch(Widget& view, PointerPhase phase, UiPoint at, std::uint64_t timestamp = 0)
{
    view.dispatchPointerEvent({.phase = phase, .source = PointerSource::Touch, .pointerId = 1,
        .button = SDL_BUTTON_LEFT, .uiPosition = at, .insidePresent = true, .timestamp = timestamp});
}

void tap(Widget& view, UiPoint at, std::uint64_t timestamp = 0)
{
    touch(view, ButtonDown, at, timestamp);
    touch(view, ButtonUp, at, timestamp + 1);
}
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
    int picked = -1;
    UiGrid grid([&](int index) { picked = index; });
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
    click(grid, {120, 105});
    CHECK(picked == -1);
    click(grid, {15, 105});
    CHECK(picked == 4);
}

TEST_CASE_METHOD(MemoryUi, "Grid shortcuts need two releases on the same enabled card", "[ui][interactions][preparation]")
{
    TestView screen(*this);
    int picked = -1;
    auto* grid = screen.addChild<UiGrid>([&](int i) { picked = i; });
    grid->onDoubleClick([&](int i) { return i == 1 ? UiAction{} : screen.resultAction(i); });
    grid->layoutChoices(frame, 9, 50, 2, {10, 4});
    auto source = PointerSource::Mouse;
    SECTION("mouse") {}
    SECTION("touch") { source = PointerSource::Touch; }
    onInput = [&](Widget& view) {
        auto tap = [&](float x, Uint8 clicks) {
            for (auto phase : {ButtonDown, ButtonUp})
                view.dispatchPointerEvent({.clicks = source == PointerSource::Touch ? Uint8{} : clicks,
                    .phase = phase, .source = source, .button = SDL_BUTTON_LEFT, .uiPosition = {x, 35}, .insidePresent = true});
        };
        tap(15, 1);
        tap(110, 2); // Column gap.
        tap(15, 2);
        grid->scrollBy({0, 8});
        tap(15, 2);
        grid->resetClicks(); // A filter can replace a card without changing the grid size.
        tap(15, 2);
        CHECK(picked == 0);
        CHECK_FALSE(view.actionRunning());
        tap(135, 1);
        tap(135, 2); // An unavailable card cannot consume the next shortcut.
        CHECK(picked == 1);
        tap(15, 1);
        CHECK_FALSE(view.actionRunning());
        tap(15, 2);
        CHECK(view.actionRunning());
    };
    CHECK(show(screen) == 0);
}

TEST_CASE_METHOD(MemoryUi, "Choice lists retain grid shortcuts after selecting an item", "[ui][interactions]")
{
    TestView screen(*this);
    auto* list = screen.addChild<UiChoiceList>();
    list->layoutChoices(frame, 9, 50, 2);
    list->onDoubleClick([&](int i) { return screen.resultAction(i); });
    onInput = [&](Widget& view) {
        const auto point = list->itemFrame(3).center();
        tap(view, point);
        CHECK(list->selected() == 3);
        CHECK_FALSE(view.actionRunning());
        tap(view, point);
        REQUIRE(view.actionRunning());
    };
    CHECK(show(screen) == 3);
}

TEST_CASE("Scrolling a rebuilt equipment grid cancels a pending double-click", "[ui][interactions][preparation]")
{
    UiClickSequence clicks;
    CHECK_FALSE(clicks.releaseInGrid("equipment:7", 36, 1, 1'000'000'000, false));
    CHECK_FALSE(clicks.releaseInGrid("equipment:7", 40, 2, 1'100'000'000, false));
    CHECK_FALSE(clicks.releaseInGrid("equipment:7", 40, 1, 2'000'000'000, false));
    CHECK(clicks.releaseInGrid("equipment:7", 40, 2, 2'100'000'000, false));
}

TEST_CASE("Keyboard navigation moves by whole rows in a multi-column choice list", "[ui][interactions]")
{
    UiChoiceList list;
    list.layoutChoices(frame, 9, 50, 2);
    for (auto [code, expected] : {std::pair{SDLK_RIGHT, 1}, {SDLK_DOWN, 3}, {SDLK_PAGEDOWN, 7},
             {SDLK_DOWN, 8}, {SDLK_UP, 6}, {SDLK_PAGEUP, 2}})
    {
        key(list, code, SDL_EVENT_KEY_DOWN);
        CHECK(list.selected() == expected);
    }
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
    auto* area = screen.addChild<KysChess::ChessTextArea>(UiScrollArea::Keys::Pages);
    area->layout(frame, {200, 500});
    area->links.beginLayout();
    auto& row = area->link("row", {20, 30, 100, 60}, screen.resultAction(9));
    auto& hidden = area->link("below", {20, 130, 100, 60}, screen.resultAction(99));
    const KysChess::ChessTermMark term{KysChess::ChessTerm::PhysicalDamage, {0, 70, 65, 100}};
    area->addTerms(std::span(&term, 1), "row");
    area->links.endLayout();
    CHECK_FALSE(hidden.getVisible());
    REQUIRE(area->getChildCount() == 3);
    CHECK(area->getChild(2)->bounds() == UiRect{10, 70, 55, 50});
    bool keyboard{};
    SECTION("tap") {}
    SECTION("keyboard") { keyboard = true; }
    onInput = [&](Widget& view) {
        view.dispatchPointerEvent({.phase = Wheel, .uiPosition = {30, 40}, .wheel = {0, -1}});
        pointer(view, ButtonDown, {30, 80}); // Start on the clipped glossary link.
        CHECK(area->hasPointerCapture());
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
        CHECK(area->focusedChild() == &row);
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

TEST_CASE_METHOD(MemoryUi, "Only overflowing axes reserve a scrollbar hit area", "[ui][scrollbar]")
{
    TestView screen(*this);
    auto* right = screen.addChild<UiRegion>(UiRect{210, 20, 44, 100});
    auto* below = screen.addChild<UiRegion>(UiRect{10, 120, 200, 44});
    right->onClick(screen.resultAction(1));
    below->onClick(screen.resultAction(2));
    auto* area = screen.addChild<UiScrollArea>();
    area->layout(frame, {200, 100});
    CHECK(area->bounds() == frame);
    bool vertical = true;
    SECTION("vertical") {}
    SECTION("horizontal") { vertical = false; }
    area->layout(frame, vertical ? UiSize{200, 500} : UiSize{500, 100});
    CHECK(area->viewport() == frame);
    onInput = [&](Widget& view) {
        // Hit the very first pixel of the gutter, outside the visible handle.
        tap(view, vertical ? UiPoint{210, 119} : UiPoint{209, 120});
        CHECK(area->offset() == area->maximum());
        CHECK_FALSE(view.actionRunning());
        tap(view, vertical ? below->bounds().center() : right->bounds().center());
    };
    CHECK(show(screen) == (vertical ? 2 : 1));
}

TEST_CASE("Touch drags over a multi-column inventory never commit a selection", "[ui][interactions]")
{
    UiChoiceList grid;
    grid.layoutChoices({10, 20, 320, 234}, 17, 60, 3, {6, 6});
    touch(grid, ButtonDown, {35, 200});
    touch(grid, Motion, {35, 48});
    touch(grid, ButtonUp, {35, 48});
    CHECK(grid.offset().y == 120);
    CHECK(grid.selected() == 0);
    CHECK(grid.indexAt({250, 220}) == -1);
    tap(grid, {150, 220});
    CHECK(grid.selected() == 16);
    // A release can carry the entire movement when no motion event is delivered.
    touch(grid, ButtonDown, {35, 30});
    touch(grid, ButtonUp, {35, 58});
    CHECK(grid.offset().y == 92);
    CHECK(grid.selected() == 16);
}

TEST_CASE_METHOD(MemoryUi, "A forwarded End key focuses the last choice before confirmation", "[ui][interactions]")
{
    TestView screen(*this);
    auto* header = screen.addChild<UiRegion>(UiRect{10, 0, 200, 20});
    header->onClick([] { FAIL("Header retained focus"); });
    auto* list = screen.addChild<UiChoiceList>();
    list->layoutChoices(frame, 19, 40);
    list->onClick([&] { screen.complete(list->selected()); });
    header->focus();
    onInput = [&](Widget& view) {
        REQUIRE(list->routeScrollKey({UiNavigation::Last}));
        CHECK(list->offset() == list->maximum());
        key(view);
    };
    CHECK(show(screen) == 18);
}

TEST_CASE("Inspector scrolling releases arrow focus at the header and footer", "[ui][interactions][focus]")
{
    UiFocusGroup panel;
    auto* header = panel.addChild<UiRegion>(UiRect{10, 0, 200, 20});
    auto* body = panel.addChild<KysChess::ChessInspectorBody>();
    auto* footer = panel.addChild<UiRegion>(UiRect{10, 120, 200, 40});
    body->setContent(frame, frame.h, [](auto&) {});
    header->focus();
    CHECK_FALSE(body->routeScrollKey({UiNavigation::Last}));
    CHECK(panel.focusedChild() == header);
    body->focus();
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(panel.focusedChild() == footer);
    body->setContent(frame, frame.h + 25, [](auto&) {});
    CHECK(body->routeScrollKey({UiNavigation::Last}));
    CHECK(body->offset().y == 25);
    CHECK(body->routeScrollKey({UiNavigation::First}));
    CHECK(panel.focusedChild() == footer);
    body->focus();
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(body->offset().y == 25);
    CHECK(panel.focusedChild() == body);
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(panel.focusedChild() == footer);
    body->focus();
    key(panel, SDLK_UP, SDL_EVENT_KEY_DOWN);
    CHECK(body->offset().y == 0);
    CHECK(panel.focusedChild() == body);
    key(panel, SDLK_UP, SDL_EVENT_KEY_DOWN);
    CHECK(panel.focusedChild() == header);
}

TEST_CASE("Arrow keys visit short inspector links before moving to adjacent controls", "[ui][interactions][focus]")
{
    UiFocusGroup panel;
    auto* body = panel.addChild<KysChess::ChessInspectorBody>();
    auto* footer = panel.addChild<UiRegion>(UiRect{10, 120, 200, 40});
    body->setContent(frame, frame.h, [](auto&) {});
    body->links.beginLayout();
    auto& first = body->link("first", {20, 25, 80, 24}, [] {});
    auto& last = body->link("last", {20, 65, 80, 24}, [] {});
    body->links.endLayout();
    body->focus();
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(body->focusedChild() == &first);
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(body->focusedChild() == &last);
    key(panel, SDLK_DOWN, SDL_EVENT_KEY_DOWN);
    CHECK(panel.focusedChild() == footer);
}

TEST_CASE_METHOD(MemoryUi, "Inspecting a synergy member preserves the expanded tier scroll position", "[ui][synergy]")
{
    using namespace KysChess;
    UiTestDrawing drawing;
    ChessSelection data{.layout = ChessSelectionLayout::Overview, .browseOnly = true};
    auto& item = data.cards.emplace_back();
    auto& members = item.overview.emplace_back(256);
    members.rows.push_back({.text = "成員", .inspect = [] { return ChessCharacterPresentation{}; }});
    auto& effects = item.overview.emplace_back(664);
    using Kind = ChessOverviewTier::Kind;
    effects.rows.push_back({.text = "已被取代的階級", .tier = ChessOverviewTier{Kind::History}});
    effects.rows.push_back({.text = "第一階", .tier = ChessOverviewTier{Kind::Replaced, {},
        std::vector<PanelTextSourceRow>(30, {.text = "效果"})}});
    effects.replacedCount = 1;
    ChessSelectionScreen screen(std::move(data));
    float scroll{};
    onInput = [&](Widget& view) {
        if (frames == 1) click(view, {660, 195});
        if (frames == 2) key(view, SDLK_END, SDL_EVENT_KEY_DOWN);
        if (frames == 3)
        {
            scroll = screen.position().detailScroll;
            CHECK(scroll > 0);
            click(view, {380, 190});
        }
        if (frames == 4)
        {
            CHECK(screen.position().detailScroll == 0);
            key(view, SDLK_ESCAPE);
        }
        if (frames == 5)
        {
            CHECK(screen.position().detailScroll == scroll);
            screen.complete();
        }
    };
    show(screen);
    CHECK(frames >= 5);
}

TEST_CASE_METHOD(MemoryUi, "Touch previews wait for a deliberate open and preserve the source", "[ui][preview]")
{
    UiTestDrawing drawing;
    TestView screen(*this);
    auto* behind = screen.addChild<UiRegion>(UiRect{740, 350, 60, 60});
    behind->onClick([] { FAIL("Tap leaked through preview"); });
    auto* area = screen.addChild<KysChess::ChessTextArea>();
    area->layout(frame, {200, 500});
    area->links.beginLayout();
    auto& badge = area->link("badge", {20, 30, 100, 60}, screen.resultAction(7));
    badge.tooltip = "羈絆效果";
    badge.touchOpenLabel = "查看羈絆";
    auto& name = area->link("name", {125, 30, 80, 60}, screen.resultAction(3));
    name.tooltip = "成員";
    area->links.endLayout();
    auto* direct = screen.addChild<KysChess::ChessPanelControl>("direct");
    direct->setFrame({960, 615, 180, 52});
    direct->onClick(screen.resultAction(7));
    direct->tooltip = badge.tooltip;
    direct->touchOpenLabel = badge.touchOpenLabel;
    auto* source = &badge;
    enum { Same, Open, Scroll, Outside, Back, Ordinary, Mouse, Keyboard, DoubleTap, HiddenButton } mode = Same;
    SECTION("second tap much later on a scrolling link") {}
    SECTION("visible open action for a standalone control") { source = direct; mode = Open; }
    SECTION("a second tap opens preparation details before the card appears")
    {
        direct->deferTouchPreview = true;
        source = direct;
        mode = DoubleTap;
    }
    SECTION("a tap over a pending preview button can only dismiss it")
    {
        direct->deferTouchPreview = true;
        source = direct;
        mode = HiddenButton;
    }
    SECTION("a long preview scrolls independently of its source")
    {
        badge.infoCard.emplace().rows.assign(36, {.text = "羈絆效果"});
        mode = Scroll;
    }
    SECTION("outside tap only dismisses") { mode = Outside; }
    SECTION("back returns to the same control") { mode = Back; }
    SECTION("ordinary touch link") { mode = Ordinary; }
    SECTION("mouse click") { mode = Mouse; }
    SECTION("keyboard confirmation") { mode = Keyboard; }
    bool previewed{};
    onInput = [&](Widget& view) {
        if (&view == &screen)
        {
            if (previewed)
            {
                if (source == &badge) CHECK(area->focusedChild() == &badge);
                CHECK(area->offset().y == 0);
                screen.answer(2);
                return;
            }
            const auto point = source->bounds().center();
            if (mode == Mouse) return click(view, point);
            if (mode == Keyboard) { source->focus(); return key(view); }
            if (mode == Ordinary) return tap(view, name.bounds().center());
            touch(view, ButtonDown, point);
            touch(view, Cancel, point);
            CHECK_FALSE(view.actionRunning());
            if (source == &badge)
            {
                touch(view, ButtonDown, point);
                touch(view, ButtonUp, {point.x, point.y - 20});
                CHECK(area->offset().y == 20);
                CHECK_FALSE(view.actionRunning());
                area->scroll({UiNavigation::First});
            }
            tap(view, point);
            return;
        }
        previewed = true;
        if (mode == DoubleTap || mode == HiddenButton)
        {
            auto& overlay = dynamic_cast<KysChess::ChessPreviewOverlay&>(view);
            REQUIRE_FALSE(overlay.card->getVisible());
            return tap(view, mode == DoubleTap ? source->bounds().center() : overlay.card->focusedChild()->bounds().center());
        }
        if (mode == Outside) return tap(view, behind->bounds().center());
        if (mode == Back) return key(view, SDLK_ESCAPE);
        if (mode == Open) return tap(view, view.focusedChild()->focusedChild()->bounds().center());
        if (mode == Scroll)
        {
            auto* body = dynamic_cast<KysChess::ChessInspectorBody*>(view.focusedChild()->getChild(0));
            REQUIRE(body);
            auto* open = view.focusedChild()->focusedChild();
            key(view, SDLK_END, SDL_EVENT_KEY_DOWN);
            CHECK(body->offset().y == body->maximum().y);
            CHECK(view.focusedChild()->focusedChild() == open);
            key(view, SDLK_HOME, SDL_EVENT_KEY_DOWN);
            CHECK(body->offset().y == 0);
            const auto center = body->viewport().center();
            touch(view, ButtonDown, center);
            touch(view, Motion, {center.x, center.y - 72});
            touch(view, ButtonUp, {center.x, center.y - 72});
            CHECK(body->offset().y == 72);
            CHECK(area->offset().y == 0);
            CHECK_FALSE(view.actionRunning());
        }
        tap(view, source->bounds().center(), 10'000'000'000);
    };
    CHECK(show(screen) == (mode == Outside || mode == Back || mode == HiddenButton ? 2 : mode == Ordinary ? 3 : 7));
    CHECK(previewed == (mode != Ordinary && mode != Mouse && mode != Keyboard));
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
