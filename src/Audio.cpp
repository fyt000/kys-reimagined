#include "Audio.h"
#include "GameUtil.h"

#ifdef __EMSCRIPTEN__
#include <emscripten/eventloop.h>
#else
#include "FileUtil.h"
#include "MusicSynth.h"
#include <chrono>
#endif

#include <cmath>

namespace
{
float volumePercentToGain(int volume)
{
    if (volume <= 0)
    {
        return 0.0f;
    }
    if (volume >= 100)
    {
        return 1.0f;
    }

    const float normalized = static_cast<float>(volume) / 100.0f;
    return std::pow(normalized, 2.2f);
}

void SDLCALL mixMusic(void* data, MIX_Mixer*, const SDL_AudioSpec* spec, float* out, int samples)
{
    static_cast<Music::Queue*>(data)->mix(out, samples / spec->channels, spec->channels);
}
}

Audio::Audio()
{
    MIX_Init();
#ifdef __EMSCRIPTEN__
    if (!EM_ASM_INT({ return Module.prepareAudio(); })) return;
#endif
    SDL_AudioSpec spec{};
    spec.freq = 22050;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    mixer_ = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (mixer_ == nullptr)
    {
        LOG("MIX_CreateMixerDevice error: {}\n", SDL_GetError());
#ifdef __EMSCRIPTEN__
        EM_ASM({ Module.audioUnavailable = true; });
#endif
        return;
    }
    else
    {
        // Post-mix runs at the requested input rate. MIX_GetMixerFormat returns
        // the hardware side of SDL's resampler, which can be a different rate.
        music_ = std::make_unique<Music::Queue>(spec.freq);
        music_->gain(volumePercentToGain(volume_));
        if (!MIX_SetPostMixCallback(mixer_, mixMusic, music_.get()))
        {
            LOG("Music output unavailable: {}\n", SDL_GetError());
            music_.reset();
        }
        else
        {
#ifdef __EMSCRIPTEN__
            EM_ASM({ Module.kysMusic.setRate($0); }, spec.freq);
#else
            producer_ = std::jthread([this, path = GameUtil::PATH() + "music/", rate = spec.freq](std::stop_token stop)
            {
                produce(stop, path, rate);
            });
#endif
        }
    }
    track_wav_.resize(20);
    for (auto& t : track_wav_)
    {
        t = MIX_CreateTrack(mixer_);
    }
}

void Audio::shutdown()
{
    if (music_) MIX_SetPostMixCallback(mixer_, nullptr, nullptr);
#ifdef __EMSCRIPTEN__
    stopMusic();
#else
    producer_ = {};
#endif
    music_.reset();
    MIX_Quit();
    mixer_ = nullptr;
}

#ifndef __EMSCRIPTEN__
void Audio::wakeProducer()
{
    wake_.fetch_add(1, std::memory_order_release);
    wake_.notify_one();
}

void Audio::produce(std::stop_token stop, const std::string& path, int rate)
{
    using namespace std::chrono_literals;
    std::unique_ptr<Music::Synth> synth;
    uint32_t playing = 0;
    int prepared = -1;
    std::vector<Music::Event> standby;
    auto load = [&](int id)
    {
        if (!synth) synth = std::make_unique<Music::Synth>((path + "mid.sf2").c_str(), rate);
        std::vector<uint8_t> bytes;
        FileUtil::readFileToVector(path + std::to_string(id) + ".mid", bytes);
        if (bytes.empty()) throw std::runtime_error("Cannot open MIDI");
        return Music::sequence(bytes, rate);
    };
    std::stop_callback interrupt(stop, [this] { wakeProducer(); });
    for (;;)
    {
        const auto observed = wake_.load(std::memory_order_acquire);
        if (stop.stop_requested()) break;
        const auto request = music_->request();
        const int id = Music::Queue::song(request);
        if (id >= 0 && request != failed_.load())
        {
            try
            {
                if (request != playing)
                {
                    auto events = id == prepared ? std::move(standby) : load(id);
                    prepared = -1;
                    if (music_->request() != request) continue;
                    synth->start(std::move(events));
                    playing = request;
                }
                if (auto* block = music_->reserve())
                {
                    synth->render(*block);
                    if (music_->request() == request) music_->publish(request);
                    continue;
                }
            }
            catch (const std::exception& error)
            {
                SDL_Log("Music %d: %s", id, error.what());
                failed_.store(request);
            }
        }
        const int pending = prefetch_.exchange(-1);
        if (pending >= 0 && pending != id && pending != prepared)
        {
            try
            {
                standby = load(pending);
                prepared = pending;
            }
            catch (const std::exception& error)
            {
                SDL_Log("Music prefetch %d: %s", pending, error.what());
            }
        }
        // Only an active stream needs periodic refill. SDL never has to wake us.
        if (id < 0 || request == failed_.load()) wake_.wait(observed, std::memory_order_acquire);
        else std::this_thread::sleep_for(20ms);
    }
}
#endif

void Audio::playMusic(int num)
{
    if (num < 0 || !music_) return;
    current_music_index_ = num;
    if (!volume_) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysMusic.request($0); }, num);
    // WebAudio keeps consuming while requestAnimationFrame is throttled or suspended.
    // Refill outside the SDL callback, independently of UI presentation and simulation.
    if (!musicTimer_)
    {
        musicTimer_ = emscripten_set_interval([](void* self) {
            static_cast<Audio*>(self)->updateMusic();
        }, 40, this);
    }
