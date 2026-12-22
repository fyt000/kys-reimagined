#include "UiLoop.h"
#include "UiTestDriver.h"
#include <boost/cobalt/race.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

using namespace std::chrono_literals;

TEST_CASE("Fixed animation ticks resume nested tasks on distinct frames of the main thread", "[ui][coroutine]")
{
    int frames{};
    UiLoop loop([&] { ++frames; }, 10ms, true);
    const auto thread = std::this_thread::get_id();
    auto child = [&]() -> UiTask<int> {
        CHECK(&UiLoop::current() == &loop);
        const auto start = loop.frameStart();
        for (int i = 1; i <= 5; ++i)
        {
            co_await loop.nextAnimationTick();
            CHECK(std::this_thread::get_id() == thread);
            CHECK(frames == i);
            CHECK(loop.frameStart() - start == i * 10ms);
        }
        co_return 42;
    };
    auto flow = [&]() -> UiTask<> { CHECK(co_await child() == 42); };
    runUi(loop, flow());
    CHECK(frames == 5);
}

TEST_CASE("Animation and timer waits unwind on cancellation without speeding up on a fast display", "[ui][coroutine]")
{
    int frames{}, steps{};
    bool timer{}, destroyed{};
    SECTION("animation") {}
    SECTION("timer") { timer = true; }
    UiLoop loop([&] { ++frames; }, 1h);
    UiInput<bool> stop;
    auto child = [&]() -> UiTask<> {
        boost::scope::scope_exit cleanup([&] { destroyed = true; });
        if (timer) co_await uiTestTimeout();
        else for (;;)
        {
            co_await loop.nextAnimationTick();
            ++steps;
        }
        FAIL("A cancelled child finished");
    };
    auto flow = [&]() -> UiTask<> { co_await boost::cobalt::left_race(stop, child()); };
    loop.start(flow());
    for (int i = 0; i < 10; ++i) CHECK(loop.iterate());
    CHECK(frames == 10);
    CHECK(steps == (timer ? 0 : 1));
    REQUIRE(stop.offer(true));
    loop.finish();
    CHECK(destroyed);
    runUi(loop, loop.nextDisplayFrame());
    CHECK(frames == 11);
}

TEST_CASE("Fixed presentation time is independent of the asset loading budget", "[ui][coroutine]")
{
    UiLoop loop([] {}, 1h, true);
    auto flow = [&]() -> UiTask<> {
        const auto start = loop.frameStart();
        co_await loop.nextDisplayFrame();
        CHECK(loop.frameStart() - start == 1h);
        CHECK(loop.elapsedWork() >= 0ns);
    };
    runUi(loop, flow());
}

TEST_CASE("Frame and application failures propagate after cleanup and leave the loop reusable", "[ui][coroutine]")
{
    bool frameFails{}, destroyed{};
    SECTION("frame") { frameFails = true; }
    SECTION("task") {}
    UiLoop loop([&] { if (frameFails) throw std::runtime_error("frame failed"); });
    auto flow = [&]() -> UiTask<> {
        boost::scope::scope_exit cleanup([&] { destroyed = true; });
        co_await loop.nextAnimationTick();
        throw std::runtime_error("task failed");
    };
    CHECK_THROWS_WITH(runUi(loop, flow()), (frameFails ? "frame failed" : "task failed"));
    CHECK(destroyed);
    frameFails = false;
    runUi(loop, loop.nextDisplayFrame());
}
