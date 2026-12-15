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
    bool full() const { return outstanding_ == 24; }
    UiTask<void> waitForSpace()
    {
        while (full()) co_await space_.wait();
    }
    void reserve()
    {
        assert(!full());
        ++outstanding_;
    }
    void release(std::size_t count)
    {
        assert(count <= outstanding_);
        outstanding_ -= count;
        if (count) space_.notify();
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

    [[nodiscard]] UiTask<DecodedSpriteSurface> take();

private:
    struct State;
    std::shared_ptr<State> state_;
};

#endif // KYS_SRC_SPRITE_DECODE_JOB_H
