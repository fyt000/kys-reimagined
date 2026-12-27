#include "ScenePreloader.h"
#include "Audio.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "BiomeKit.h"
#include "ChessTips.h"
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
#include <format>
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
    if (UiLoop::current().inputPending()) return PendingInput::Action;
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
void drawLoadProgress(const LoadQueue& loads, UiRect track, int labelX, int labelY)
{
    using namespace KysChess::ChessUiStyle;
    const double fraction = loads.fraction();
    const int percentX = track.x + track.w - 52;
    label(loads.currentLabel(), Type::metadata, labelX, labelY, context, percentX - labelX - 22);
    label(std::format("{}%", static_cast<int>(fraction * 100)), Type::metadata, percentX, labelY, gold, 52);
    auto* renderer = UIRenderer::getInstance();
    renderer->fillColor(activeFill, track.x, track.y, track.w, track.h);
    renderer->fillColor(context, track.x, track.y, static_cast<int>(track.w * fraction), track.h);
}

class PreloadPrompt : public Widget
{
public:
    PreloadPrompt(std::string message, const LoadQueue& loads, bool standalone, std::string_view tip) :
        // During travel, keep the last complete world frame until the new map is ready.
        Widget(standalone ? UiLayer::World : UiLayer::Overlay), message_(std::move(message)),
        loads_(loads), top_(standalone ? 293 : 566), delay_(standalone ? 0 : LoadingGraceFrames),
        tip_(tip.empty() ? KysChess::chessLoadingTips()[nextTipIndex_++ % KysChess::chessLoadingTips().size()] : tip) {}

    void draw() override
    {
        using namespace KysChess::ChessUiStyle;
        if (!loads_.running() || delay_-- > 0) return;
        constexpr int x = 384;
        const int y = top_;
        popupSurface({x - 20, y, 552, 134});
        label(message_, Type::sectionTitle, x, y + 12, gold, 512);
        drawLoadProgress(loads_, {x, y + 72, 512, 4}, x, y + 46);
        UIRenderer::getInstance()->fillColor(line, x, y + 84, 512, 1);
        label(std::format("貼士：{}", tip_), 15, x, y + 92, muted, 512, 2, 4);
    }

private:
    static inline std::size_t nextTipIndex_{};
    std::string message_;
    const LoadQueue& loads_;
    int top_, delay_;
    std::string_view tip_;
};

#ifndef __EMSCRIPTEN__
class LoadFailure : public UiScreen<bool>
{
public:
    LoadFailure(UiFlow& ui, const std::string& asset) : asset_(asset)
    {
        action_ = addChild<UiRegion>();
        action_->setFrame({526, 406, 228, 46});
        action_->onClick([&ui] { ui.requestShutdown(); });
        action_->focus();
    }

