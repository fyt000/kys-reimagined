#include "TextureUpload.h"

#include <SDL3_image/SDL_image.h>
#include <png.h>
#include <webp/decode.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace
{
// Compute opaque alpha bounds and extract the white-mask alpha plane in a single pass.
void analyzeRgbaAlpha(const SDL_Surface& surface, SDL_Rect* outBounds, std::vector<Uint8>* outAlpha)
{
    if (SDL_MUSTLOCK(&surface))
    {
        if (outBounds) *outBounds = {0, 0, surface.w, surface.h};
        if (outAlpha) outAlpha->clear();
        return;
    }

    if (outAlpha) outAlpha->resize(static_cast<std::size_t>(surface.w) * surface.h);
    int left = surface.w, right = 0, top = surface.h, bottom = 0;
    const auto* row = static_cast<const Uint8*>(surface.pixels);
    for (int y = 0; y < surface.h; ++y, row += surface.pitch)
    {
        if (outAlpha)
        {
            auto* dst = outAlpha->data() + static_cast<std::size_t>(y) * surface.w;
            for (int x = 0; x < surface.w; ++x)
            {
                const Uint8 a = row[x * 4 + 3];
                dst[x] = a;
                if (outBounds && a != 0)
                {
                    left = std::min(left, x);
                    right = std::max(right, x + 1);
                    top = std::min(top, y);
                    bottom = y + 1;
                }
            }
        }
        else if (outBounds)
        {
            int x = 0;
            while (x < surface.w && row[x * 4 + 3] == 0) ++x;
            if (x == surface.w) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            bottom = y + 1;
            int end = surface.w;
            while (end > right && row[(end - 1) * 4 + 3] == 0) --end;
            right = std::max(right, end);
        }
    }
    if (outBounds)
    {
        *outBounds = bottom == 0 ? SDL_Rect{} : SDL_Rect{left, top, right - left, bottom - top};
    }
}

// Size icons from visible pixels on load only, without enlarging buttons or altering hit boxes.
SDL_Surface* trimIconSurface(SDL_Surface* surface)
{
    int left = surface->w, top = surface->h, right = -1, bottom = -1;
    for (int y = 0; y < surface->h; ++y)
        for (int x = 0; x < surface->w; ++x)
        {
            Uint8 r{}, g{}, b{}, a{};
            if (SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a) && a >= 16)
            {
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
    if (right < left || (left == 0 && top == 0 && right == surface->w - 1 && bottom == surface->h - 1))
        return surface;
    SDL_Rect bounds{left, top, right - left + 1, bottom - top + 1};
    auto* trimmed = SDL_CreateSurface(bounds.w, bounds.h, SDL_PIXELFORMAT_RGBA32);
    if (!trimmed) return surface;
    SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_NONE);
    if (!SDL_BlitSurface(surface, &bounds, trimmed, nullptr))
    {
        SDL_DestroySurface(trimmed);
        return surface;
    }
    SDL_DestroySurface(surface);
    return trimmed;
}

SDL_Surface* tryDecodePngDirect(std::span<const char> bytes)
{
    if (bytes.size() < 8
        || png_sig_cmp(reinterpret_cast<png_const_bytep>(bytes.data()), 0, 8) != 0)
    {
        return nullptr;
    }
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, bytes.data(), bytes.size()))
    {
        png_image_free(&image);
        return nullptr;
    }
    image.format = PNG_FORMAT_RGBA;
    auto* surface = SDL_CreateSurface(static_cast<int>(image.width), static_cast<int>(image.height),
        SDL_PIXELFORMAT_RGBA32);
    if (!surface)
    {
        png_image_free(&image);
        return nullptr;
    }
    if (!png_image_finish_read(&image, nullptr, surface->pixels, surface->pitch, nullptr))
    {
        SDL_DestroySurface(surface);
        png_image_free(&image);
        return nullptr;
    }
    png_image_free(&image);
    return surface;
}

