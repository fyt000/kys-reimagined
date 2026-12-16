#ifndef KYS_SRC_SPRITE_DECODE_JOB_H
#define KYS_SRC_SPRITE_DECODE_JOB_H

#include "TextureUpload.h"
#include "UiInput.h"
#include <unordered_map>

#include <memory>

struct TextureWarpper;

// Shared by all queues in one UI loop. Slots cover the entire request lifetime,
// including encoded work waiting for a worker and surfaces waiting for upload.
class SpriteDecoder
{
public:
    struct SharedFrame
    {
        TextureWarpper* owner{};
        bool decoding{};
        UiSignal staged;
    };
    SharedFrame& frame(std::size_t key) { return frames_[key]; }

#ifdef __EMSCRIPTEN__
    static std::size_t capacity();
#else
    static constexpr std::size_t capacity() { return 24; }
#endif

    UiTask<void> acquire()
    {
        if (outstanding_ < capacity()) ++outstanding_;
        else co_await space_.wait();
    }

    void release()
    {
        assert(outstanding_);
        // Transfer the slot directly to the oldest waiter, so a busy group
        // cannot reclaim it before the other groups resume.
        if (outstanding_ > capacity() || !space_.notifyOne()) --outstanding_;
    }

#ifdef __EMSCRIPTEN__
    void deliverCompletions();
#endif

private:
    // TextureManager owns the immutable archived frames for the entire UI loop.
    std::unordered_map<std::size_t, SharedFrame> frames_;
    std::size_t outstanding_{};
    UiSignal space_;
#ifdef __EMSCRIPTEN__
    friend class SpriteDecodeJob;
    std::unordered_map<int, UiResult<int>*> pending_;
#endif
};

// Construction submits immediately. The batch awaits and consumes each result once.
class SpriteDecodeJob
{
public:
    explicit SpriteDecodeJob(SpriteRawSource source);
    SpriteDecodeJob(SpriteDecodeJob&&) noexcept = default;
    SpriteDecodeJob& operator=(SpriteDecodeJob&&) noexcept = default;

    // Defer copying worker pixels and uploading until the UI has frame budget.
    [[nodiscard]] UiTask<DecodedSpriteSurface> take(UiTask<void> beforeConsume = boost::cobalt::noop{});

private:
    struct State;
    std::shared_ptr<State> state_;
};

#endif // KYS_SRC_SPRITE_DECODE_JOB_H
