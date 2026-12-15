#include "MusicSynth.h"

#include <algorithm>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include <stb_vorbis.c>
#define TSF_NO_STDIO
#endif

// https://github.com/schellingb/TinySoundFont/tree/a3621a19c6504885cd9583e6e26c35bc954fc8ec
#define TSF_IMPLEMENTATION
#include "../others/tsf.h"

namespace Music
{
#ifndef __EMSCRIPTEN__
Synth::Synth(const char* path, int rate) : Synth(tsf_load_filename(path), rate) {}
#else
Synth::Synth(std::span<const uint8_t> sf3, int rate) :
    Synth(tsf_load_memory(sf3.data(), static_cast<int>(sf3.size())), rate) {}
#endif

Synth::Synth(tsf* bank, int rate) : bank_(bank)
{
    if (!bank_) throw std::runtime_error("Cannot open music bank");
    if (!tsf_set_max_voices(bank_, 256))
    {
        tsf_close(bank_);
        throw std::bad_alloc();
    }
    tsf_set_output(bank_, TSF_STEREO_INTERLEAVED, rate, -15.0f);
}

Synth::~Synth()
{
    tsf_close(bank_);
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
    tsf_reset(bank_);
    if (!tsf_channel_set_bank(bank_, 15, 0)) throw std::bad_alloc();
    for (int channel = 0; channel < 16; ++channel)
        tsf_channel_set_presetnumber(bank_, channel, 0, channel == 9);
}

void Synth::dispatch(Event e)
{
    const int channel = e.status & 15;
    switch (e.status & 0xf0)
    {
    case 0x80: tsf_channel_note_off(bank_, channel, e.first); break;
    case 0x90:
        // Tracks 60 and 62 keep the pedal down for hundreds of notes. A
        // restruck piano key releases its previous sustained layers, so TSF
        // can recycle their tails instead of dropping incoming notes.
        if (e.second && bank_->channels->channels[channel].sustain)
        {
            for (int i = 0; i < bank_->voiceNum; ++i)
            {
                auto& v = bank_->voices[i];
                if (v.playingPreset >= 0 && v.playingChannel == channel && v.playingKey == e.first &&
                    v.heldSustain && v.ampenv.segment < TSF_SEGMENT_RELEASE)
                    tsf_voice_end(bank_, &v);
            }
        }
        tsf_channel_note_on(bank_, channel, e.first, e.second / 127.0f);
        break;
    case 0xb0: tsf_channel_midi_control(bank_, channel, e.first, e.second); break;
    case 0xc0: tsf_channel_set_presetnumber(bank_, channel, e.first, channel == 9); break;
    case 0xe0: tsf_channel_set_pitchwheel(bank_, channel, e.first | (e.second << 7)); break;
    case 0xf0: reset(); break;
    }
}

void Synth::render(float* stereo, int frames)
{
    while (frames)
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
        const auto count = static_cast<int>(std::min<uint64_t>(frames, e.frame - frame_));
        tsf_render_float(bank_, stereo, count, 0);
        frame_ += count;
        frames -= count;
        stereo += 2 * count;
    }
}
}
