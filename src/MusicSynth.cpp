#include "MusicSynth.h"

#include <algorithm>
#include <cassert>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>
#else
#include <SDL3/SDL_iostream.h>
#endif

// https://github.com/schellingb/TinySoundFont/tree/a3621a19c6504885cd9583e6e26c35bc954fc8ec
#define TSF_NO_STDIO
#define TSF_IMPLEMENTATION
#include "../others/tsf.h"

namespace Music
{
#ifndef __EMSCRIPTEN__
// SDL handles UTF-8 filenames and streams the large native bank without a second full copy.
static tsf* loadBank(const char* path)
{
    std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> file(SDL_IOFromFile(path, "rb"), SDL_CloseIO);
    if (!file) return nullptr;
    tsf_stream stream{
        file.get(),
        [](void* io, void* dest, unsigned size) {
            return static_cast<int>(SDL_ReadIO(static_cast<SDL_IOStream*>(io), dest, size));
        },
        [](void* io, unsigned count) {
            return static_cast<int>(SDL_SeekIO(static_cast<SDL_IOStream*>(io), count, SDL_IO_SEEK_CUR) >= 0);
        }
    };
    return tsf_load(&stream);
}

Synth::Synth(const char* path, int rate) : Synth(loadBank(path), rate) {}
#else
Synth::Synth(std::span<const uint8_t> sf3, int rate) :
    Synth(tsf_load_memory(sf3.data(), static_cast<int>(sf3.size())), rate) {}
#endif

Synth::Synth(tsf* bank, int rate) : bank_(bank)
{
    if (!bank_) throw std::runtime_error("Cannot open music bank");
    if (!tsf_set_max_voices(bank, 256)) throw std::bad_alloc();
    tsf_set_output(bank, TSF_STEREO_INTERLEAVED, rate, -15.0f);
}

void Synth::Close::operator()(tsf* bank) const noexcept
{
    tsf_close(bank);
}

void Synth::start(std::vector<Event> events)
{
    events_ = std::move(events);
    frame_ = next_ = 0;
    reset();
}

void Synth::reset()
{
    // Reset also releases dangling voices and clears sustain, bend, RPN and bank state.
    tsf_reset(bank_.get());
    if (!tsf_channel_set_bank(bank_.get(), 15, 0)) throw std::bad_alloc();
    for (int channel = 0; channel < 16; ++channel)
        tsf_channel_set_presetnumber(bank_.get(), channel, 0, channel == 9);
}

// Scores 60 and 62 hold the pedal for hundreds of notes. TSF's public pedal
// control releases every key. Only release the previous layers of this key.
static void releaseRestruckKey(tsf* bank, int channel, int key)
{
    if (!bank->channels->channels[channel].sustain) return;
    for (auto& voice : std::span(bank->voices, bank->voiceNum))
    {
        if (voice.playingPreset >= 0 && voice.playingChannel == channel && voice.playingKey == key &&
            voice.heldSustain && voice.ampenv.segment < TSF_SEGMENT_RELEASE)
            tsf_voice_end(bank, &voice);
    }
}

void Synth::dispatch(Event e)
{
    const int channel = e.status & 15;
    auto* bank = bank_.get();
    switch (e.status & 0xf0)
    {
    case 0x80: tsf_channel_note_off(bank, channel, e.first); break;
    case 0x90:
        if (e.second) releaseRestruckKey(bank, channel, e.first);
        tsf_channel_note_on(bank, channel, e.first, e.second / 127.0f);
        break;
    case 0xb0:
        tsf_channel_midi_control(bank, channel, e.first, e.second);
        if (e.first == 121) // TSF leaves pedal and pitch wheel untouched on Reset All Controllers.
        {
            tsf_channel_set_sustain(bank, channel, 0);
            tsf_channel_set_pitchwheel(bank, channel, 8192);
        }
        break;
    case 0xc0: tsf_channel_set_presetnumber(bank, channel, e.first, channel == 9); break;
    case 0xe0: tsf_channel_set_pitchwheel(bank, channel, e.first | (e.second << 7)); break;
    case 0xf0: reset(); break;
    }
}

void Synth::render(std::span<float> stereo)
{
    assert(stereo.size() % 2 == 0);
    while (!stereo.empty())
    {
        const auto& e = events_[next_];
        if (frame_ == e.frame)
        {
            if (!e.status)
            {
                frame_ = next_ = 0;
                reset();
            }
            else
            {
                dispatch(e);
                ++next_;
            }
            continue;
        }
        const auto count = static_cast<int>(std::min<uint64_t>(stereo.size() / 2, e.frame - frame_));
        tsf_render_float(bank_.get(), stereo.data(), count, 0);
        frame_ += count;
        stereo = stereo.subspan(2 * count);
    }
}
}
