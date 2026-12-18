#include "UiLoop.h"
#include "UiInput.h"
#include "SpriteDecodeJob.h"

#include <algorithm>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/cobalt/op.hpp>
#include <boost/cobalt/race.hpp>
#include <boost/cobalt/this_coro.hpp>
#include <cassert>
#ifndef __EMSCRIPTEN__
#include <boost/asio/thread_pool.hpp>
#include <thread>

struct UiLoop::Workers
{
    boost::asio::thread_pool pool{std::clamp(std::thread::hardware_concurrency() / 2, 2u, 6u)};
};

boost::asio::any_io_executor UiLoop::workerExecutor()
{
    if (!workers_) workers_ = std::make_unique<Workers>();
    return workers_->pool.get_executor();
}
#endif

UiLoop::~UiLoop() = default;

SpriteDecoder& UiLoop::spriteDecoder()
{
    if (!decoder_) decoder_ = std::make_unique<SpriteDecoder>();
    return *decoder_;
}

UiLoop* UiLoop::active_{ };

UiLoop::UiLoop(std::function<void()> frame, std::chrono::steady_clock::duration animationInterval, bool fixedStep) :
    frame_(std::move(frame)),
    animationInterval_(animationInterval),
    fixedStep_(fixedStep)
{
    assert(animationInterval_ > std::chrono::steady_clock::duration::zero());
}

UiLoop& UiLoop::current()
{
    assert(active_);
    return *active_;
}

void UiLoop::start(UiTask<void> task)
{
    assert(!active_ && "UI event loops cannot nest; use co_await");
    active_ = this;
    context_.restart();
    frameStart_ = std::chrono::steady_clock::now();
    nextAnimationTick_ = fixedStep_ ? frameStart_ + animationInterval_ : frameStart_;
    running_.emplace(supervise(std::move(task), boost::asio::executor_arg, executor()));
}

bool UiLoop::iterate()
{
    assert(active_ == this && running_);
#ifdef __EMSCRIPTEN__
    if (decoder_) decoder_->deliverCompletions();
#endif
    context_.poll();
    if (!running_->ready())
    {
        frameRequested_.offer(true);
        context_.poll();
    }
    return collectResult();
}

void UiLoop::finish()
{
    if (running_)
    {
        context_.run();
        assert(running_->ready());
        collectResult();
    }
}

bool UiLoop::collectResult()
{
    if (!running_->ready())
    {
        return true;
    }
    auto completed = std::move(*running_);
    running_.reset();
    active_ = nullptr;
    completed.get();
    return false;
}

boost::cobalt::promise<void> UiLoop::supervise(UiTask<void> task, boost::asio::executor_arg_t, boost::asio::any_io_executor)
{
    auto work = boost::asio::make_work_guard(context_);
    // Defer starting UI flows until SDL_AppInit returns and the platform loop is running.
    co_await boost::asio::post(boost::cobalt::use_op);
    co_await boost::cobalt::left_race(std::move(task), pump());
}

UiTask<void> UiLoop::nextAnimationTick()
{
    const auto executor = co_await boost::cobalt::this_coro::executor;
    assert(active_ == this && &executor.context() == &context_);
    co_await animationTick_.wait();
}

UiTask<void> UiLoop::nextDisplayFrame()
{
    const auto executor = co_await boost::cobalt::this_coro::executor;
    assert(active_ == this && &executor.context() == &context_);
    co_await displayFrame_.wait();
}

UiTask<void> UiLoop::delay(std::chrono::steady_clock::duration duration)
{
    if (fixedStep_)
    {
        const auto deadline = frameStart_ + duration;
        do { co_await nextAnimationTick(); } while (frameStart_ < deadline);
        co_return;
    }
    boost::asio::steady_timer timer(co_await boost::cobalt::this_coro::executor);
    timer.expires_after(std::max(duration, std::chrono::steady_clock::duration::zero()));
    co_await timer.async_wait(boost::cobalt::use_op);
}

UiTask<void> UiLoop::pump()
{
    for (;;)
    {
        co_await frameRequested_.wait();
        frame_();
        const auto now = frameStart_ = fixedStep_ ? nextAnimationTick_ : std::chrono::steady_clock::now();
        if (now >= nextAnimationTick_)
        {
            // Rendering follows SDL; game animation keeps its fixed cadence regardless of display refresh rate.
            nextAnimationTick_ += animationInterval_;
            if (nextAnimationTick_ <= now)
            {
                nextAnimationTick_ = now + animationInterval_;
            }
            animationTick_.notify();
        }
        displayFrame_.notify();
    }
}
