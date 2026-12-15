#include "SpriteDecodeJob.h"

#include "UiInput.h"
#include "UiLoop.h"
#include <optional>
#include <utility>

#ifdef __EMSCRIPTEN__

#include "../wasm/SpriteWorkerProtocol.h"
#include "FileUtil.h"
#include <emscripten.h>
#include <cstring>
#include <unordered_map>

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

struct SpriteDecodeJob::State
{
    static inline std::unordered_map<int, State*> pending;
    UiInput<bool> ready;
    SpriteRawSource source;
    int id{};
    std::optional<int> size;

    ~State()
    {
        if (!id) return;
        pending.erase(id);
        sprite_worker_cancel(id);
    }
};

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    state_->source = std::move(source);
    if (!sprite_worker_available()) return;
    const auto packed = packRequest(state_->source);
    state_->id = sprite_worker_submit(packed.data(), static_cast<int>(packed.size()));
    if (state_->id) State::pending.emplace(state_->id, state_.get());
}

void SpriteDecodeJob::deliverCompletions()
{
    // Called at SDL frame entry. A cancelled job has already withdrawn its JS notification.
    while (!State::pending.empty())
    {
        const int id = sprite_worker_next_ready();
        if (!id) break;
        auto* job = State::pending.at(id);
        State::pending.erase(id);
        job->size = sprite_worker_result_size(id);
        job->ready.offer(true);
    }
}

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take()
{
    auto job = std::move(state_);
    if (job->id && !job->size) co_await job->ready.wait();
    if (!job->id || *job->size < 0) co_return decodeSpriteCandidates(job->source);
    if (!*job->size) co_return DecodedSpriteSurface{};
    std::vector<std::uint8_t> packed(static_cast<std::size_t>(*job->size));
    sprite_worker_take(std::exchange(job->id, 0), packed.data());
    co_return unpackDecodedSurface(packed);
}

#else

#include <boost/asio/post.hpp>
#include <exception>

struct SpriteDecodeJob::State
{
    UiInput<bool> ready;
    std::optional<DecodedSpriteSurface> result;
    std::exception_ptr error;
};

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source) : state_(std::make_shared<State>())
{
    auto& loop = UiLoop::current();
    boost::asio::post(loop.workerExecutor(),
        [target = std::weak_ptr(state_), ui = loop.executor(), source = std::move(source)] {
            if (target.expired()) return;
            DecodedSpriteSurface result;
            std::exception_ptr error;
            try
            {
                result = decodeSpriteCandidates(source);
            }
            catch (...)
            {
                error = std::current_exception();
            }
            // The worker never owns the waiter or touches a cancellation slot.
            boost::asio::post(ui, [target, result = std::move(result), error]() mutable {
                if (auto job = target.lock())
                {
                    job->result.emplace(std::move(result));
                    job->error = error;
                    job->ready.offer(true);
                }
            });
        });
}

UiTask<DecodedSpriteSurface> SpriteDecodeJob::take()
{
    auto job = std::move(state_);
    if (!job->result) co_await job->ready.wait();
    if (job->error) std::rethrow_exception(job->error);
    co_return std::move(*job->result);
}

#endif
