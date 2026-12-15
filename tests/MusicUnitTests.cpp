#include "MidiSequence.h"
#include "MusicAmbience.h"
#include "MusicQueue.h"
#include "MusicSynth.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace
{
using Bytes = std::vector<uint8_t>;

Bytes midi(std::initializer_list<Bytes> tracks)
{
    Bytes file{'M','T','h','d', 0,0,0,6, 0,uint8_t(tracks.size() > 1), 0,uint8_t(tracks.size()), 0,96};
    for (const auto& track : tracks)
    {
        file.insert(file.end(), {'M','T','r','k', 0,0,0,uint8_t(track.size())});
        file.insert(file.end(), track.begin(), track.end());
    }
    return file;
}

Bytes words(std::initializer_list<int> values)
{
    Bytes bytes;
    for (int v : values)
    {
        bytes.push_back(uint8_t(v));
        bytes.push_back(uint8_t(v >> 8));
    }
    return bytes;
}

void chunk(Bytes& parent, std::string_view tag, const Bytes& body)
{
    parent.insert(parent.end(), tag.begin(), tag.end());
    for (int shift = 0; shift < 32; shift += 8) parent.push_back(uint8_t(body.size() >> shift));
    parent.insert(parent.end(), body.begin(), body.end());
}

// One looping sawtooth, one instrument with global and local zones, one preset.
// The real loader and voice renderer run without any installed bank or audio device.
Bytes soundFont(int vibrato = 0, int resonance = 0, Bytes global = {}, Bytes local = {}, int filterLfo = 0)
{
    Bytes samples;
    for (int i = 0; i < 64; ++i)
    {
        samples.push_back(0);
        samples.push_back(uint8_t(2 * i - 64));
    }
    samples.resize(samples.size() + 92);
    Bytes sdta{'s','d','t','a'};
    chunk(sdta, "smpl", samples);

    Bytes pdta{'p','d','t','a'};
    Bytes presets(76), instruments(44), headers(92);
    presets[38 + 24] = 1;
    instruments[22 + 20] = 2;
    const auto sample = words({0,0, 64,0, 0,0, 64,0, 22050,0, 60,0,1});
    std::ranges::copy(sample, headers.begin() + 20);
    chunk(pdta, "phdr", presets);
    chunk(pdta, "pbag", words({0,0, 1,0}));
    chunk(pdta, "pmod", Bytes(10));
    chunk(pdta, "pgen", words({41,0, 0,0}));
    chunk(pdta, "inst", instruments);
    const int globals = int(global.size() / 10);
    global.insert(global.end(), local.begin(), local.end());
    chunk(pdta, "ibag", words({0,0, 4,globals, 6,int(global.size() / 10)}));
    global.resize(global.size() + 10);
    chunk(pdta, "imod", global);
    chunk(pdta, "igen", words({6,vibrato, 8,9700, 9,resonance, 10,filterLfo, 54,1, 53,0, 0,0}));
    chunk(pdta, "shdr", headers);

    Bytes body{'s','f','b','k'}, result;
    chunk(body, "LIST", sdta);
    chunk(body, "LIST", pdta);
    chunk(result, "RIFF", body);
    return result;
}

std::vector<float> play(Music::Synth& synth, std::vector<Music::Event> events, int extraFrames = 0)
{
    constexpr int frames = 2048;
    events.push_back({frames});
    synth.start(std::move(events));
    std::vector<float> output(2 * (frames + extraFrames));
    synth.render(output);
    return output;
}

void push(Music::Queue& queue, float value)
{
    auto* block = queue.reserve();
    REQUIRE(block);
    block->fill(value);
    queue.publish(queue.request());
}
}

TEST_CASE("MIDI merges tempo tracks, preserves order and loops at the last end marker", "[music]")
{
    auto events = Music::sequence(midi({
        {96,0xff,0x51,3,0x0f,0x42,0x40, 0x81,0x40,0xff,0x2f,0},
        {0,0xc9,8, 0,0x99,26,120, 96,26,0, 48,0xe3,1,66, 48,0xff,0x2f,0}
    }), 44100);
    REQUIRE(events.size() == 5);
    CHECK(events[0].status == 0xc9);
    CHECK(events[1].status == 0x99);
    CHECK(events[1].first == 26);
    CHECK(events[2].frame == 22050);
    CHECK(events[2].status == 0x99);
    CHECK(events[2].second == 0);
    CHECK(events[3].frame == 44100);
    CHECK(events[3].status == 0xe3);
    CHECK((events[3].first | (events[3].second << 7)) == 8449);
    CHECK(events.back().status == 0);
    CHECK(events.back().frame == 110250);
}

