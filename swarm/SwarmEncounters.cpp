#include "SwarmEncounters.h"

#include "SwarmCatalog.h"

#include <algorithm>
#include <utility>

namespace KysChess::Swarm
{
std::array<Sect,3> arrivalOrder(const Expedition& run)
{
    auto order = Territories[id(run.stage)].factions();
    if (run.seed & 1) std::swap(order[1], order[2]);
    return order;
}

Sect championSect(const Expedition& run, int second)
{
    const auto order = arrivalOrder(run);
    return order[(second / ChampionInterval - 1) % order.size()];
}

Sect garrison(Stage stage, Source site)
{
    const auto& region = Territories[id(stage)];
    switch (site)
    {
    case Source::Drum: case Source::Scroll: return region.home;
    case Source::Sword: return region.sword;
    case Source::Bell: return region.bell;
    default: return Sect::Count;
    }
}

Sect reinforcements(const Expedition& run, int second, int roll)
{
    const auto order = arrivalOrder(run);
    const int end = Stages[id(run.stage)].seconds;
    const int start = crossover(run.stage);
    if (second >= start)
    {
        const int wild = 20 + 60 * (std::min(second, end) - start) / (end - start);
        if (roll < wild) return Sect::Count;
        roll = (roll - wild) * 100 / (100 - wild);
    }
    if (second < ChampionInterval || roll < 55) return order[0];
    if (second < 2 * ChampionInterval || roll < 80) return order[1];
    return order[2];
}

Kind recruit(Sect sect, int roll, float progress)
{
    // Freely mixed fighters still use the ordinary encounter budget.
    if (sect == Sect::Count)
        return roll < 18 ? Kind::Runner : roll < 27 ? Kind::Rider : roll < 37 ? Kind::Archer :
            roll < 51 ? Kind::Guard : Kind::Foot;
    const auto form = Sects[id(sect)].formation;
    if (roll >= (form == Formation::Wall ? 68 : 88) && progress > .10f) return Kind::Guard;
    if (roll < (form == Formation::Pincer ? 34 : form == Formation::Serpent ? 26 : 12)) return Kind::Runner;
    if (form == Formation::Fan && roll < 26) return Kind::Archer;
    if (form == Formation::Wedge && roll < 26) return Kind::Rider;
    if (form == Formation::Cross && roll < 32) return roll % 2 ? Kind::Archer : Kind::Rider;
    if (form == Formation::Pincer && progress > .25f && roll < 41) return Kind::Rider;
    return Kind::Foot;
}

Roster::Roster(const Catalog& catalog) : catalog_(catalog), deck_(catalog.cast) {}

Appearance Roster::draw(Sect sect, Kind kind, ChessRunRandom& random, bool captain)
{
    if (sect != Sect::Count)
    {
        const auto& uniforms = catalog_.garrisons[id(sect)];
        if (kind == Kind::Elite || kind == Kind::Keeper) return uniforms.elite;
        if (kind == Kind::Champion) return uniforms.champion;
        if (captain || kind == Kind::Duelist) return uniforms.ranks[2];
        if (kind == Kind::Guard) return uniforms.guard;
        const bool skirmisher = kind == Kind::Runner || kind == Kind::Rider || kind == Kind::Archer ||
            (kind == Kind::Echo && sect == Sect::Venoms);
        return uniforms.ranks[skirmisher ? 1 : 0];
    }
    if (!left_) left_ = deck_.size();
    const int i = random.nextInt(ChessRngStream::EnemyEquipment, int(left_));
    std::swap(deck_[i], deck_[--left_]);
    return deck_[left_];
}

Pointf station(Formation formation, int rank)
{
    if (!rank) return {};
    const float side = rank % 2 ? -1.f : 1.f;
    const int n = (rank + 1) / 2;
    switch (formation)
    {
    case Formation::Serpent:
        return {side * 27 + 66 * std::sin(n * 1.34f), 49.f * n};
    case Formation::Fan:
        return {side * 43 * n, -14.f * n - 2.f * n * n};
    case Formation::Wedge:
        return {side * 34 * n, 33.f * n};
    case Formation::Pincer:
        return {side * (78 + 18 * n), -112.f + 38 * (n - 1)};
    case Formation::Wall:
        return {side * 42 * n, -47.f + 6 * (n % 2)};
    case Formation::Cross:
        return {side * 37 * n, side * 24 * n};
    case Formation::Count: std::unreachable();
    }
    std::unreachable();
}

Pointf formationOffset(Pointf forward, Pointf slot)
{
    return Pointf{-forward.y, forward.x} * slot.x - forward * slot.y;
}
} // namespace KysChess::Swarm
