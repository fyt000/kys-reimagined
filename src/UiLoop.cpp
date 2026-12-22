#include "UiLoop.h"
#include "SpriteDecodeJob.h"

#include <algorithm>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/cobalt/op.hpp>
#include <boost/cobalt/race.hpp>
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

UiLoop::UiLoop(std::function<void()> frame, Clock::duration interval, bool fixedStep, std::function<bool()> inputPending) :
    frame_(std::move(frame)), inputPending_(std::move(inputPending)), interval_(interval), fixedStep_(fixedStep)
{
    assert(interval > Clock::duration::zero());
}

UiLoop::~UiLoop() = default;

SpriteDecoder& UiLoop::spriteDecoder()
{
    if (!decoder_) decoder_ = std::make_unique<SpriteDecoder>();
    return *decoder_;
}

void UiLoop::start(UiTask<> task)
{
    assert(!active_ && "UI event loops cannot nest; use co_await");
    active_ = this;
    context_.restart();
    frameStart_ = workStart_ = Clock::now();
    nextAnimationTick_ = fixedStep_ ? frameStart_ + interval_ : frameStart_;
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
    if (!running_->ready()) return true;
    finish();
    return false;
}

void UiLoop::finish()
{
    if (!running_) return;
    if (!running_->ready()) context_.run();
    assert(running_->ready());
    auto completed = std::move(*running_);
    running_.reset();
    active_ = nullptr;
    completed.get();
}

boost::cobalt::promise<void> UiLoop::supervise(UiTask<> task, boost::asio::executor_arg_t, boost::asio::any_io_executor)
{
    auto work = boost::asio::make_work_guard(context_);
    // Defer the application until SDL_AppInit returns. Either side failing cancels and joins the other.
    co_await boost::asio::post(boost::cobalt::use_op);
    co_await boost::cobalt::left_race(std::move(task), pump());
}

UiTask<> UiLoop::pump()
{
    for (;;)
    {
        co_await frameRequested_;
        frame_();
        workStart_ = Clock::now();
        frameStart_ = fixedStep_ ? nextAnimationTick_ : workStart_;
        if (frameStart_ >= nextAnimationTick_)
        {
            nextAnimationTick_ += interval_;
            if (nextAnimationTick_ <= frameStart_) nextAnimationTick_ = frameStart_ + interval_;
            animationTick_.notify();
        }
        displayFrame_.notify();
    }
}
