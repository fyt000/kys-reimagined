#include "MusicQueue.h"
#include "MusicSynth.h"

#include <emscripten.h>
#include <memory>

namespace
{
std::unique_ptr<Music::Synth> synth;
Music::Queue::Pcm block;
}

extern "C" EMSCRIPTEN_KEEPALIVE int prepare(const uint8_t* bank, int size, const uint8_t* midi, int length, int rate)
{
    try
    {
        synth = std::make_unique<Music::Synth>(std::span(bank, size), rate);
        synth->start(Music::sequence(std::span(midi, length), rate));
        return sizeof(block);
    }
    catch (const std::exception&)
    {
        return 0;
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE float* render()
{
    synth->render(block.data(), Music::Queue::frames);
    return block.data();
}