TEST_CASE("GM reset, clipped parameters, sustain and pressure retain their timing", "[music]")
{
    auto events = Music::sequence(midi({
        {0,0xf0,5,126,127,9,1,247, 0,0xb5,64,255, 1,0xd5,23, 1,0x95,60,234, 94,0xff,47,0}
    }), 22050);
    REQUIRE(events.size() == 5);
    CHECK(events[0].status == 0xf0);
    CHECK(events[1].first == 64);
    CHECK(events[1].second == 127);
    CHECK(events[2].status == 0xd5);
    CHECK(events[3].frame == 230);
    CHECK(events[3].second == 127);
    CHECK(events[4].frame == 11025);
}

TEST_CASE("Truncated or zero duration MIDI cannot spin the renderer", "[music]")
{
    for (const auto& track : std::vector<Bytes>{
        {0}, {0,0x90,60}, {0,60,70}, {0x80,0x80,0x80,0x80}, {0,0x90,60,70, 0,0xff,47,0}})
    {
        CHECK_THROWS_AS(Music::sequence(midi({track}), 22050), std::runtime_error);
    }
}

TEST_CASE("Pressure and wheel add half-depth vibrato to the instrument on their own channel", "[music]")
{
    Music::Synth synth(soundFont(5), 22050), reference(soundFont(30), 22050);
    constexpr Music::Event note{0, 0x92, 60, 95}, pressure{0, 0xd2, 64}, wheel{0, 0xb2, 1, 64};
    const auto plain = play(synth, {note});
    const auto both = play(synth, {pressure, wheel, note});
    CHECK(both != plain);
    CHECK(both == play(reference, {note}));
    CHECK(play(synth, {pressure, note}) == play(synth, {wheel, note}));
    CHECK(play(synth, {{0, 0xd3, 64}, {0, 0xb3, 1, 64}, note}) == plain);
    CHECK(play(synth, {pressure, wheel, {0, 0xb2, 121}, note}) == plain);
    CHECK(play(synth, {pressure, wheel, {0, 0xf0}, note}) == plain);
    CHECK(play(synth, {pressure, wheel, {0, 0xb3, 121}, note}) == both);
    CHECK(play(synth, {pressure, wheel, {0, 0xe2, 0, 96}, note}) == play(reference, {{0, 0xe2, 0, 96}, note}));
}

TEST_CASE("A held note keeps its oscillator phase before pressure arrives", "[music]")
{
    Music::Synth synth(soundFont(), 22050);
    constexpr Music::Event note{0, 0x90, 60, 95};
    const auto plain = play(synth, {note});
    const auto late = play(synth, {note, {512, 0xd0, 114}});
    CHECK(std::equal(plain.begin(), plain.begin() + 1024, late.begin()));
    // An oscillator starting at zero at frame 512 would leave this first block unchanged.
    CHECK_FALSE(std::equal(plain.begin() + 1024, plain.begin() + 1152, late.begin() + 1024));
    CHECK(late == play(synth, {note, {512, 0xb0, 1, 114}}));
    CHECK(plain == play(synth, {note}));
    const auto looping = play(synth, {note, {512, 0xd0, 114}, {1024, 0x80, 60}}, 512);
    CHECK(std::equal(plain.begin(), plain.begin() + 1024, looping.begin() + 4096));
}

TEST_CASE("Instrument velocity filters inherit, override and clamp independently per note", "[music]")
{
    const auto cutoff = words({0x0502, 8, -1000, 0, 0});
    const auto resonance = words({0x0402, 9, -470, 0x0d02, 0});
    Music::Synth plain(soundFont(), 22050), filtered(soundFont(0, 0, cutoff), 22050);
    Music::Synth disabled(soundFont(0, 0, cutoff, words({0x0502, 8, 0, 0, 0})), 22050);
    Music::Synth other(soundFont(0, 0, {}, words({0x0502, 8, -1000, 0, 2})), 22050);
    Music::Synth resonant(soundFont(0, 20), 22050), gated(soundFont(0, 20, {}, resonance), 22050);
    constexpr Music::Event soft{0, 0x90, 60, 63}, loud{0, 0x90, 60, 127}, edge{0, 0x90, 60, 64};
    const auto quiet = play(filtered, {soft});
    auto expected = play(plain, {loud});
    CHECK(quiet != play(plain, {soft}));
    CHECK(play(filtered, {loud}) == expected);
    std::ranges::transform(quiet, expected, expected.begin(), std::plus{});
    CHECK(play(filtered, {soft, loud}) == expected);
    CHECK(play(disabled, {soft}) == play(plain, {soft}));
    CHECK(play(other, {soft}) == play(plain, {soft}));
    CHECK(play(gated, {soft}) == play(plain, {soft}));
    CHECK(play(gated, {edge}) == play(resonant, {edge}));
    CHECK(play(gated, {soft}) != play(resonant, {soft}));

    SECTION("A moving cutoff retains the per-voice velocity offset")
    {
        Music::Synth moving(soundFont(0, 0, {}, {}, 1200), 22050);
        Music::Synth layered(soundFont(0, 0, cutoff, {}, 1200), 22050);
        CHECK(play(layered, {soft}) != quiet);
        CHECK(play(layered, {soft}) != play(moving, {soft}));
        CHECK(play(layered, {loud}) == play(moving, {loud}));
    }
}

