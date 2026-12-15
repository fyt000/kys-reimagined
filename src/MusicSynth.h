#pragma once

#include "MidiSequence.h"
#include "MusicAmbience.h"
#include <array>
#include <memory>

struct tsf;

namespace Music
{
// Owned exclusively by the producer. The SDL callback only sees rendered PCM.
class Synth
{
public:
#ifndef __EMSCRIPTEN__
    explicit Synth(const char* path, int rate);
#endif
    explicit Synth(std::span<const uint8_t> soundFont, int rate);
    void start(std::vector<Event> events);
    void render(std::span<float> stereo);

private:
    Synth(tsf* bank, int rate);
    void reset();
    void dispatch(Event e);
    void renderVoices(std::span<float> stereo);

    struct Vibrato
    {
        uint8_t pressure{}, wheel{};

        float cents() const
        {
            // Half the SF2 default depth for each controller. A seven-bit
            // positive unipolar source ranges from 0 to 127/128.
            constexpr float depth = 25.0f;
            return (pressure + wheel) * (depth / 128);
        }
    };

    struct Close
    {
        void operator()(tsf* bank) const noexcept;
    };
    std::unique_ptr<tsf, Close> bank_;
    Ambience ambience_;
    std::array<Vibrato, 16> vibrato_{};
    std::vector<Event> events_;
    size_t next_{};
    uint64_t frame_{};
};
}
