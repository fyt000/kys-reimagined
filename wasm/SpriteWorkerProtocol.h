#pragma once

#include "TextureUpload.h"
#include <cstdint>
#include <type_traits>

// Both endpoints use the same wasm32 build. Only value data crosses the worker boundary.
namespace SpriteWorker
{
// Followed by candidateCount pairs of uint32 byte length and encoded image bytes.
struct Request
{
    bool trimTransparent;
    bool fightSprite;
    bool computeShadowFootprint;
    bool extractWhiteAlpha;
    int pixelsPerUnit;
    std::uint32_t candidateCount;
    bool compact;
};

// Followed by tightly packed RGBA32 rows and an optional one-byte-per-pixel mask.
struct Result
{
    int width;
    int height;
    SDL_Rect alphaBounds;
    SDL_Point cropOrigin;
    SpriteShadowFootprint shadowFootprint;
    std::uint32_t whiteAlphaBytes;
};

static_assert(std::is_trivially_copyable_v<Request> && std::is_trivially_copyable_v<Result>);
}
