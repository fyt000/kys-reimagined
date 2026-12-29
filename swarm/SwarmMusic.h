#pragma once

#include "SwarmEncounters.h"

#include <algorithm>
#include <array>

namespace KysChess::Swarm
{
inline constexpr int HubMusic = 16;

struct MusicCue
{
    int second;
    int track;
};

using Playlist = std::array<MusicCue, 4>;

inline Playlist battlePlaylist(const Expedition& run)
{
    constexpr std::array tracks{
#include "BattleMusic.inc"
    };
    // Reserve the faster themes for the boss. Rank the rest without drawing
    // from any gameplay stream, so a retry has the same score and encounters.
    constexpr std::array bosses{70, 75, 88, 90};
    static_assert(std::ranges::all_of(bosses, [&](int track) { return std::ranges::contains(tracks, track); }));
    static_assert(tracks.size() >= bosses.size() + 1 + 3);
    // Tracks 10 and 48 are arrangements of the same theme.
    const int alternate = run.seed & 1 ? 10 : 48;
    auto waves = tracks;
    const auto endOfWaves = std::ranges::remove_if(waves, [&](int track) {
        return track == alternate || std::ranges::contains(bosses, track);
    }).begin();
    std::ranges::sort(waves.begin(), endOfWaves, {}, [&](int track) {
        return ChessRunRandom::rank(run.seed, track);
    });
    const int end = Stages[id(run.stage)].seconds;
    const int boss = bosses[ChessRunRandom::rank(run.seed, id(run.stage)) % bosses.size()];
    return {{{0, waves[0]}, {end / 3, waves[1]}, {crossover(run.stage), waves[2]}, {end, boss}}};
}
}
