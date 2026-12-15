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
using ScenePreloader::LoadProgress;
using ScenePreloader::LoadState;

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

PreloadPrompt::PreloadPrompt(std::string message, const LoadQueue* loads)
    : message_(std::move(message)), loads_(loads)
{
    setBackgroundPolicy(UiBackground::None);
    // Freeze the previous screen so drawing the prompt never opens more assets.
    auto* engine = Engine::getInstance();
    auto* target = engine->getRenderTarget();
    int width{ }, height{ };
    engine->getTextureSize(engine->getMainTexture(), width, height);
    background_ = std::format("scene-preload-{}", static_cast<void*>(this));
    engine->createRenderedTexture(background_, width, height);
    engine->setRenderTarget(background_);
    engine->renderTexture(engine->getMainTexture(), 0, 0, width, height);
    engine->setRenderTarget(target);
}

PreloadPrompt::~PreloadPrompt()
{
    Engine::getInstance()->destroyTexture(background_);
}

namespace
{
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
    auto* engine = Engine::getInstance();
    engine->renderTexture(engine->getTexture(background_), 0, 0, engine->getUIWidth(), engine->getUIHeight());
    UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, engine->getUIWidth(), engine->getUIHeight());
    panel(360, 264, 560, 192);
    // The prompt uses only text and primitives, without depending on icons that have not been downloaded yet.
    label(message_, Type::pageTitle, 384, 288, context, 512);
    if (loads_)
    {
        label(loads_->complete() ? "資源已就緒" : loads_->currentLabel(), Type::body, 384, 330, ink, 440);
        label(std::format("{}%", static_cast<int>(loads_->fraction() * 100)), Type::metadata, 844, 332, context, 60);
        UIRenderer::getInstance()->fillColor(activeFill, 384, 366, 512, 4);
        UIRenderer::getInstance()->fillColor(context, 384, 366, static_cast<int>(512 * loads_->fraction()), 4);
    }
    else
    {
        label("正在準備資料與場景", Type::body, 384, 330, ink, 440);
    }
    label("請稍候，完成後將自動繼續", Type::body, 384, 398, muted, 512);
}

struct TextureLoadBatch::ParallelDecodeState
{
    struct Animation
    {
        std::shared_ptr<TextureWarpper> staged;
        std::vector<SpriteDecodeJob> frames;
        std::size_t slot{};
    };
    std::optional<Animation> animation;
    // Limit decoded surfaces awaiting upload and check input between groups of archive reads.
    static constexpr std::size_t Lookahead = 24;
    static constexpr std::size_t MaxReadsPerAdvance = 4;
    std::deque<SpriteDecodeJob> inflight;
};

TextureLoadBatch::TextureLoadBatch(std::vector<TextureWarpper*> textures, const std::set<int>& whiteMasks)
    : pending_(std::move(textures)), whiteMasks_(whiteMasks), total_(pending_.size())
{
    std::erase_if(pending_, [this](const auto* texture) {
        return !texture || !texture->hasImage || textureReady(*texture, whiteMasks_.contains(texture->num_));
    });
    if (!pending_.empty())
    {
        parallel_ = std::make_shared<ParallelDecodeState>();
    }
}

LoadProgress TextureLoadBatch::progress() const { return {total_ - pending_.size() + index_, total_}; }

LoadProgress TextureLoadBatch::failCurrent(LoadPolicy policy)
{
    parallel_->animation.reset();
    const auto* texture = pending_[index_];
    if (policy != LoadPolicy::Optional)
        return {.state = LoadState::Failed, .failedAsset = std::format("{}/{}", texture->group_info_->path, texture->num_)};
    ++index_;
    return progress();
}

