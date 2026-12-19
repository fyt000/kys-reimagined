#include "Button.h"
#include "InputBox.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

using namespace UiTests;

template<class View>
constexpr bool hasScreenResult = requires { typename View::Decision; };

static_assert(!hasScreenResult<Button> && hasScreenResult<InputBox>);

TEST_CASE_METHOD(MemoryUi, "Only one deferred decision is delivered per screen opening", "[ui][coroutine][session]")
{
    TestView view(*this);
    int received{}, published{};
    onInput = [&](Widget&) {
        CHECK(view.answer(++published));
        CHECK(received == published - 1);
        CHECK_FALSE(view.answer(99));
    };
    auto app = [&]() -> UiTask<> {
        for (int i : {1, 2})
        {
            CHECK_FALSE(view.answer(99));
            CHECK(co_await ui.run(view) == i);
            ++received;
            co_await ui.nextAnimationTick();
            CHECK(published == received);
        }
    };
    run(app());
    CHECK(received == 2);
    CHECK_FALSE(view.answer(99));
}

TEST_CASE_METHOD(MemoryUi, "Shutdown cancels a queued screen completion", "[ui][coroutine][session]")
{
    TestView view(*this);
    onInput = [&](Widget&) {
        session.requestShutdown();
        CHECK(view.answer(7));
    };
    auto app = [&]() -> UiTask<> {
        co_await ui.run(view);
        FAIL("Screen resumed after shutdown");
    };
    run(app());
    CHECK_FALSE(view.answer(7));
    CHECK_FALSE(session.inputOwner());
}

TEST_CASE_METHOD(MemoryUi, "Lifetime work continues beneath a modal and waits for dismissal", "[ui][coroutine][lifetime]")
{
    TestView parent(*this), log(*this);
    int steps{}, pauses{};
    bool dismissed{};
    auto playback = [&]() -> UiTask<> {
        while (steps < 8)
        {
            co_await ui.nextAnimationTick();
            if (pauses != 1) ++steps;
        }
        while (!ui.ownsInput(parent) || parent.actionRunning()) co_await ui.nextAnimationTick();
        CHECK(dismissed);
        parent.complete(7);
    };
    parent.onClick([&](UiFlow flow) -> UiTask<> {
        CHECK(co_await flow.run(log) == 5);
        CHECK_FALSE(parent.hasKeyboardFocus());
        dismissed = true;
    });
    onInput = [&](Widget& view) {
        if (&view == &parent) key(view);
        else if (pauses < 2) ++pauses;
        else if (steps == 8)
        {
            CHECK(log.hasKeyboardFocus());
            pointer(log, PointerPhase::Motion, {});
            log.answer(5);
        }
    };
    CHECK(show(parent, playback()) == 7);
    CHECK(pauses == 2);
}

TEST_CASE_METHOD(MemoryUi, "Closing, failure and shutdown join cleanup before detach", "[ui][coroutine][lifetime]")
{
    TestView view(*this);
    bool cleaned{};
    auto suspend = [&]() -> UiTask<> {
        boost::scope::scope_exit cleanup([&] {
            CHECK(ui.ownsInput(view));
            cleaned = true;
        });
        co_await idle();
    };
    SECTION("close cancels work") {
        onInput = [&](Widget&) { view.answer(1); };
        CHECK(show(view, suspend()) == 1);
    }
    SECTION("work failure cancels the opening action") {
        view.onOpen(suspend);
        auto fail = [&]() -> UiTask<> {
            co_await ui.nextAnimationTick();
            throw std::runtime_error("lifetime failed");
        };
        CHECK_THROWS_WITH(show(view, fail()), "lifetime failed");
    }
    SECTION("shutdown cancels the opening action") {
        view.onOpen(suspend);
        onPresent = [&] { session.requestShutdown(); };
        auto app = [&]() -> UiTask<> {
            try
            {
                co_await ui.run(view);
                FAIL("Shutdown should cancel run");
            }
            catch (const boost::system::system_error& error)
            {
                CHECK(error.code() == boost::asio::error::operation_aborted);
            }
        };
        run(app());
    }
    CHECK(cleaned);
    CHECK_FALSE(ui.ownsInput(view));
}