    void draw() override
    {
        using namespace KysChess::ChessUiStyle;
        popupSurface({300, 240, 680, 240});
        label("遊戲資源載入失敗", Type::pageTitle, 328, 266, negative, 624);
        label(asset_, Type::metadata, 328, 310, muted, 624);
        constexpr auto message = "請檢查遊戲檔案後重新啟動遊戲。尚未儲存的進度將會遺失。";
        constexpr auto action = "結束遊戲";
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
#endif
}

UiTask<void> showLoadFailure(UiFlow& ui, const std::string& asset)
{
    LOG("Required asset failed: {}\n", asset);
    // This terminal screen can only be cancelled by shutdown or page reload.
#ifdef __EMSCRIPTEN__
    // The web shell can export a checkpoint even if a required UI asset failed.
    EM_ASM({ Module.kysAssetFailure(UTF8ToString($0)); }, asset.c_str());
    UiScreen<> failure(UiLayer::Overlay);
#else
    LoadFailure failure(ui, asset);
#endif
    co_await ui.run(failure);
}

namespace
{
// Never leave the atlas in batch mode while a coroutine is suspended.
class StageUpload
{
public:
    explicit StageUpload(const LoadQueue& loads) { atlas_.beginBatch(loads.compactBattle()); }
    ~StageUpload() { atlas_.finishPreloadFrame(false); }
private:
    SpriteAtlas& atlas_ = Engine::getInstance()->spriteAtlas();
};

UiTask<void> flushTo(LoadQueue& loads, std::size_t threshold)
{
    auto& atlas = Engine::getInstance()->spriteAtlas();
    auto needsFlush = [&] {
        return atlas.hasPendingUploads() && (!threshold || atlas.pendingUploadBytes() >= threshold);
    };
    while (needsFlush())
    {
        co_await loads.checkpoint();
        if (!loads.running() || !needsFlush()) co_return;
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
    const auto frames = sources->size();
    co_await loads.forEach(frames, frames, [&](std::size_t slot) -> UiTask<void> {
        auto& decoder = UiLoop::current().spriteDecoder();
        co_await decoder.acquire();
        boost::scope::scope_exit release([&] { decoder.release(); });
        co_await loads.checkpoint();
        if (!loads.running() || textureReady(texture, whiteMask)) co_return;
        SpriteDecodeJob job(std::move((*sources)[slot]));
        auto decoded = co_await job.take(loads.checkpoint());
        if (!loads.running() || textureReady(texture, whiteMask)) co_return;
        // Keep authored indices even if frame zero is the last to finish.
        // publishAnimation validates the contiguous prefix after upload.
        StageUpload upload(loads);
        TextureWarpper::stageFrame(staged, static_cast<int>(slot), decoded, optional);
    });
    if (!loads.running()) co_return false;
    if (staged->isUploadPending()) co_await flushTo(loads, 0);
    if (!loads.running()) co_return false;
    co_return textureReady(texture, whiteMask) || texture.publishAnimation(*staged, static_cast<int>(frames), whiteMask);
}

// Only single-source battle sprites share pixels. A hash is just a lookup
// hint: re-read the original archive entry on a hit to verify exact equality.
SpriteDecoder::SharedFrame* sharedFrame(SpriteDecoder& decoder, TextureWarpper& texture,
    const SpriteRawSource& source)
{
    if (!texture.group_info_->zip.opened() || source.candidates.size() != 1 ||
        (!source.fightSprite && !TextureGroup::isBattleVfxGroup(texture.group_info_->path))) return nullptr;
    const auto& bytes = source.candidates.front().bytes;
    const auto hash = std::hash<std::string_view>{}(bytes);
    return &decoder.frame(texture.mirrored() ? ~hash : hash);
}

bool sameFrame(const TextureWarpper& owner, const SpriteRawSource& source)
{
    if (owner.pixelsPerUnit != source.outputDensity() || owner.compact() != source.compact ||
        TextureGroup::isFightGroup(owner.group_info_->path) != source.fightSprite) return false;
    const auto original = owner.readPrimarySource(false);
    return original && original->candidates.size() == 1 &&
        original->candidates.front().bytes == source.candidates.front().bytes;
}

UiTask<bool> loadTexture(LoadQueue& loads, TextureWarpper& texture, bool mask, bool optional)
{
    while (loads.running())
    {
        if (textureReady(texture, mask)) co_return true;
        const auto state = TextureManager::getInstance()->prepareTexture(texture, mask);
        if (state == Readiness::Ready) break;
        if (state == Readiness::Failed) co_return false;
        co_await UiLoop::current().nextAnimationTick();
    }
    if (!loads.running()) co_return false;
    co_await loads.checkpoint();
    if (!loads.running() || textureReady(texture, mask)) co_return true;
    if (auto source = texture.readPrimarySource(mask))
    {
        auto& decoder = UiLoop::current().spriteDecoder();
        auto* shared = mask || optional || texture.tex_white || texture.isUploadPending()
            ? nullptr : sharedFrame(decoder, texture, *source);
        if (shared)
        {
            // A cancelled producer may be replaced before the waiter resumes.
            // Validate the current owner only after waking, without holding a slot.
            while (shared->decoding && loads.running()) co_await shared->staged.wait();
            if (!loads.running() || textureReady(texture, mask)) co_return true;
            if (shared->owner && textureReady(*shared->owner, false))
            {
                if (texture.mirrored() == shared->owner->mirrored() && sameFrame(*shared->owner, *source))
                {
                    texture.sharePixels(*shared->owner);
                    co_return true;
                }
                shared = nullptr;
            }
            else shared->decoding = true;
        }
        boost::scope::scope_exit publish([&] {
            if (!shared) return;
            shared->owner = textureReady(texture, false) ? &texture : nullptr;
            shared->decoding = false;
            shared->staged.notify();
        });
        co_await decoder.acquire();
        boost::scope::scope_exit release([&] { decoder.release(); });
        co_await loads.checkpoint();
        if (!loads.running() || textureReady(texture, mask)) co_return true;
        SpriteDecodeJob job(std::move(*source));
        auto decoded = co_await job.take(loads.checkpoint());
        // An atlas midway through a strip upload cannot accept placements.
        // Finish the active band before a parallel crowd decode opens another page.
        if (loads.compactBattle() && Engine::getInstance()->spriteAtlas().uploadingPage())
        {
            co_await flushTo(loads, 0);
            if (!loads.running()) co_return true;
        }
        if (!loads.failedAsset().empty() || textureReady(texture, mask)) co_return true;
        if (decoded.rgba)
        {
            StageUpload upload(loads);
            texture.applyPrimaryDecoded(decoded, optional);
            co_return textureReady(texture, mask);
        }
    }
    if (!loads.running()) co_return false;
    co_return co_await loadAnimation(loads, texture, mask, optional);
}

UiTask<Readiness> prepare(LoadQueue& loads, const std::string& group, int id)
{
    co_await loads.checkpoint();
    if (!loads.running()) co_return Readiness::Loading;
    auto* textures = TextureManager::getInstance();
    auto state = textures->prepareTexture(group, id);
    while (loads.running() && state == Readiness::Loading)
    {
        co_await UiLoop::current().nextAnimationTick();
        if (loads.running()) state = textures->prepareTexture(group, id);
    }
    co_return state;
}
}

UiTask<void> LoadQueue::loadTextures(Milestone step, std::vector<TextureWarpper*> textures,
    LoadPolicy policy, const std::set<int>& whiteMasks)
{
    const auto total = textures.size();
    std::erase_if(textures, [&](const auto* texture) {
        return !texture || !texture->hasImage || textureReady(*texture, whiteMasks.contains(texture->num_));
    });
    auto completed = total - textures.size();
    report(step, completed, total);
    const bool optional = policy == LoadPolicy::Optional;
    // Limit background work to four frames per group so the foreground
    // can take over without a full window of queued attack animations.
    const auto lanes = priority_ == Priority::Background ? 4u : SpriteDecoder::capacity();
    co_await forEach(textures.size(), lanes, [&](std::size_t index) -> UiTask<void> {
        auto& texture = *textures[index];
        const bool loaded = co_await loadTexture(*this, texture, whiteMasks.contains(texture.num_), optional);
        if (!running()) co_return;
        if (!loaded && !optional)
        {
            fail(std::format("{}/{}", texture.group_info_->path, texture.sourceBase()));
            co_return;
        }
        report(step, ++completed, total);
        constexpr std::size_t FlushThreshold = 2 * 1024 * 1024;
        co_await flushTo(*this, FlushThreshold);
    });
}

LoadQueue::Milestone LoadQueue::flushAtlas()
{
    if (complete() && !Engine::getInstance()->spriteAtlas().hasPendingUploads()) return end();
    add("上傳圖集", [](LoadQueue& loads) { return flushTo(loads, 0); });
    return end();
}

UiTask<void> LoadQueue::checkpoint() const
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
    const auto budget = priority_ == Priority::Background || input == PendingInput::Motion ? MotionBudget : IdleBudget;
    if (input == PendingInput::Action) co_await loop.nextAnimationTick();
    // Other consumers woken on the same tick may have spent this frame's budget.
    while (running() && loop.elapsedWork() + StepReserve >= budget)
        co_await loop.nextAnimationTick();
}

UiTask<void> LoadQueue::run()
{
    while (running())
    {
        co_await checkpoint();
        if (running()) co_await runNext();
    }
    if (complete()) Engine::getInstance()->spriteAtlas().releaseStagingMemory();
}

void LoadQueue::addBattleAudio(const std::string& label, BattleAudio kind, int id)
{
    if (id < 0) return;
    add(label, [kind, id, label](LoadQueue& loads) -> UiTask<void> {
        auto* audio = Audio::getInstance();
        auto state = audio->preloadBattleAudio(kind, id);
        while (state == AssetReadiness::Loading)
        {
            co_await UiLoop::current().nextAnimationTick();
            state = audio->preloadBattleAudio(kind, id);
        }
        if (state == AssetReadiness::Failed) loads.fail(std::format("{} {}", label, id));
    });
}

void LoadQueue::addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy)
{
    if (id < 0) return;
    const auto* cached = TextureManager::getInstance()->findTexture(group, id);
    addIndependent(label, [group, id, policy](LoadQueue& loads, Milestone step) -> UiTask<void> {
        const auto readiness = co_await prepare(loads, group, id);
        if (!loads.running()) co_return;
        auto* texture = readiness == Readiness::Ready ? TextureManager::getInstance()->getTexture(group, id) : nullptr;
        if (!texture || !texture->hasImage)
        {
            if (policy == LoadPolicy::Required || (policy == LoadPolicy::AllowMissing && readiness != Readiness::Ready))
                loads.fail(std::format("{}/{}", group, id));
            co_return;
        }
        std::vector<TextureWarpper*> selection{texture};
        co_await loads.loadTextures(step, std::move(selection), policy, {});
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
    std::set<int> whiteMasks, std::optional<std::set<int>> spriteFilter, std::function<std::set<int>(TextureGroup*)> select,
    std::function<void()> onUploaded)
{
    // The final scene may add overlays to the speculative set. Validate its
    // actual IDs before yielding a frame for work already done during selection.
    if (policy == LoadPolicy::Required && spriteFilter && !select && !onUploaded)
    {
        const auto* cached = TextureManager::getInstance()->findTextureGroup(group);
        if (cached && !findMissingFilteredSprite(cached->group_, spriteFilter)
            && std::ranges::all_of(*spriteFilter, [&](int id) {
                return textureReady(*cached->group_[id], whiteMasks.contains(id));
            }) && groupPassesSchemaValidation(group, *cached))
            return;
    }
    addIndependent(label, [group, policy, whiteMasks = std::move(whiteMasks), spriteFilter = std::move(spriteFilter),
        select = std::move(select), onUploaded = std::move(onUploaded)](LoadQueue& loads, Milestone step) mutable -> UiTask<void> {
        const auto readiness = co_await prepare(loads, group, -1);
        if (!loads.running()) co_return;
        if (readiness == Readiness::Failed)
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
        auto selection = filterGroupTextures(metadata->group_, spriteFilter);
        const auto& path = metadata->info_.path;
        if (loads.compactBattle() && (TextureGroup::isFightGroup(path) || TextureGroup::isBattleVfxGroup(path)))
            for (auto*& frame : selection)
                if (frame && frame->hasImage) frame = frame->atGameScale();
        if (!spriteFilter)
        {
            for (bool headOnRight : {false, true})
                if (auto* dead = metadata->deadSprite(headOnRight)) selection.push_back(dead);
        }
        co_await loads.loadTextures(step, std::move(selection), policy, whiteMasks);
        if (onUploaded && loads.running())
        {
            co_await flushTo(loads, 0);
            if (loads.running()) onUploaded();
        }
    });
}

UiTask<void> waitForLoading(UiFlow& ui, LoadQueue& loads, std::string message, std::string tip)
{
    if (loads.running())
    {
        PreloadPrompt prompt(std::move(message), loads, ui.location() != nullptr, tip);
        auto display = ui.open(prompt);
        co_await loads.waitFor();
    }
    if (!loads.failedAsset().empty()) co_await showLoadFailure(ui, loads.failedAsset());
}

UiTask<void> finishLoading(UiFlow& ui, LoadQueue& loads, std::string message, std::string tip)
{
    co_await boost::cobalt::join(loads.run(), waitForLoading(ui, loads, std::move(message), std::move(tip)));
}
}
