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
struct TextureGroup;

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

enum class LoadPolicy
{
    Required,       // Missing asset/empty group or download/upload failure fails the step.
    AllowMissing,   // Sparse missing entries skip cleanly; download/upload failure fails the step.
    Optional,       // Missing entries and download/upload failures complete cleanly.
};

// A queue owns the ordered work and progress. Views can await any published
// milestone without owning, cancelling or restarting the producer.
class LoadQueue
{
public:
    using Milestone = std::size_t;
    using Work = std::function<UiTask<void>(LoadQueue&)>;

    void add(std::string label, Work work, double credit = 0.0)
    {
        const bool wasComplete = complete();
        steps_.push_back({std::move(label), std::move(work), credit});
        if (wasComplete) skipCached();
    }

    void addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy = LoadPolicy::AllowMissing);
    void addTextureGroup(const std::string& label, const std::string& group, LoadPolicy policy = LoadPolicy::AllowMissing,
        std::set<int> whiteMasks = {}, std::optional<std::set<int>> spriteFilter = std::nullopt,
        std::function<std::set<int>(TextureGroup*)> select = {});
    Milestone flushAtlas();

    Milestone end() const { return steps_.size(); }
    bool reached(Milestone goal) const { return index_ >= goal; }
    bool complete() const { return reached(end()); }
    bool running() const { return !complete() && failedAsset_.empty(); }
    const std::string& failedAsset() const { return failedAsset_; }
    const std::string& currentLabel() const
    {
        assert(!complete());
        return steps_[index_].label;
    }

    void fail(std::string asset)
    {
        assert(!asset.empty());
        failedAsset_ = std::move(asset);
        changed_.notify();
    }

    void report(std::size_t completed, std::size_t total)
    {
        assert(completed <= total);
        auto& credit = steps_[index_].credit;
        const double fraction = total ? static_cast<double>(completed) / total : 1.0;
        assert(fraction >= credit);
        credit = fraction;
    }

    double fraction(Milestone first, Milestone goal) const
    {
        assert(first <= goal && goal <= end());
        if (reached(goal)) return 1.0;
        double completed{};
        for (auto i = first; i < goal; ++i) completed += steps_[i].credit;
        return completed / (goal - first);
    }

    double fraction() const { return fraction(0, end()); }

    // Without a fixed milestone, include work discovered by running steps.
    [[nodiscard]] UiTask<void> waitFor(std::optional<Milestone> goal = std::nullopt)
    {
        while (running() && (!goal || !reached(*goal))) co_await changed_.wait();
    }

    [[nodiscard]] UiTask<void> runNext()
    {
        assert(running());
        // Own the callable in this coroutine frame. Discovery can grow steps_
        // while its lambda is suspended and still using its captures.
        auto work = std::move(steps_[index_].work);
        co_await work(*this);
        if (!failedAsset_.empty()) co_return;
        steps_[index_].credit = 1.0;
        skipCached();
        changed_.notify();
    }

    [[nodiscard]] UiTask<void> run();
    [[nodiscard]] static UiTask<void> checkpoint();

private:
    struct Step
    {
        std::string label;
        Work work;
        double credit;
    };

    std::vector<Step> steps_;
    Milestone index_{};
    std::string failedAsset_;
    UiSignal changed_;

    void skipCached()
    {
        while (!complete() && steps_[index_].credit == 1.0)
        {
            steps_[index_].work = {};
            ++index_;
        }
    }

    [[nodiscard]] UiTask<void> loadTextures(std::vector<TextureWarpper*> textures, LoadPolicy policy,
        const std::set<int>& whiteMasks);
};

[[nodiscard]] UiTask<void> showLoadFailure(UiFlow& ui, const std::string& asset);
[[nodiscard]] UiTask<void> waitForLoading(UiFlow& ui, LoadQueue& loads, std::string message);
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
