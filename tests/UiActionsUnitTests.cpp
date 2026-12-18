#include "UiRegion.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

using namespace UiTests;

TEST_CASE_METHOD(MemoryUi, "Cancellation skips an accepted action before it starts", "[ui][coroutine][actions]")
{
    TestView screen(*this);
    UiSignal stop;
    bool invoked{};
    onInput = [&](Widget&) {
        stop.notify();
        CHECK(screen.activate([&] { invoked = true; }));
    };
    auto app = [&]() -> UiTask<> { co_await boost::cobalt::left_race(stop.wait(), ui.run(screen)); };
    run(app());
    CHECK_FALSE(invoked);
}

TEST_CASE_METHOD(MemoryUi, "Sync and async actions close the gate before dispatch returns", "[ui][coroutine][actions]")
{
    TestView view(*this);
    bool dispatching{};
    int starts{};
    auto change = [&] {
        CHECK_FALSE(dispatching);
        CHECK(view.actionRunning());
        CHECK(ui.ownsInput(view));
        ++starts;
    };
    UiAction action;
    SECTION("synchronous") { action = change; }
    SECTION("synchronous with flow") { action = [&](UiFlow flow) { CHECK(flow.ownsInput(view)); change(); }; }
    SECTION("suspending") {
        action = [&]() -> UiTask<> {
            change();
            co_await ui.nextAnimationTick();
            CHECK_FALSE(view.answer(99));
        };
    }
    onInput = [&](Widget&) {
        dispatching = true;
        if (!starts)
        {
            CHECK(view.activate(action));
            CHECK_FALSE(view.activate(action));
            CHECK(starts == 0);
        }
        else CHECK(view.answer(7));
        dispatching = false;
    };
    CHECK(show(view) == 7);
    CHECK(starts == 1);
}

TEST_CASE_METHOD(MemoryUi, "A completed action accepts the next event in the same SDL batch", "[ui][coroutine][actions]")
{
    TestView view(*this);
    int events{}, actions{};
    pending = [&] { return events == 1; };
    onInput = [&](Widget&) {
        CHECK(actions == events);
        CHECK(frames == 1);
        CHECK(view.pointerCancels == 0);
        ++events;
        CHECK(view.activate([&] { if (++actions == 2) view.complete(9); }));
    };
    CHECK(show(view) == 9);
    CHECK(actions == 2);
}

TEST_CASE_METHOD(MemoryUi, "Nested dialogs own input until their caller resumes", "[ui][coroutine][actions]")
{
    TestView parent(*this), child(*this);
    parent.onClick([&](UiFlow flow) -> UiTask<> {
        CHECK(co_await flow.run(child) == 3);
        CHECK_FALSE(parent.answer(0));
        co_await flow.nextAnimationTick();
        parent.complete(7);
    });
    onInput = [&](Widget& view) {
        if (&view == &parent) key(view);
        else
        {
            CHECK(&view == &child);
            CHECK_FALSE(parent.answer(0));
            child.answer(3);
        }
    };
    CHECK(show(parent) == 7);
    CHECK(dismissals == 2);
}

TEST_CASE_METHOD(MemoryUi, "A deferred action can replace its own control and suspend", "[ui][coroutine][actions]")
{
    TestView root(*this);
    auto* button = root.addChild<UiRegion>(UiRect{0, 0, 50, 50});
    button->onClick([&, value = std::string("11")](UiFlow flow) -> UiTask<> {
        root.clearChildren();
        co_await flow.nextAnimationTick();
        root.complete(std::stoi(value));
        CHECK_FALSE(root.answer(99));
    });
    onInput = [&](Widget& view) {
        click(view, {30, 30});
        CHECK(view.getChildCount() == 1);
    };
    CHECK(show(root) == 11);
    CHECK(root.getChildCount() == 0);
    CHECK(frames == 2);
}

TEST_CASE_METHOD(MemoryUi, "Action failures detach the screen before propagating", "[ui][coroutine][actions]")
{
    TestView view(*this);
    SECTION("coroutine") {
        view.onOpen([](UiFlow flow) -> UiTask<> {
            co_await flow.nextAnimationTick();
            throw std::runtime_error("action failed");
        });
    }
    SECTION("synchronous") { view.onOpen([] { throw std::runtime_error("action failed"); }); }
    CHECK_THROWS_WITH(show(view), "action failed");
    CHECK_FALSE(ui.ownsInput(view));
}