SDL_Surface* tryDecodeWebpDirect(std::span<const char> bytes)
{
    if (bytes.size() < 12
        || std::memcmp(bytes.data(), "RIFF", 4) != 0
        || std::memcmp(bytes.data() + 8, "WEBP", 4) != 0)
    {
        return nullptr;
    }
    const auto* raw = reinterpret_cast<const uint8_t*>(bytes.data());
    int width{}, height{};
    if (!WebPGetInfo(raw, bytes.size(), &width, &height) || width <= 0 || height <= 0)
    {
        return nullptr;
    }
    auto* surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return nullptr;
    if (!WebPDecodeRGBAInto(raw, bytes.size(), static_cast<uint8_t*>(surface->pixels),
            static_cast<std::size_t>(surface->pitch) * height, surface->pitch))
    {
        SDL_DestroySurface(surface);
        return nullptr;
    }
    return surface;
}

// KYS1 (fighters) and KYSV (effects) are baked by tools/art/bake_sprites.py.
// Preserve the original WebP stream. libwebp writes the visible rectangle
// directly into the final SDL surface, including the filtering gutter.
struct SpriteGeometry
{
    char tag[4];
    Uint32 size;
    Uint16 x, y, width, height;
    Uint16 alphaX, alphaY, alphaWidth, alphaHeight;
    Uint16 solidX, solidY, solidWidth, solidHeight;
    Uint16 footLeft, footRight;
    float refX, refY, slope;
};
static_assert(sizeof(SpriteGeometry) == 48 && SDL_BYTEORDER == SDL_LIL_ENDIAN);

bool readBakedGeometry(std::span<const char> bytes, const SpriteRawSource& source,
    SpriteGeometry& frame, WebPBitstreamFeatures& info)
{
    if (bytes.size() < sizeof(SpriteGeometry) + 12 || (source.fightSprite && source.pixelsPerUnit != 2)) return false;
    std::memcpy(&frame, bytes.data() + bytes.size() - sizeof(frame), sizeof(frame));
    if (std::memcmp(frame.tag, source.fightSprite ? "KYS1" : "KYSV", 4) || frame.size != sizeof(frame) - 8) return false;
    const auto* raw = reinterpret_cast<const uint8_t*>(bytes.data());
    if (WebPGetFeatures(raw, bytes.size(), &info) != VP8_STATUS_OK
        || (frame.x | frame.y) % 2 || !frame.width || !frame.height
        || frame.width % source.pixelsPerUnit || frame.height % source.pixelsPerUnit
        || frame.x + frame.width > info.width || frame.y + frame.height > info.height
        || frame.alphaX + frame.alphaWidth > frame.width || frame.alphaY + frame.alphaHeight > frame.height
        || frame.solidX + frame.solidWidth > frame.width || frame.solidY + frame.solidHeight > frame.height
        || frame.footLeft > frame.footRight || frame.footRight > frame.width
        || !std::isfinite(frame.refX) || !std::isfinite(frame.refY) || !std::isfinite(frame.slope))
        return false;
    return true;
}

// KYSA contains two lossless differences on the baked crop. First remove
// excessive trails from the display alpha, then all remaining FX from the
// existing white flash mask. No additional surface or GPU texture is needed.
bool readFighterCoverage(std::span<const char> bytes, DecodedSpriteSurface& decoded)
{
    auto& surface = *decoded.rgba;
    auto& alpha = decoded.whiteAlpha;
    bytes = bytes.subspan(12); // RIFF size and WEBP tag
    while (bytes.size() >= 8)
    {
        Uint32 length{};
        std::memcpy(&length, bytes.data() + 4, sizeof(length));
        const auto padding = length & 1;
        if (length > bytes.size() - 8 || padding > bytes.size() - 8 - length) return false;
        if (std::memcmp(bytes.data(), "KYSA", 4) == 0)
        {
            if (length < 4) return false;
            Uint32 display{};
            std::memcpy(&display, bytes.data() + 8, sizeof(display));
            if (display >= length - 4) return false;
            const auto* src = reinterpret_cast<const Bytef*>(bytes.data() + 12);
            alpha.resize(size_t(surface.w) * surface.h);
            const auto subtract = [&](const Bytef* data, Uint32 size, bool changeDisplay) {
                auto count = static_cast<uLongf>(alpha.size());
                if (uncompress(alpha.data(), &count, data, size) != Z_OK || count != alpha.size()) return false;
                for (int y = 0; y < surface.h; ++y)
                {
                    auto* row = static_cast<Uint8*>(surface.pixels) + y * surface.pitch;
                    auto* mask = alpha.data() + y * surface.w;
                    for (int x = 0; x < surface.w; ++x)
                    {
                        auto& pixel = row[x * 4 + 3];
                        if (mask[x] > pixel) return false;
                        const auto remaining = Uint8(pixel - mask[x]);
                        if (changeDisplay) pixel = remaining;
                        else mask[x] = remaining;
                    }
                }
                return true;
            };
            if (display && !subtract(src, display, true)) return false;
            return subtract(src + display, length - 4 - display, false);
        }
        bytes = bytes.subspan(8 + size_t(length) + padding);
    }
    analyzeRgbaAlpha(surface, nullptr, &alpha);
    return true;
}

