#include "TextureUpload.h"

#include <emscripten.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <utility>
#include <vector>

namespace
{
struct RequestHeader
{
    std::uint32_t flags;
    std::int32_t pixelsPerUnit;
    std::uint32_t candidateCount;
};

struct ResultHeader
{
    std::int32_t width;
    std::int32_t height;
    std::int32_t alphaX;
    std::int32_t alphaY;
    std::int32_t alphaW;
    std::int32_t alphaH;
    std::int32_t cropX;
    std::int32_t cropY;
    std::int32_t shadowX;
    std::int32_t shadowY;
    std::int32_t shadowW;
    std::int32_t shadowH;
    float shadowRefX;
    float shadowRefY;
    float shadowSlope;
    std::uint32_t shadowValid;
    std::uint32_t shadowFootLeft;
    std::uint32_t shadowFootRight;
    std::uint32_t rgbaBytes;
    std::uint32_t whiteAlphaBytes;
};

static_assert(sizeof(RequestHeader) == 12);
static_assert(sizeof(ResultHeader) == 80);

std::vector<std::uint8_t> outputBuffer;
}

extern "C" EMSCRIPTEN_KEEPALIVE int decode_sprite(const std::uint8_t* data, int size)
{
    try
    {
        outputBuffer.clear();
        if (!data || size < static_cast<int>(sizeof(RequestHeader))) return 0;

        RequestHeader req{};
        std::memcpy(&req, data, sizeof(req));
        std::size_t offset = sizeof(req);
        const auto totalSize = static_cast<std::size_t>(size);
        if (req.candidateCount > (totalSize - offset) / sizeof(std::uint32_t)) return 0;

        SpriteRawSource source;
        source.trimTransparent = (req.flags & 1u) != 0;
        source.fightSprite = (req.flags & 2u) != 0;
        source.computeShadowFootprint = (req.flags & 4u) != 0;
        source.extractWhiteAlpha = (req.flags & 8u) != 0;
        source.pixelsPerUnit = req.pixelsPerUnit > 0 ? req.pixelsPerUnit : 1;
        source.candidates.reserve(req.candidateCount);

        for (std::uint32_t i = 0; i < req.candidateCount; ++i)
        {
            if (offset + sizeof(std::uint32_t) > totalSize) return 0;
            std::uint32_t len{};
            std::memcpy(&len, data + offset, sizeof(len));
            offset += sizeof(len);
            if (len > totalSize - offset) return 0;
            SpriteRawCandidate candidate;
            candidate.bytes.assign(reinterpret_cast<const char*>(data + offset), len);
            offset += len;
            source.candidates.push_back(std::move(candidate));
        }

        const auto decoded = decodeSpriteCandidates(source);
        if (!decoded.rgba) return 0;

        const auto& rgba = *decoded.rgba;
        if (rgba.w <= 0 || rgba.h <= 0 || !rgba.pixels) return 0;
        const auto rowBytes = static_cast<std::size_t>(rgba.w) * 4;
        const auto rgbaBytes = rowBytes * static_cast<std::size_t>(rgba.h);
        const auto whiteBytes = decoded.whiteAlpha.size();

        ResultHeader res{};
        res.width = rgba.w;
        res.height = rgba.h;
        res.alphaX = decoded.alphaBounds.x;
        res.alphaY = decoded.alphaBounds.y;
        res.alphaW = decoded.alphaBounds.w;
        res.alphaH = decoded.alphaBounds.h;
        res.cropX = decoded.cropOrigin.x;
        res.cropY = decoded.cropOrigin.y;
        res.shadowX = decoded.shadowFootprint.solidBounds.x;
        res.shadowY = decoded.shadowFootprint.solidBounds.y;
        res.shadowW = decoded.shadowFootprint.solidBounds.w;
        res.shadowH = decoded.shadowFootprint.solidBounds.h;
        res.shadowRefX = decoded.shadowFootprint.refX;
        res.shadowRefY = decoded.shadowFootprint.refY;
        res.shadowSlope = decoded.shadowFootprint.slope;
        res.shadowValid = decoded.shadowFootprint.valid ? 1u : 0u;
        res.shadowFootLeft = decoded.shadowFootprint.footLeft;
        res.shadowFootRight = decoded.shadowFootprint.footRight;
        res.rgbaBytes = static_cast<std::uint32_t>(rgbaBytes);
        res.whiteAlphaBytes = static_cast<std::uint32_t>(whiteBytes);

        outputBuffer.resize(sizeof(res) + rgbaBytes + whiteBytes);
        std::memcpy(outputBuffer.data(), &res, sizeof(res));

        auto* dst = outputBuffer.data() + sizeof(res);
        const auto* src = static_cast<const std::uint8_t*>(rgba.pixels);
        if (rgba.pitch == static_cast<int>(rowBytes))
        {
            std::memcpy(dst, src, rgbaBytes);
        }
        else
        {
            for (int y = 0; y < rgba.h; ++y)
            {
                std::memcpy(dst + static_cast<std::size_t>(y) * rowBytes,
                    src + static_cast<std::size_t>(y) * static_cast<std::size_t>(rgba.pitch), rowBytes);
            }
        }

        if (whiteBytes > 0)
        {
            std::memcpy(dst + rgbaBytes, decoded.whiteAlpha.data(), whiteBytes);
        }
        return static_cast<int>(outputBuffer.size());
    }
    catch (const std::exception&)
    {
        outputBuffer.clear();
        return 0;
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE const std::uint8_t* decode_sprite_result()
{
    return outputBuffer.data();
}
