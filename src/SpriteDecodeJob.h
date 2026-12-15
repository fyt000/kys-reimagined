#ifndef KYS_SRC_SPRITE_DECODE_JOB_H
#define KYS_SRC_SPRITE_DECODE_JOB_H

#include "TextureUpload.h"
#include "UiTask.h"

#include <memory>

// Construction submits immediately. The batch awaits and consumes each result once.
class SpriteDecodeJob
{
public:
    explicit SpriteDecodeJob(SpriteRawSource source);
    SpriteDecodeJob(SpriteDecodeJob&&) noexcept = default;
    SpriteDecodeJob& operator=(SpriteDecodeJob&&) noexcept = default;

    [[nodiscard]] UiTask<DecodedSpriteSurface> take();

#ifdef __EMSCRIPTEN__
    static void deliverCompletions();
#endif

private:
    struct State;
    std::shared_ptr<State> state_;
};

#endif // KYS_SRC_SPRITE_DECODE_JOB_H
