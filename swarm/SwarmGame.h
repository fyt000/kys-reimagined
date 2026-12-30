#pragma once

#include "SwarmCombat.h"


namespace KysChess::Swarm
{
struct Input
{
    Pointf move;
    bool dash{};
    bool counter{};
    bool guard{};
    Pointf aim{};
};

// Start a step when its first fraction is needed. This keeps exact 60 Hz
// refreshes on the current pose and does not add a tick of input latency.
class DisplayClock
{
public:
    void feed(double milliseconds)
    {
        double clamped = std::clamp(milliseconds, 0., 100.);
        if (pauseMs_ > 0)
        {
            const double spent = std::min(pauseMs_, clamped);
            pauseMs_ -= spent;
            clamped -= spent;
        }
        progress_ += clamped * TickRate;
    }
    bool step()
    {
        if (pauseMs_ > 0 || progress_ <= 1000.000001) return false;
        progress_ -= 1000;
        return true;
    }
    void pause(double milliseconds)
    {
        if (milliseconds <= 0) return;
        const double carry = std::max(0., progress_ - 1000.) / TickRate;
        const double absorbed = std::min(milliseconds, carry);
        progress_ -= absorbed * TickRate;
        pauseMs_ = std::max(pauseMs_, milliseconds - absorbed);
    }
    int advance(double milliseconds)
    {
        feed(milliseconds);
        int steps{};
        // Ignore sub-nanosecond roundoff at exact refresh boundaries.
        while (step()) ++steps;
        return steps;
    }
    FrameSample sample() const { return {float(progress_ / 1000.)}; }

private:
    double progress_ = 1000;
    double pauseMs_{};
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
    None, TrialWon, TrialLost, Boss, Revived, Mastery, Treasure, Rest, Bank, Power, Clue, Keeper,
    Page, Intercept, ChampionDown, Seal, Map, Courier, Stamp, Compass, ShrineOpen, ShrineFound,
    Equipped, Tempered, Sent, Path, Trait, Crossover, ArtifactClue, FengGuards, FengPatch, FengDefeated,
    Medicine, HiddenFight, HiddenVictory, Ambush, Elite, Champion
};

struct Opponent
{
    const char* name;
    int head;
    const char* hint;
};

// The only clock is a fixed simulation step. Decisions, pause screens and loading never advance it.
class Game
{
public:
    Game(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links = {});
    void tick(Input input);
    void choose(int card);
    bool banish(int card);
    bool skipOffer();
    bool passEquipment();
    bool owns(Artifact item) const;
    bool canVisitPost() const;
    int deliveries() const;
    bool canShip(Slot slot) const;
    bool ship(Slot slot);
    int progress(Quest quest) const;
    bool reroll();
    void markMapOpened() { fight_.record.usedMap = true; }
    void retreat();

    const Combat& fight() const { return fight_; }
    const Trial& trial() const { return trial_; }
    const std::optional<Offer>& offer() const { return offer_; }
    Outcome outcome() const { return outcome_; }
    Notice notice() const { return noticeTime_ ? notice_ : Notice::None; }
    const std::string& customNotice() const { return customNotice_; }
    bool hasCustomNotice() const { return noticeTime_ > 0 && !customNotice_.empty(); }
    int experienceNeeded() const;
    int levelWait() const { return std::max(0, std::max(nextLevel_, nextReward_) - fight_.frame); }
    int bossTime() const { return Stages[id(fight_.expedition.stage)].seconds; }
    int nextEncounter() const { return nextChampion_ <= bossTime() - ChampionCutoff ? nextChampion_ : bossTime(); }
    Sect localFaction() const;
    Opponent opponent(const Enemy* current) const;
    Sect announcedSect() const { return announced_; }
    const Enemy* duel() const;
    int wave() const { return 1 + fight_.frame / ticks(30); }

protected:
    Game(Expedition expedition, const Table<Perk, int>& perks, const Catalog& catalog, Techniques links, World layout);

private:
    Combat fight_;
    Roster roster_;
    std::optional<Offer> offer_;
    Outcome outcome_{};
    Trial trial_;
    Notice notice_{};
    Sect announced_ = Sect::Count;
    std::string customNotice_;
    std::string pendingComboNotice_;
    int noticeTime_{};
    int nextSerial_{};
    int pendingChests_{};
    static constexpr int RewardInterval = ticks(5);
    int nextLevel_ = ticks(15);
    int nextReward_{};
    int pendingEquipment_{};
    int horseJade_{};
    int legendProgress_{};
    float spawnCredit_{};
    int pressureCredit_{};
    int nextElite_ = ticks(FirstElite);
    int nextChampion_ = ChampionInterval;
    int nextHazard_ = ticks(14);
    int nextIntercept_ = ticks(38);
    int nextBand_ = ticks(7);
    int ambushUntil_{};
    int bossPattern_{};
    int ritualStep_{};
    int starsCalled_{};
    std::vector<Pointf> explosions_;
    std::vector<Pointf> venomBursts_;

    bool bossArrived() const { return fight_.record.seconds >= bossTime(); }
    void notify(Notice notice, Sect sect = Sect::Count);
    void discover(Artifact item);
    void checkLegend();
    void awardTrophy();
    void visit(const Landmark& site);
    void outfitChanged(int previousLife);
    int grade() const;
    void decide();
    void move(Input input);
    void collect();
    void battleEvents();
    void intercept();
    bool spawn(Kind kind, Pointf position, Sect sect, Posting post = {}, bool pursuer = false);
    struct Squad
    {
        Kind leader;
        Kind wings = Kind::Echo;
        Kind line = Kind::Echo;
    };
    void squad(Sect sect, Pointf position, int count, Squad ranks, const Room* hall = nullptr);
    void advanceBands(float progress);
    void ambush();
    Pointf spawnPoint(float angle, float distance) const;
    void advanceCrowd();
    void bossAttack(Enemy& boss, Pointf aim);
    void hiddenAttack(Enemy& enemy, Pointf aim);
    void starFormation(Enemy& leader);
    void towerGate(Enemy& keeper);
    void eliteAttack(Enemy& enemy, Pointf aim);
    void championAttack(Enemy& enemy, Pointf aim, ChampionStyle style);
    void signature(const Enemy& boss, Pointf aim);
    void fatalities();
    void absorb();
    void updateTrial();
    void startTrial(Source source);
    void seekHiddenFight();
};
} // namespace KysChess::Swarm
