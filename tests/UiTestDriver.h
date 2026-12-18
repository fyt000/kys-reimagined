#pragma once

#include "UiTask.h"
#include <boost/asio/steady_timer.hpp>
#include <boost/cobalt/op.hpp>
#include <boost/cobalt/this_coro.hpp>
#include <chrono>
#include <thread>

// Only tests drive ticks directly. SDL owns the production event loop.
template<class Ui, class... Tasks>
void runUi(Ui& ui, Tasks... tasks)
{
    ui.start(std::move(tasks)...);
    while (ui.iterate()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

inline UiTask<> uiTestTimeout()
{
    boost::asio::steady_timer timer(co_await boost::cobalt::this_coro::executor, std::chrono::seconds(10));
    co_await timer.async_wait(boost::cobalt::use_op);
}
