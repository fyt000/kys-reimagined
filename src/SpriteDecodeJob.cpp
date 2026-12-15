#include "SpriteDecodeJob.h"

#include <utility>

#ifdef __EMSCRIPTEN__

#include <emscripten.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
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

bool readFileBytes(const std::string& filename, std::string& out)
{
    if (filename.empty()) return false;
    std::ifstream input(filename, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto size = input.tellg();
    if (size <= 0) return false;
    out.resize(static_cast<std::size_t>(size));
    input.seekg(0);
    return static_cast<bool>(input.read(out.data(), size));
}

std::vector<std::uint8_t> packRequest(const SpriteRawSource& source)
{
    std::vector<std::string> resolvedFiles;
    std::vector<std::string_view> payloads;
    payloads.reserve(source.candidates.size());
    std::size_t totalBytes = sizeof(RequestHeader);

    for (const auto& candidate : source.candidates)
    {
        if (!candidate.bytes.empty())
        {
            payloads.emplace_back(candidate.bytes);
            totalBytes += sizeof(std::uint32_t) + candidate.bytes.size();
        }
        else if (!candidate.filename.empty())
        {
            std::string fileBytes;
            if (readFileBytes(candidate.filename, fileBytes) && !fileBytes.empty())
            {
                totalBytes += sizeof(std::uint32_t) + fileBytes.size();
                resolvedFiles.push_back(std::move(fileBytes));
                payloads.emplace_back(resolvedFiles.back());
            }
        }
    }

    if (payloads.empty()) return {};

    RequestHeader header{};
    header.flags = (source.trimTransparent ? 1u : 0u)
        | (source.fightSprite ? 2u : 0u)
        | (source.computeShadowFootprint ? 4u : 0u)
        | (source.extractWhiteAlpha ? 8u : 0u);
    header.pixelsPerUnit = source.pixelsPerUnit;
    header.candidateCount = static_cast<std::uint32_t>(payloads.size());

    std::vector<std::uint8_t> packed(totalBytes);
    std::memcpy(packed.data(), &header, sizeof(header));
    std::size_t offset = sizeof(header);
    for (const auto payload : payloads)
    {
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
    if (packed.size() < sizeof(ResultHeader)) return {};
    ResultHeader res{};
    std::memcpy(&res, packed.data(), sizeof(res));
    if (res.width <= 0 || res.height <= 0) return {};

    const auto rowBytes = static_cast<std::uint64_t>(res.width) * 4;
    const auto rgbaBytes = rowBytes * static_cast<std::uint64_t>(res.height);
    const auto whiteBytes = static_cast<std::uint64_t>(res.whiteAlphaBytes);
    if (res.rgbaBytes != rgbaBytes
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
    decoded.alphaBounds = {res.alphaX, res.alphaY, res.alphaW, res.alphaH};
    decoded.cropOrigin = {res.cropX, res.cropY};
    decoded.shadowFootprint.solidBounds = {res.shadowX, res.shadowY, res.shadowW, res.shadowH};
    decoded.shadowFootprint.refX = res.shadowRefX;
    decoded.shadowFootprint.refY = res.shadowRefY;
    decoded.shadowFootprint.slope = res.shadowSlope;
    decoded.shadowFootprint.valid = res.shadowValid != 0;
    decoded.shadowFootprint.footLeft = static_cast<Uint16>(res.shadowFootLeft);
    decoded.shadowFootprint.footRight = static_cast<Uint16>(res.shadowFootRight);
    if (whiteBytes > 0)
    {
        decoded.whiteAlpha.resize(static_cast<std::size_t>(whiteBytes));
        std::memcpy(decoded.whiteAlpha.data(), src + rgbaSize, decoded.whiteAlpha.size());
    }
    return decoded;
}
}

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source)
{
    if (!sprite_worker_available())
    {
        syncResult_.emplace(decodeSpriteCandidates(source));
        return;
    }
    const auto packed = packRequest(source);
    if (packed.empty())
    {
        syncResult_.emplace();
        return;
    }
    id_ = sprite_worker_submit(packed.data(), static_cast<int>(packed.size()));
    if (id_ <= 0)
    {
        id_ = 0;
        syncResult_.emplace(decodeSpriteCandidates(source));
    }
}

SpriteDecodeJob::~SpriteDecodeJob()
{
    if (id_ > 0) sprite_worker_cancel(id_);
}

SpriteDecodeJob::SpriteDecodeJob(SpriteDecodeJob&& other) noexcept
    : id_(std::exchange(other.id_, 0))
    , syncResult_(std::exchange(other.syncResult_, std::nullopt))
{
}

SpriteDecodeJob& SpriteDecodeJob::operator=(SpriteDecodeJob&& other) noexcept
{
    if (this != &other)
    {
        if (id_ > 0) sprite_worker_cancel(id_);
        id_ = std::exchange(other.id_, 0);
        syncResult_ = std::exchange(other.syncResult_, std::nullopt);
    }
    return *this;
}

std::optional<DecodedSpriteSurface> SpriteDecodeJob::poll()
{
    if (syncResult_)
    {
        auto result = std::move(*syncResult_);
        syncResult_.reset();
        return result;
    }
    if (id_ <= 0) return DecodedSpriteSurface{};
    const int size = sprite_worker_poll_size(id_);
    if (size < 0) return std::nullopt;
    if (size == 0)
    {
        sprite_worker_cancel(id_);
        id_ = 0;
        return DecodedSpriteSurface{};
    }
    std::vector<std::uint8_t> packed(static_cast<std::size_t>(size));
    sprite_worker_take(id_, packed.data());
    id_ = 0;
    return unpackDecodedSurface(packed);
}

#else

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
class SpriteDecodePool
{
public:
    static SpriteDecodePool& instance()
    {
        static SpriteDecodePool pool;
        return pool;
    }

    std::future<DecodedSpriteSurface> enqueue(SpriteRawSource source)
    {
        std::packaged_task<DecodedSpriteSurface()> task([src = std::move(source)]() {
            return decodeSpriteCandidates(src);
        });
        auto future = task.get_future();
        {
            std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        cv_.notify_one();
        return future;
    }

private:
    SpriteDecodePool()
    {
        const unsigned hw = std::thread::hardware_concurrency();
        const unsigned count = std::clamp(hw / 2, 2u, 6u);
        workers_.reserve(count);
        for (unsigned i = 0; i < count; ++i)
        {
            workers_.emplace_back([this]() { run(); });
        }
    }

    ~SpriteDecodePool()
    {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
        for (auto& worker : workers_)
        {
            if (worker.joinable()) worker.join();
        }
    }

    void run()
    {
        for (;;)
        {
            std::packaged_task<DecodedSpriteSurface()> task;
            {
                std::unique_lock lock(mutex_);
                cv_.wait(lock, [this]() { return stopping_ || !tasks_.empty(); });
                if (stopping_ && tasks_.empty()) return;
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            task();
        }
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::packaged_task<DecodedSpriteSurface()>> tasks_;
    std::vector<std::thread> workers_;
    bool stopping_{};
};
}

SpriteDecodeJob::SpriteDecodeJob(SpriteRawSource source)
    : future_(SpriteDecodePool::instance().enqueue(std::move(source)))
{
}

SpriteDecodeJob::~SpriteDecodeJob() = default;
SpriteDecodeJob::SpriteDecodeJob(SpriteDecodeJob&&) noexcept = default;
SpriteDecodeJob& SpriteDecodeJob::operator=(SpriteDecodeJob&&) noexcept = default;

std::optional<DecodedSpriteSurface> SpriteDecodeJob::poll()
{
    if (!future_.valid()) return DecodedSpriteSurface{};
    if (future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    {
        return std::nullopt;
    }
    return future_.get();
}

#endif
