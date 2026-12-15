#include "ScenePreloader.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "BiomeKit.h"
#include "ChessUiStyle.h"
#include "Engine.h"
#include "Font.h"
#include "PointerInput.h"
#include "UiRegion.h"
#include "SpriteDecodeJob.h"
#include "TextureManager.h"
#include "FileUtil.h"
#include "GameUtil.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <optional>
#include <span>
#include <utility>
#ifdef __EMSCRIPTEN__
EM_JS(int, begin_asset_prefetch, (), { return Module.kysLazyAssets.beginPrefetch(); });
EM_JS(void, confirm_asset_prefetch, (int id), { Module.kysLazyAssets.confirmPrefetch(id); });
EM_JS(void, prefetch_asset_file, (int id, const char* path), {
    Module.kysLazyAssets.prefetchFile(id, UTF8ToString(path));
});
EM_JS(void, end_asset_prefetch, (int id), { Module.kysLazyAssets.endPrefetch(id); });
#endif

namespace
{
using Readiness = TextureManager::Availability;
using ScenePreloader::LoadPolicy;

bool groupHasAnyImage(const TextureGroup& group)
{
    return std::ranges::any_of(group.group_, [](const TextureWarpper* texture) {
        return texture && texture->hasImage;
    });
}

bool groupPassesSchemaValidation(const std::string& groupName, const TextureGroup& group)
{
    if (!groupHasAnyImage(group))
    {
        return false;
    }
    if (!KysChess::isBiomeKitTextureGroup(groupName))
    {
        return true;
    }
    const std::string filename(KysChess::kBiomeKitSchemaFilename);
    std::string schema;
    if (group.info_.zip.opened())
    {
        schema = group.info_.zip.readFile(filename);
    }
    else if (group.info_.atlas.opened())
    {
        schema = group.info_.atlas.readFile(filename);
    }
    else
    {
        schema = FileUtil::readFileToString(group.info_.path + "/" + filename);
    }
    if (!KysChess::validateBiomeKitSchemaContent(schema))
    {
        return false;
    }
    auto hasSprite = [&](int id) {
        const auto index = static_cast<std::size_t>(id);
        return index < group.group_.size() && group.group_[index] && group.group_[index]->hasImage;
    };
    if (groupName == KysChess::biomeKitTextureGroup(KysChess::BiomeKitPack::MountainSect))
    {
        return hasSprite(KysChess::SectKitSprite::kWarBanner) && hasSprite(KysChess::SectKitSprite::kWarBannerFlip);
    }
    if (groupName == KysChess::biomeKitTextureGroup(KysChess::BiomeKitPack::MountainCave))
    {
        // Earlier v5 cave archives end at the cap and lack the Sanctum wall strip.
        return hasSprite(KysChess::CaveKitSprite::kSanctumBasalt);
    }
    if (groupName == KysChess::biomeKitTextureGroup(KysChess::BiomeKitPack::ChessHubs))
    {
        // Older v5 archives lack the garden/observatory tiles and the shared mounted lantern.
        for (int id = 0; id <= KysChess::ChessHubKitSprite::kBeacon; ++id)
            if (!hasSprite(id)) return false;
    }
    return true;
}

bool textureReady(const TextureWarpper& texture, bool whiteMask)
{
    return (texture.tex[0] || texture.pendingColorPages[0])
        && (!whiteMask || texture.count > 1 || texture.tex_white || texture.pendingWhitePage);
}

enum class PendingInput
{
    None,
    Motion,
    Action,
};

PendingInput pendingUserInput()
{
    if (!PointerInput::instance().empty()) return PendingInput::Action;
#ifndef __EMSCRIPTEN__
    SDL_PumpEvents();
    if (SDL_HasEvent(SDL_EVENT_MOUSE_BUTTON_DOWN)
        || SDL_HasEvent(SDL_EVENT_MOUSE_BUTTON_UP)
        || SDL_HasEvent(SDL_EVENT_MOUSE_WHEEL)
        || SDL_HasEvent(SDL_EVENT_KEY_DOWN)
        || SDL_HasEvent(SDL_EVENT_FINGER_DOWN))
    {
        return PendingInput::Action;
    }
    if (SDL_HasEvent(SDL_EVENT_MOUSE_MOTION))
    {
        return PendingInput::Motion;
    }
#endif
    return PendingInput::None;
}

}