DecodedSpriteSurface decodeBakedSprite(std::span<const char> bytes, const SpriteRawSource& source)
{
    WebPDecoderConfig config{};
    SpriteGeometry frame;
    if (!WebPInitDecoderConfig(&config) || !readBakedGeometry(bytes, source, frame, config.input)) return {};
    const auto* raw = reinterpret_cast<const uint8_t*>(bytes.data());
    DecodedSpriteSurface decoded;
    decoded.rgba.reset(SDL_CreateSurface(frame.width, frame.height, SDL_PIXELFORMAT_RGBA32));
    if (!decoded.rgba) return {};
    auto& surface = *decoded.rgba;
    config.options.use_cropping = 1;
    config.options.crop_left = frame.x;
    config.options.crop_top = frame.y;
    config.options.crop_width = frame.width;
    config.options.crop_height = frame.height;
    config.output.colorspace = MODE_RGBA;
    config.output.is_external_memory = 1;
    config.output.u.RGBA = {static_cast<uint8_t*>(surface.pixels), surface.pitch,
        static_cast<std::size_t>(surface.pitch) * surface.h};
    const auto status = WebPDecode(raw, bytes.size(), &config);
    WebPFreeDecBuffer(&config.output);
    if (status != VP8_STATUS_OK) return {};

    decoded.cropOrigin = {frame.x / source.pixelsPerUnit, frame.y / source.pixelsPerUnit};
    decoded.alphaBounds = {frame.alphaX, frame.alphaY, frame.alphaWidth, frame.alphaHeight};
    if (source.fightSprite)
    {
        if (!readFighterCoverage(bytes, decoded)) return {};
    }
    else if (source.extractWhiteAlpha) analyzeRgbaAlpha(surface, nullptr, &decoded.whiteAlpha);
    if (source.computeShadowFootprint && frame.solidWidth)
        decoded.shadowFootprint = {{frame.solidX, frame.solidY, frame.solidWidth, frame.solidHeight},
            frame.refX, frame.refY, frame.slope, true, frame.footLeft, frame.footRight};
    return decoded;
}

// A held pose may occupy only a small part of a large spell canvas. Trim transparent
// margins on whole game units and keep a filtering gutter wherever space permits.
void trimFightPadding(DecodedSpriteSurface& decoded, int density)
{
    auto& bounds = decoded.alphaBounds;
    const auto& surface = *decoded.rgba;
    if (bounds.w == 0 || bounds.h == 0) return;
    const int x = std::max(0, bounds.x / density - 1) * density;
    const int y = std::max(0, bounds.y / density - 1) * density;
    const auto end = [density](int edge, int limit) {
        return std::min(limit, ((edge + density - 1) / density + 1) * density);
    };
    const int w = end(bounds.x + bounds.w, surface.w) - x;
    const int h = end(bounds.y + bounds.h, surface.h) - y;
    if (w == surface.w && h == surface.h) return;
    auto* cropped = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!cropped) return;
    auto* alpha = decoded.whiteAlpha.data();
    const auto* src = static_cast<const Uint8*>(surface.pixels) + y * surface.pitch + 4 * x;
    auto* dst = static_cast<Uint8*>(cropped->pixels);
    for (int row = 0; row < h; ++row)
    {
        std::memcpy(dst + row * cropped->pitch, src + row * surface.pitch, 4 * w);
        std::memmove(alpha + row * w, alpha + (y + row) * surface.w + x, w);
    }
    decoded.whiteAlpha.resize(w * h);
    decoded.rgba.reset(cropped);
    decoded.cropOrigin = {x / density, y / density};
    bounds.x -= x;
    bounds.y -= y;
}

