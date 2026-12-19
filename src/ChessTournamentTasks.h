#pragma once

#ifndef __EMSCRIPTEN__
#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/use_future.hpp>
#include <future>
#endif
#include <algorithm>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{
// Publish progress in completion order, but store results and report errors in submission order.
template<class T, class Execute, class Progress>
std::string runTournamentTasks(std::vector<T>& results, int workers, Execute execute, Progress progress)
{
    std::mutex mutex;
    std::size_t completed{};
    auto run = [&](std::size_t index) {
        std::string error;
        auto result = execute(index, error);
        if (!result) return error;
        const std::lock_guard lock(mutex);
        results[index] = std::move(*result);
        progress(++completed, results[index]);
        return std::string{};
    };
#ifdef __EMSCRIPTEN__
    for (std::size_t i = 0; i < results.size(); ++i)
        if (auto error = run(i); !error.empty()) return error;
#else
    boost::asio::thread_pool pool(std::min<std::size_t>(workers, results.size()));
    std::vector<std::future<std::string>> futures;
    futures.reserve(results.size());
    for (std::size_t i = 0; i < results.size(); ++i)
        futures.push_back(boost::asio::post(pool, boost::asio::use_future([&run, i] { return run(i); })));
    for (auto& future : futures)
        if (auto error = future.get(); !error.empty()) return error;
    pool.join();
#endif
    return {};
}
}
