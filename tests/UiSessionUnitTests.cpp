#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#if defined(_MSC_VER) && defined(_M_X64)
#include <coroutine>
#include <cstdint>
#endif

using namespace std::chrono_literals;
using namespace UiTests;

#if defined(_MSC_VER) && defined(_M_X64)
TEST_CASE_METHOD(MemoryUi, "UI coroutine frame has default new alignment on MSVC x64", "[ui][coroutine][session]")
{
    struct FrameAddress
    {
        bool await_ready() const noexcept { return false; }
        bool await_suspend(std::coroutine_handle<> self) noexcept
        {
            address = reinterpret_cast<std::uintptr_t>(self.address());
            return false;
        }
        std::uintptr_t await_resume() const noexcept { return address; }
        std::uintptr_t address{};
    };

    auto app = []() -> UiTask<> {
        const auto address = co_await FrameAddress{};
        CHECK(address % __STDCPP_DEFAULT_NEW_ALIGNMENT__ == 0);
    };
    run(app());
}
#endif

TEST_CASE_METHOD(MemoryUi, "Session joins both workflows on return or failure", "[ui][coroutine][session]")
{
    enum class Exit { App, System, Frame };
    Exit source = Exit::App;
    bool fail{};
    SECTION("application completes") {}
    SECTION("application fails") { fail = true; }
    SECTION("system completes") { source = Exit::System; }
    SECTION("system fails") { source = Exit::System; fail = true; }
    SECTION("frame fails") { source = Exit::Frame; fail = true; }

    TestView view(*this);
    int destroyed{};
    onPresent = [&] { if (source == Exit::Frame) throw std::runtime_error("frame failed"); };
    auto workflow = [&](Exit role) -> UiTask<> {
        boost::scope::scope_exit cleanup([&] { ++destroyed; });
        Widget overlay;
        auto screen = ui.open(role == Exit::App ? view : overlay);
        if (source != role) co_await idle();
        co_await ui.nextAnimationTick();
        if (fail) throw std::runtime_error("task failed");
    };
    auto start = [&] { run(workflow(Exit::App), workflow(Exit::System)); };
    if (fail) CHECK_THROWS_WITH(start(), source == Exit::Frame ? "frame failed" : "task failed");
    else start();
    CHECK(destroyed == 2);
    CHECK_FALSE(session.inputOwner());
}

TEST_CASE_METHOD(MemoryUi, "Termination before the first tick unwinds deferred work", "[ui][coroutine][lifetime]")
{
    int started{}, destroyed{};
    auto app = [&]() -> UiTask<> {
        ++started;
        boost::scope::scope_exit cleanup([&] { ++destroyed; });
        co_await idle();
    };
    session.start(app(), app());
    CHECK(started == 0);
    session.stop();
    CHECK(started == 2);
    CHECK(destroyed == 2);
    CHECK(frames == 0);
}

TEST_CASE("Input batches yield to posted work even before the first frame", "[ui][coroutine][input]")
{
    int pending = 2;
    bool completed{};
    UiSession session({
        .present = [&] { CHECK(pending == 0); },
        .dispatchInput = [&](UiSession&, Widget* view, std::uint64_t) {
            CHECK_FALSE(view);
            if (pending == 2) boost::asio::post(UiLoop::current().executor(), [&] { completed = true; });
            if (pending == 1) CHECK(completed);
            if (pending) --pending;
        },
        .inputPending = [&] { return pending != 0; }
    });
    auto app = []() -> UiTask<> { co_await UiLoop::current().nextAnimationTick(); };
    runUi(session, app(), idle());
    CHECK(pending == 0);
}