// Crowd sprites are smaller on screen than their logical size. Filter on the
// decoder thread after applying the authored coverage, before GPU upload.
void reduceBattleSprite(DecodedSpriteSurface& decoded, bool requireMask)
{
    const auto& src = *decoded.rgba;
    if ((src.w | src.h) & 1)
    {
        decoded = {};
        return;
    }
    const int w = src.w / 2, h = src.h / 2;
    auto* small = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    if (!small)
    {
        decoded = {};
        return;
    }
    assert(decoded.whiteAlpha.empty() || decoded.whiteAlpha.size() == size_t(src.w) * src.h);
    auto* mask = decoded.whiteAlpha.empty() ? nullptr : decoded.whiteAlpha.data();
    for (int y = 0; y < h; ++y)
    {
        const auto* row = static_cast<const Uint8*>(src.pixels) + y*2*src.pitch;
        auto* out = static_cast<Uint8*>(small->pixels) + y*small->pitch;
        for (int x = 0; x < w; ++x, row += 8, out += 4)
        {
            // Weight the 2x2 box by coverage so transparent padding cannot
            // darken hair, weapons or the edges of a translucent trail.
            const auto* next = row + src.pitch;
            const int a = row[3], b = row[7], c = next[3], d = next[7];
            const int total = a+b+c+d;
            for (int k = 0; k < 3; ++k)
                out[k] = total ? Uint8((row[k]*a + row[k+4]*b + next[k]*c + next[k+4]*d + total/2) / total) : row[k];
            out[3] = Uint8((total+2)/4);
            if (!mask) continue;
            const auto* top = mask + y*2*src.w + x*2;
            const Uint8 coverage = Uint8((top[0]+top[1]+top[src.w]+top[src.w+1]+2)/4);
            mask[y*w+x] = coverage;
            requireMask |= coverage != out[3];
        }
    }
    // The color alpha already casts the correct shadow unless a painted
    // effect extends beyond the physical artwork or a white flash is needed.
    decoded.whiteAlpha.resize(requireMask ? size_t(w)*h : 0);
    decoded.rgba.reset(small);
    const auto half = [](SDL_Rect r) {
        return SDL_Rect{r.x/2, r.y/2, (r.x+r.w+1)/2-r.x/2, (r.y+r.h+1)/2-r.y/2};
    };
    // cropOrigin is already in game units. Only texel coordinates change.
    decoded.alphaBounds = half(decoded.alphaBounds);
    auto& shadow = decoded.shadowFootprint;
    if (!shadow.valid) return;
    shadow.solidBounds = half(shadow.solidBounds);
    shadow.refX = (shadow.refX + .5f) * .5f - .5f;
    shadow.refY *= .5f;
    shadow.footLeft /= 2;
    shadow.footRight = Uint16((shadow.footRight + 1) / 2);
}

SDL_Surface* decodeWithSdlImageLocked(std::span<const char> bytes)
{
    // SDL_image's internal codec init counter is non-atomic; serialize the fallback path across threads.
    static std::mutex sdlImageMutex;
    std::lock_guard lock(sdlImageMutex);
    auto* rw = SDL_IOFromConstMem(bytes.data(), bytes.size());
    if (!rw) return nullptr;
    return IMG_Load_IO(rw, true);
}

DecodedSpriteSurface finalizeDecodedSurface(SDL_Surface* raw, bool trimTransparent,
    bool computeAlphaBounds, bool extractWhiteAlpha, bool fightSprite, bool computeShadowFootprint)
{
    DecodedSpriteSurface result;
    if (!raw) return result;
    if (trimTransparent) raw = trimIconSurface(raw);

    const bool hasColorKey = SDL_SurfaceHasColorKey(raw);
    if (raw->format != SDL_PIXELFORMAT_RGBA32 || hasColorKey)
    {
        auto* converted = SDL_ConvertSurfaceAndColorspace(raw, SDL_PIXELFORMAT_RGBA32, nullptr,
            SDL_GetSurfaceColorspace(raw), SDL_GetSurfaceProperties(raw));
        SDL_DestroySurface(raw);
        if (!converted) return result;
        result.rgba.reset(converted);
    }
    else
    {
        result.rgba.reset(raw);
    }

    const auto& rgba = *result.rgba;
    if (hasColorKey && !fightSprite)
    {
        if (computeAlphaBounds) result.alphaBounds = {0, 0, rgba.w, rgba.h};
        if (extractWhiteAlpha) analyzeRgbaAlpha(rgba, nullptr, &result.whiteAlpha);
    }
    else if (computeAlphaBounds || extractWhiteAlpha)
    {
        analyzeRgbaAlpha(rgba,
            computeAlphaBounds ? &result.alphaBounds : nullptr,
            extractWhiteAlpha ? &result.whiteAlpha : nullptr);
    }
    if (computeShadowFootprint)
    {
        result.shadowFootprint = computeSpriteShadowFootprint(rgba);
    }
    return result;
}
}

