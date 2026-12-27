#include "SpriteDecodeJob.h"

#include "UiInput.h"
#include "UiLoop.h"
#include <utility>

#ifdef __EMSCRIPTEN__

#include "../wasm/SpriteWorkerProtocol.h"
#include "FileUtil.h"
#include <boost/container/small_vector.hpp>
#include <emscripten.h>
#include <algorithm>
#include <cstring>

namespace
{
EM_JS(int, sprite_queue_capacity, (), {
    return Module.kysSpriteDecoder ? Module.kysSpriteDecoder.capacity() : 0;
});

EM_JS(int, sprite_worker_submit, (const void* header, unsigned size, const unsigned* parts, unsigned count, unsigned estimate), {
    const first = parts >>> 2;
    return Module.kysSpriteDecoder.submit(HEAPU8, header >>> 0, size, HEAPU32.subarray(first, first + 2 * count), estimate >>> 0);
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

int submitRequest(SpriteRawSource& source)
{
    const SpriteWorker::Request header{source.trimTransparent, source.fightSprite, source.computeShadowFootprint,
        source.extractWhiteAlpha, source.pixelsPerUnit, static_cast<std::uint32_t>(source.candidates.size()),
        source.compact};
    // The JS bridge gathers these borrowed wasm32 spans into one transferable
    // buffer before returning. Keep the original candidates for crash fallback.
    boost::container::small_vector<unsigned, 8> parts;
    parts.reserve(2 * source.candidates.size());
    for (auto& candidate : source.candidates)
    {
        if (candidate.bytes.empty()) candidate.bytes = FileUtil::readFileToString(candidate.filename);
        parts.push_back(reinterpret_cast<std::uintptr_t>(candidate.bytes.data()));
        parts.push_back(candidate.bytes.size());
    }
    const auto pixels = estimateSpritePixelBytes(source);
    return sprite_worker_submit(&header, sizeof(header), parts.data(), header.candidateCount,
        pixels ? pixels + sizeof(SpriteWorker::Result) : 0);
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

std::size_t SpriteDecoder::capacity()
{
    // With no workers the fallback decodes one sprite synchronously.
    return std::max(1, sprite_queue_capacity());
}

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    state_->source = std::move(source);
    if (!sprite_queue_capacity()) return;
    state_->id = submitRequest(state_->source);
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

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take(UiTask<void> beforeConsume)
{
    auto job = std::move(state_);
    const int size = job->id ? co_await job->size.take() : -1;
    co_await std::move(beforeConsume);
    if (size < 0) co_return decodeSpriteCandidates(job->source);
    co_return takeSurface(job->id, size);
}

#else

#include <boost/asio/post.hpp>

struct SpriteDecodeJob::State : UiResult<DecodedSpriteSurface> {};

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    auto& loop = UiLoop::current();
    boost::asio::post(loop.workerExecutor(),
        [target = std::weak_ptr(state_), ui = loop.executor(), source = std::move(source)]() noexcept {
            if (target.expired()) return;
            // The worker never owns the waiter or touches a cancellation slot.
            boost::asio::post(ui, [target, result = decodeSpriteCandidates(source)]() mutable {
                if (auto job = target.lock()) job->complete(std::move(result));
            });
        });
}

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take(UiTask<void> beforeConsume)
{
    auto job = std::move(state_);
    auto decoded = co_await job->take();
    co_await std::move(beforeConsume);
    co_return std::move(decoded);
}

#endif