namespace ScenePreloader
{

#ifdef __EMSCRIPTEN__
AssetPrefetch::AssetPrefetch() : id_(begin_asset_prefetch()) {}

AssetPrefetch::~AssetPrefetch()
{
    end_asset_prefetch(id_);
}

void AssetPrefetch::file(const std::string& fullPath) const
{
    prefetch_asset_file(id_, fullPath.c_str());
}

void AssetPrefetch::texture(const std::string& group, int id) const
{
    TextureManager::getInstance()->prefetchTexture(id_, group, id);
}

void AssetPrefetch::confirm() const
{
    confirm_asset_prefetch(id_);
}
#endif

void LoadQueue::addFiles(const std::string& label,
    const std::vector<std::string>& files)
{
    for (const auto& path : files)
    {
        const auto initial = GameUtil::prepareAssetFile(path);
        if (initial == AssetReadiness::Ready || initial == AssetReadiness::Absent)
        {
            continue;
        }
        add(label, [path](ScenePreloader::LoadQueue& queue) -> UiTask<void> {
            auto state = GameUtil::prepareAssetFile(path);
            while (state == AssetReadiness::Loading)
            {
                co_await UiLoop::current().nextAnimationTick();
                state = GameUtil::prepareAssetFile(path);
            }
            if (state == AssetReadiness::Failed) queue.fail(path);
        });
    }
}

namespace
{
class PreloadPrompt : public UiScreen<bool>
{
public:
    PreloadPrompt(std::string message, const LoadQueue& loads)
        : message_(std::move(message)), loads_(loads)
    {
        setBackgroundPolicy(UiBackground::PreviousScreen);
    }

    void draw() override;

private:
    std::string message_;
    const LoadQueue& loads_;
    int frames_{};
};

class LoadFailure : public UiScreen<bool>
{
public:
    LoadFailure(UiFlow& ui, const std::string& asset) : asset_(asset)
    {
        setBackgroundPolicy(UiBackground::None);
        action_ = addChild<UiRegion>();
        action_->setFrame({526, 406, 228, 46});
        action_->onClick([&ui] {
#ifdef __EMSCRIPTEN__
            EM_ASM({ window.location.reload(); });
#else
            ui.requestShutdown();
#endif
        });
        action_->focus();
    }

    void draw() override
    {
        using namespace KysChess::ChessUiStyle;
        UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, 1280, 720);
        panel(300, 240, 680, 240);
        label("遊戲資源載入失敗", Type::pageTitle, 328, 266, negative, 624);
        label(asset_, Type::metadata, 328, 310, muted, 624);
#ifdef __EMSCRIPTEN__
        constexpr auto message = "請檢查網路連線後重新載入遊戲。尚未儲存的進度將會遺失。";
        constexpr auto action = "重新載入遊戲";
#else
        constexpr auto message = "請檢查遊戲檔案後重新啟動遊戲。尚未儲存的進度將會遺失。";
        constexpr auto action = "結束遊戲";
#endif
        label(message, Type::body, 328, 354, ink, 624);
        auto state = action_->interaction();
        state.primary = true;
        controlSurface(action_->bounds(), state);
        controlLabel(action_->bounds(), action, Type::sectionTitle, darkLabel);
    }

private:
    std::string asset_;
    UiRegion* action_{};
};
}

UiTask<void> showLoadFailure(UiFlow& ui, const std::string& asset)
{
    LOG("Required asset failed: {}\n", asset);
    // This terminal screen can only be cancelled by shutdown or page reload.
    LoadFailure failure(ui, asset);
    co_await ui.run(failure);
}

void PreloadPrompt::draw()
{
    using namespace KysChess::ChessUiStyle;
    if (!loads_.running() || frames_++ < LoadingGraceFrames) return;

    // Leave the scene unobscured and animate even when a single file takes a while.
    constexpr int width = 512;
    const int x = (1280 - width) / 2;
    panel(x - 20, 640, width + 40, 60, {25, 23, 22, 238});
    const auto phase = static_cast<int>(SDL_GetTicks() / 160 % 3);
    for (int i = 0; i < 3; ++i)
        UIRenderer::getInstance()->fillColor(i == phase ? gold : muted, x + 8 * i, 663, 5, 5);
    label(message_, Type::body, x + 32, 656, ink, 190);
    const double fraction = loads_.fraction();
    label(loads_.currentLabel(), Type::metadata, x + 232, 658, context, 206);
    label(std::format("{}%", static_cast<int>(fraction * 100)), Type::metadata, x + width - 52, 658, gold, 52);
    UIRenderer::getInstance()->fillColor(activeFill, x, 684, width, 4);
    UIRenderer::getInstance()->fillColor(context, x, 684, static_cast<int>(width * fraction), 4);
}

