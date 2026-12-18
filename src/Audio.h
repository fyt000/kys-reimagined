#ifndef KYS_SRC_AUDIO_H
#define KYS_SRC_AUDIO_H

#include "MusicQueue.h"
#include <functional>
#include <memory>
#ifndef __EMSCRIPTEN__
#include <stop_token>
#include <thread>
#endif
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL3_mixer/SDL_mixer.h>

using WAV = MIX_Audio*;
enum class AssetReadiness;
enum class BattleAudio { Attack, Effect };

class Audio
{
public:
    static Audio* getInstance()
    {
        static Audio a;
        return &a;
    }

    void playMusic(int num);
    void shutdown();
    void prefetchMusic(int id);
    void playASound(int num, int volume = -1);
    void playESound(int num, int volume = -1);
    void pauseMusic();
    void resumeMusic();
    void stopMusic();

    void stopWav();

    void setVolume(int v);
    void setVolumeWav(int v);

    void playVoice(int voice_id, int volume = -1);

    int getCurrentMusic() const { return current_music_index_; }

    static std::string battleSoundPath(BattleAudio kind, int id);
    std::function<void(BattleAudio, int, int)> onBattleSound;
    AssetReadiness preloadBattleAudio(BattleAudio kind, int id);

private:
    Audio();
    void stopStream();

    std::unique_ptr<Music::Queue> music_;
#ifdef __EMSCRIPTEN__
    int musicTimer_{};
    void updateMusic();
#else
    std::atomic<int> prefetch_{-1};
    std::atomic<uint32_t> failed_{};
    std::atomic<unsigned> wake_{};
    void wakeProducer();
    std::jthread producer_;
    void produce(std::stop_token stop, const std::string& path, int rate);
#endif
    std::unordered_map<int, WAV> asound_, esound_;
    std::unordered_map<int, WAV> voice_;
    WAV current_sound_{ };

    int volume_ = 20;
    int volume_wav_ = 50;
    int current_music_index_ = -1;
    std::vector<MIX_Track*> track_wav_;
    MIX_Mixer* mixer_{ };
    int current_track_num_ = 0;

    WAV loadWav(const std::string& file);
    void playWav(WAV w, int volume, int track_num = -1);
};

#endif // KYS_SRC_AUDIO_H