SDL_Palette* whiteAlphaPalette()
{
    static std::unique_ptr<SDL_Palette, decltype(&SDL_DestroyPalette)> palette{[] {
        auto* p = SDL_CreatePalette(256);
        if (!p) return p;
        std::array<SDL_Color, 256> colors;
        for (std::size_t i = 0; i < colors.size(); ++i)
            colors[i] = {255, 255, 255, static_cast<Uint8>(i)};
        if (!SDL_SetPaletteColors(p, colors.data(), 0, static_cast<int>(colors.size())))
        {
            SDL_DestroyPalette(p);
            return static_cast<SDL_Palette*>(nullptr);
        }
        return p;
    }(), SDL_DestroyPalette};
    return palette.get();
}

bool rendererSupportsNativeIndex8(SDL_Renderer* renderer)
{
    if (!renderer) return false;
    const auto props = SDL_GetRendererProperties(renderer);
    if (!props) return false;
    const auto* formats = static_cast<const SDL_PixelFormat*>(
        SDL_GetPointerProperty(props, SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr));
    if (!formats) return false;
    for (int i = 0; formats[i] != SDL_PIXELFORMAT_UNKNOWN; ++i)
    {
        if (formats[i] == SDL_PIXELFORMAT_INDEX8) return true;
    }
    return false;
}

void mirrorFighterSurface(DecodedSpriteSurface& decoded)
{
    // Flip after trimming, once, before the upload to either atlas. Keep the
    // source crop origin so shared pixels can resolve different pivot offsets.
    auto& surface = *decoded.rgba;
    if (!SDL_FlipSurface(&surface, SDL_FLIP_HORIZONTAL)) throw std::runtime_error(SDL_GetError());
    const int w = surface.w;
    for (auto it = decoded.whiteAlpha.begin(); it != decoded.whiteAlpha.end(); it += w)
        std::reverse(it, it + w);
    auto flip = [w](SDL_Rect& r) { r.x = w - r.x - r.w; };
    flip(decoded.alphaBounds);
    auto& shadow = decoded.shadowFootprint;
    if (shadow.valid)
    {
        flip(shadow.solidBounds);
        // The reference follows pixel indices, unlike the half-open foot span.
        shadow.refX = (w - 1) - shadow.refX;
        shadow.slope = -shadow.slope;
        const auto left = shadow.footLeft;
        shadow.footLeft = Uint16(w - shadow.footRight);
        shadow.footRight = Uint16(w - left);
    }
}

