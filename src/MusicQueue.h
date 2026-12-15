#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>

namespace Music
{
// One producer (native synth thread or web frame pump), one consumer (SDL).
// Each slot belongs to the writer until publication and to SDL until fully consumed.
class Queue
{
public:
    static constexpr int frames = 2048;
    using Pcm = std::array<float, frames * 2>;

    explicit Queue(int rate) : rate_(rate) {}

    void select(int id)
    {
        assert(id >= -1 && id < 65535);
        // One atomic snapshot pairs the song with a generation, including stop/replay of the same id.
        const auto next = ((request() + 0x10000u) & 0xffff0000u) | unsigned(id + 1);
        wanted_.store(next, std::memory_order_release);
    }

    uint32_t request() const { return wanted_.load(std::memory_order_acquire); }
    static int song(uint32_t request) { return static_cast<int>(request & 0xffffu) - 1; }

    void pause(bool value) { paused_.store(value, std::memory_order_relaxed); }
    void gain(float value) { gain_.store(value, std::memory_order_relaxed); }

    Pcm* reserve()
    {
        auto write = write_.load(std::memory_order_relaxed);
        if (write - read_.load(std::memory_order_acquire) == capacity) return nullptr;
        return &blocks_[write % capacity].pcm;
    }

    void publish(uint32_t request)
    {
        auto write = write_.load(std::memory_order_relaxed);
        blocks_[write % capacity].request = request;
        write_.store(write + 1, std::memory_order_release);
    }

    void mix(float* out, int count, int channels) noexcept
    {
        const auto wanted = request();
        const float volume = gain_.load(std::memory_order_relaxed);
        const bool paused = paused_.load(std::memory_order_relaxed);
        auto read = read_.load(std::memory_order_relaxed);
        // Never chase the producer. Even a stream of cancelled songs costs at most one queue scan.
        const auto end = write_.load(std::memory_order_acquire);
        while (count && read != end)
        {
            auto& block = blocks_[read % capacity];
            const bool stale = block.request != wanted;
            if (stale && (paused || active_ != block.request || level_ <= 0 || !volume))
            {
                offset_ = 0;
                ++read;
                continue;
            }
            if (paused) break;
            if (active_ != block.request)
            {
                active_ = block.request;
                level_ = 0;
            }
            // Finish a stop within the remaining queued PCM even during an underrun.
            const int available = static_cast<int>(end - read) * frames - offset_;
            const float step = !stale ? 2.0f / rate_ :
                -std::max(level_ / available, (song(wanted) < 0 ? 1.0f : 40.0f) / rate_);
            const int n = std::min(count, frames - offset_);
            for (int i = 0; i < n; ++i)
            {
                level_ = std::clamp(level_ + step, 0.0f, 1.0f);
                if (stale && level_ == 0)
                {
                    offset_ = frames;
                    break;
                }
                auto samples = block.pcm.data() + 2 * offset_++;
                const float scale = level_ * volume;
                if (channels == 1) out[0] += (samples[0] + samples[1]) * (0.5f * scale);
                else
                {
                    out[0] += samples[0] * scale;
                    out[1] += samples[1] * scale;
                }
                out += channels;
                --count;
            }
            if (offset_ == frames)
            {
                offset_ = 0;
                ++read;
            }
        }
        read_.store(read, std::memory_order_release);
    }

private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free &&
        std::atomic<bool>::is_always_lock_free);
    static constexpr unsigned capacity = 16;
    struct Block
    {
        uint32_t request;
        Pcm pcm;
    };
    std::array<Block, capacity> blocks_;
    const int rate_;
    std::atomic<uint32_t> wanted_{}, read_{}, write_{};
    std::atomic<float> gain_{};
    std::atomic<bool> paused_{};

    // SDL only.
    uint32_t active_{};
    int offset_{};
    float level_{};
};
}
