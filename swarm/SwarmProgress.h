#pragma once

#include "SwarmJourney.h"

#include <filesystem>
#include <optional>

namespace KysChess::Swarm
{
struct Expedition
{
    Hero hero{};
    Stage stage{};
    Tier tier{};
    std::uint32_t seed{};
    Stage page = Stage::Count;
    Legacy legacy;
};

enum class Outcome { Playing, Defeat, Victory, Retreat };

struct Record
{
    int kills{};
    int seconds{};
    int level{};
    int sites{};
    int relics{};
    int evolved{};
    int trials{};
    int champions{};
    int untouched{};
    int treasure{};
    bool recovered{};
    Finds finds;
};

struct Reward
{
    int base{};
    int bonus{};
    bool newPage{};
    Table<Feat, bool> achieved{};
    JourneyReward journey;
    int total() const { return base + bonus + journey.insight; }
};

struct StageRecord
{
    int bestKills{};
    int bestSeconds{};
    int victories{};
    int bestTier = -1;
    bool page{};
};

struct Profile
{
    int version = 2;
    int insight{};
    int runs{};
    int victories{};
    int equipped = -1;
    Table<Stage, StageRecord> stages{};
    Table<Perk, int> perks{};
    Table<Feat, int> feats{};
    Legacy legacy;

    bool unlocked(Hero hero) const;
    Stage selectedPage() const { return equipped == -1 ? Stage::Count : Stage(equipped); }
    int pageCount() const;
    bool achieved(Feat feat) const { return feats[id(feat)] >= Feats[id(feat)].goal; }
    static int price(int rank) { return 20 + 15 * rank + 8 * rank * rank; }
    bool train(Perk perk);
    Reward settle(const Expedition& expedition, Outcome outcome, const Record& record);
    bool valid() const;
};

// A missing file is a new profile. An unreadable or incompatible file must never be overwritten.
std::optional<Profile> loadProfile(const std::filesystem::path& path);
bool saveProfile(const std::filesystem::path& path, const Profile& profile);
} // namespace KysChess::Swarm