SpriteShadowFootprint computeSpriteShadowFootprint(const SDL_Surface& surface)
{
    SpriteShadowFootprint result;
    if (surface.w <= 0 || surface.h <= 0 || SDL_MUSTLOCK(&surface)) return result;

    constexpr Uint8 kSolidAlpha = 96;
    std::vector<int> colBot(static_cast<std::size_t>(surface.w), -1);
    int minX = surface.w;
    int maxX = -1;
    int minY = surface.h;
    int maxY = -1;
    const auto* row = static_cast<const Uint8*>(surface.pixels);
    for (int y = 0; y < surface.h; ++y, row += surface.pitch)
    {
        for (int x = 0; x < surface.w; ++x)
        {
            if (row[x * 4 + 3] >= kSolidAlpha)
            {
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
                colBot[static_cast<std::size_t>(x)] = y;
            }
        }
    }
    if (maxY < 0) return result;

    const int solidW = maxX - minX + 1;
    const int solidH = maxY - minY + 1;
    result.solidBounds = { minX, minY, solidW, solidH };

    // Build the lower visual convex hull across ground-touching columns (bottom 30% of solid height)
    // so diagonal isometric props and striding stances pin both feet/legs directly to the ground.
    const float bandY = static_cast<float>(maxY) - static_cast<float>(solidH) * 0.30f;
    // Fighters need the sole band even when a sleeve creates a plausible sloping prop hull.
    const float footBandY = maxY - std::max(4.0f, solidH * 0.04f);
    int footMinX = maxX;
    int footMaxX = minX;
    struct GridPt { int x; int y; };
    std::vector<GridPt> hull;
    hull.reserve(static_cast<std::size_t>(solidW));
    for (int x = minX; x <= maxX; ++x)
    {
        const int y = colBot[static_cast<std::size_t>(x)];
        if (y >= 0 && y >= footBandY)
        {
            footMinX = std::min(footMinX, x);
            footMaxX = x;
        }
        if (y < 0 || static_cast<float>(y) < bandY) continue;
        while (hull.size() >= 2)
        {
            const auto& a = hull[hull.size() - 2];
            const auto& b = hull[hull.size() - 1];
            const long long cross = static_cast<long long>(b.x - a.x) * (y - a.y)
                - static_cast<long long>(b.y - a.y) * (x - a.x);
            if (cross >= 0) hull.pop_back();
            else break;
        }
        hull.push_back({ x, y });
    }

    float bestSlope = 0.0f;
    int bestSpan = 0;
    GridPt bestA{};
    GridPt bestB{};
    for (std::size_t i = 0; i + 1 < hull.size(); ++i)
    {
        const auto& a = hull[i];
        const auto& b = hull[i + 1];
        const int span = b.x - a.x;
        if (span <= 0) continue;
        const float slope = static_cast<float>(b.y - a.y) / static_cast<float>(span);
        if (std::abs(slope) <= 0.62f && span > bestSpan)
        {
            bestSpan = span;
            bestSlope = slope;
            bestA = a;
            bestB = b;
        }
    }

    result.footLeft = static_cast<Uint16>(footMinX);
    result.footRight = static_cast<Uint16>(footMaxX + 1);
    if (bestSpan > 0 && static_cast<float>(bestSpan) >= static_cast<float>(solidW) * 0.22f
        && std::abs(bestSlope) >= 0.12f)
    {
        result.refX = static_cast<float>(bestA.x + bestB.x) * 0.5f;
        result.refY = static_cast<float>(bestA.y + bestB.y) * 0.5f + 1.0f;
        result.slope = bestSlope;
    }
    else
    {
        result.refX = static_cast<float>(footMinX + footMaxX) * 0.5f;
        result.refY = static_cast<float>(maxY + 1);
        result.slope = 0.0f;
    }
    result.valid = true;
    return result;
}

DecodedSpriteSurface decodeSpriteFromMemory(std::span<const char> bytes, bool trimTransparent,
    bool computeAlphaBounds, bool extractWhiteAlpha, bool fightSprite, bool computeShadowFootprint)
{
    if (bytes.empty()) return {};
    SDL_Surface* raw = tryDecodePngDirect(bytes);
    if (!raw) raw = tryDecodeWebpDirect(bytes);
    if (!raw) raw = decodeWithSdlImageLocked(bytes);
    return finalizeDecodedSurface(raw, trimTransparent, computeAlphaBounds, extractWhiteAlpha,
        fightSprite, computeShadowFootprint);
}

DecodedSpriteSurface decodeSpriteFromFile(const std::string& filename, bool trimTransparent,
    bool computeAlphaBounds, bool extractWhiteAlpha, bool fightSprite, bool computeShadowFootprint)
{
    if (filename.empty()) return {};
    std::ifstream input(filename, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const auto size = input.tellg();
    if (size <= 0) return {};
    std::vector<char> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(bytes.data(), size)) return {};
    return decodeSpriteFromMemory(bytes, trimTransparent, computeAlphaBounds, extractWhiteAlpha,
        fightSprite, computeShadowFootprint);
}

