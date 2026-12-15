#include "SpriteWorkerProtocol.h"

#include <emscripten.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <utility>

namespace
{
using namespace SpriteWorker;
// Copy once from the live decoded surface into the transferable buffer.
EM_JS(void, send_sprite, (int id, const Result* header, int headerSize, const void* pixels,
    int pitch, int rowBytes, int rows, const void* alpha, int alphaBytes), {
    Module.kysSendSprite(id, header >>> 0, headerSize, pixels >>> 0, pitch, rowBytes, rows, alpha >>> 0, alphaBytes);
});
}

extern "C" EMSCRIPTEN_KEEPALIVE int decode_sprite(int id, const std::uint8_t* data, int size)
{
    try
    {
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
        const auto whiteBytes = decoded.whiteAlpha.size();

        const Result res{rgba.w, rgba.h, decoded.alphaBounds, decoded.cropOrigin, decoded.shadowFootprint,
            static_cast<std::uint32_t>(whiteBytes)};

        send_sprite(id, &res, sizeof(res), rgba.pixels, rgba.pitch, static_cast<int>(rowBytes), rgba.h,
            decoded.whiteAlpha.data(), static_cast<int>(whiteBytes));
        return 1;
    }
    catch (const std::exception&)
    {
        // Let the retained main-thread source handle exceptional worker failures.
        return -1;
    }
}