TEST_CASE("SoundFont sends combine zone and channel amounts without leaking between parts", "[music]")
{
    Music::Ambience room(22050);
    room.control(2, 91, 127);
    room.control(5, 93, 127);
    const auto strings = room.sends(2, 130, 25);
    const auto winds = room.sends(5, 0, 850);
    CHECK(std::abs(strings.reverb - 0.33f) < 1e-6f);
    CHECK(std::abs(strings.chorus - 0.025f) < 1e-6f);
    CHECK(winds.reverb == 0);
    CHECK(winds.chorus == 1);
    room.control(2, 91, 0);
    CHECK(room.sends(2, 0, 0).reverb == 0);
    room.resetChannels();
    CHECK(room.sends(5, 0, 0).chorus == 0);
}

TEST_CASE("Music reflections survive loop boundaries and stop on a song switch", "[music]")
{
    Music::Ambience room(22050);
    std::array<Music::Ambience::Sends, 512> send{};
    std::array<float, 1024> stereo{};
    send.front().reverb = 1;
    room.mix(send, stereo);
    CHECK(std::ranges::all_of(stereo, [](float x) { return x == 0; }));
    room.resetChannels();
    send.front() = {};
    room.mix(send, stereo);
    CHECK(std::ranges::any_of(stereo, [](float x) { return std::abs(x) > 1e-4f; }));
    room.start();
    stereo.fill(0.25f);
    for (int i = 0; i < 6; ++i) room.mix(send, stereo);
    CHECK(std::ranges::all_of(stereo, [](float x) { return x == 0.25f; }));
}

TEST_CASE("Chorus taps use the synth rate and survive splitting a render block", "[music]")
{
    for (int rate : {22050, 44100})
    {
        Music::Ambience whole(rate), split(rate);
        std::array<Music::Ambience::Sends, 2048> send{};
        std::array<float, 4096> reference{}, result{};
        send.front().chorus = 1;
        whole.mix(send, reference);
        split.mix(std::span(send).first(97), std::span(result).first(194));
        split.mix(std::span(send).subspan(97), std::span(result).subspan(194));
        CHECK(result == reference);
        const auto first = std::ranges::find_if(result, [](float x) { return x != 0; });
        const double seconds = (first - result.begin()) / (2.0 * rate);
        CHECK(seconds > 0.010);
        CHECK(seconds < 0.016);
    }
}

TEST_CASE("SDL mix preserves effects, handles partial blocks, pause, channel count and starvation", "[music]")
{
    auto q = std::make_unique<Music::Queue>(4);
    q->select(1);
    q->gain(0.5f);
    auto* pcm = q->reserve();
    pcm->fill(1);
    (*pcm)[0] = 0;
    q->publish(q->request());
    float out[]{1,2,3,4};
    q->pause(true);
    q->mix(out, 1, 4);
    CHECK(out[1] == 2);
    q->pause(false);
    q->mix(out, 1, 4);
    CHECK(out[0] == 1);
    CHECK(out[1] == 2.25f);
    CHECK(out[2] == 3);
    CHECK(out[3] == 4);
    push(*q, -1);
    std::array<float, Music::Queue::frames * 2> mono{};
    q->mix(mono.data(), static_cast<int>(mono.size()), 1);
    CHECK(mono[0] == 0.5f);
    CHECK(mono[Music::Queue::frames - 1] == -0.5f);
    CHECK(mono.back() == 0);
    q->mix(out, 2, 2);
    CHECK(out[1] == 2.25f);
}

TEST_CASE("Backpressure protects unread audio and stop/replay skips cancelled generations", "[music]")
{
    auto q = std::make_unique<Music::Queue>(2);
    q->gain(1);
    q->select(0);
    const auto old = q->request();
    while (q->reserve()) push(*q, 1);
    CHECK_FALSE(q->reserve());
    q->select(-1);
    q->select(0);
    CHECK(q->request() != old);
    CHECK(Music::Queue::song(q->request()) == 0);
    float out[2]{};
    q->mix(out, 1, 2);
    CHECK(out[0] == 0);
    push(*q, -1);
    q->mix(out, 1, 2);
    CHECK(out[0] == -1);
    CHECK(out[1] == -1);
}

TEST_CASE("A quick switch fades the old song and mixes the replacement within the same callback", "[music]")
{
    auto q = std::make_unique<Music::Queue>(80);
    q->gain(1);
    q->select(16);
    push(*q, 1);
    std::array<float, 40> warmup{};
    q->mix(warmup.data(), 40, 1);
    q->select(60);
    push(*q, 0.5f);
    q->select(62);
    push(*q, -1);
    float out[4]{};
    q->mix(out, 4, 1);
    CHECK(out[0] > 0);
    CHECK(out[1] < 0);
    CHECK(out[3] < out[1]);
}
