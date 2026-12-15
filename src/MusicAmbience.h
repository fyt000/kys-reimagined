#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

namespace Music
{
// Each synth owns two mono send buses. All delay storage is reserved when the
// producer opens the bank. The SDL callback only sees the resulting stereo mix.
class Ambience
{
public:
    struct Sends
    {
        float reverb{}, chorus{};
    };

    explicit Ambience(int rate) :
        scale_(rate / 22050.0f), slow_(0.29, rate), fast_(0.43, rate),
        chorus_(length(560)), predelay_(length(311)),
        diffusion_{Delay(length(97)), Delay(length(157)), Delay(length(241))},
        highpass_(1.0f - std::pow(0.976f, 1.0f / scale_)),
        damping_(1.0f - std::pow(0.33f, 1.0f / scale_))
    {
        // Coprime delays tuned at the native post-mix rate. Set each loop's
        // feedback for a 60 dB decay over 1.75 seconds before treble damping.
        constexpr int taps[]{641, 719, 857, 947, 1093, 1201, 1361, 1453};
        for (int j = 0; j < 8; ++j)
        {
            const int samples = length(taps[j]);
            lines_[j] = Delay(samples);
            feedback_[j] = std::pow(0.001f, samples / (1.75f * rate));
        }
    }

    // A loop (including a leading GM reset) resets MIDI state, while existing
    // reflections decay into its first notes. A different song starts silent.
    void resetChannels() { channels_.fill({}); }

    void start()
    {
        resetChannels();
        slow_.reset();
        fast_.reset();
        chorus_.clear();
        predelay_.clear();
        for (auto& delay : diffusion_) delay.clear();
        for (auto& delay : lines_) delay.clear();
        lowpass_.fill(0);
        dc_ = 0;
    }

    void control(int channel, int cc, int value)
    {
        // The default SoundFont controller contribution is up to 200 per mille.
        if (cc == 91) channels_[channel].reverb = value * (0.2f / 127);
        if (cc == 93) channels_[channel].chorus = value * (0.2f / 127);
    }

    Sends sends(int channel, float reverb, float chorus) const
    {
        auto midi = channels_[channel];
        return {std::min(1.0f, reverb * 0.001f + midi.reverb),
                std::min(1.0f, chorus * 0.001f + midi.chorus)};
    }

    void mix(std::span<const Sends> input, std::span<float> stereo)
    {
        for (const auto [reverb, chorus] : input)
        {
            // Two independently modulated, interpolated delay taps per side.
            chorus_.write(chorus);
            const float left = tap(321 + 48 * slow_.s) + tap(488 - 39 * fast_.c);
            const float right = tap(347 - 48 * slow_.c) + tap(513 + 39 * fast_.s);
            slow_.step();
            fast_.step();
            stereo[0] += 0.25f * left;
            stereo[1] += 0.25f * right;
            reflect(reverb, stereo[0], stereo[1]);
            stereo = stereo.subspan(2);
        }
    }

private:
    struct Delay
    {
        std::vector<float> data;
        int head{};

        Delay() = default;
        explicit Delay(int frames) : data(frames) {}
        void clear()
        {
            head = 0;
            std::ranges::fill(data, 0.0f);
        }
        float read() const { return data[head]; }
        void write(float x)
        {
            data[head] = x;
            if (++head == static_cast<int>(data.size())) head = 0;
        }
    };

    struct Oscillator
    {
        double s{}, c = 1.0, ds, dc;
        Oscillator(double hz, int rate) :
            ds(std::sin(2 * std::numbers::pi * hz / rate)), dc(std::cos(2 * std::numbers::pi * hz / rate)) {}
        void reset() { s = 0; c = 1; }
        void step()
        {
            const double next = s * dc + c * ds;
            c = c * dc - s * ds;
            s = next;
        }
    };

    int length(int samples) const { return static_cast<int>(std::round(samples * scale_)); }

    float tap(double delay) const
    {
        const float frames = static_cast<float>(delay * scale_);
        const int whole = static_cast<int>(frames);
        int i = chorus_.head - 1 - whole;
        const int size = static_cast<int>(chorus_.data.size());
        if (i < 0) i += size;
        const float a = chorus_.data[i];
        return a + (frames - whole) * (chorus_.data[i ? i - 1 : size - 1] - a);
    }

    void reflect(float x, float& left, float& right)
    {
        // Keep inaudible feedback tails out of denormal arithmetic.
        dc_ += highpass_ * (x - dc_);
        if (std::abs(dc_) < 1e-20f) dc_ = 0;
        float input = predelay_.read();
        predelay_.write(x - dc_);
        for (auto& delay : diffusion_)
        {
            const float out = delay.read() - 0.62f * input;
            const float next = input + 0.62f * out;
            delay.write(std::abs(next) < 1e-20f ? 0.0f : next);
            input = out;
        }

        // Eight damped delay lines with an energy-preserving Hadamard feedback
        // matrix. Different output signs decorrelate the left and right tails.
        constexpr float norm = 0.35355339f; // 1 / sqrt(8)
        auto& t = lowpass_;
        for (int j = 0; j < 8; ++j)
        {
            t[j] += damping_ * (lines_[j].read() - t[j]);
            if (std::abs(t[j]) < 1e-20f) t[j] = 0;
        }
        left += 0.72f * norm * (t[0] + t[1] - t[2] - t[3] + t[4] - t[5] + t[6] - t[7]);
        right += 0.72f * norm * (t[0] - t[1] + t[2] - t[3] - t[4] + t[5] + t[6] - t[7]);
        auto mix = t;
        for (int stride = 1; stride < 8; stride *= 2)
            for (int base = 0; base < 8; base += 2 * stride)
                for (int j = base; j < base + stride; ++j)
                {
                    const float a = mix[j], b = mix[j + stride];
                    mix[j] = a + b;
                    mix[j + stride] = a - b;
                }
        for (int j = 0; j < 8; ++j)
            lines_[j].write(norm * (input + feedback_[j] * mix[j]));
    }

    std::array<Sends, 16> channels_{};
    float scale_;
    Oscillator slow_, fast_;
    Delay chorus_, predelay_;
    std::array<Delay, 3> diffusion_;
    std::array<Delay, 8> lines_;
    std::array<float, 8> lowpass_{}, feedback_{};
    float highpass_, damping_, dc_{};
};
}