std::size_t estimateSpritePixelBytes(const SpriteRawSource& source)
{
    const int channels = source.fightSprite || source.extractWhiteAlpha ? 5 : 4;
    std::size_t largest{};
    for (const auto& candidate : source.candidates)
    {
        const auto& bytes = candidate.bytes;
        const auto* raw = reinterpret_cast<const uint8_t*>(bytes.data());
        SpriteGeometry frame;
        WebPBitstreamFeatures info{};
        int width{}, height{};
        if (readBakedGeometry(bytes, source, frame, info))
        {
            width = frame.width;
            height = frame.height;
        }
        else if (bytes.size() >= 24 && png_sig_cmp(raw, 0, 8) == 0)
        {
            width = static_cast<int>(png_get_uint_32(raw + 16));
            height = static_cast<int>(png_get_uint_32(raw + 20));
        }
        else if (!WebPGetInfo(raw, bytes.size(), &width, &height)) return 0;
        if (width <= 0 || height <= 0 || width > SDL_MAX_SINT32 / channels / height) return 0;
        largest = std::max(largest, static_cast<std::size_t>(width) * height * channels);
    }
    return largest;
}

DecodedSpriteSurface decodeSpriteCandidate(const SpriteRawSource& source, std::span<const char> bytes,
    const std::string& filename)
{
    const bool white = source.fightSprite || source.extractWhiteAlpha;
    const bool trimFight = source.fightSprite && (source.pixelsPerUnit > 1 || source.compact);
    const bool analyzeShadow = source.computeShadowFootprint && !trimFight;
    DecodedSpriteSurface decoded;
    if (!bytes.empty()) decoded = decodeBakedSprite(bytes, source);
    if (!decoded.rgba)
    {
        decoded = !bytes.empty()
            ? decodeSpriteFromMemory(bytes, source.trimTransparent, source.fightSprite, white, source.fightSprite, analyzeShadow)
            : decodeSpriteFromFile(filename, source.trimTransparent, source.fightSprite, white, source.fightSprite, analyzeShadow);
        if (decoded.rgba && trimFight)
        {
            trimFightPadding(decoded, source.pixelsPerUnit);
            if (source.computeShadowFootprint) decoded.shadowFootprint = computeSpriteShadowFootprint(*decoded.rgba);
        }
    }
    if (decoded.rgba && source.compact)
    {
        if (source.pixelsPerUnit == 2) reduceBattleSprite(decoded, source.extractWhiteAlpha);
        else if (!source.extractWhiteAlpha) decoded.whiteAlpha.clear();
    }
    return decoded;
}

DecodedSpriteSurface decodeSpriteCandidates(const SpriteRawSource& source)
{
    for (const auto& candidate : source.candidates)
    {
        auto decoded = decodeSpriteCandidate(source, candidate.bytes, candidate.filename);
        if (decoded.rgba) return decoded;
    }
    return {};
}

void whitenTextureSurface(SDL_Surface* surface)
{
    const bool rgbaBytes = surface->format == SDL_PIXELFORMAT_RGBA32 || surface->format == SDL_PIXELFORMAT_BGRA32;
    if (rgbaBytes && !SDL_SurfaceHasColorKey(surface) && !SDL_MUSTLOCK(surface))
    {
        // Common battle sprites store RGB in the first three bytes; preserve decoded alpha and row pitch directly.
        auto* row = static_cast<Uint8*>(surface->pixels);
        for (int y = 0; y < surface->h; ++y, row += surface->pitch)
            for (int x = 0; x < surface->w; ++x)
            {
                auto* pixel = row + x * 4;
                pixel[0] = pixel[1] = pixel[2] = 255;
            }
        return;
    }
    for (int y = 0; y < surface->h; ++y)
        for (int x = 0; x < surface->w; ++x)
        {
            Uint8 r, g, b, a;
            if (SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a))
                SDL_WriteSurfacePixel(surface, x, y, 255, 255, 255, a);
        }
}

