#include "SpriteWorkerProtocol.h"

#include <emscripten.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <utility>
#include <vector>

namespace
{
using namespace SpriteWorker;
std::vector<std::uint8_t> outputBuffer;
}

extern "C" EMSCRIPTEN_KEEPALIVE int decode_sprite(const std::uint8_t* data, int size)
{
    try
    {
        outputBuffer.clear();
        if (!data || size < static_cast<int>(sizeof(Request))) return 0;

        Request req{};
        std::memcpy(&req, data, sizeof(req));
        std::size_t offset = sizeof(req);
        const auto totalSize = static_cast<std::size_t>(size);
        if (req.candidateCount > (totalSize - offset) / sizeof(std::uint32_t)) return 0;

        SpriteRawSource source;
        source.trimTransparent = req.trimTransparent;
        source.fightSprite = req.fightSprite;
        source.computeShadowFootprint = req.computeShadowFootprint;
        source.extractWhiteAlpha = req.extractWhiteAlpha;
        source.pixelsPerUnit = req.pixelsPerUnit;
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

        const Result res{rgba.w, rgba.h, decoded.alphaBounds, decoded.cropOrigin, decoded.shadowFootprint,
            static_cast<std::uint32_t>(whiteBytes)};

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
