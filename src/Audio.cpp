#include "Audio.h"
#include "Engine.h"
#include "GameUtil.h"

#include <fluidsynth.h>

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

bool isMidiFile(const std::string& file)
{
    return file.contains(".mid") || file.contains(".midi") || file.contains(".kar");
}

void suppressFluidSynthDebugLogs()
{
    fluid_set_log_function(FLUID_DBG, nullptr, nullptr);
    fluid_set_log_function(FLUID_INFO, nullptr, nullptr);
}
}

Audio::Audio()
{
    suppressFluidSynthDebugLogs();
    MIX_Init();
    SDL_AudioSpec spec{};
    spec.freq = 22050;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    mixer_ = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (mixer_ == nullptr)
    {
        LOG("MIX_CreateMixerDevice error: {}\n", SDL_GetError());
    }
    track_music_ = MIX_CreateTrack(mixer_);
    track_wav_.resize(20);
    for (auto& t : track_wav_)
    {
        t = MIX_CreateTrack(mixer_);
    }
    init();
}

Audio::~Audio()
{
    // If SDL_Mixer is used, teardown must happen before SDL_Quit; this singleton cannot guarantee that order, so skip cleanup here.
}

void Audio::init()
{
    // Audio files are loaded on demand in play*() methods.
}

void Audio::playMusic(int num)
{
    if (num < 0)
    {
        return;
    }
#ifdef __EMSCRIPTEN__
    if (current_music_index_ != num && playing_music_ >= 0)
    {
        MIX_StopTrack(track_music_, 22050);
        playing_music_ = -1;
    }
    current_music_index_ = num;
    if (prepared_music_ == num)
    {
        // Cancel any older foreground download. Only updateMusic starts playback.
        EM_ASM({ Module.kysMusic.request(-1); });
        return;
    }
    discardStandby();
    if (volume_ && playing_music_ != num)
    {
        EM_ASM({ Module.kysMusic.request($0); }, num);
    }
#else
    // Lazy load on first access
    if (music_.find(num) == music_.end())
    {
        auto path = std::format("{}music/{}.mid", GameUtil::PATH(), num);
        music_[num] = loadMusic(path);
    }
    if (music_[num] == 0)
    {
        return;
    }
    stopMusic();
    if (!track_music_ || !MIX_SetTrackAudio(track_music_, music_[num]) || !startMusic()) return;
    current_music_ = music_[num];
    current_music_index_ = num;
#endif
}

#ifdef __EMSCRIPTEN__
void Audio::prefetchMusic(int id)
{
    if (id >= 0 && volume_ && id != playing_music_ && id != prepared_music_)
    {
        EM_ASM({ Module.kysMusic.request($0, true); }, id);
    }
}

void Audio::discardStandby()
{
    if (standby_) MIX_DestroyTrack(standby_);
    standby_ = nullptr;
    prepared_music_ = -1;
}

bool Audio::advanceBattleMusic(int id)
{
    if (id < 0 || !volume_ || id == playing_music_ || id == prepared_music_) return true;
    if (EM_ASM_INT({ return Module.kysMusic.waitingForPrefetch($0, performance.now()); }, id)) return false;
    discardStandby();
    if (bindMusic(id, true)) prepared_music_ = id;
    return true;
}

void Audio::playPreparedBattleMusic(int id)
{
    // Never start a new download or bind a synth in combat after a failed preload.
    if (volume_ && id != playing_music_ && id != prepared_music_)
    {
        stopMusic();
        return;
    }
    playMusic(id);
}

bool Audio::bindMusic(int id, bool prefetch)
{
    const bool ready = EM_ASM_INT({
        const bank = $1 ? Module.kysMusic.takePrefetched($0) : Module.kysMusic.take();
        if (!bank) return 0;
        FS.writeFile('/tmp/current.sf3', bank, {canOwn: true});
        return 1;
    }, id, int(prefetch));
    if (!ready) return false;

    // SDL_mixer copies the SF3 on load. Binding initializes FluidSynth and
    // retains the audio, but the mixer won't advance the song until PlayTrack.
    const double started = emscripten_get_now();
    auto audio = loadMusic(std::format("{}music/{}.mid", GameUtil::PATH(), id));
    EM_ASM({ FS.unlink('/tmp/current.sf3'); });
    if (!audio) return false;
    const double loaded = emscripten_get_now();
    if (prefetch) standby_ = MIX_CreateTrack(mixer_);
    auto* track = prefetch ? standby_ : track_music_;
    const bool bound = track && MIX_SetTrackAudio(track, audio);
    if (!bound) LOG("Music {}: bind failed: {}\n", id, SDL_GetError());
    MIX_DestroyAudio(audio);
    LOG("Music {}: {} load {:.1f} ms, bind {:.1f} ms\n", id, prefetch ? "standby" : "foreground",
        loaded - started, emscripten_get_now() - loaded);
    if (!bound && prefetch) discardStandby();
    return bound;
}

void Audio::updateMusic()
{
    if (music_paused_) return;
    // After a swap the old track occupies the standby slot until its fade ends.
    if (standby_ && prepared_music_ < 0 && !MIX_TrackPlaying(standby_)) discardStandby();
    if (!volume_ || current_music_index_ < 0 || playing_music_ == current_music_index_) return;
    const bool prepared = prepared_music_ == current_music_index_;
    if (prepared) std::swap(track_music_, standby_);
    else if (!bindMusic(current_music_index_, false)) return;

    const double started = emscripten_get_now();
    const bool ok = startMusic();
    if (prepared)
    {
        if (ok)
        {
            prepared_music_ = -1;
        }
        else
        {
            std::swap(track_music_, standby_);
            stopMusic();
            return;
        }
    }
    if (ok) playing_music_ = current_music_index_;
    LOG("Music {}: {} start {:.1f} ms\n", current_music_index_, prepared ? "prepared" : "foreground",
        emscripten_get_now() - started);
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
        auto path = std::format("{}sound/atk{:02}.wav", GameUtil::PATH(), num);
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
        auto path = std::format("{}sound/e{:02}.wav", GameUtil::PATH(), num);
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
    playWav(esound_[num], volume);
    current_sound_ = esound_[num];
}

