#pragma once

#include "ChessRunRandom.h"
#include "SwarmProgress.h"

#include <array>
#include <optional>

namespace KysChess::Swarm
{
enum class Source { Level, Chest, Stele, Forge, Spring, Drum, Scroll, Sword, Bell, Map, Arsenal, Courier, Shrine, Count };
constexpr bool isChallenge(Source source)
{
    return source == Source::Drum || source == Source::Sword || source == Source::Bell;
}
enum class Gift { Technique, Inner, Treasure, Heal, Power, Insight, Challenge, Magnet, Refresh, Gear, Temper, Form, Trait };

struct Choice
{
    Gift gift{};
    int key{};
    int ranks = 1;
    bool operator==(const Choice&) const = default;
};

struct Offer
{
    Source source{};
    std::array<Choice, 3> cards{};
    bool alternatives{};
    int count = 3;
};

struct Attributes
{
    int life{};
    float speed{};
    float power{};
    float rate{};
    float size{};
    float experience{};
    float protection{};
    float magnet{};
    float fortune{};
    int critical{};
    int regeneration{};
    int bonus{};
    int dashDelay{};
};

class Build
{
public:
    Build(Hero hero, const Table<Perk, int>& perks, Stage page = Stage::Count, const Legacy& legacy = {},
        Studies studies = {}, int masteryCount = 0);
    Hero hero() const { return hero_; }
    void setActiveLinks(int count);
    int activeLinks() const { return activeLinks_; }
    int rank(Art art) const { return arts_[id(art)]; }
    int rank(InnerSkill inner) const { return innerSkills_[id(inner)]; }
    bool has(Relic relic) const { return relics_[id(relic)]; }
    bool has(Trait trait) const { return traits_[id(trait)/TraitPool] == trait; }
    Trait trait(int row) const { return traits_[row]; }
    Form form(Art art) const { return forms_[id(art)]; }
    int damage(Art art, int rank) const;
    int cooldown(Art art, int rank) const;
    Piece worn(Slot slot) const { return outfit_[id(slot)]; }
    Pairing pairing() const { return pairing_; }
    int value(Gear gear) const;
    int pieces(Suit suit) const;
    int largestSet() const;
    void remove(Slot slot);
    const Studies& studies() const { return studies_; }
    bool matches(Art art, InnerSkill inner) const;
    Art partner(InnerSkill inner) const;
    InnerSkill partner(Art art) const;
    bool harmonious(Art art) const;
    bool evolved(Art art) const;
    static constexpr int masteryRank(Stage page) { return page == Stage::Palace ? ArtMax - 1 : ArtMax; }
    int masteryRank() const { return masteryRank(page_); }
    int artCount() const;
    bool opening() const;
    int innerCount() const;
    int relicCount() const;
    int evolvedCount() const;
    const Attributes& stats() const { return stats_; }
    int rerolls() const { return rerolls_; }
    void gainReroll() { ++rerolls_; }
    bool canReroll(const Offer& offer) const;
    Offer draw(ChessRunRandom& rng, Source source) const;
    Offer equipment(ChessRunRandom& rng, Source source, int grade, const Offer* previous = nullptr) const;
    Offer traitChoice(ChessRunRandom& rng, int row, const Offer* previous = nullptr) const;
    Offer formChoice(Art art, bool hidden) const;
    void reroll(ChessRunRandom& rng, Offer& offer);
    void take(Choice choice);

private:
    Hero hero_;
    Stage page_;
    Studies studies_;
    Table<Perk, int> perks_;
    Table<Art, int> arts_{};
    Table<InnerSkill, int> innerSkills_{};
    Table<Relic, bool> relics_{};
    Table<Relic, bool> unlocked_{};
    Table<Slot, Piece> outfit_{};
    int collected_{};
    Pairing pairing_{};
    Table<Art, Form> forms_{};
    std::array<Trait, TraitLevels.size()> traits_{};
    Table<Trait, bool> available_{};
    int rerolls_{};
    int growth_{};
    int masteryCount_{};
    int activeLinks_{};
    Attributes stats_{};
    void recalculate();
    Offer generate(ChessRunRandom& rng, Source source, const Offer* previous) const;
};
} // namespace KysChess::Swarm
