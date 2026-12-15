#pragma once

#include "MidiSequence.h"
#include "MusicAmbience.h"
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
#else
    explicit Synth(std::span<const uint8_t> sf3, int rate);
#endif
    void start(std::vector<Event> events);
    void render(std::span<float> stereo);

private:
    Synth(tsf* bank, int rate);
    void reset();
    void dispatch(Event e);

    struct Close
    {
        void operator()(tsf* bank) const noexcept;
    };
    std::unique_ptr<tsf, Close> bank_;
    Ambience ambience_;
    std::vector<Event> events_;
    size_t next_{};
    uint64_t frame_{};
};
}