SDL_Texture* createNormalizedTextureFromSurface(SDL_Renderer* renderer, SDL_Surface* surface,
    SDL_Rect* alphaBounds)
{
    // Fall back to SDL's error handling when font rendering or decoding fails.
    if (!surface)
    {
        return SDL_CreateTextureFromSurface(renderer, surface);
    }

    const bool hasColorKey = SDL_SurfaceHasColorKey(surface);
    SDL_BlendMode blendMode{};
    Uint8 r{}, g{}, b{}, a{};
    SDL_GetSurfaceBlendMode(surface, &blendMode);
    SDL_GetSurfaceColorMod(surface, &r, &g, &b);
    SDL_GetSurfaceAlphaMod(surface, &a);

    SDL_Surface* converted{};
    if (surface->format != SDL_PIXELFORMAT_RGBA32)
    {
        converted = SDL_ConvertSurfaceAndColorspace(surface, SDL_PIXELFORMAT_RGBA32, nullptr,
            SDL_GetSurfaceColorspace(surface), SDL_GetSurfaceProperties(surface));
        if (!converted)
        {
            return nullptr;
        }
    }

    // Let SDL handle color-key transparency and final texture colorspace without baking modulation into pixels.
    auto* upload = converted ? converted : surface;
    if (alphaBounds)
    {
        if (hasColorKey)
            *alphaBounds = {0, 0, upload->w, upload->h};
        else
            analyzeRgbaAlpha(*upload, alphaBounds, nullptr);
    }
    auto* texture = SDL_CreateTextureFromSurface(renderer, upload);
    // Format conversion resets the blend mode; restore the effective state from the original upload.
    if (texture && (!SDL_SetTextureBlendMode(texture, hasColorKey ? SDL_BLENDMODE_BLEND : blendMode)
        || !SDL_SetTextureColorMod(texture, r, g, b)
        || !SDL_SetTextureAlphaMod(texture, a)))
    {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
    SDL_DestroySurface(converted);
    return texture;
}

SDL_Texture* createWhiteMaskTextureFromAlpha(SDL_Renderer* renderer, int w, int h,
    const Uint8* alphaData, int alphaPitch)
{
    if (!renderer || !alphaData || w <= 0 || h <= 0) return nullptr;

    if (rendererSupportsNativeIndex8(renderer))
    {
        if (auto* palette = whiteAlphaPalette())
        {
            auto* indexed = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, w, h);
            if (indexed)
            {
                if (SDL_SetTexturePalette(indexed, palette)
                    && SDL_SetTextureBlendMode(indexed, SDL_BLENDMODE_BLEND)
                    && SDL_UpdateTexture(indexed, nullptr, alphaData, alphaPitch))
                {
                    return indexed;
                }
                SDL_DestroyTexture(indexed);
            }
        }
    }

    auto* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!texture) return nullptr;
    std::vector<Uint8> rgba(static_cast<std::size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
    {
        const auto* src = alphaData + static_cast<std::size_t>(y) * alphaPitch;
        auto* dst = rgba.data() + static_cast<std::size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x)
        {
            dst[x * 4 + 0] = 255;
            dst[x * 4 + 1] = 255;
            dst[x * 4 + 2] = 255;
            dst[x * 4 + 3] = src[x];
        }
    }
    if (!SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND)
        || !SDL_UpdateTexture(texture, nullptr, rgba.data(), w * 4))
    {
        SDL_DestroyTexture(texture);
        return nullptr;
    }
    return texture;
}

SDL_Texture* createWhiteMaskTextureFromSurface(SDL_Renderer* renderer, SDL_Surface* surface)
{
    if (!surface) return nullptr;

    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> converted{nullptr, SDL_DestroySurface};
    const bool directRgba = (surface->format == SDL_PIXELFORMAT_RGBA32 || surface->format == SDL_PIXELFORMAT_BGRA32)
        && !SDL_SurfaceHasColorKey(surface) && !SDL_MUSTLOCK(surface);
    if (!directRgba)
    {
        converted.reset(SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32));
        if (!converted) return nullptr;
    }
    const auto& source = converted ? *converted : *surface;
    std::vector<Uint8> alpha;
    analyzeRgbaAlpha(source, nullptr, &alpha);
    if (!alpha.empty())
    {
        return createWhiteMaskTextureFromAlpha(renderer, source.w, source.h, alpha.data(), source.w);
    }

    if (!converted)
    {
        converted.reset(SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32));
        if (!converted) return nullptr;
    }
    whitenTextureSurface(converted.get());
    auto* fallback = createNormalizedTextureFromSurface(renderer, converted.get());
    if (fallback) SDL_SetTextureBlendMode(fallback, SDL_BLENDMODE_BLEND);
    return fallback;
}
