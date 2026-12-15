#ifndef KYS_SRC_SPRITE_DECODE_JOB_H
#define KYS_SRC_SPRITE_DECODE_JOB_H

#include "TextureUpload.h"
#include "UiInput.h"
#ifdef __EMSCRIPTEN__
#include <unordered_map>
#endif

#include <memory>

// Shared by all queues in one UI loop. Ready but unconsumed surfaces retain
// their slots so a stalled upload cannot grow the decode backlog unboundedly.
class SpriteDecoder
{
public:
    static constexpr std::size_t Capacity = 24;

    UiTask<void> acquire()
    {
        if (outstanding_ < Capacity) ++outstanding_;
        else co_await space_.wait();
    }

    void release()
    {
        assert(outstanding_);
        // Transfer the slot directly to the oldest waiter, so a busy group
        // cannot reclaim it before the other groups resume.
        if (!space_.notifyOne()) --outstanding_;
    }

#ifdef __EMSCRIPTEN__
    void deliverCompletions();
#endif

private:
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
