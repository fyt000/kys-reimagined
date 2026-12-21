#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>

// A shortcut consumes its entire click burst, including clicks on a replacement in the same slot.
struct UiClickSequence
{
    std::string key;
    std::uint64_t lastTimestamp{};
    bool consumed{};
    float scrollY{};

    bool releaseInGrid(const std::string& target, float offset, std::uint8_t clicks, std::uint64_t timestamp, bool touch)
    {
        // The selection may rebuild the grid between releases, so keep the offset with the sequence.
        if (scrollY != offset)
        {
            reset();
            scrollY = offset;
        }
        return release(target, clicks, timestamp, touch);
    }

    bool release(const std::string& target, std::uint8_t clicks, std::uint64_t timestamp, bool touch, bool single = false)
    {
        const auto interval = timestamp - std::exchange(lastTimestamp, timestamp);
        const bool close = interval <= 500'000'000;
        if (consumed && close) return false;
        consumed = single || (close && key == target && (touch || clicks == 2));
        key = target;
        return consumed;
    }

    void reset() { *this = {}; }
};

// Leaving a touch target disarms its preview and consumes the release, even after re-entry.
struct UiLongPress
{
    static constexpr auto delay = std::chrono::milliseconds(350);
    std::string key;
    double startedAt{};
    bool canceled{};

    void start(std::string target, double now) { *this = {std::move(target), now}; }
    void move(const std::string& target) { canceled |= target != key; }
    bool active() const { return !key.empty() && !canceled; }
    bool visible(double now) const { return active() && now - startedAt >= delay.count(); }

    bool release(double now)
    {
        bool consumed = !key.empty() && (canceled || visible(now));
        reset();
        return consumed;
    }

    void reset() { *this = {}; }
};
