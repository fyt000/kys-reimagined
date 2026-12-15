#include "SpriteDecodeJob.h"

#include <utility>

#ifdef __EMSCRIPTEN__

#include "../wasm/SpriteWorkerProtocol.h"
#include "FileUtil.h"
#include <emscripten.h>
#include <cstring>

namespace
{
EM_JS(int, sprite_worker_available, (), {
    return Module.kysSpriteDecoder && Module.kysSpriteDecoder.available() ? 1 : 0;
});

EM_JS(int, sprite_worker_submit, (const std::uint8_t* ptr, int size), {
    return Module.kysSpriteDecoder ? Module.kysSpriteDecoder.submit(HEAPU8, ptr >>> 0, size) : 0;
});

EM_JS(int, sprite_worker_poll_size, (int id), {
    return Module.kysSpriteDecoder ? Module.kysSpriteDecoder.pollSize(id) : 0;
});

EM_JS(int, sprite_worker_take, (int id, std::uint8_t* ptr), {
    return Module.kysSpriteDecoder ? Module.kysSpriteDecoder.take(id, HEAPU8, ptr >>> 0) : 0;
});

EM_JS(void, sprite_worker_cancel, (int id), {
    if (Module.kysSpriteDecoder) Module.kysSpriteDecoder.cancel(id);
});

std::vector<std::uint8_t> packRequest(SpriteRawSource& source)
{
    const SpriteWorker::Request header{source.trimTransparent, source.fightSprite, source.computeShadowFootprint,
        source.extractWhiteAlpha, source.pixelsPerUnit, static_cast<std::uint32_t>(source.candidates.size())};
    std::size_t totalBytes = sizeof(header);
    for (auto& candidate : source.candidates)
    {
        if (candidate.bytes.empty()) candidate.bytes = FileUtil::readFileToString(candidate.filename);
        totalBytes += sizeof(std::uint32_t) + candidate.bytes.size();
    }
    std::vector<std::uint8_t> packed(totalBytes);
    std::memcpy(packed.data(), &header, sizeof(header));
    std::size_t offset = sizeof(header);
    for (const auto& candidate : source.candidates)
    {
        const auto& payload = candidate.bytes;
        const auto len = static_cast<std::uint32_t>(payload.size());
        std::memcpy(packed.data() + offset, &len, sizeof(len));
        offset += sizeof(len);
        std::memcpy(packed.data() + offset, payload.data(), len);
        offset += len;
    }
    return packed;
}

DecodedSpriteSurface unpackDecodedSurface(const std::vector<std::uint8_t>& packed)
{
    if (packed.size() < sizeof(SpriteWorker::Result)) return {};
    SpriteWorker::Result res{};
    std::memcpy(&res, packed.data(), sizeof(res));
    if (res.width <= 0 || res.height <= 0) return {};

    const auto rowBytes = static_cast<std::uint64_t>(res.width) * 4;
    const auto rgbaBytes = rowBytes * static_cast<std::uint64_t>(res.height);
    const auto whiteBytes = static_cast<std::uint64_t>(res.whiteAlphaBytes);
    if ((whiteBytes != 0 && whiteBytes != rgbaBytes / 4)
        || sizeof(res) + rgbaBytes + whiteBytes != static_cast<std::uint64_t>(packed.size()))
    {
        return {};
    }

    auto* surface = SDL_CreateSurface(res.width, res.height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) return {};

    const auto* src = packed.data() + sizeof(res);
    auto* dst = static_cast<std::uint8_t*>(surface->pixels);
    const auto rowSize = static_cast<std::size_t>(rowBytes);
    const auto rgbaSize = static_cast<std::size_t>(rgbaBytes);
    if (surface->pitch == static_cast<int>(rowSize))
    {
        std::memcpy(dst, src, rgbaSize);
    }
    else
    {
        for (int y = 0; y < res.height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(surface->pitch),
                src + static_cast<std::size_t>(y) * rowSize, rowSize);
        }
    }

    DecodedSpriteSurface decoded;
    decoded.rgba.reset(surface);
    decoded.alphaBounds = res.alphaBounds;
    decoded.cropOrigin = res.cropOrigin;
    decoded.shadowFootprint = res.shadowFootprint;
    if (whiteBytes > 0)
    {
        decoded.whiteAlpha.resize(static_cast<std::size_t>(whiteBytes));
        std::memcpy(decoded.whiteAlpha.data(), src + rgbaSize, decoded.whiteAlpha.size());
    }
    return decoded;
}
}

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : source_(std::move(source))
{
    if (!sprite_worker_available()) return;
    const auto packed = packRequest(source_);
    id_ = sprite_worker_submit(packed.data(), static_cast<int>(packed.size()));
}

SpriteDecodeJob::~SpriteDecodeJob()
{
    if (id_ > 0) sprite_worker_cancel(id_);
}

SpriteDecodeJob::SpriteDecodeJob(SpriteDecodeJob&& other) noexcept
    : id_(std::exchange(other.id_, 0))
    , source_(std::move(other.source_))
{
}

SpriteDecodeJob& SpriteDecodeJob::operator=(SpriteDecodeJob&& other) noexcept
{
    if (this != &other)
    {
        if (id_ > 0) sprite_worker_cancel(id_);
        id_ = std::exchange(other.id_, 0);
        source_ = std::move(other.source_);
    }
    return *this;
}

std::optional<DecodedSpriteSurface> SpriteDecodeJob::poll()
{
    if (!id_) return decodeSpriteCandidates(source_);
    const int size = sprite_worker_poll_size(id_);
    if (size < 0) return std::nullopt;
    if (size == 0)
    {
        sprite_worker_cancel(std::exchange(id_, 0));
        if (!sprite_worker_available()) return decodeSpriteCandidates(source_);
        return DecodedSpriteSurface{};
    }
    std::vector<std::uint8_t> packed(static_cast<std::size_t>(size));
    sprite_worker_take(id_, packed.data());
    id_ = 0;
    return unpackDecodedSurface(packed);
}

#else

#include <boost/asio/post.hpp>
#include <boost/asio/thread_pool.hpp>

#include <algorithm>
#include <chrono>
#include <thread>

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source)
{
    static boost::asio::thread_pool pool(std::clamp(std::thread::hardware_concurrency() / 2, 2u, 6u));
    std::packaged_task<DecodedSpriteSurface()> decode([source = std::move(source)] {
        return decodeSpriteCandidates(source);
    });
    future_ = decode.get_future();
    boost::asio::post(pool, std::move(decode));
}

SpriteDecodeJob::~SpriteDecodeJob() = default;
SpriteDecodeJob::SpriteDecodeJob(SpriteDecodeJob&&) noexcept = default;
SpriteDecodeJob& SpriteDecodeJob::operator=(SpriteDecodeJob&&) noexcept = default;

std::optional<DecodedSpriteSurface> SpriteDecodeJob::poll()
{
    if (future_.wait_for(std::chrono::microseconds(200)) != std::future_status::ready)
    {
        return std::nullopt;
    }
    return future_.get();
}

#endif
