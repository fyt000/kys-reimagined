#include "SpriteDecodeJob.h"

#include "UiInput.h"
#include "UiLoop.h"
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

EM_JS(int, sprite_worker_next_ready, (), {
    return Module.kysSpriteDecoder.nextReady();
});

EM_JS(int, sprite_worker_result_size, (int id), {
    return Module.kysSpriteDecoder.resultSize(id);
});

EM_JS(void, sprite_worker_copy, (int id, std::uint8_t* ptr, int offset, int size), {
    Module.kysSpriteDecoder.copy(id, HEAPU8, ptr >>> 0, offset, size);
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

DecodedSpriteSurface takeSurface(int id, int size)
{
    if (size < static_cast<int>(sizeof(SpriteWorker::Result))) return {};
    SpriteWorker::Result res{};
    sprite_worker_copy(id, reinterpret_cast<std::uint8_t*>(&res), 0, sizeof(res));
    if (res.width <= 0 || res.height <= 0) return {};
    const auto pixels = static_cast<std::uint64_t>(res.width) * res.height;
    if ((res.whiteAlphaBytes && res.whiteAlphaBytes != pixels)
        || sizeof(res) + 4 * pixels + res.whiteAlphaBytes != static_cast<std::uint64_t>(size)) return {};

    DecodedSpriteSurface decoded;
    decoded.rgba.reset(SDL_CreateSurface(res.width, res.height, SDL_PIXELFORMAT_RGBA32));
    if (!decoded.rgba) return {};
    auto* dst = static_cast<std::uint8_t*>(decoded.rgba->pixels);
    const int pitch = decoded.rgba->pitch;
    const int row = 4 * res.width;
    if (pitch == row)
        sprite_worker_copy(id, dst, sizeof(res), row * res.height);
    else
        for (int y = 0; y < res.height; ++y)
            sprite_worker_copy(id, dst + y * pitch, sizeof(res) + y * row, row);

    decoded.alphaBounds = res.alphaBounds;
    decoded.cropOrigin = res.cropOrigin;
    decoded.shadowFootprint = res.shadowFootprint;
    if (res.whiteAlphaBytes)
    {
        decoded.whiteAlpha.resize(res.whiteAlphaBytes);
        sprite_worker_copy(id, decoded.whiteAlpha.data(), sizeof(res) + row * res.height, res.whiteAlphaBytes);
    }
    return decoded;
}
}

struct SpriteDecodeJob::State
{
    SpriteDecoder& decoder = UiLoop::current().spriteDecoder();
    UiResult<int> size;
    SpriteRawSource source;
    int id{};

    ~State()
    {
        if (!id) return;
        decoder.pending_.erase(id);
        sprite_worker_cancel(id);
    }
};

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    state_->source = std::move(source);
    if (!sprite_worker_available()) return;
    const auto packed = packRequest(state_->source);
    state_->id = sprite_worker_submit(packed.data(), static_cast<int>(packed.size()));
    if (state_->id) state_->decoder.pending_.emplace(state_->id, &state_->size);
}

void SpriteDecoder::deliverCompletions()
{
    // Called at SDL frame entry. Cancellation withdraws the JS notification.
    while (!pending_.empty())
    {
        const int id = sprite_worker_next_ready();
        if (!id) break;
        auto* result = pending_.at(id);
        pending_.erase(id);
        result->complete(sprite_worker_result_size(id));
    }
}

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take()
{
    auto job = std::move(state_);
    if (!job->id) co_return decodeSpriteCandidates(job->source);
    const int size = co_await job->size.take();
    if (size < 0) co_return decodeSpriteCandidates(job->source);
    co_return takeSurface(job->id, size);
}

#else

#include <boost/asio/post.hpp>
#include <exception>
#include <expected>

namespace
{
using DecodeResult = std::expected<DecodedSpriteSurface, std::exception_ptr>;

DecodeResult decodeOnWorker(const SpriteRawSource& source) noexcept
{
    // An exception escaping an Asio pool handler terminates the process.
    // Corrupt candidates already return an empty surface through the value path.
    try
    {
        return decodeSpriteCandidates(source);
    }
    catch (...)
    {
        return std::unexpected(std::current_exception());
    }
}
}

struct SpriteDecodeJob::State : UiResult<DecodeResult> {};

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    auto& loop = UiLoop::current();
    boost::asio::post(loop.workerExecutor(),
        [target = std::weak_ptr(state_), ui = loop.executor(), source = std::move(source)] {
            if (target.expired()) return;
            // The worker never owns the waiter or touches a cancellation slot.
            boost::asio::post(ui, [target, result = decodeOnWorker(source)]() mutable {
                if (auto job = target.lock()) job->complete(std::move(result));
            });
        });
}

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take()
{
    auto job = std::move(state_);
    auto result = co_await job->take();
    if (!result) std::rethrow_exception(result.error());
    co_return std::move(*result);
}

#endif
