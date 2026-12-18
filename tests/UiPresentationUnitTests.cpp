#include "UiControls.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>

using namespace std::chrono_literals;
using namespace UiTests;

TEST_CASE_METHOD(MemoryUi, "Screens keep the map and confirmations dim just the visible page", "[ui][coroutine][presentation]")
{
    struct Layer : TestView
    {
        using TestView::TestView;
        void drawBackground() override { memory.drawn.push_back(name + " map"); }
        void drawTopmostOverlay() override { memory.drawn.push_back(name + " tooltip"); }
    } world(*this, "hub", UiLayer::World), menu(*this, "menu"), dialog(*this, "confirm", UiLayer::Dialog);
    TestView previous(*this, "covered");
    menu.addChild<TestView>(*this, "card");
    onInput = [&](Widget& view) { REQUIRE(&view == &dialog); dialog.answer(7); };
    auto app = [&]() -> UiTask<> {
        auto scene = ui.open(world);
        auto lower = ui.open(previous);
        auto page = ui.open(menu);
        CHECK(co_await ui.run(dialog) == 7);
        CHECK(drawn == std::vector<std::string>{"hub map", "menu", "card", "dim", "confirm", "confirm tooltip"});
        drawn.clear();
        CHECK(ui.ownsInput(menu));
        co_await ui.nextDisplayFrame();
        CHECK(drawn == std::vector<std::string>{"hub map", "menu", "card", "menu tooltip"});
    };
    run(app());
}

TEST_CASE_METHOD(MemoryUi, "Passive layers stay visible without claiming focus or dismissal", "[ui][coroutine][session]")
{
    TestView parent(*this, "parent", UiLayer::World), decoration(*this, "decoration", UiLayer::Overlay);
    TestView child(*this, "child", UiLayer::Overlay);
    onInput = [&](Widget& view) { CHECK(&view == &child); child.answer(7); };
    auto app = [&]() -> UiTask<> {
        auto main = ui.open(parent);
        auto visible = ui.openWithoutInput(decoration);
        CHECK(ui.ownsInput(parent));
        CHECK(co_await ui.run(child) == 7);
        CHECK(ui.ownsInput(parent));
        CHECK(parent.pointerCancels == 1);
    };
    run(app());
    CHECK_FALSE(session.inputOwner());
    CHECK(parent.pointerCancels == 2);
    CHECK(child.pointerCancels == 1);
    CHECK(decoration.pointerCancels == 0);
    CHECK(dismissals == 2);
    for (auto name : {"parent", "decoration", "child"}) CHECK(std::ranges::count(drawn, name) == frames);
}

TEST_CASE_METHOD(MemoryUi, "System dialogs and decorations retain priority over later content", "[ui][coroutine][session]")
{
    TestView parent(*this, "parent"), late(*this, "late"), prompt(*this, "system", UiLayer::Overlay);
    TestView decoration(*this, "decoration", UiLayer::Overlay), child(*this, "child", UiLayer::Overlay);
    UiFlow systemUi(session, UiPriority::System);
    prompt.onOpen([&](UiFlow flow) -> UiTask<> { CHECK(co_await flow.run(child) == 9); });
    auto system = [&]() -> UiTask<> {
        co_await systemUi.nextAnimationTick();
        auto layer = systemUi.openWithoutInput(decoration);
        CHECK(co_await systemUi.run(prompt) == 0);
        co_await idle();
    };
    std::vector<std::string> order;
    onPresent = [&] {
        if (std::ranges::contains(drawn, "late") && session.inputOwner() != &late)
        {
            std::vector<std::string> expected{"late", "decoration", "system"};
            if (session.inputOwner() == &child) expected.push_back("child");
            CHECK(drawn == expected);
            order.push_back(drawn.back());
        }
        drawn.clear();
    };
    onInput = [&](Widget& view) {
        if (&view == &child) { if (frames >= 3) child.answer(9); }
        else if (&view == &prompt) prompt.answer(0);
        else { CHECK(&view == &late); late.answer(8); }
    };
    auto app = [&]() -> UiTask<> {
        auto content = ui.open(parent);
        co_await ui.nextAnimationTick();
        co_await ui.nextAnimationTick();
        CHECK(co_await ui.run(late) == 8);
    };
    run(app(), system());
    CHECK(order == std::vector<std::string>{"child", "system"});
    CHECK(dismissals == 4);
}

TEST_CASE_METHOD(MemoryUi, "System capture survives a content layer opening and closing", "[ui][coroutine][presentation][input]")
{
    UiFlow systemUi(session, UiPriority::System);
    TestView background(*this), late(*this, "covered"), prompt(*this);
    auto* button = prompt.addChild<UiRegion>(UiRect{0, 0, 80, 40});
    button->onClick(prompt.resultAction(7));
    UiSignal pressed;
    bool closed{};
    onInput = [&](Widget& view) {
        REQUIRE(&view == &prompt);
        if (closed) pointer(view, PointerPhase::ButtonUp, {20, 20});
        else if (frames == 1)
        {
            pointer(view, PointerPhase::ButtonDown, {20, 20});
            REQUIRE(button->hasPointerCapture());
            pressed.notify();
        }
    };
    auto app = [&]() -> UiTask<> {
        auto world = ui.open(background);
        co_await pressed.wait();
        const int before = resets;
        {
            auto content = ui.open(late);
            CHECK(button->hasPointerCapture());
            co_await ui.nextDisplayFrame();
            CHECK_FALSE(std::ranges::contains(drawn, "covered"));
        }
        CHECK(button->hasPointerCapture());
        CHECK(resets == before);
        CHECK(dismissals == 0);
        closed = true;
        co_await idle();
    };
    auto system = [&]() -> UiTask<> { CHECK(co_await systemUi.run(prompt) == 7); };
    run(app(), system());
    CHECK(closed);
}

TEST_CASE("Presentation and input advance between animation ticks", "[ui][coroutine][presentation][input]")
{
    MemoryUi memory(1h, false);
    auto& ui = memory.ui;
    TestView message(memory, "message"), dialog(memory);
    memory.onInput = [&](Widget& view) { CHECK(&view == &dialog); dialog.answer(8); };
    auto app = [&]() -> UiTask<> {
        co_await ui.nextAnimationTick();
        REQUIRE(memory.frames == 1);
        {
            auto loading = ui.open(message);
            co_await loading.presented();
            CHECK(memory.drawn.back() == "message");
            co_await loading.presented();
            CHECK(memory.frames == 2);
        }
        CHECK(co_await ui.run(dialog) == 8);
        CHECK(memory.frames == 3);
    };
    memory.run(app());
}

TEST_CASE_METHOD(MemoryUi, "Opening work can complete its covered screen", "[ui][coroutine][actions]")
{
    TestView root(*this), overlay(*this);
    root.onOpen([&](UiFlow flow) -> UiTask<> {
        auto modal = flow.open(overlay);
        co_await flow.nextAnimationTick();
        CHECK(flow.ownsInput(overlay));
        root.complete(4);
    });
    CHECK(show(root) == 4);
    CHECK_FALSE(session.inputOwner());
}