namespace
{
// All queues run on the UI executor. Courtyard and talent tasks share this
// limit, including completed surfaces that haven't been uploaded yet.
class DecodeWindow
{
public:
    DecodeWindow() = default;
    DecodeWindow(const DecodeWindow&) = delete;
    DecodeWindow& operator=(const DecodeWindow&) = delete;
    ~DecodeWindow() { clear(); }
    bool empty() const { return jobs_.empty(); }
    std::size_t size() const { return jobs_.size(); }
    bool full() const { return decoder_.full(); }

    UiTask<void> waitForSpace()
    {
        // Drain our own results before waiting for another batch to release a slot.
        if (empty() && full()) co_await decoder_.waitForSpace();
    }

    void submit(SpriteRawSource source)
    {
        assert(!full());
        jobs_.emplace_back(std::move(source));
        decoder_.reserve();
    }

    // Each job matches the corresponding texture in the remaining span.
    // Stop at an animation or a pending download and drain earlier work first.
    UiTask<bool> fill(std::span<TextureWarpper* const> remaining, const std::set<int>& whiteMasks)
    {
        co_await waitForSpace();
        unsigned reads{};
        while (!full() && size() < remaining.size())
        {
            auto& next = *remaining[size()];
            const bool mask = whiteMasks.contains(next.num_);
            if (textureReady(next, mask)) break;
            const auto state = TextureManager::getInstance()->prepareTexture(next, mask);
            if (state != Readiness::Ready)
            {
                if (!empty()) break;
                if (state == Readiness::Failed) co_return false;
                co_await UiLoop::current().nextAnimationTick();
                co_await waitForSpace();
                continue;
            }
            auto source = next.readPrimarySource(mask);
            if (!source) break;
            submit(std::move(*source));
            if (++reads % 4 == 0) co_await LoadQueue::checkpoint();
        }
        co_return true;
    }

    UiTask<DecodedSpriteSurface> take()
    {
        auto decoded = co_await jobs_.front().take();
        jobs_.pop_front();
        decoder_.release(1);
        co_return std::move(decoded);
    }

    void clear()
    {
        decoder_.release(size());
        jobs_.clear();
    }

private:
    SpriteDecoder& decoder_ = UiLoop::current().spriteDecoder();
    std::deque<SpriteDecodeJob> jobs_;
};

// Never leave the atlas in batch mode while a coroutine is suspended.
class StageUpload
{
public:
    StageUpload() { atlas_.beginBatch(); }
    ~StageUpload() { atlas_.finishPreloadFrame(false); }
private:
    SpriteAtlas& atlas_ = Engine::getInstance()->spriteAtlas();
};

UiTask<void> flushTo(LoadQueue& loads, std::size_t threshold)
{
    auto& atlas = Engine::getInstance()->spriteAtlas();
    while (atlas.hasPendingUploads() && (!threshold || atlas.pendingUploadBytes() >= threshold))
    {
        co_await LoadQueue::checkpoint();
        if (atlas.flushOneStep() == SpriteAtlas::FlushStatus::Failed)
        {
            loads.fail("sprite-atlas");
            co_return;
        }
    }
}

UiTask<bool> loadAnimation(LoadQueue& loads, TextureWarpper& texture, bool whiteMask, bool optional)
{
    auto sources = texture.readAnimationSources(whiteMask);
    if (!sources) co_return false;
    auto staged = texture.stageAnimation();
    DecodeWindow frames;
    std::size_t next{};
    int slot{};
    while (next < sources->size() || !frames.empty())
    {
        co_await frames.waitForSpace();
        while (!frames.full() && next < sources->size()) frames.submit(std::move((*sources)[next++]));
        auto decoded = co_await frames.take();
        co_await LoadQueue::checkpoint();
        if (textureReady(texture, whiteMask)) co_return true;
        StageUpload upload;
        if (TextureWarpper::stageFrame(staged, slot, decoded, optional)) ++slot;
        else if (texture.minimumFrames() > 1 || slot == 0) co_return false;
    }
    if (staged->isUploadPending()) co_await flushTo(loads, 0);
    if (!loads.running()) co_return false;
    co_return textureReady(texture, whiteMask) || texture.publishAnimation(*staged, slot, whiteMask);
}

UiTask<bool> loadNext(LoadQueue& loads, DecodeWindow& jobs, std::span<TextureWarpper* const> remaining,
    const std::set<int>& whiteMasks, bool optional)
{
    if (!co_await jobs.fill(remaining, whiteMasks)) co_return false;
    auto& texture = *remaining.front();
    const bool mask = whiteMasks.contains(texture.num_);
    DecodedSpriteSurface decoded;
    if (!jobs.empty()) decoded = co_await jobs.take();
    co_await LoadQueue::checkpoint();
    if (textureReady(texture, mask)) co_return true;
    if (!decoded.rgba)
    {
        // A corrupt single image can still have valid numbered frames.
        jobs.clear();
        co_return co_await loadAnimation(loads, texture, mask, optional);
    }
    StageUpload upload;
    texture.applyPrimaryDecoded(decoded, optional);
    co_return textureReady(texture, mask);
}

UiTask<Readiness> prepare(const std::string& group, int id)
{
    auto* textures = TextureManager::getInstance();
    auto state = textures->prepareTexture(group, id);
    while (state == Readiness::Loading)
    {
        co_await UiLoop::current().nextAnimationTick();
        state = textures->prepareTexture(group, id);
    }
    co_return state;
}
}

