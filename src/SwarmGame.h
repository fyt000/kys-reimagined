#pragma once

#include "SwarmCombat.h"

#include <span>

namespace KysChess::Swarm
{
struct Input
{
    Pointf move;
    bool dash{};
    bool counter{};
};

// Start a step when its first fraction is needed. This keeps exact 60 Hz
// refreshes on the current pose and does not add a tick of input latency.
class DisplayClock
{
public:
    int advance(double milliseconds)
    {
        progress_ += std::clamp(milliseconds, 0., 100.) * TickRate;
        int steps{};
        // Ignore sub-nanosecond roundoff at exact refresh boundaries.
        while (progress_ > 1000.000001)
        {
            progress_ -= 1000;
            ++steps;
        }
        return steps;
    }
    FrameSample sample() const { return {float(progress_ / 1000.)}; }

private:
    double progress_ = 1000;
};

struct Trial
{
    Pointf position;
    int remaining{};
    int progress{};
    Source source = Source::Drum;
    std::array<Pointf, 3> seals{};
    bool clean = true;
    static constexpr int Duration = ticks(18);
    static constexpr int Required = ticks(10);
    static constexpr int Radius = 208;
    static constexpr int Touch = 44;
    int goal() const { return source == Source::Drum ? Required : 3; }
    std::optional<Pointf> destination() const
    {
        if (!remaining) return {};
        if (source == Source::Bell) return seals[progress];
        if (source == Source::Drum) return position;
        return {};
    }
    const char* title() const
    {
        return source == Source::Sword ? "三劍問心" : source == Source::Bell ? "踏印鳴鐘" : "擂鼓守陣";
    }
};

enum class Notice
{
    None, TrialWon, TrialLost, Ambush, Elite, Boss, Revived, Mastery, Treasure, Rest, Bank, Power,
    Clue, Keeper, Page, Intercept, Champion, ChampionDown, Seal, Map, Courier, Stamp, Compass,
    ShrineOpen, ShrineFound, Equipped, Tempered, Sent, Path, Trait
};

// The only clock is a fixed simulation step. Decisions, pause screens and loading never advance it.
class Game
{
public:
    Game(Expedition expedition, const Table<Perk, int>& perks, std::span<const int> heads,
        const Battle::BattleAttackTagConfig& tags = {}, Techniques links = {});
    void tick(Input input);
    void choose(int card);
    bool passEquipment();
    bool owns(Artifact item) const;
    int deliveries() const;
    bool canShip(Slot slot) const;
    bool ship(Slot slot);
    int progress(Quest quest) const;
    bool reroll();
    void retreat();

    const Combat& fight() const { return fight_; }
    const Trial& trial() const { return trial_; }
    const std::optional<Offer>& offer() const { return offer_; }
    Outcome outcome() const { return outcome_; }
    Notice notice() const { return noticeTime_ ? notice_ : Notice::None; }
    int experienceNeeded() const;
    int bossTime() const { return Stages[id(fight_.expedition.stage)].seconds; }
    int nextEncounter() const { return nextChampion_ <= bossTime() - 30 ? nextChampion_ : bossTime(); }
    int championStyle(int second) const;
    const Enemy* boss() const;
    const Enemy* champion() const;
    int wave() const { return 1 + fight_.frame / ticks(30); }

private:
    Combat fight_;
    std::vector<int> heads_;
    std::optional<Offer> offer_;
    Outcome outcome_{};
    Trial trial_;
    Notice notice_{};
    int noticeTime_{};
    int nextSerial_{};
    int pendingChests_{};
    int pendingEquipment_{};
    int horseJade_{};
    int legendProgress_{};
    float spawnCredit_{};
    int nextElite_{};
    int nextChampion_ = ChampionInterval;
    int nextHazard_{};
    int nextIntercept_ = ticks(38);
    int nextBand_ = ticks(7);
    int ambushUntil_{};
    int bossPattern_{};
    int bossSerial_{};
    int nextHead_{};
    bool rested_{};
    std::vector<Pointf> explosions_;

    void notify(Notice notice);
    void discover(Artifact item);
    void checkLegend();
    void awardTrophy();
    void visit(Source source);
    void outfitChanged(int previousLife);
    int grade() const;
    void decide();
    void move(Input input);
    void collect();
    void battleEvents();
    void intercept();
    void spawn(Kind kind, Pointf position);
    Pointf spawnPoint(float angle, float distance) const;
    void advanceCrowd();
    void bossAttack(Enemy& boss, Pointf aim);
    void championAttack(Enemy& enemy, Pointf aim);
    void signature(const Enemy& boss, Pointf aim);
    void fatalities();
    void absorb();
    void updateTrial();
    void startTrial(Source source);
    void shuffleHeads();
};
} // namespace KysChess::Swarm
