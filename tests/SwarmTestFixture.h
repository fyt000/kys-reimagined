#pragma once

#include "SwarmGame.h"
#include "SwarmTestCatalog.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

namespace KysChess::Swarm
{
// Only reuse the two common opening layouts. Every fight owns its own copy,
// including visited sites, alerts, navigation and shrine state.
inline World testWorld(const Expedition& run)
{
    if (run.stage == Stage::Bamboo && !run.legacy.owns(Artifact::Map) &&
        !HiddenFights[id(run.stage)].available(run))
    {
        if (run.seed == 0)
        {
            static const World opening(Expedition{});
            return opening;
        }
        if (run.seed == 124)
        {
            static const World journey(Expedition{.seed = 124});
            return journey;
        }
    }
    return World(run);
}

template<class T>
struct SwarmFixture : T
{
    explicit SwarmFixture(Expedition run = {}, const Table<Perk, int>& perks = {},
        const Catalog& catalog = testCatalog(), Techniques links = {}) :
        T(run, perks, catalog, std::move(links), testWorld(run)) {}
};

using TestCombat = SwarmFixture<Combat>;
struct TestGame : SwarmFixture<Game>
{
    using SwarmFixture<Game>::SwarmFixture;
    Combat& combat() { return const_cast<Combat&>(fight()); }
    Trial& activeTrial() { return const_cast<Trial&>(trial()); }

    void approachChest()
    {
        const auto& world = fight().world;
        const auto chest = std::ranges::find(world.sites(), Source::Chest, &Landmark::source);
        REQUIRE(chest != world.sites().end());
        const auto& room = world.rooms()[chest->room];
        const auto heading = direction(room.center-room.door(-1));
        combat().player.position = room.door(-1)-heading*132;
        for (int i = 0; i < ticks(3); ++i) tick({heading, i == 0});
        REQUIRE(offer());
        REQUIRE(offer()->source == Source::Chest);
    }

    void enterTrial(Source source)
    {
        const auto& sites = fight().world.sites();
        const auto site = std::ranges::find(sites, source, &Landmark::source);
        REQUIRE(site != sites.end());
        combat().player.position = site->position;
        tick({});
        REQUIRE(offer());
        choose(0);
        REQUIRE(trial().source == source);
        REQUIRE(trial().remaining > 0);
    }
};

template<class Pending, class Step>
void advanceWhile(Pending pending, int budget, Step step)
{
    for (int i = 0; i < budget && pending(); ++i) step();
    INFO("Simulation did not finish within " << budget << " steps");
    REQUIRE_FALSE(pending());
}

inline Enemy testTarget(Combat& f, int serial, Pointf position)
{
    return {.position = position, .serial = serial, .radius = 12, .unit = &f.battle.enter(1, 10000)};
}

inline void choosePending(Game& game)
{
    for (int choices = 0; game.offer(); ++choices)
    {
        if (choices == 32) FAIL("Offers did not clear at frame " << game.fight().frame);
        game.choose(0);
    }
}

inline void nextStep(Game& game, Input input = {})
{
    choosePending(game);
    game.tick(input);
}

inline void checkArtDamage(Art art, Form path)
{
    CAPTURE(art, path);
    TestCombat f;
    f.build.take({Gift::Technique, id(art), ArtMax - f.build.rank(art)});
    if (path != Form::None) f.build.take({Gift::Form, id(art), id(path)});
    CHECK_FALSE(f.build.evolved(art));
    f.build.take({Gift::Inner, id(Arts[id(art)].pair)});
    REQUIRE(f.build.evolved(art));
    CHECK(f.build.form(art) == path);
    for (int j = 0; j < 32; ++j)
        f.crowd.enemies.push_back(testTarget(f, j + 1, polar(j * .2f) * 88));
    f.crowd.index({});
    for (f.frame = 1; f.frame <= ticks(2) && !f.player.damage[id(art)]; ++f.frame)
        f.advance();
    CHECK(f.player.damage[id(art)] > 0);
}
} // namespace KysChess::Swarm