LoadProgress TextureLoadBatch::advanceAnimation(LoadPolicy policy)
{
    auto* current = pending_[index_];
    auto& animation = parallel_->animation;
    if (!animation)
    {
        auto sources = current->readAnimationSources(whiteMasks_.contains(current->num_));
        if (!sources) return failCurrent(policy);
        animation.emplace();
        animation->staged = current->stageAnimation();
        // readAnimationSources is bounded by TextureWarpper::SUB_TEXTURE_COUNT.
        for (auto& source : *sources) animation->frames.emplace_back(std::move(source));
        return progress();
    }
    if (animation->slot < animation->frames.size())
    {
        const auto slot = animation->slot;
        auto decoded = animation->frames[slot].poll();
        if (!decoded) return {.state = LoadState::Waiting};
        if (TextureWarpper::stageFrame(animation->staged, static_cast<int>(slot), *decoded, policy == LoadPolicy::Optional))
            ++animation->slot;
        else if (current->minimumFrames() > 1 || slot == 0)
            return failCurrent(policy);
        else
            animation->frames.erase(animation->frames.begin() + slot, animation->frames.end());
        return progress();
    }
    if (animation->staged->isUploadPending())
    {
        if (Engine::getInstance()->spriteAtlas().flushOneStep() == SpriteAtlas::FlushStatus::Failed)
            return {.state = LoadState::Failed, .failedAsset = "sprite-atlas"};
        return progress();
    }
    if (!current->publishAnimation(*animation->staged, static_cast<int>(animation->slot),
            whiteMasks_.contains(current->num_))) return failCurrent(policy);
    animation.reset();
    ++index_;
    return progress();
}

LoadProgress TextureLoadBatch::advance(LoadPolicy policy)
{
    assert(index_ < pending_.size());
    auto* current = pending_[index_];
    auto& jobs = parallel_->inflight;
    const bool whiteMask = whiteMasks_.contains(current->num_);
    if (textureReady(*current, whiteMask))
    {
        if (!jobs.empty()) jobs.pop_front();
        parallel_->animation.reset();
        ++index_;
        return progress();
    }
    if (parallel_->animation) return advanceAnimation(policy);

    // Entries mirror pending_[index_ ...] in order. A multi-frame sprite is a
    // boundary so that its frames can be published atomically before moving on.
    auto* textures = TextureManager::getInstance();
    const auto before = jobs.size();
    const auto limit = std::min({pending_.size() - index_, ParallelDecodeState::Lookahead,
        before + ParallelDecodeState::MaxReadsPerAdvance});
    while (jobs.size() < limit)
    {
        auto* next = pending_[index_ + jobs.size()];
        const bool mask = whiteMasks_.contains(next->num_);
        if (textureReady(*next, mask)) break;
        const auto readiness = textures->prepareTexture(*next, mask);
        if (readiness != Readiness::Ready)
        {
            if (!jobs.empty()) break;
            if (readiness == Readiness::Loading) return {.state = LoadState::Waiting};
            return failCurrent(policy);
        }
        auto source = next->readPrimarySource(mask);
        if (!source) break;
        jobs.emplace_back(std::move(*source));
    }
    if (!jobs.empty())
    {
        auto decoded = jobs.front().poll();
        if (!decoded)
        {
            // Fill the lookahead within this frame's budget before yielding to the worker.
            if (jobs.size() > before && jobs.size() < ParallelDecodeState::Lookahead) return progress();
            return {.state = LoadState::Waiting};
        }
        jobs.pop_front();
        if (decoded->rgba)
        {
            current->applyPrimaryDecoded(*decoded, policy == LoadPolicy::Optional);
            if (!textureReady(*current, whiteMask)) return failCurrent(policy);
            ++index_;
            return progress();
        }
        // A corrupt single image can still have valid numbered frames.
        jobs.clear();
    }
    return advanceAnimation(policy);
}

namespace
{
LoadProgress uploadAtlasStrip()
{
    auto& atlas = Engine::getInstance()->spriteAtlas();
    if (atlas.flushOneStep() == SpriteAtlas::FlushStatus::Failed)
        return {.state = LoadState::Failed, .failedAsset = "sprite-atlas"};
    return {atlas.hasPendingUploads() ? 0u : 1u, 1};
}
}

LoadQueue::Milestone LoadQueue::flushAtlas()
{
    add("上傳圖集", uploadAtlasStrip);
    return end();
}

