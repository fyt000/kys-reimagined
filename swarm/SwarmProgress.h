#pragma once

#include "SwarmJourney.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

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
    Studies studies;
    int pressure{};
    int masteryCount{};
    int rewardRate() const { return Tiers[id(tier)].reward + pressure * InsightBonus; }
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
    int counters{};
    int counterMask{};
    int reflected{};
    int dashes{};
    int rerollsUsed{};
    int crits{};
    int thornHits{};
    int bombBursts{};
    int tempers{};
    int wallDeflects{};
    int twinProcs{};
    int needleDashes{};
    int venomKills{};
    int fistDamage{};
    int artsLearned{};
    int artsMaxed{};
    int innersMaxed{};
    int activeLinks{};
    int activeHarmonies{};
    int evolvedMask{};
    int innerMask{};
    bool usedMap{};
    bool gotPoisoned{};
    bool gotBleed{};
    bool bossWounded{};
    bool anyRevived{};
    bool halfHpBossKill{};
    bool hasTaixuanMax{};
    bool hasStudentTrait{};
    bool hasTwinsRelic{};
    bool hasKeyAndBomb{};
    bool hasPairing{};
    bool hasAllGearSlots{};
    bool hasFullSuit3{};
    bool hasFullGradeSuit{};
    bool hasBloodArt{};
    bool hasNineYang{};
    int fengGuardsDefeated{};
    bool brewedMedicine{};
    Feat hiddenVictory = Feat::Count;
};

struct Reward
{
    int base{};
    int bonus{};
    int newCourts{};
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
    int courts{};
};

struct Profile
{
    static constexpr int Version = 6;
    int version = Version;
    int insight{};
    int runs{};
    int victories{};
    int equipped = -1;
    Table<Stage, StageRecord> stages{};
    Table<Perk, int> perks{};
    Table<Feat, int> feats{};
    Legacy legacy;
    int pressureLimit{};
    int pressure{};

    bool unlocked(Hero hero) const;
    bool unlocked(Stage stage) const;
    Studies studies() const;
    bool changePressure(int rank);
    Stage selectedPage() const { return equipped == -1 ? Stage::Count : Stage(equipped); }
    int pageCount() const;
    bool achieved(Feat feat) const { return feats[id(feat)] >= Feats[id(feat)].goal; }
    int achievedCount() const;
    int achievedCount(FeatGroup group) const;
    float masteryXpBonus() const { return achievedCount() * FeatXpBonusStep; }
    static int price(int rank) { return 20 + 15 * rank + 8 * rank * rank; }
    bool train(Perk perk);
    Reward settle(const Expedition& expedition, Outcome outcome, const Record& record);
    bool valid() const;
};

std::optional<Profile> parseProfile(std::string_view data);
std::optional<std::string> serializeProfile(const Profile& profile);

// A missing file is a new profile. An unreadable or incompatible file must never be overwritten.
std::optional<Profile> loadProfile(const std::filesystem::path& path);
bool saveProfile(const std::filesystem::path& path, const Profile& profile);
} // namespace KysChess::Swarm
