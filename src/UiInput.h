#pragma once

#include "UiTask.h"
#include <algorithm>
#include <boost/asio/post.hpp>
#include <boost/cobalt/op.hpp>
#include <cassert>
#include <optional>
#include <vector>

// Single waiter on the UI executor. Detach immediately, resume after the event traversal.
template<class T>
class UiInput : public boost::cobalt::op<boost::system::error_code, T>
{
    using Error = boost::system::error_code;
    using Handler = boost::cobalt::completion_handler<Error, T>;
    std::optional<Handler> receiver_;

    void initiate(Handler handler) final
    {
        assert(!receiver_);
        auto slot = receiver_.emplace(std::move(handler)).get_cancellation_slot();
        if (slot.is_connected()) slot.assign([this](boost::asio::cancellation_type type) {
            if (type != boost::asio::cancellation_type::none) deliver(boost::asio::error::operation_aborted, {});
        });
    }

    void deliver(Error error, T value)
    {
        auto handler = std::move(*receiver_);
        receiver_.reset();
        handler.get_cancellation_slot().clear();
        auto executor = handler.get_executor();
        boost::asio::post(executor, [handler = std::move(handler), error, value = std::move(value)]() mutable {
            handler(error, std::move(value));
        });
    }

public:
    UiInput() = default;
    UiInput(const UiInput&) = delete;
    UiInput& operator=(const UiInput&) = delete;
    ~UiInput() override { assert(!receiver_); }

    bool waiting() const { return receiver_.has_value(); }
    bool offer(T value)
    {
        if (!waiting()) return false;
        deliver({}, std::move(value));
        return true;
    }
};

// A single-use result also accepts completion before the consumer starts waiting.
template<class T>
class UiResult
{
    std::optional<T> stored_;
    UiInput<T> waiter_;

public:
    void complete(T value)
    {
        assert(!stored_);
        if (waiter_.waiting()) waiter_.offer(std::move(value));
        else stored_.emplace(std::move(value));
    }
    UiTask<T> take()
    {
        if (stored_) co_return std::move(*stored_);
        co_return co_await waiter_;
    }
};

class UiSignal
{
public:
    UiTask<> wait()
    {
        UiInput<bool> ready;
        waiters_.push_back(&ready);
        boost::scope::scope_exit unregister([&] { std::erase(waiters_, &ready); });
        co_await ready;
    }

    bool notifyOne()
    {
        return std::ranges::any_of(waiters_, [](auto* waiter) { return waiter->offer(true); });
    }

    void notify()
    {
        for (auto* waiter : waiters_) waiter->offer(true);
        waiters_.clear();
    }

private:
    std::vector<UiInput<bool>*> waiters_;
};