void advanceForFrame(LoadQueue& loads)
{
    if (!loads.running()) return;
    auto& atlas = Engine::getInstance()->spriteAtlas();
#ifdef __EMSCRIPTEN__
    constexpr auto IdleBudget = std::chrono::milliseconds(11);
#else
    constexpr auto IdleBudget = std::chrono::milliseconds(12);
#endif
    constexpr auto MotionBudget = std::chrono::milliseconds(5);
    constexpr std::size_t FlushThresholdBytes = 2 * 1024 * 1024;
    const auto start = std::chrono::steady_clock::now();

    // Enable batched staging without flushing on scope exit so every upload stays under input and budget checks.
    atlas.beginBatch();
    UiScopeExit guard([&] { atlas.finishPreloadFrame(!loads.failedAsset().empty()); });
    auto flush = [&] {
        auto result = uploadAtlasStrip();
        if (result.state == LoadState::Failed) loads.fail(std::move(result.failedAsset));
    };

    do
    {
        if (atlas.pendingUploadBytes() >= FlushThresholdBytes)
        {
            flush();
        }
        else if (loads.advance() == LoadState::Waiting)
        {
            if (atlas.hasPendingUploads()) flush();
#ifdef __EMSCRIPTEN__
            // Worker results and fetch callbacks need the browser event loop.
            break;
#endif
        }
        const auto input = pendingUserInput();
        if (input == PendingInput::Action) break;
        const auto budget = input == PendingInput::Motion ? MotionBudget : IdleBudget;
        constexpr auto StepReserve = std::chrono::milliseconds(2);
        if (std::chrono::steady_clock::now() - start + StepReserve >= budget) break;
    } while (loads.running());

    if (loads.complete())
    {
        atlas.releaseStagingMemory();
    }
}

void LoadQueue::addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy)
{
    if (id < 0) return;
    const auto* cached = TextureManager::getInstance()->findTexture(group, id);
    add(label, [group, id, policy, batch = std::optional<TextureLoadBatch>{}]() mutable -> LoadProgress {
        if (batch) return batch->advance(policy);
        auto* textures = TextureManager::getInstance();
        const auto readiness = textures->prepareTexture(group, id);
        if (readiness == Readiness::Loading) return {.state = LoadState::Waiting};
        auto* texture = readiness == Readiness::Ready ? textures->getTexture(group, id) : nullptr;
        if (!texture || !texture->hasImage)
        {
            if (policy == LoadPolicy::Optional || (policy == LoadPolicy::AllowMissing && readiness == Readiness::Ready))
                return {1, 1};
            return {.state = LoadState::Failed, .failedAsset = std::format("{}/{}", group, id)};
        }
        batch.emplace(std::vector<TextureWarpper*>{texture});
        return batch->progress();
    }, {cached && cached->tex[0] ? 1u : 0u, 1});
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
    std::set<int> whiteMasks, std::optional<std::set<int>> spriteFilter)
{
    add(label, [group, policy, whiteMasks = std::move(whiteMasks), spriteFilter = std::move(spriteFilter),
        batch = std::optional<TextureLoadBatch>{}]() mutable -> LoadProgress {
        if (batch) return batch->advance(policy);
        auto* textures = TextureManager::getInstance();
        const auto readiness = textures->prepareTexture(group, -1);
        if (readiness == Readiness::Loading) return {.state = LoadState::Waiting};
        if (readiness == Readiness::Failed)
        {
            if (policy == LoadPolicy::Optional) return {1, 1};
            return {.state = LoadState::Failed, .failedAsset = group};
        }
        const auto& metadata = *textures->getTextureGroup(group);
        if (!groupPassesSchemaValidation(group, metadata))
        {
            if (policy != LoadPolicy::Required) return {1, 1};
            return {.state = LoadState::Failed, .failedAsset = group};
        }
        if (policy == LoadPolicy::Required)
        {
            if (const auto missing = findMissingFilteredSprite(metadata.group_, spriteFilter))
                return {.state = LoadState::Failed, .failedAsset = std::format("{}#{}", group, *missing)};
        }
        batch.emplace(filterGroupTextures(metadata.group_, spriteFilter), whiteMasks);
        return batch->progress();
    });
}

UiTask<void> warmUp(UiFlow& ui, LoadQueue& loads)
{
    while (loads.running())
    {
        co_await ui.nextAnimationTick();
        advanceForFrame(loads);
    }
}

UiTask<void> finishLoading(UiFlow& ui, LoadQueue& loads, std::string message)
{
    // A warm transition can finish within one frame without showing a modal.
    advanceForFrame(loads);
    if (loads.running())
    {
        PreloadPrompt prompt(std::move(message), &loads);
        auto display = ui.open(prompt);
        co_await display.presented();
        co_await warmUp(ui, loads);
    }
    if (!loads.failedAsset().empty()) co_await showLoadFailure(ui, loads.failedAsset());
}

Loading::Loading(UiFlow& ui, std::string message) : prompt_(std::move(message)), presentation_(ui.open(prompt_))
{
}
}
