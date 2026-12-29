#include "ChessGameSessionTestHelpers.h"
#include "ChessGuiSessionAdapter.h"
#include "ChessPreparationScreen.h"
#include "ChessSelectionScreen.h"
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

UiPoint controlCenter(Widget& screen, std::string_view key)
{
    for (const auto& child : screen.getChild(0)->children())
        if (const auto* control = dynamic_cast<KysChess::ChessPanelControl*>(child.get()); control && control->key == key)
            return control->bounds().center();
    throw std::runtime_error(std::format("Missing preparation control {}", key));
}
}

TEST_CASE_METHOD(PreparationUi, "Touch equipment and synergy navigation in preparation", "[ui][preparation][equipment][synergy]")
{
    using namespace KysChess;
    auto data = Test::configuredMapChoiceData();
    data.balance.minBattleSize = 2;
    data.balance.shopSlotCount = 8;
    data.balance.benchSize = 12;
    data.balance.expTable = {4, 6, 10};
    data.balance.maxLevel = 3;
    std::string effects;
    for (int i = 1; i <= 12; ++i) effects += std::format("- {{類型: 攻擊加成, 點數: {}}}\n", i);
    Test::Detail::appendEquipment(data, 501, 1, 1, "測試防具", effects);
    auto other = data.combos.front();
    other.id = 1;
    other.name = "第二羈絆";
    data.combos.push_back(std::move(other));
    ChessGameSession game(std::make_shared<const ChessGameContent>(std::move(data)), 123);
    REQUIRE(game.beginAction(Test::buySlot(0)).accepted);
    REQUIRE(game.beginAction(Test::buySlot(1, ChessPurchaseDestination::Bench)).accepted);
    auto checkpoint = ChessSessionCheckpoint::capture(game, 1);
    auto& state = checkpoint.state;
    for (int id = 1; id <= 18; ++id) state.equipmentInventory.emplace(id, ChessEquipmentInstance{id, 500});
    state.equipmentInventory.emplace(19, ChessEquipmentInstance{19, 501, 1});
    state.roster.at(1).armorInstanceId = 19;
    state.nextEquipmentInstanceId = 20;
    state.roster.at(1).weaponInstanceId = 18;
    state.equipmentInventory.at(18).assignedChessInstanceId = 1;
    REQUIRE(checkpoint.restore(game) == ChessCheckpointError::None);
    ChessGuiSessionAdapter adapter(game);
    const SystemSettingsData preferences{.preparationGuideSeen = true, .preparationSingleClick = true};
    ChessPreparationScreen screen(game, adapter, preferences);
    auto press = [&](std::string_view key) { tap(screen, controlCenter(screen, key), frames * 100'000'000ULL); };
    auto item = [&](int index) {
        for (const auto& child : screen.getChild(0)->children())
            if (auto* grid = dynamic_cast<UiChoiceList*>(child.get())) return grid->itemFrame(index).center();
        throw std::runtime_error("Missing equipment grid");
    };
    auto preview = [&]() -> ChessInspectorBody* {
        for (const auto& panel : screen.children())
        {
            if (!panel->getVisible() || panel.get() == screen.getChild(0)) continue;
            for (const auto& child : panel->children())
                if (auto* body = dynamic_cast<ChessInspectorBody*>(child.get())) return body;
        }
        return nullptr;
    };
    SECTION("A stationary pointer cannot reopen a desktop hover card after touch equip")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) press("piece-gear:1:18");
            if (frames == 2)
            {
                REQUIRE(preview());
                CHECK(preview()->parent()->inSideUi(controlCenter(screen, "buy:2")));
                move(item(9));
            }
            if (frames == 2 || frames == 3) tap(view, item(9), frames * 100'000'000ULL);
            if (frames == 8)
            {
                CHECK(game.state().roster.at(1).weaponInstanceId == 10);
                CHECK_FALSE(preview());
                screen.complete();
            }
        };
        show(screen);
    }
    SECTION("Bench controls preserve long effects and wheel events stop at the card")
    {
        for (int id = 3; id <= 12; ++id)
            state.roster.emplace(id, ChessSessionPiece{.instanceId = id, .roleId = 10, .star = 1});
        state.nextChessInstanceId = 13;
        REQUIRE(checkpoint.restore(game) == ChessCheckpointError::None);
        float scroll{};
        onInput = [&](Widget& view) {
            if (frames == 1) return press("piece-gear:1:19");
            auto* body = preview();
            REQUIRE(body);
            if (frames == 2)
            {
                REQUIRE(body->maximum().y > 0);
                scroll = body->maximum().y;
                view.dispatchPointerEvent({.phase = PointerPhase::Wheel, .uiPosition = body->bounds().center(), .wheel = {0, -30}});
            }
            CHECK(body->offset().y == scroll);
            if (frames == 3) press("bench-names");
            if (frames == 4) press("bench-next");
            if (frames == 5) press("bench-prev");
            if (frames == 6 || frames == 7)
            {
                auto point = body->bounds().center();
                if (frames == 6) point.y = body->parent()->bounds().y + 10.f;
                view.dispatchPointerEvent({.phase = PointerPhase::Wheel, .uiPosition = point, .wheel = {0, -1}});
                CHECK_FALSE(view.actionRunning());
            }
            if (frames == 8) screen.complete();
        };
        show(screen);
    }
    SECTION("Tap to compare, equip, then double-tap to transfer to a benched recipient")
    {
        UiPoint tile;
        onInput = [&](Widget& view) {
            REQUIRE(&view == &screen);
            if (frames == 1) press("equipment");
            if (frames == 2) press("piece:1");
            if (frames == 3) tap(view, item(0), 300'000'000);
            if (frames == 4) tap(view, item(1), 400'000'000);
            if (frames == 5)
            {
                CHECK(game.state().roster.at(1).weaponInstanceId == 18);
                press("equip");
            }
            if (frames == 6)
            {
                CHECK(game.state().roster.at(1).weaponInstanceId == 2);
                press("piece:2");
            }
            if (frames == 7)
            {
                tile = item(1);
                tap(view, tile, 700'000'000);
            }
            if (frames == 8) tap(view, tile, 800'000'000);
            if (frames == 9) screen.complete();
        };
        show(screen);
        CHECK(game.state().roster.at(1).weaponInstanceId == -1);
        CHECK(game.state().roster.at(2).weaponInstanceId == 2);
        CHECK_FALSE(game.state().roster.at(2).deployed);
    }
    SECTION("Scrolling the effects or dismissing outside interrupts a double tap")
    {
        const auto money = game.state().money;
        onInput = [&](Widget& view) {
            REQUIRE(&view == &screen);
            if (frames == 1) press("piece-gear:1:18");
            if (frames == 2 || frames == 4 || frames == 6) tap(view, item(9), frames * 100'000'000ULL);
            if (frames == 3)
            {
                touch(view, PointerPhase::ButtonDown, {300, 575});
                touch(view, PointerPhase::Motion, {300, 515});
                touch(view, PointerPhase::ButtonUp, {300, 515});
            }
            if (frames == 5) press("battle");
            if (frames == 7) screen.complete();
        };
        show(screen);
        CHECK(game.state().money == money);
        CHECK(game.state().roster.at(1).weaponInstanceId == 18);
    }
    SECTION("An equipped slot opens its item directly and preserves the scrolled grid")
    {
        UiPoint tile;
        onInput = [&](Widget& view) {
            REQUIRE(&view == &screen);
            if (frames == 1) press("piece-gear:1:18");
            if (frames == 2)
            {
                tile = item(17);
                CHECK(tile.y < 500);
                press("unequip");
            }
            if (frames == 3)
            {
                CHECK(item(17).y == tile.y);
                tap(view, tile, 300'000'000);
            }
            if (frames == 4) tap(view, tile, 400'000'000);
            if (frames == 5) screen.complete();
        };
        show(screen);
        CHECK(game.state().roster.at(1).weaponInstanceId == 18);
    }
    SECTION("The badge and details tab open the right synergy and Back restores the character")
    {
        ChessPreparationScreen summary(game, adapter, {.preparationGuideSeen = true});
        onInput = [&](Widget& view) {
            if (frames == 1) tap(view, controlCenter(summary, "piece:1"));
            if (frames == 2) tap(view, controlCenter(summary, "character:10:synergy:1"));
            if (frames == 3 || frames == 6)
            {
                const auto* details = dynamic_cast<ChessSelectionScreen*>(&view);
                REQUIRE(details);
                CHECK(details->position().selected == (frames == 3 ? "combo:1" : "combo:0"));
                key(view, SDLK_ESCAPE);
            }
            if (frames == 4) tap(view, controlCenter(summary, "character:10:details"));
            if (frames == 5) tap(view, controlCenter(summary, "character:10:tab:3"));
            if (frames == 7) tap(view, controlCenter(summary, "character:10:summary"));
            if (frames == 8) tap(view, controlCenter(summary, "character:10:equipment:0"));
            if (frames == 9)
            {
                REQUIRE(&view == &summary);
                tap(view, controlCenter(summary, "unequip"));
            }
            if (frames == 10) summary.complete();
        };
        show(summary);
        CHECK(game.state().roster.at(1).weaponInstanceId == -1);
    }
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
    SECTION("Touch can buy EXP on the first two frames after opening the level card")
    {
        onInput = [&](Widget& view) {
            if (frames == 1) tap(view, {635, 36});
            if (frames == 2 || frames == 3) tap(view, {635, 225});
            if (frames == 4) tap(view, {800, 380});
            if (frames == 5) screen.complete();
        };
        show(screen);
        CHECK(game.state().money == gold - 2 * game.content().balance().buyExpCost);
    }
    SECTION("Double-tapping the level opens details without spending gold")
    {
        onInput = [&](Widget& view) {
            if (frames == 1 || frames == 2) tap(view, {635, 36});
            if (frames == 3)
            {
                CHECK(game.state().money == gold);
                tap(view, {1080, 612}); // Buy from the level inspector.
            }
            if (frames == 4) screen.complete();
        };
        show(screen);
        CHECK(game.state().money == gold - game.content().balance().buyExpCost);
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
