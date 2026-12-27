#pragma once

#include <algorithm>
#include <array>

namespace KysChess::Swarm
{
// Estimate the radius containing the nearest fighters without sorting the
// simulation or picking winners by spawn order. Only presentation uses it.
class CrowdDetail
{
public:
    explicit CrowdDetail(bool reduced) : limit_(reduced ? 24 : 40), reach_(reduced ? 158.f : MaxRange) {}

    void observe(float distance)
    {
        if (distance < reach_) ++rings_[int(distance / Step)];
    }

    float radius() const
    {
        int remaining = limit_;
        for (int i = 0; i < int(rings_.size()); ++i)
        {
            // A formation can occupy a single exact radius. Keep that band
            // together rather than spending the entire budget on one tie.
            if (rings_[i] > remaining) return float(i * Step);
            remaining -= rings_[i];
        }
        return reach_;
    }

private:
    static constexpr int Step = 16;
    static constexpr int MaxRange = 685;
    int limit_;
    float reach_;
    std::array<int, (MaxRange + Step - 1) / Step> rings_{};
};

// CPU work and presentation intervals are different signals. A VSync wait on a
// healthy 60 Hz screen is not a missed 144 Hz frame. No mode limits the refresh rate.
class FrameBudget
{
public:
    enum class Mode { Automatic, Fast, Detailed };
    static constexpr double Fastest = 1000. / 144;
    static constexpr double WorkFraction = 5.5 / Fastest;

    explicit FrameBudget(double refresh, bool software = false) :
        interval_(1000. / std::clamp(refresh, 60., 144.)), software_(software) {}

    Mode mode() const { return mode_; }
    void cycle()
    {
        mode_ = mode_ == Mode::Automatic ? Mode::Fast : mode_ == Mode::Fast ? Mode::Detailed : Mode::Automatic;
        resetWindow();
        clearTime_ = 0;
    }
    bool reduced() const
    {
        return mode_ == Mode::Fast || (mode_ == Mode::Automatic && (software_ || reduced_));
    }
    bool allowsAcrylic() const { return !software_ && !reduced(); }
    double interval() const { return interval_; }

    // Sample only active gameplay. The frame interval catches GPU pressure even
    // when the graphics driver accepts CPU commands without blocking.
    void record(double workMs, double intervalMs)
    {
        if (mode_ != Mode::Automatic || software_ || workMs <= 0 || intervalMs <= 0 || intervalMs > 100) return;
        if (intervalMs < interval_ * .9)
        {
            fastTime_ += intervalMs;
            ++fastFrames_;
        }
        const bool late = intervalMs > interval_ * 1.35;
        if (late || workMs > interval_ * WorkFraction) ++over_;
        if (late || workMs > interval_ * .5) ++busy_;
        if (++frames_ < Window) return;

        // Some web and mobile drivers report a nominal 60 Hz even at 90 or 120 Hz.
        if (fastFrames_ >= Window * 3/4)
            interval_ = std::max(Fastest, fastTime_ / fastFrames_);
        if (over_ > Window / 20)
        {
            reduced_ = true;
            clearTime_ = 0;
        }
        else if (reduced_)
        {
            // Restore detail only after sustained headroom. Space out rechecks
            // if the GPU can keep up exclusively at the lower resolution.
            clearTime_ = busy_ <= 1 ? clearTime_ + Window * interval_ : 0;
            if (clearTime_ >= retryAfter_)
            {
                reduced_ = false;
                clearTime_ = 0;
                retryAfter_ = std::min(60000., retryAfter_ * 2);
            }
        }
        resetWindow();
    }

private:
    static constexpr int Window = 60;
    double interval_;
    bool software_;
    Mode mode_ = Mode::Automatic;
    bool reduced_{};
    int frames_{}, over_{}, busy_{}, fastFrames_{};
    double fastTime_{}, clearTime_{};
    double retryAfter_ = 6000;

    void resetWindow()
    {
        frames_ = over_ = busy_ = fastFrames_ = 0;
        fastTime_ = 0;
    }
};
} // namespace KysChess::Swarm