#else
    prefetch_.store(-1);
    const auto request = music_->request();
    if (Music::Queue::song(request) != num || failed_.load() == request)
    {
        music_->select(num);
        wakeProducer();
    }
#endif
}

void Audio::prefetchMusic(int id)
{
    if (!music_ || id < 0 || !volume_ || id == current_music_index_) return;
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysMusic.request($0, true); }, id);
#else
    prefetch_.store(id);
    wakeProducer();
#endif
}

#ifdef __EMSCRIPTEN__
void Audio::updateMusic()
{
    if (!music_ || !volume_ || current_music_index_ < 0) return;
    // Keep this timer independent of Asyncify, file I/O and scene state.
    for (int i = 0; i < 4; ++i)
    {
        auto* block = music_->reserve();
        if (!block) break;
        const int id = EM_ASM_INT({ return Module.kysMusic.read(HEAPF32, $0 >>> 2); }, block->data());
        if (id < 0) break;
        if (Music::Queue::song(music_->request()) != id) music_->select(id);
        music_->publish(music_->request());
    }
}
#endif

void Audio::playASound(int num, int volume)
{
    if (num < 0)
    {
        return;
    }
    // Lazy load on first access
    if (asound_.find(num) == asound_.end())
    {
        const auto path = battleSoundPath(BattleAudio::Attack, num);
        asound_[num] = loadWav(path);
    }
    if (asound_[num] == 0)
    {
        return;
    }
    if (volume < 0 || volume > 100)
    {
        volume = volume_wav_;
    }
    if (onBattleSound) onBattleSound(BattleAudio::Attack, num, volume);
    playWav(asound_[num], volume);
    current_sound_ = asound_[num];
}

void Audio::playESound(int num, int volume)
{
    if (num < 0)
    {
        return;
    }
    // Lazy load on first access
    if (esound_.find(num) == esound_.end())
    {
        const auto path = battleSoundPath(BattleAudio::Effect, num);
        esound_[num] = loadWav(path);
    }
    if (esound_[num] == 0)
    {
        return;
    }
    if (volume < 0 || volume > 100)
    {
        volume = volume_wav_;
    }
    if (onBattleSound) onBattleSound(BattleAudio::Effect, num, volume);
    playWav(esound_[num], volume);
    current_sound_ = esound_[num];
}

void Audio::pauseMusic()
{
    if (music_) music_->pause(true);
}

void Audio::resumeMusic()
{
    if (music_) music_->pause(false);
}

void Audio::stopMusic()
{
    current_music_index_ = -1;
    stopStream();
}

void Audio::stopStream()
{
    if (music_) music_->select(-1);
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysMusic.request(-1); });
    if (musicTimer_) emscripten_clear_interval(musicTimer_);
    musicTimer_ = 0;
#endif
}

void Audio::stopWav()
{
    if (mixer_) MIX_StopTrack(track_wav_[0], 0);
}

void Audio::playVoice(int voice_id, int volume)
{
    stopWav();
    if (voice_.find(voice_id) == voice_.end())
    {
        const auto filename = std::format("{}voice/{}.wav", GameUtil::PATH(), voice_id);
        voice_[voice_id] = loadWav(filename);
    }
    playWav(voice_[voice_id], volume, 0);
    current_sound_ = voice_[voice_id];
}

void Audio::setVolume(int v)
{
    const bool wasMuted = !volume_;
    volume_ = GameUtil::limit(v, 0, 100);
    if (!music_) return;
    music_->gain(volumePercentToGain(volume_));
    if (!volume_)
    {
        stopStream();
    }
    else if (wasMuted) playMusic(current_music_index_);
}

void Audio::setVolumeWav(int v)
{
    volume_wav_ = GameUtil::limit(v, 0, 100);
}

WAV Audio::loadWav(const std::string& file)
{
    return mixer_ ? MIX_LoadAudio(nullptr, file.c_str(), false) : nullptr;
}

void Audio::playWav(WAV w, int volume, int track_num)
{
    if (volume < 0 || volume > 100)
    {
        volume = volume_wav_;
    }

    int tnum = track_num;
    if (tnum < 0)
    {
        tnum = current_track_num_;
    }
    if (tnum < 0 || tnum >= static_cast<int>(track_wav_.size()) || !track_wav_[tnum])
    {
        return;
    }

    MIX_SetTrackGain(track_wav_[tnum], volumePercentToGain(volume));
    MIX_SetTrackAudio(track_wav_[tnum], w);
    MIX_PlayTrack(track_wav_[tnum], 0);
    current_track_num_++;
    if (current_track_num_ >= static_cast<int>(track_wav_.size()))
    {
        current_track_num_ = 0;
    }
}

std::string Audio::battleSoundPath(BattleAudio kind, int id)
{
    return std::format("{}sound/{}{:02}.wav", GameUtil::PATH(), kind == BattleAudio::Attack ? "atk" : "e", id);
}

AssetReadiness Audio::preloadBattleAudio(BattleAudio kind, int id)
{
    using enum AssetReadiness;
    if (!mixer_ || id < 0) return Absent;
    auto& cache = kind == BattleAudio::Attack ? asound_ : esound_;
    if (auto found = cache.find(id); found != cache.end() && found->second) return Ready;

    const auto path = battleSoundPath(kind, id);
    const auto status = GameUtil::prepareAssetFile(path);
    if (status != Ready) return status;
    auto audio = loadWav(path);
    if (!audio) return Failed;
    cache[id] = audio;
    return Ready;
}
