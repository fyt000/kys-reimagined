#ifndef KYS_SRC_SCENE_PRELOADER_H
#define KYS_SRC_SCENE_PRELOADER_H

#include "UiFlow.h"
#include "UiScreen.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

struct TextureWarpper;
struct TextureGroup;
enum class BattleAudio;

namespace ScenePreloader
{

inline constexpr int LoadingGraceFrames = 5;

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
    enum class Priority { Foreground, Background, Draining };
    LoadQueue() = default;
    explicit LoadQueue(Priority priority) : priority_(priority) {}

    // Small-scale combat views can share source archives with full-size battles.
    void useCompactBattleArt() { compactBattle_ = true; }
    bool compactBattle() const { return compactBattle_; }

    // A foreground queue will take over validation and publication. Finish
    // submitted decodes, but don't start another download or batch.
    void drain()
    {
        assert(priority_ == Priority::Background);
        priority_ = Priority::Draining;
        changed_.notify();
    }
    using Milestone = std::size_t;
    using Work = std::function<UiTask<void>(LoadQueue&)>;

    using IndependentWork = std::function<UiTask<void>(LoadQueue&, Milestone)>;

    void add(std::string label, Work work, double credit = 0.0)
    {
        append({std::move(label), std::move(work), credit});
    }

    // Only adjacent independent steps may overlap. Every ordinary step,
    // including atlas publication and scene discovery, is a barrier.
    void addIndependent(std::string label, IndependentWork work, double credit = 0.0)
    {
        append({std::move(label), std::move(work), credit});
    }

    void addFiles(const std::string& label, const std::vector<std::string>& files);
    void addBattleAudio(const std::string& label, BattleAudio kind, int id);
    void addTexture(const std::string& label, const std::string& group, int id, LoadPolicy policy = LoadPolicy::AllowMissing);
    void addTextureGroup(const std::string& label, const std::string& group, LoadPolicy policy = LoadPolicy::AllowMissing,
        std::set<int> whiteMasks = {}, std::optional<std::set<int>> spriteFilter = std::nullopt,
        std::function<std::set<int>(TextureGroup*)> select = {}, std::function<void()> onUploaded = {});
    Milestone flushAtlas();

    Milestone end() const { return steps_.size(); }
    bool reached(Milestone goal) const { return index_ >= goal; }
    bool complete() const { return reached(end()); }
    bool running() const { return !complete() && failedAsset_.empty() && priority_ != Priority::Draining; }
    const std::string& failedAsset() const { return failedAsset_; }
    const std::string& currentLabel() const
    {
        assert(!complete());
        return steps_[index_].label;
    }

    void fail(std::string asset)
    {
        assert(!asset.empty());
        if (!failedAsset_.empty()) return;
        failedAsset_ = std::move(asset);
        changed_.notify();
    }

    void report(std::size_t completed, std::size_t total)
    {
        report(index_, completed, total);
    }

    void report(Milestone step, std::size_t completed, std::size_t total)
    {
        assert(completed <= total);
        auto& credit = steps_[step].credit;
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
        const auto first = index_;
        if (auto* ordered = std::get_if<Work>(&steps_[first].work))
        {
            // Discovery may grow steps_ while the callable is suspended.
            auto work = std::move(*ordered);
            co_await work(*this);
            finish(first);
            co_return;
        }

        auto last = first;
        while (last < end() && !std::holds_alternative<Work>(steps_[last].work)) ++last;
        auto loadStep = [this, first](std::size_t offset) -> UiTask<void> {
            const auto step = first + offset;
            if (auto* task = std::get_if<IndependentWork>(&steps_[step].work))
            {
                auto work = std::move(*task);
                co_await work(*this, step);
                finish(step);
            }
        };
        // A sibling can be parked on a download or a decode slot indefinitely.
        // Cancel the entire batch on failure, including nested frame loads.
        auto waitForFailure = [this]() -> UiTask<void> {
            while (failedAsset_.empty()) co_await changed_.wait();
        };
        co_await boost::cobalt::left_race(forEach(last - first, 4, loadStep), waitForFailure());
    }

    // These coroutines share the UI executor. Each takes the next index as
    // soon as its own result has been consumed, regardless of submission order.
    template<class Action>
    UiTask<void> forEach(std::size_t count, std::size_t limit, Action action)
    {
        std::size_t next{};
        auto consume = [&]() -> UiTask<void> {
            while (next < count && running()) co_await action(next++);
        };
        const auto lanes = std::min(count, limit);
        if (lanes <= 1)
        {
            co_await consume();
            co_return;
        }
        std::vector<UiTask<void>> tasks;
        tasks.reserve(lanes);
        for (std::size_t i = 0; i < lanes; ++i) tasks.push_back(consume());
        co_await boost::cobalt::join(std::move(tasks));
    }

    [[nodiscard]] UiTask<void> run();
    [[nodiscard]] UiTask<void> checkpoint() const;

private:
    struct Step
    {
        std::string label;
        std::variant<std::monostate, Work, IndependentWork> work;
        double credit;
    };

    std::vector<Step> steps_;
    bool compactBattle_{};
    Priority priority_{Priority::Foreground};
    Milestone index_{};
    std::string failedAsset_;
    UiSignal changed_;

    void append(Step step)
    {
        if (step.credit == 1.0) step.work = std::monostate{};
        steps_.push_back(std::move(step));
        advance();
    }

    void finish(Milestone step)
    {
        if (!running()) return;
        steps_[step].credit = 1.0;
        steps_[step].work = std::monostate{};
        advance();
    }

    void advance()
    {
        const auto first = index_;
        while (!complete() && std::holds_alternative<std::monostate>(steps_[index_].work)) ++index_;
        if (index_ != first) changed_.notify();
    }

    [[nodiscard]] UiTask<void> loadTextures(Milestone step, std::vector<TextureWarpper*> textures,
        LoadPolicy policy, const std::set<int>& whiteMasks);
};

[[nodiscard]] UiTask<void> showLoadFailure(UiFlow& ui, const std::string& asset);
[[nodiscard]] UiTask<void> waitForLoading(UiFlow& ui, LoadQueue& loads, std::string message, std::string tip = {});
[[nodiscard]] UiTask<void> finishLoading(UiFlow& ui, LoadQueue& loads, std::string message, std::string tip = {});

}    //namespace ScenePreloader

#endif // KYS_SRC_SCENE_PRELOADER_H
