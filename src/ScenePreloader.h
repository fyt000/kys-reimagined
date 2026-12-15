#ifndef KYS_SRC_SCENE_PRELOADER_H
#define KYS_SRC_SCENE_PRELOADER_H

#include "UiFlow.h"
#include "UiScreen.h"

#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct TextureWarpper;

namespace ScenePreloader
{

// A newer screen supersedes earlier download hints. Actual loads still own
// readiness and publication of each asset.
class AssetPrefetch
{
public:
    AssetPrefetch(const AssetPrefetch&) = delete;
    AssetPrefetch& operator=(const AssetPrefetch&) = delete;

#ifdef __EMSCRIPTEN__
    AssetPrefetch();
    ~AssetPrefetch();
    void file(const std::string& fullPath) const;
    void texture(const std::string& group, int id = -1) const;
    void confirm() const;

private:
    int id_{};
#else
    AssetPrefetch() = default;
    void file(const std::string&) const {}
    void texture(const std::string&, int = -1) const {}
    void confirm() const {}
#endif
};

enum class LoadState { Advanced, Waiting, Failed };

enum class LoadPolicy
{
    Required,       // Missing asset/empty group or download/upload failure fails the step.
    AllowMissing,   // Sparse missing entries skip cleanly; download/upload failure fails the step.
    Optional,       // Missing entries and download/upload failures complete cleanly.
};

struct LoadProgress
{
    std::size_t completed{ };
    std::size_t total = 1;
    LoadState state = LoadState::Advanced;
    std::string failedAsset;

    double fraction() const
    {
        assert(completed <= total);
        return total == 0 ? 1.0 : static_cast<double>(completed) / total;
    }
};

// Each stage keeps a fixed weight and updates per texture within a group; querying progress does not trigger asset I/O.
class LoadQueue
{
public:
    void addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy = LoadPolicy::AllowMissing);
    void addTextureGroup(const std::string& label, const std::string& group, LoadPolicy policy = LoadPolicy::AllowMissing,
        std::set<int> whiteMasks = {}, std::optional<std::set<int>> spriteFilter = std::nullopt);

    using Milestone = std::size_t;

    void add(std::string label, std::function<LoadProgress()> advance, LoadProgress progress = {})
    {
        steps_.push_back({std::move(label), std::move(advance), progress});
        skipCompleted();
    }

    // Publishing is an ordered step. Later uploads cannot undo a reached milestone.
    Milestone flushAtlas();
    Milestone end() const { return steps_.size(); }
    bool reached(Milestone goal) const { return index_ >= goal; }
    bool complete() const { return reached(end()); }
    bool running() const { return !complete() && failedAsset_.empty(); }
    const std::string& failedAsset() const { return failedAsset_; }

    LoadState fail(std::string asset)
    {
        assert(!asset.empty());
        failedAsset_ = std::move(asset);
        return LoadState::Failed;
    }

    LoadState advance()
    {
        assert(!complete());
        if (!failedAsset_.empty()) return LoadState::Failed;
        auto& step = steps_[index_];
        auto progress = step.advance();
        if (progress.state == LoadState::Failed) return fail(std::move(progress.failedAsset));
        if (progress.state == LoadState::Waiting) return LoadState::Waiting;
        assert(progress.fraction() >= step.progress.fraction());
        step.progress = std::move(progress);
        skipCompleted();
        return LoadState::Advanced;
    }

    const std::string& currentLabel() const
    {
        assert(!complete());
        return steps_[index_].label;
    }

    double fraction(Milestone first, Milestone goal) const
    {
        assert(first <= goal && goal <= end());
        if (reached(goal)) return 1.0;
        double completed{};
        for (auto i = first; i < goal; ++i) completed += steps_[i].progress.fraction();
        return completed / (goal - first);
    }

    double fraction() const { return fraction(0, end()); }

private:
    struct Step
    {
        std::string label;
        std::function<LoadProgress()> advance;
        LoadProgress progress;
    };

    std::vector<Step> steps_;
    Milestone index_{};
    std::string failedAsset_;

    void skipCompleted()
    {
        while (!complete() && steps_[index_].progress.completed == steps_[index_].progress.total)
        {
            steps_[index_].advance = {};
            ++index_;
        }
    }
};

struct TextureLoadBatch
{
    explicit TextureLoadBatch(std::vector<TextureWarpper*> textures, const std::set<int>& whiteMasks = {});
    LoadProgress progress() const;
    LoadProgress advance(LoadPolicy policy);

private:
    LoadProgress failCurrent(LoadPolicy policy);
    LoadProgress advanceAnimation(LoadPolicy policy);
    struct ParallelDecodeState;
    std::vector<TextureWarpper*> pending_;
    std::set<int> whiteMasks_;
    std::size_t total_{ };
    std::size_t index_{ };
    std::shared_ptr<ParallelDecodeState> parallel_;
};

// Advance the preload queue within the per-frame budget, yielding immediately when user input arrives.
void advanceForFrame(LoadQueue& loads);
[[nodiscard]] UiTask<void> warmUp(UiFlow& ui, LoadQueue& loads);
[[nodiscard]] UiTask<void> showLoadFailure(UiFlow& ui, const std::string& asset);

[[nodiscard]] UiTask<void> finishLoading(UiFlow& ui, LoadQueue& loads, std::string message);

class PreloadPrompt : public UiScreen<bool>
{
public:
    explicit PreloadPrompt(std::string message, const LoadQueue* loads = nullptr);
    ~PreloadPrompt() override;
    void draw() override;

private:
    std::string message_;
    const LoadQueue* loads_{ };
    std::string background_;
};

// The loading prompt lifetime is owned by a caller local variable; data operations run sequentially.
class Loading
{
public:
    Loading(UiFlow& ui, std::string message);
    Loading(const Loading&) = delete;
    Loading& operator=(const Loading&) = delete;

    UiTask<void> presented()
    {
        return presentation_.presented();
    }

private:
    PreloadPrompt prompt_;
    UiPresentation presentation_;
};

}    //namespace ScenePreloader

#endif // KYS_SRC_SCENE_PRELOADER_H