UiTask<void> LoadQueue::loadTextures(std::vector<TextureWarpper*> textures,
    LoadPolicy policy, const std::set<int>& whiteMasks)
{
    const auto total = textures.size();
    std::erase_if(textures, [&](const auto* texture) {
        return !texture || !texture->hasImage || textureReady(*texture, whiteMasks.contains(texture->num_));
    });
    const auto cached = total - textures.size();
    report(cached, total);
    const bool optional = policy == LoadPolicy::Optional;
    DecodeWindow jobs;
    for (std::size_t index = 0; index < textures.size(); ++index)
    {
        const bool loaded = co_await loadNext(*this, jobs, std::span(textures).subspan(index), whiteMasks, optional);
        if (!running()) co_return;
        if (!loaded && !optional)
        {
            const auto& texture = *textures[index];
            fail(std::format("{}/{}", texture.group_info_->path, texture.num_));
            co_return;
        }
        report(cached + index + 1, total);
        constexpr std::size_t FlushThreshold = 2 * 1024 * 1024;
        co_await flushTo(*this, FlushThreshold);
        if (!running()) co_return;
        co_await checkpoint();
    }
}

LoadQueue::Milestone LoadQueue::flushAtlas()
{
    if (complete() && !Engine::getInstance()->spriteAtlas().hasPendingUploads()) return end();
    add("上傳圖集", [](LoadQueue& loads) { return flushTo(loads, 0); });
    return end();
}

UiTask<void> LoadQueue::checkpoint()
{
#ifdef __EMSCRIPTEN__
    constexpr auto IdleBudget = std::chrono::milliseconds(11);
#else
    constexpr auto IdleBudget = std::chrono::milliseconds(12);
#endif
    constexpr auto MotionBudget = std::chrono::milliseconds(5);
    constexpr auto StepReserve = std::chrono::milliseconds(2);
    const auto input = pendingUserInput();
    auto& loop = UiLoop::current();
    const auto budget = input == PendingInput::Motion ? MotionBudget : IdleBudget;
    if (input == PendingInput::Action || std::chrono::steady_clock::now() - loop.frameStart() + StepReserve >= budget)
        co_await loop.nextAnimationTick();
}

UiTask<void> LoadQueue::run()
{
    while (running())
    {
        co_await checkpoint();
        co_await runNext();
    }
    if (complete()) Engine::getInstance()->spriteAtlas().releaseStagingMemory();
}

