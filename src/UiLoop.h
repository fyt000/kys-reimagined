#pragma once

#include "UiInput.h"
#include <boost/asio/io_context.hpp>
#include <boost/cobalt/promise.hpp>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

class SpriteDecoder;

// SDL owns the main loop. Each iteration presents at most once, regardless of animation cadence.
class UiLoop
{
    using Clock = std::chrono::steady_clock;

public:
    static constexpr auto AnimationInterval = std::chrono::nanoseconds(16'666'666);
    explicit UiLoop(std::function<void()> frame, Clock::duration interval = AnimationInterval, bool fixedStep = false,
        std::function<bool()> inputPending = [] { return false; });
    ~UiLoop();

    static UiLoop& current() { assert(active_); return *active_; }
    SpriteDecoder& spriteDecoder();
    UiTask<> nextAnimationTick() { return animationTick_.wait(); }
    UiTask<> nextDisplayFrame() { return displayFrame_.wait(); }
    auto frameStart() const { return frameStart_; }
    // Studio advances presentation by a fixed step even when writing a frame
    // takes longer. Loading budgets still measure real work in this frame.
    auto elapsedWork() const { return Clock::now() - workStart_; }
    bool inputPending() const { return inputPending_(); }
    boost::asio::any_io_executor executor() { return context_.get_executor(); }
#ifndef __EMSCRIPTEN__
    boost::asio::any_io_executor workerExecutor();
#endif

    void start(UiTask<> task);
    bool iterate();
    void finish();

private:
    static inline UiLoop* active_{};
    std::unique_ptr<SpriteDecoder> decoder_;
    boost::asio::io_context context_{1};
#ifndef __EMSCRIPTEN__
    // Workers join before destruction of the context receiving their results.
    struct Workers;
    std::unique_ptr<Workers> workers_;
#endif
    UiSignal animationTick_, displayFrame_;
    std::function<void()> frame_;
    std::function<bool()> inputPending_;
    Clock::duration interval_;
    bool fixedStep_;
    Clock::time_point nextAnimationTick_, frameStart_, workStart_;
    UiInput<bool> frameRequested_;
    std::optional<boost::cobalt::promise<void>> running_;

    boost::cobalt::promise<void> supervise(UiTask<> task, boost::asio::executor_arg_t, boost::asio::any_io_executor);
    UiTask<> pump();
};
