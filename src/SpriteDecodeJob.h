#ifndef KYS_SRC_SPRITE_DECODE_JOB_H
#define KYS_SRC_SPRITE_DECODE_JOB_H

#include "TextureUpload.h"

#include <optional>
#ifndef __EMSCRIPTEN__
#include <future>
#endif

class SpriteDecodeJob
{
public:
    explicit SpriteDecodeJob(SpriteRawSource source);
    ~SpriteDecodeJob();
    SpriteDecodeJob(SpriteDecodeJob&&) noexcept;
    SpriteDecodeJob& operator=(SpriteDecodeJob&&) noexcept;

    std::optional<DecodedSpriteSurface> poll();

private:
#ifdef __EMSCRIPTEN__
    int id_{};
    SpriteRawSource source_; // Retained until completion in case the worker becomes unavailable.
#else
    std::future<DecodedSpriteSurface> future_;
#endif
};

#endif // KYS_SRC_SPRITE_DECODE_JOB_H