void Audio::pauseMusic()
{
#ifdef __EMSCRIPTEN__
    music_paused_ = true;
    if (standby_ && prepared_music_ < 0) MIX_PauseTrack(standby_);
#endif
    MIX_PauseTrack(track_music_);
}

void Audio::resumeMusic()
{
#ifdef __EMSCRIPTEN__
    music_paused_ = false;
    if (standby_ && prepared_music_ < 0) MIX_ResumeTrack(standby_);
#endif
    MIX_ResumeTrack(track_music_);
}

void Audio::stopMusic()
{
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysMusic.request(-1); });
    discardStandby();
    playing_music_ = current_music_index_ = -1;
#endif
    MIX_StopTrack(track_music_, 22050);  // ~1 second fade at 22050 Hz (param is sample frames, not ms)
}

void Audio::stopWav()
{
    MIX_StopTrack(track_wav_[0], 0);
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
#ifdef __EMSCRIPTEN__
    const bool wasMuted = !volume_;
#endif
    volume_ = GameUtil::limit(v, 0, 100);
#ifdef __EMSCRIPTEN__
    if (!volume_)
    {
        discardStandby();
        EM_ASM({ Module.kysMusic.request(-1); });
    }
    else if (standby_ && prepared_music_ < 0)
    {
        MIX_SetTrackGain(standby_, volumePercentToGain(volume_));
    }
    else if (wasMuted && current_music_index_ >= 0)
    {
        playMusic(current_music_index_);
    }
#endif
    if (track_music_)
    {
        MIX_SetTrackGain(track_music_, volumePercentToGain(volume_));
    }
}

void Audio::setVolumeWav(int v)
{
    volume_wav_ = GameUtil::limit(v, 0, 100);
}

MUSIC Audio::loadMusic(const std::string& file)
{
    if (isMidiFile(file))
    {
        // Load MIDI with fluidsynth + soundfont
        Prop pro;
        auto io = SDL_IOFromFile(file.c_str(), "rb");
        if (!io)
        {
            LOG("loadMusic: failed to open {}: {}\n", file, SDL_GetError());
            return nullptr;
        }
        pro.set(MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, io);
        pro.set(MIX_PROP_AUDIO_DECODER_STRING, "fluidsynth");
#ifdef __EMSCRIPTEN__
        pro.set("SDL_mixer.decoder.fluidsynth.soundfont_path", "/tmp/current.sf3");
        Prop synthProps;
        synthProps.set("synth.lock-memory", 0);
        pro.set("SDL_mixer.decoder.fluidsynth.props", static_cast<int64_t>(synthProps.id()));
#else
        pro.set("SDL_mixer.decoder.fluidsynth.soundfont_path", (GameUtil::PATH() + "music/mid.sf2").c_str());
#endif
        auto m = MIX_LoadAudioWithProperties(pro.id());
        SDL_CloseIO(io);
        if (!m)
        {
            LOG("loadMusic: fluidsynth failed for {}: {}\n", file, SDL_GetError());
        }
        return m;
    }
    auto m = MIX_LoadAudio(nullptr, file.c_str(), false);
    if (!m)
    {
        LOG("loadMusic: failed to load {}: {}\n", file, SDL_GetError());
    }
    return m;
}

WAV Audio::loadWav(const std::string& file)
{
    return MIX_LoadAudio(nullptr, file.c_str(), false);
}

bool Audio::startMusic()
{
    MIX_SetTrackGain(track_music_, volumePercentToGain(volume_));
    Prop pro;
    pro.set(MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, 500);
    pro.set(MIX_PROP_PLAY_LOOPS_NUMBER, -1);
    bool ok = MIX_PlayTrack(track_music_, pro.id());
    if (!ok)
    {
        LOG("playMusic: MIX_PlayTrack failed: {}\n", SDL_GetError());
    }
    return ok;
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

AssetReadiness Audio::preloadBattleAudio(BattleAudio kind, int id, bool retry)
{
    using enum AssetReadiness;
    if (id < 0) return Absent;
#ifdef __EMSCRIPTEN__
    if (kind == BattleAudio::Music)
    {
        prefetchMusic(id);
        return Ready;
    }
    auto& cache = kind == BattleAudio::Attack ? asound_ : esound_;
#else
    auto& cache = kind == BattleAudio::Music ? music_ : kind == BattleAudio::Attack ? asound_ : esound_;
#endif
    if (auto found = cache.find(id); found != cache.end() && found->second) return Ready;

    const auto& root = GameUtil::PATH();
    const bool music = kind == BattleAudio::Music;
    const auto path = music ? std::format("{}music/{}.mid", root, id)
        : std::format("{}sound/{}{:02}.wav", root, kind == BattleAudio::Attack ? "atk" : "e", id);
    const auto status = GameUtil::prepareAssetFile(path, retry);
    if (status != Ready) return status;
    auto audio = music ? loadMusic(path) : loadWav(path);
    if (!audio) return Failed;
    cache[id] = audio;
    return Ready;
}