void LoadQueue::addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy)
{
    if (id < 0) return;
    const auto* cached = TextureManager::getInstance()->findTexture(group, id);
    add(label, [group, id, policy](LoadQueue& loads) -> UiTask<void> {
        const auto readiness = co_await prepare(group, id);
        auto* texture = readiness == Readiness::Ready ? TextureManager::getInstance()->getTexture(group, id) : nullptr;
        if (!texture || !texture->hasImage)
        {
            if (policy == LoadPolicy::Required || (policy == LoadPolicy::AllowMissing && readiness != Readiness::Ready))
                loads.fail(std::format("{}/{}", group, id));
            co_return;
        }
        std::vector<TextureWarpper*> selection{texture};
        co_await loads.loadTextures(std::move(selection), policy, {});
    }, cached && cached->tex[0] ? 1.0 : 0.0);
}

namespace
{
std::optional<int> findMissingFilteredSprite(
    const std::vector<TextureWarpper*>& group, const std::optional<std::set<int>>& spriteFilter)
{
    if (!spriteFilter) return std::nullopt;
    for (const int id : *spriteFilter)
    {
        if (id < 0 || static_cast<std::size_t>(id) >= group.size())
        {
            return id;
        }
        const auto* tex = group[static_cast<std::size_t>(id)];
        if (!tex || !tex->hasImage)
        {
            return id;
        }
    }
    return std::nullopt;
}

std::vector<TextureWarpper*> filterGroupTextures(
    const std::vector<TextureWarpper*>& group, const std::optional<std::set<int>>& spriteFilter)
{
    if (!spriteFilter) return group;
    std::vector<TextureWarpper*> filtered;
    filtered.reserve(spriteFilter->size());
    for (const int id : *spriteFilter)
    {
        if (id >= 0 && static_cast<std::size_t>(id) < group.size())
        {
            filtered.push_back(group[static_cast<std::size_t>(id)]);
        }
    }
    return filtered;
}
}

void LoadQueue::addTextureGroup(const std::string& label, const std::string& group, LoadPolicy policy,
    std::set<int> whiteMasks, std::optional<std::set<int>> spriteFilter, std::function<std::set<int>(TextureGroup*)> select)
{
    // The final scene may add overlays to the speculative set. Validate its
    // actual IDs before yielding a frame for work already done during selection.
    if (policy == LoadPolicy::Required && spriteFilter && !select)
    {
        const auto* cached = TextureManager::getInstance()->findTextureGroup(group);
        if (cached && !findMissingFilteredSprite(cached->group_, spriteFilter)
            && std::ranges::all_of(*spriteFilter, [&](int id) {
                return textureReady(*cached->group_[id], whiteMasks.contains(id));
            }) && groupPassesSchemaValidation(group, *cached))
            return;
    }
    add(label, [group, policy, whiteMasks = std::move(whiteMasks), spriteFilter = std::move(spriteFilter),
        select = std::move(select)](LoadQueue& loads) mutable -> UiTask<void> {
        if (co_await prepare(group, -1) == Readiness::Failed)
        {
            if (policy != LoadPolicy::Optional) loads.fail(group);
            co_return;
        }
        auto* metadata = TextureManager::getInstance()->getTextureGroup(group);
        if (!groupPassesSchemaValidation(group, *metadata))
        {
            if (policy == LoadPolicy::Required) loads.fail(group);
            co_return;
        }
        if (select) spriteFilter = select(metadata);
        if (policy == LoadPolicy::Required)
        {
            if (const auto missing = findMissingFilteredSprite(metadata->group_, spriteFilter))
            {
                loads.fail(std::format("{}#{}", group, *missing));
                co_return;
            }
        }
        co_await loads.loadTextures(filterGroupTextures(metadata->group_, spriteFilter), policy, whiteMasks);
    });
}

UiTask<void> waitForLoading(UiFlow& ui, LoadQueue& loads, std::string message)
{
    if (loads.running())
    {
        PreloadPrompt prompt(std::move(message), loads);
        if (ui.location()) prompt.setBackgroundPolicy(UiBackground::SceneOnly);
        auto display = ui.open(prompt);
        co_await loads.waitFor();
    }
    if (!loads.failedAsset().empty()) co_await showLoadFailure(ui, loads.failedAsset());
}

UiTask<void> finishLoading(UiFlow& ui, LoadQueue& loads, std::string message)
{
    co_await boost::cobalt::join(loads.run(), waitForLoading(ui, loads, std::move(message)));
}
}
