#pragma once

#include "MidiSequence.h"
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
    ~Synth();
    Synth(const Synth&) = delete;
    Synth& operator=(const Synth&) = delete;

    void start(std::vector<Event> events);
    void render(float* stereo, int frames);

private:
    Synth(tsf* bank, int rate);
    void reset();
    void dispatch(Event e);

    tsf* bank_;
    std::vector<Event> events_;
    size_t next_{};
    uint64_t frame_{};
};
}
