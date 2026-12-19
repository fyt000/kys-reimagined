#include "ScenePreloader.h"
#include "SpriteDecodeJob.h"
#include "UiTestDriver.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <array>
#include <chrono>
#include <vector>

TEST_CASE("texture groups consume ready results without crossing publication steps", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    std::vector<int> finished;
    queue.addIndependent("slow group", [&](LoadQueue& loads, std::size_t step) -> UiTask<void> {
        loads.report(step, 1, 2);
        co_await loop.nextDisplayFrame();
        CHECK(finished == std::vector<int>{2});
        CHECK(loads.fraction(0, 3) == Catch::Approx(2.5 / 3));
        CHECK_FALSE(loads.reached(1));
        CHECK(loads.currentLabel() == "slow group");
        finished.push_back(0);
    });
    queue.addIndependent("cached group", {}, 1.0);
    queue.addIndependent("fast group", [&](LoadQueue& loads, std::size_t step) -> UiTask<void> {
        loads.report(step, 1, 1);
        finished.push_back(static_cast<int>(step));
        co_return;
    });
    queue.add("publish", [&](LoadQueue&) -> UiTask<void> {
        finished.push_back(3);
        co_return;
    });
    queue.addIndependent("combat", [&](LoadQueue&, std::size_t) -> UiTask<void> {
        finished.push_back(4);
        co_return;
    });

    runUi(loop, queue.runNext());
    CHECK(queue.reached(3));
    CHECK(queue.currentLabel() == "publish");
    CHECK(finished == std::vector<int>{2, 0});
    runUi(loop, queue.runNext());
    CHECK(finished == std::vector<int>{2, 0, 3});
    runUi(loop, queue.runNext());
    CHECK(finished == std::vector<int>{2, 0, 3, 4});
    CHECK(queue.complete());
}

TEST_CASE("map confirmation drains submitted frames without starting new work or publishing milestones", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue(LoadQueue::Priority::Background);
    int started{}, finished{};
    queue.addIndependent("actions", [&](LoadQueue& loads, std::size_t) -> UiTask<void> {
        co_await loads.forEach(20, 4, [&](std::size_t) -> UiTask<void> {
            ++started;
            co_await loop.nextDisplayFrame();
            ++finished;
        });
    });
    queue.add("unused", [](LoadQueue&) -> UiTask<void> {
        FAIL("Confirmation stops background scheduling");
        co_return;
    });
    auto choose = [&]() -> UiTask<void> {
        CHECK(started == 4);
        queue.drain();
        co_return;
    };
    auto run = [&]() -> UiTask<void> {
        co_await boost::cobalt::join(queue.runNext(), choose());
    };
    runUi(loop, run());
    CHECK(finished == 4);
    CHECK_FALSE(queue.running());
    CHECK_FALSE(queue.reached(1));
    CHECK(queue.failedAsset().empty());
}

TEST_CASE("a slow frame does not block reuse of another decode slot", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    std::array<int, 4> frames{};
    std::vector<std::size_t> consumed;
    queue.add("animation", [&](LoadQueue& loads) -> UiTask<void> {
        co_await loads.forEach(frames.size(), 2, [&](std::size_t slot) -> UiTask<void> {
            if (slot == 0) co_await loop.nextDisplayFrame();
            frames[slot] = static_cast<int>(slot + 10);
            consumed.push_back(slot);
        });
    });
    runUi(loop, queue.runNext());
    CHECK(consumed == std::vector<std::size_t>{1, 2, 3, 0});
    CHECK(frames == std::array<int, 4>{10, 11, 12, 13});
}

TEST_CASE("cancellation releases all shared decode slots", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    auto& decoder = loop.spriteDecoder();
    std::size_t active{}, peak{};
    LoadQueue queue;
    for (int group = 0; group < 2; ++group)
        queue.addIndependent("frames", [&](LoadQueue& loads, std::size_t) -> UiTask<void> {
            co_await loads.forEach(SpriteDecoder::capacity(), SpriteDecoder::capacity(), [&](std::size_t) -> UiTask<void> {
                co_await decoder.acquire();
                boost::scope::scope_exit release([&] { --active; decoder.release(); });
                peak = std::max(peak, ++active);
                co_await uiTestTimeout();
            });
        });
    auto cancel = [&]() -> UiTask<void> {
        const auto winner = co_await boost::cobalt::left_race(queue.runNext(), loop.nextDisplayFrame());
        CHECK(winner == 1);
    };
    runUi(loop, cancel());
    CHECK(peak == SpriteDecoder::capacity());
    CHECK(active == 0);

    auto reuse = [&]() -> UiTask<void> {
        for (std::size_t i = 0; i < SpriteDecoder::capacity(); ++i) co_await decoder.acquire();
        for (std::size_t i = 0; i < SpriteDecoder::capacity(); ++i) decoder.release();
    };
    auto verify = [&]() -> UiTask<void> {
        const auto winner = co_await boost::cobalt::left_race(reuse(), loop.nextDisplayFrame());
        CHECK(winner == 0);
    };
    runUi(loop, verify());
}

TEST_CASE("a freed slot goes to a waiting group before a new decode", "[chess][loading]")
{
    UiLoop loop([] {});
    auto& decoder = loop.spriteDecoder();
    std::vector<int> order;
    auto waiting = [&]() -> UiTask<void> {
        co_await decoder.acquire();
        order.push_back(1);
        decoder.release();
    };
    auto busy = [&]() -> UiTask<void> {
        decoder.release();
        co_await decoder.acquire();
        order.push_back(2);
        decoder.release();
    };
    auto run = [&]() -> UiTask<void> {
        for (std::size_t i = 0; i < SpriteDecoder::capacity(); ++i) co_await decoder.acquire();
        co_await boost::cobalt::join(waiting(), busy());
        for (std::size_t i = 1; i < SpriteDecoder::capacity(); ++i) decoder.release();
    };
    runUi(loop, run());
    CHECK(order == std::vector<int>{1, 2});
}

TEST_CASE("concurrent group failures preserve the first error and stop scheduling", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue failed;
    UiSignal blocked;
    int active{};
    failed.addIndependent("blocked frames", [&](LoadQueue& loads, std::size_t) -> UiTask<void> {
        co_await loads.forEach(2, 2, [&](std::size_t) -> UiTask<void> {
            ++active;
            boost::scope::scope_exit release([&] { --active; });
            co_await blocked.wait();
        });
    });
    failed.addIndependent("first failure", [&](LoadQueue& loads, std::size_t) -> UiTask<void> {
        CHECK(active == 2);
        loads.fail("first");
        loads.fail("later");
        co_return;
    });
    failed.addIndependent("unstarted", [](LoadQueue&, std::size_t) -> UiTask<void> {
        FAIL("No new work after failure");
        co_return;
    });
    auto verify = [&]() -> UiTask<void> {
        const auto winner = co_await boost::cobalt::left_race(failed.runNext(), loop.nextDisplayFrame());
        CHECK(winner == 0);
    };
    runUi(loop, verify());
    CHECK(active == 0);
    CHECK(failed.failedAsset() == "first");
    CHECK_FALSE(failed.reached(1));
}
