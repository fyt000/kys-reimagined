#include "SwarmGame.h"
#include "SwarmPerformance.h"
#include "SwarmSight.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <utility>

using namespace KysChess::Swarm;

namespace
{
constexpr std::array TestHeads{5, 7, 11, 13, 21, 27, 35, 102, 250, 399, 553, 899};

Enemy dummy(int serial, Pointf position)
{
    return {.position = position, .serial = serial, .radius = 12, .hp = 10000, .maxHp = 10000};
}

void takeFirstAndMove(Game& game, Input input)
{
    while (game.offer()) game.choose(0);
    game.tick(input);
}
}

TEST_CASE("Crowded fights bound leg detail by local density independently of spawn order", "[swarm][timing]")
{
    CrowdDetail sparse(false), dense(false), reverse(false), fast(true);
    for (int i = 0; i < Crowd::Capacity; ++i)
    {
        sparse.observe(1000.f + i);
        dense.observe(float(i));
        reverse.observe(float(Crowd::Capacity-1-i));
        fast.observe(float(i));
    }
    CHECK(sparse.radius() == CrowdDetail(false).radius());
    CHECK(dense.radius() == reverse.radius());
    CHECK(dense.radius() < sparse.radius());
    CHECK(fast.radius() < dense.radius());
    CHECK(fast.radius() > 0);
    CrowdDetail circle(false);
    for (int i = 0; i < Crowd::Capacity; ++i) circle.observe(160);
    CHECK(circle.radius() <= 160);
}

TEST_CASE("Swarm reduces rendering after sustained overload and recovers with headroom", "[swarm][timing]")
{
    FrameBudget budget(144);
    CHECK(budget.allowsAcrylic());
    const auto frame = 1000./144;
    CHECK(std::abs(budget.interval()*FrameBudget::WorkFraction - 5.5) < .00001);
    for (int i = 0; i < 60; ++i) budget.record(i < 3 ? 7 : 4, frame);
    CHECK_FALSE(budget.reduced());
    for (int i = 0; i < 60; ++i) budget.record(i < 4 ? 5.6 : 4, frame);
    REQUIRE(budget.reduced());
    CHECK_FALSE(budget.allowsAcrylic());
    for (int i = 0; i < 1440; ++i) budget.record(4, frame);
    CHECK(budget.reduced());
    for (int i = 0; i < 720; ++i) budget.record(2, frame);
    CHECK(budget.reduced());
    for (int i = 0; i < 240; ++i) budget.record(2, frame);
    CHECK_FALSE(budget.reduced());
    // A fast CPU can still miss refreshes when the GPU stalls.
    for (int i = 0; i < 60; ++i) budget.record(1, 2*frame);
    CHECK(budget.reduced());
    budget.cycle();
    REQUIRE(budget.mode() == FrameBudget::Mode::Fast);
    CHECK(budget.reduced());
    CHECK_FALSE(budget.allowsAcrylic());
    budget.cycle();
    REQUIRE(budget.mode() == FrameBudget::Mode::Detailed);
    CHECK(budget.allowsAcrylic());
    for (int i = 0; i < 120; ++i) budget.record(10, 2*frame);
    CHECK_FALSE(budget.reduced());
    budget.cycle();
    CHECK(budget.mode() == FrameBudget::Mode::Automatic);
    CHECK(budget.reduced());
}

TEST_CASE("A slow panel, device suspension or a capture clock does not cause spurious detail changes", "[swarm][timing]")
{
    FrameBudget budget(60);
    for (int i = 0; i < 120; ++i) budget.record(9, 1000./60);
    CHECK_FALSE(budget.reduced());
    for (int i = 0; i < 120; ++i) budget.record(2, 1000./120);
    CHECK(std::abs(budget.interval() - 1000./120) < .00001);
    for (int i = 0; i < 60; ++i)
    {
        budget.record(1, 500);
        budget.record(0, 1000./60);
    }
    CHECK_FALSE(budget.reduced());
    FrameBudget software(0, true);
    CHECK(software.reduced());
    software.cycle();
    software.cycle();
    CHECK_FALSE(software.reduced());
    CHECK_FALSE(software.allowsAcrylic());
    FrameBudget fast(240);
    CHECK(fast.interval() == FrameBudget::Fastest);
}

TEST_CASE("Swarm samples continuous motion at display rate with 60 combat ticks a second", "[swarm][timing]")
{
    Game reference({.seed = 124}, {}, TestHeads);
    const Input move{{1, 0}};
    for (int i = 0; i < TickRate; ++i) takeFirstAndMove(reference, move);
    for (int rate : {30, 60, 90, 120, 144, 165, 240})
    {
        CAPTURE(rate);
        DisplayClock clock;
        Game game({.seed = 124}, {}, TestHeads);
        const auto& f = game.fight();
        float last{};
        for (int i = 1; i <= rate; ++i)
        {
            for (int steps = clock.advance(1000./rate); steps > 0; --steps)
                takeFirstAndMove(game, move);
            const auto sample = clock.sample();
            const auto p = sample.position(f.player);
            REQUIRE(p.x > last);
            last = p.x;
            REQUIRE(std::abs(sample.tick(f.frame) - float(i)*TickRate/rate) < .00001f);
        }
        CHECK(clock.advance(0) == 0);
        CHECK(f.frame == TickRate);
        CHECK(last == reference.fight().player.position.x);
        CHECK(f.record.kills == reference.fight().record.kills);
        CHECK(f.crowd.enemies.size() == reference.fight().crowd.enemies.size());
    }
    DisplayClock clock;
    CHECK(clock.advance(-1) == 0);
    CHECK(clock.advance(2000) == 6);
    CHECK(clock.sample().phase == 1.f);
}

TEST_CASE("Swarm moving attacks, fallen enemies and respawns have local interpolation endpoints", "[swarm][timing]")
{
    Combat f({}, {});
    f.crowd.index({});
    const Pointf from{90, 75};
    f.shoot(from, {240, 0}, 2);
    const FrameSample half{.5f};
    CHECK(half.position(f.missiles.front()).x == from.x);
    auto enemy = dummy(7, from);
    enemy.impact = {1, 0};
    f.knockAway(enemy);
    const auto launch = f.bodies.front().height;
    f.advance();
    REQUIRE(f.missiles.size() == 1);
    CHECK(half.position(f.missiles.front()).x == from.x + 2);
    const auto& body = f.bodies.front();
    CHECK(half.position(body).x > from.x);
    CHECK(half.position(body).x < body.position.x);
    CHECK(half.height(body) > launch);
    CHECK(half.height(body) < body.height);

    Game game({.seed = 124}, {}, TestHeads);
    auto& distant = const_cast<Enemy&>(game.fight().crowd.enemies.front());
    distant.position = {3000,3000};
    game.tick({});
    const auto& returned = game.fight().crowd.enemies.front();
    CHECK(lengthSquared(returned.position) < 1310*1310);
    CHECK(lengthSquared(half.position(returned)-returned.position) == 0);
}

TEST_CASE("Swarm worlds are seeded and discoverable, with solid props clear of landmarks", "[swarm]")
{
    World a({.seed = 31}), b({.seed = 31}), c({.seed = 32});
    REQUIRE(a.sites().size() > 150);
    REQUIRE(a.sites().size() == b.sites().size());
    CHECK(a.sites()[6].position.x != c.sites()[6].position.x);
    std::set<Source> kinds;
    for (int i = 0; i < int(a.sites().size()); ++i)
    {
        const auto& site = a.sites()[i];
        REQUIRE(lengthSquared(site.position - b.sites()[i].position) == 0);
        REQUIRE(site.source == b.sites()[i].source);
        kinds.insert(site.source);
        auto position = site.position;
        a.resolve(position, 13, {1, 0});
        CHECK(lengthSquared(position - site.position) == 0);
        if (site.source == Source::Shrine)
        {
            CHECK_FALSE(a.visit(position));
            CHECK(a.nearest(position) != &site);
            a.openShrine();
            CHECK(a.nearest(position) == &site);
        }
        CHECK(a.visit(position) == site.source);
        CHECK_FALSE(a.visit(position));
    }
    CHECK(kinds.size() == id(Source::Count)-1);
    CHECK(a.nearest({}) == nullptr);
    Pointf position{30000, -30000};
    a.resolve(position, 13, {});
    CHECK(position.x == World::Extent - 13);
    CHECK(position.y == -World::Extent + 13);
}

TEST_CASE("A single hidden archive per Swarm stage can be found by clue or proximity", "[swarm]")
{
    for (int stage = 0; stage < id(Stage::Count); ++stage)
    {
        CAPTURE(stage);
        World world({.stage = Stage(stage), .seed = 2718});
        REQUIRE(std::ranges::count(world.sites(), Source::Scroll, &Landmark::source) == 1);
        REQUIRE(std::ranges::all_of(world.sites(), [&](const auto& site) { return world.trail(site.position) > .9f; }));
        CHECK_FALSE(world.scrollKnown());
        const auto& scroll = world.scroll();
        CHECK_FALSE(world.marked(scroll, false));
        CHECK(scroll.position.norm() > World::RevealRange);
        const auto stone = std::ranges::find(world.sites(), Source::Stele, &Landmark::source);
        REQUIRE(stone != world.sites().end());
        CHECK(world.visit(stone->position) == Source::Stele);
        CHECK(world.marked(scroll, false));
        CHECK(world.visit(scroll.position) == Source::Scroll);
        CHECK_FALSE(world.marked(scroll, false));
        CHECK_FALSE(world.visit(scroll.position));

        World nearby({.stage = Stage(stage), .seed = 2718});
        CHECK_FALSE(nearby.visit(scroll.position + Pointf{300, 0}));
        CHECK(nearby.scrollKnown());
        const auto drum = std::ranges::find(nearby.sites(), Source::Drum, &Landmark::source);
        REQUIRE(drum != nearby.sites().end());
        CHECK_FALSE(nearby.visit(drum->position, true));
        CHECK(nearby.nearest(drum->position, true) != &*drum);
        CHECK(nearby.visit(drum->position) == Source::Drum);
    }
}

TEST_CASE("Swarm uses the connected subscene footprint for its floor, walls and both doors", "[swarm][map]")
{
    World world({.stage = Stage::Bamboo, .seed = 124});
    REQUIRE(world.rooms().size() > 50);
    bool bothOrientations[2]{};
    bool wider{};
    for (const auto& room : world.rooms())
    {
        bothOrientations[room.sideDoor] = true;
        wider |= room.halfX != room.halfY;
        REQUIRE(world.sites()[room.site].room == &room - world.rooms().data());
        REQUIRE(room.distance(world.sites()[room.site].position) < -1);
        bool consistent = true;
        for (int y = -room.halfY; y <= room.halfY; ++y)
            for (int x = -room.halfX; x <= room.halfX; ++x)
            {
                const auto p = room.center + World::tile(x,y);
                consistent &= world.surfaceAt(p) == room.floor();
                consistent &= world.wallAt(p,0) == room.wall(x,y);
                if (!room.wall(x,y)) continue;
                consistent &= room.ports(x,y) != 0;
                if (room.ports(x,y) & 2) consistent &= (room.ports(x+1,y) & 8) != 0;
                if (room.ports(x,y) & 4) consistent &= (room.ports(x,y+1) & 1) != 0;
            }
        CHECK(consistent);
        for (const int side : {-1,1})
        {
            const auto door = room.door(side);
            REQUIRE_FALSE(world.wallAt(door,33));
            const auto outward = direction(door - room.center);
            CHECK(world.trail(door + outward * 87) > .8f);
        }
    }
    CHECK(bothOrientations[0]);
    CHECK(bothOrientations[1]);
    CHECK(wider);
}

TEST_CASE("The Swarm pursuit field routes a boss and a normal fighter through an opening", "[swarm][map]")
{
    World world({.seed = 124});
    for (const auto& room : std::span(world.rooms()).first(4))
    {
        world.routeTo(room.center);
        for (float size : {12.f, 33.f})
            for (int i = 0; i < 8; ++i)
            {
                auto p = room.center + polar(i*.785398f)*400;
                for (int t = 0; t < 540 && (p-room.center).norm() > 16; ++t)
                {
                    const auto move = world.pursuit(p, room.center)*2.f;
                    p += move;
                    world.resolve(p, size, move);
                }
                CAPTURE(room.site, size, i);
                CHECK((p-room.center).norm() <= 16.f);
            }
    }
}

TEST_CASE("Swarm fog, incoming shots and moving lights share subscene occlusion", "[swarm][fog][lighting]")
{
    Combat f({.seed = 124}, {});
    f.crowd.index({});
    const auto& room = f.world.rooms().front();
    const auto eye = room.center;
    const auto across = direction(room.door(1)-eye);
    const auto closed = direction(World::tile(0,1));
    const auto beyondDoor = eye + across*260;
    const auto beyondWall = eye + closed*260;
    Sight sight;
    sight.update(f.world, eye, {}, true);
    REQUIRE(sight.visible(beyondDoor));
    CHECK_FALSE(sight.visible(beyondWall));
    CHECK_FALSE(sight.known(beyondWall));
    CHECK(sight.known(beyondDoor));
    const auto revision = sight.revision();
    sight.update(f.world, eye, {}, true);
    CHECK(sight.revision() == revision);

    const auto lit = [&](Pointf point, bool ground) {
        return sight.field().surfaceLight(sight.local(point),ground).diffuse.r;
    };
    std::array light{BattleFogLight{sight.local(eye), 384.f, {255, 64, 24, 255}, 1.f, 1.f}};
    sight.setLights(light);
    CHECK(lit(beyondDoor,true) > 0);
    CHECK(lit(beyondDoor,false) > 0);
    CHECK(lit(beyondWall,true) == 0);
    CHECK(lit(beyondWall,false) == 0);
    light.front().position = sight.local(beyondWall);
    sight.setLights(light);
    CHECK(lit(beyondWall,true) > 0);
    CHECK(lit(eye,false) == 0);
    CHECK_FALSE(sight.visible(beyondWall));

    f.player.position = eye;
    f.shoot(beyondWall, -closed*300, 20);
    for (int i = 0; i < 56; ++i) f.advance();
    CHECK(f.missiles.empty());
    CHECK(f.player.hp == f.build.stats().life);
    f.shoot(beyondDoor, -across*300, 20);
    for (int i = 0; i < 56; ++i) f.advance();
    CHECK(f.player.hp == f.build.stats().life-20);

    const Pointf distant{8496, -8862};
    sight.update(f.world, distant, {}, true);
    CHECK(sight.visible(distant));
    CHECK_FALSE(sight.visible(eye));
    CHECK(sight.known(eye));
    CHECK_FALSE(sight.known({-9000,7850}));
    sight.update(f.world, distant, {}, false);
    CHECK(sight.visible(eye));
    CHECK(sight.known({-9000,7850}));
}

TEST_CASE("Swarm weather is continuous, seeded and independent of the encounter clock", "[swarm][map]")
{
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        World world({.stage = Stage(i), .seed = 99});
        std::set<Weather> skies;
        auto last = world.climate(0, {});
        bool blended{};
        float darkest{}, lightest = 1;
        for (int t = 1; t < ticks(150); ++t)
        {
            auto current = world.climate(t, {});
            skies.insert(current.sky);
            darkest = std::max(darkest, current.night);
            lightest = std::min(lightest, current.night);
            float total{};
            for (int j = 0; j < id(Weather::Count); ++j)
            {
                total += current.weight[j];
                if (std::abs(current.weight[j]-last.weight[j]) > .01f) FAIL("Abrupt weather shift");
                blended |= current.weight[j] > .1f && current.weight[j] < .9f;
            }
            if (std::abs(total-1) > .00001f || std::abs(last.night-current.night) > .01f) FAIL("Invalid weather blend");
            last = current;
        }
        REQUIRE(skies.size() >= 3);
        CHECK(blended);
        CHECK(darkest-lightest > .3f);
        CHECK(world.climate(ticks(150)-1, {}).weight == last.weight);
    }
}

TEST_CASE("Swarm pond borders never connect across a missing neighbor", "[swarm][map]")
{
    World world({.seed = 15});
    std::set<int> codes;
    for (int y = -113; y < 114; ++y)
        for (int x = -113; x < 114; ++x)
        {
            if (world.surface(x,y) != Surface::Pond) continue;
            const int mask = world.shore(x,y);
            bool inPool{};
            codes.insert(mask);
            const int edges = (world.surface(x,y-1) != Surface::Pond)
                | (world.surface(x,y+1) != Surface::Pond) << 1
                | (world.surface(x-1,y) != Surface::Pond) << 2
                | (world.surface(x+1,y) != Surface::Pond) << 3;
            if ((mask & 15) != edges) FAIL("Mismatched water rim");
            for (int i = 0; i < 2; ++i)
                for (int j = 0; j < 2; ++j)
                {
                    const bool connected = world.surface(x,y+2*i-1) == Surface::Pond
                        && world.surface(x+2*j-1,y) == Surface::Pond;
                    const bool corner = connected && world.surface(x+2*j-1,y+2*i-1) != Surface::Pond;
                    if (bool(mask & (16 << (2*i+j))) != corner) FAIL("Disconnected shoreline corner");
                    inPool |= connected && !corner;
                }
            if (!inPool) FAIL("Stray water tile");
        }
    CHECK(codes.contains(0));
    // Cover every outer edge, outward bend and inward bend of an uninterrupted pool.
    for (int mask : {1,2,4,8,5,6,9,10,16,32,64,128}) CHECK(codes.contains(mask));
}

TEST_CASE("A fallen Swarm enemy flies along the impact, lands, lingers and fades", "[swarm][combat]")
{
    Combat f({}, {});
    f.crowd.index({});
    auto target = dummy(7, {0, 90});
    target.finalDamage = 32;
    target.impact = {-1,0};
    target.head = 35;
    f.knockAway(target);
    REQUIRE(f.bodies.size() == 1);
    const auto& body = f.bodies.front();
    CHECK_FALSE(body.right);
    const float launch = body.height;
    f.advance();
    CHECK(body.height > launch);
    CHECK(body.position.x < target.position.x);
    CHECK(body.position.y == target.position.y);
    for (int i = 0; i < ticks(1) && !body.grounded; ++i) f.advance();
    REQUIRE(body.grounded == 1);
    CHECK(body.height == 0);
    for (int i = 1; i < Fallen::Rest; ++i) f.advance();
    CHECK(body.opacity() == 1.f);
    const auto settled = body.position;
    for (int i = 0; i < Fallen::Fade/2; ++i) f.advance();
    CHECK(body.opacity() < .55f);
    CHECK(body.opacity() > .45f);
    CHECK(lengthSquared(body.position-settled) == 0);
    for (int i = 0; i < Fallen::Fade; ++i) f.advance();
    CHECK(f.bodies.empty());
    for (int i = 0; i < 3*Combat::BodyLimit; ++i)
    {
        target.head = i;
        f.knockAway(target);
    }
    CHECK(std::ranges::all_of(f.bodies, [](const Fallen& b) { return b.head >= 2*Combat::BodyLimit; }));
    CHECK(f.bodies.size() == Combat::BodyLimit);
    CHECK(f.crowd.enemies.empty());
}

TEST_CASE("Swarm draws never overflow slots, offer duplicates or sell a useless reroll", "[swarm]")
{
    KysChess::ChessRunRandom rng(99);
    Build build(Hero::Wanderer, {});
    auto first = build.draw(rng, Source::Level);
    const auto original = first;
    build.reroll(rng, first);
    for (auto choice : first.cards) CHECK_FALSE(std::ranges::contains(original.cards, choice));
    CHECK(build.rerolls() == 2);
    for (int i = 0; i < 128; ++i)
    {
        const auto offer = build.draw(rng, Source::Level);
        const auto& cards = offer.cards;
        CHECK(cards[0] != cards[1]);
        CHECK(cards[1] != cards[2]);
        CHECK(cards[2] != cards[0]);
        build.take(cards[0]);
        REQUIRE(build.artCount() <= ArtLimit);
        REQUIRE(build.manualCount() <= ManualLimit);
    }
    CHECK(build.artCount() == ArtLimit);
    CHECK(build.manualCount() == ManualLimit);
    CHECK_FALSE(build.canReroll(build.draw(rng, Source::Level)));
    for (int i = 0; i < RelicLimit; ++i)
    {
        const auto treasure = build.draw(rng, Source::Chest).cards[0];
        REQUIRE(treasure.gift == Gift::Treasure);
        build.take(treasure);
    }
    CHECK(build.relicCount() == RelicLimit);
    CHECK(build.draw(rng, Source::Chest).cards[0].gift == Gift::Power);
}

TEST_CASE("Each Swarm art evolves with its own manual and damages real targets", "[swarm]")
{
    for (int i = 0; i < id(Art::Count); ++i)
    {
        CAPTURE(i);
        Combat f({}, {});
        const auto art = Art(i);
        f.build.take({Gift::Technique, i, ArtMax - f.build.rank(art)});
        CHECK_FALSE(f.build.evolved(art));
        f.build.take({Gift::Inner, id(Arts[i].pair)});
        REQUIRE(f.build.evolved(art));
        for (int j = 0; j < 32; ++j)
            f.crowd.enemies.push_back(dummy(j + 1, polar(j * .2f) * 90));
        f.crowd.index({});
        for (int t = 0; t < ticks(2); ++t)
        {
            ++f.frame;
            f.advance();
        }
        CHECK(f.player.damage[i] > 0);
    }
}

TEST_CASE("Swarm close-range arts wait for an enemy within the actual attack radius", "[swarm]")
{
    for (const auto [art, distance] : {std::pair{Art::Blade, 153.f}, std::pair{Art::Stars, 246.f},
                                       std::pair{Art::Frost, 235.f}})
    {
        CAPTURE(art);
        Combat f({}, {});
        f.build.take({Gift::Technique, id(art)});
        f.crowd.enemies.push_back(dummy(1, {distance, 0}));
        f.crowd.index({});
        ++f.frame;
        f.advance();
        CHECK(f.player.damage[id(art)] == 0);
        CHECK(f.player.casting != art);
        f.crowd.enemies.front().position = {94, 0};
        f.crowd.index({});
        for (int i = 0; i < 5; ++i)
        {
            ++f.frame;
            f.advance();
        }
        CHECK(f.player.damage[id(art)] > 0);
    }
}

TEST_CASE("Swarm tracks each staff target once at the maximum chain length", "[swarm]")
{
    Combat f({.hero = Hero::Prince}, {});
    f.build.take({Gift::Technique, id(Art::Staff), ArtMax});
    f.build.take({Gift::Inner, id(Manual::Precision)});
    f.build.take({Gift::Inner, id(Manual::Volley), ManualMax});
    f.build.take({Gift::Treasure, id(Relic::Bow)});
    for (int i = 0; i < 40; ++i)
        f.crowd.enemies.push_back(dummy(i + 1, {float((i + 1) * 20), 0}));
    f.crowd.index({});
    f.advance();
    std::set<float> targets;
    for (const auto& effect : f.effects)
        if (effect.kind == Visual::Chain) REQUIRE(targets.insert(effect.end.x).second);
    CHECK(targets.size() == 28);
}

TEST_CASE("Swarm grid includes large targets across cell boundaries and negative coordinates", "[swarm]")
{
    Crowd crowd;
    for (int i = 0; i < Crowd::Capacity; ++i)
    {
        auto e = dummy(i + 1, {float(i % 40 * 61 - 1250), float(i / 40 * 61 - 1250)});
        e.radius = i % 8 == 0 ? 33.f : 13.f;
        crowd.enemies.push_back(e);
    }
    crowd.index({-15, 20});
    for (Pointf origin : {Pointf{}, Pointf{-410, 510}, Pointf{901, -905}})
    {
        std::set<int> nearby, expected;
        crowd.within(origin, 155, [&](Enemy& e) { nearby.insert(e.serial); });
        for (const auto& e : crowd.enemies)
            if ((origin - e.position).norm() <= 155 + e.radius) expected.insert(e.serial);
        CHECK(nearby == expected);
    }
}

TEST_CASE("Swarm choices freeze the clock and fixed input reproduces a run", "[swarm]")
{
    const Expedition start{.seed = 1234};
    Game a(start, {}, TestHeads), b(start, {}, TestHeads);
    std::set<int> seen;
    for (const auto& e : a.fight().crowd.enemies) seen.insert(e.head);
    CHECK(seen.size() == TestHeads.size());
    for (int i = 0; i < 240; ++i)
    {
        const Input input{{1, .33f}, i == 0};
        a.tick(input);
        b.tick(input);
    }
    REQUIRE(a.offer());
    REQUIRE(b.offer());
    CHECK(a.fight().frame < 240);
    CHECK(a.fight().player.dashDelay > 0);
    CHECK(a.offer()->source == Source::Chest);
    CHECK(a.offer()->cards == b.offer()->cards);
    const int frame = a.fight().frame;
    a.tick({});
    CHECK(a.fight().frame == frame);
    a.choose(0);
    b.choose(0);
    CHECK(a.fight().build.relicCount() == 1);
    for (int i = 0; i < 360; ++i)
    {
        if (a.offer())
        {
            REQUIRE(b.offer());
            CHECK(a.offer()->cards == b.offer()->cards);
            a.choose(1);
            b.choose(1);
        }
        a.tick({});
        b.tick({});
    }
    CHECK(a.fight().record.kills == b.fight().record.kills);
    CHECK(a.fight().player.hp == b.fight().player.hp);
    a.retreat();
    a.tick({});
    CHECK(a.outcome() == Outcome::Retreat);
}

TEST_CASE("Swarm damage respects invulnerability and a single revive", "[swarm]")
{
    Combat f({}, {});
    f.build.take({Gift::Treasure, id(Relic::Snow)});
    f.dash();
    f.wound(1000);
    CHECK(f.player.hp == f.build.stats().life);
    f.player.immunity = 0;
    f.wound(1000);
    CHECK(f.player.revived);
    CHECK(f.player.hp == f.build.stats().life / 2);
    f.player.immunity = 0;
    f.wound(1000);
    CHECK(f.player.hp <= 0);
}

TEST_CASE("Swarm manuscripts change actions independently of the equipped martial arts", "[swarm]")
{
    SECTION("The bamboo counter fires only on landing and does not inflate sword statistics")
    {
        Combat f({.page = Stage::Bamboo}, {});
        f.crowd.enemies.push_back(dummy(1, {70, 0}));
        f.crowd.index({});
        f.advance();
        auto& target = f.crowd.enemies.front();
        CHECK(target.hp == target.maxHp);
        f.player.landed = true;
        f.advance();
        CHECK(target.hp < target.maxHp);
        CHECK(target.momentum.x > 0);
        CHECK(f.player.damage[id(Art::Swords)] == 0);
    }
    SECTION("A peach page releases twelve independent projectiles")
    {
        Combat f({.page = Stage::Peach}, {});
        f.frame = ticks(6) - 1;
        f.advance();
        CHECK(f.missiles.empty());
        ++f.frame;
        f.advance();
        CHECK(f.missiles.size() == 12);
        CHECK(std::ranges::all_of(f.missiles, &Missile::secondary));
    }
    SECTION("The summit page adds three pierces to normal attacks")
    {
        Combat base({}, {}), page({.page = Stage::Summit}, {});
        for (auto* f : {&base, &page})
        {
            f->crowd.enemies.push_back(dummy(1, {160, 0}));
            f->crowd.index({});
            f->advance();
            REQUIRE(f->missiles.size() == 1);
        }
        CHECK(page.missiles.front().pierce == base.missiles.front().pierce + 3);
    }
    SECTION("Snow freezes foot soldiers and cancels nearby incoming shots only")
    {
        Combat f({.page = Stage::Snow}, {});
        f.crowd.enemies = {dummy(1, {100, 0}), dummy(2, {-90, 0}), dummy(3, {400, 0})};
        f.crowd.enemies[1].kind = Kind::Elite;
        f.crowd.index({});
        for (auto x : {14.f, 120.f, 320.f}) f.shoot({x, 0}, {-60, 0}, 10);
        f.advance();
        CHECK(f.crowd.enemies[0].frozen == ticks(1));
        CHECK_FALSE(f.crowd.enemies[1].frozen);
        CHECK_FALSE(f.crowd.enemies[2].frozen);
        CHECK(std::ranges::count(f.missiles, Art::Count, &Missile::art) == 1);
    }
    SECTION("The sanctuary page heals and burns only below half life")
    {
        Combat f({.page = Stage::Sanctum}, {});
        f.frame = ticks(3);
        f.player.hp /= 2;
        const auto half = f.player.hp;
        f.advance();
        CHECK(f.player.hp == half);
        --f.player.hp;
        f.frame += ticks(3);
        f.crowd.enemies.push_back(dummy(1, {100, 0}));
        f.crowd.index({});
        f.advance();
        CHECK(f.player.hp == half + 3);
        CHECK(f.crowd.enemies.front().hp < 10000);
        CHECK(f.player.damage[id(Art::Flames)] == 0);
    }
    SECTION("Palace mastery still requires the correct manual")
    {
        Build build(Hero::Wanderer, {}, Stage::Palace);
        build.take({Gift::Technique, id(Art::Fist), 3});
        CHECK_FALSE(build.evolved(Art::Fist));
        build.take({Gift::Inner, id(Manual::Force)});
        CHECK(build.evolved(Art::Fist));
    }
}

TEST_CASE("Swarm pickup compaction preserves value and the newest drop position", "[swarm]")
{
    Combat f({}, {});
    for (int i = 1; i <= 2400; ++i)
    {
        const auto kind = i % 12 == 0 ? Loot::Chest : Loot::Jade;
        f.drop({float(i % 120 * 90), float(i / 120 * 90)}, kind, 1);
    }
    CHECK(f.loot.size() < 1000);
    CHECK(f.loot.back().position.x == 0);
    CHECK(f.loot.back().position.y == 1800);
    int jade{}, chests{};
    for (const auto& drop : f.loot)
        (drop.kind == Loot::Jade ? jade : chests) += drop.value;
    CHECK(jade == 2200);
    CHECK(chests == 200);
}

TEST_CASE("Jade clustering keeps a magnet sweep separate from new loot", "[swarm]")
{
    Combat f({}, {});
    for (int i = 0; i < 128; ++i) f.drop({float(-500 - i), 0}, Loot::Jade, 1);
    f.drop({}, Loot::Jade, 3);
    f.loot.back().pulled = true;
    f.drop({4, 0}, Loot::Jade, 2);
    f.drop({9, 0}, Loot::Jade, 2);
    REQUIRE(f.loot.size() == 130);
    CHECK(f.loot[128].pulled);
    CHECK(f.loot[128].value == 3);
    CHECK_FALSE(f.loot.back().pulled);
    CHECK(f.loot.back().value == 4);
}

TEST_CASE("Swarm enemy warnings survive saturated ground effects and relic hits are separate", "[swarm]")
{
    Combat f({}, {});
    f.build.take({Gift::Treasure, id(Relic::Gourd)});
    for (int i = 0; i < 300; ++i) f.dash();
    f.hazard({}, 80, 1, 15);
    REQUIRE(f.fields.back().hostile);
    f.player.immunity = 0;
    f.crowd.enemies.push_back(dummy(1, {100, 0}));
    f.crowd.index({});
    f.advance();
    CHECK(f.player.hp == f.build.stats().life - 15);
    CHECK(f.crowd.enemies.front().hp < 10000);
    CHECK(f.player.damage[id(Art::Venom)] == 0);
}

TEST_CASE("A Swarm drum trial rewards time in the circle and expires away from it", "[swarm]")
{
    Game game({.seed = 124}, {}, TestHeads);
    const auto& f = game.fight();
    const auto drum = std::ranges::find(f.world.sites(), Source::Drum, &Landmark::source);
    REQUIRE(drum != f.world.sites().end());
    while (!game.trial().remaining && f.frame < ticks(8))
    {
        if (game.offer()) game.choose(0);
        else game.tick({drum->position - f.player.position});
    }
    REQUIRE(game.trial().remaining == Trial::Duration);
    REQUIRE(game.trial().destination());
    CHECK(lengthSquared(*game.trial().destination() - game.trial().position) == 0);
    SECTION("Hold the circle")
    {
        for (int i = 0; i < Trial::Required; ++i)
            takeFirstAndMove(game, {polar(i * .055f)});
        CHECK(game.trial().remaining == 0);
        CHECK(game.trial().progress == Trial::Required);
        CHECK_FALSE(game.trial().destination());
        CHECK(f.record.trials == 1);
    }
    SECTION("Leave the circle")
    {
        for (int i = 0; i < Trial::Duration; ++i)
            takeFirstAndMove(game, {{1, 0}});
        CHECK(game.trial().remaining == 0);
        CHECK(game.trial().progress < Trial::Required);
        CHECK_FALSE(game.trial().destination());
        CHECK(f.record.trials == 0);
    }
}

TEST_CASE("Swarm sword and bell trials use their own objectives and pause for choices", "[swarm][combat]")
{
    Table<Perk, int> trained;
    trained.fill(PerkMax);
    Game game({.hero = Hero::Beggar, .seed = 124}, trained, TestHeads);
    const auto& f = game.fight();
    const auto& trial = game.trial();
    const auto playTo = [&](Pointf target) {
        for (int i = 0; i < ticks(9) && game.outcome() == Outcome::Playing && !trial.remaining; ++i)
        {
            if ((target-f.player.position).norm() < 6) break;
            takeFirstAndMove(game, {target-f.player.position});
        }
    };

    SECTION("Three marked swordsmen must all fall")
    {
        const auto sword = std::ranges::find(f.world.sites(), Source::Sword, &Landmark::source);
        REQUIRE(sword != f.world.sites().end());
        playTo(sword->position);
        REQUIRE(trial.source == Source::Sword);
        REQUIRE(trial.remaining > 0);
        CHECK_FALSE(trial.destination());
        CHECK(std::ranges::count(f.crowd.enemies, Kind::Duelist, &Enemy::kind) == 3);
        while (trial.remaining && game.outcome() == Outcome::Playing)
            takeFirstAndMove(game, {polar(f.frame*.038f)});
        CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Duelist, &Enemy::kind));
        CHECK(trial.progress == 3);
        CHECK(f.record.trials == 1);
    }

    SECTION("Only the lit seal counts, and a missed deadline earns no chest")
    {
        const auto bell = std::ranges::find(f.world.sites(), Source::Bell, &Landmark::source);
        REQUIRE(bell != f.world.sites().end());
        playTo({0, 620});
        playTo(bell->position);
        REQUIRE(trial.source == Source::Bell);
        REQUIRE(trial.remaining > 0);
        for (int i = 0; i < ticks(2); ++i)
            takeFirstAndMove(game, {trial.seals[2] - f.player.position});
        REQUIRE((trial.seals[2] - f.player.position).norm() < Trial::Touch);
        REQUIRE(trial.progress == 0);
        SECTION("Follow the sequence")
        {
            while (trial.remaining && game.outcome() == Outcome::Playing)
            {
                REQUIRE(trial.destination());
                REQUIRE(lengthSquared(*trial.destination() - trial.seals[trial.progress]) == 0);
                takeFirstAndMove(game, {*trial.destination() - f.player.position});
            }
            CHECK(trial.progress == 3);
            CHECK_FALSE(trial.destination());
            CHECK(f.record.trials == 1);
            REQUIRE(game.offer());
            const int frame = f.frame;
            game.tick({{1,0}, true});
            CHECK(f.frame == frame);
            CHECK(f.record.trials == 1);
        }
        SECTION("Stay outside")
        {
            while (trial.remaining && game.outcome() == Outcome::Playing)
                takeFirstAndMove(game, {{0,1}});
            REQUIRE(game.outcome() == Outcome::Playing);
            CHECK(f.record.trials == 0);
            CHECK(game.notice() == Notice::TrialLost);
        }
    }
}

TEST_CASE("Swarm can end in defeat from incoming attacks without a retreat", "[swarm]")
{
    Game game({.tier = Tier::Abyss, .seed = 124}, {}, TestHeads);
    while (game.outcome() == Outcome::Playing && game.fight().frame < ticks(60))
        takeFirstAndMove(game, {});
    REQUIRE(game.outcome() == Outcome::Defeat);
    CHECK(game.fight().player.hp <= 0);
    const auto frame = game.fight().frame;
    game.tick({{1, 0}, true});
    CHECK(game.fight().frame == frame);
}

TEST_CASE("Following a Swarm stele to its keeper earns the page even on retreat", "[swarm]")
{
    Game game({.seed = 124}, {}, TestHeads);
    const auto& f = game.fight();
    auto& world = f.world;
    const auto stone = std::ranges::find(world.sites(), Source::Stele, &Landmark::source);
    REQUIRE(stone != world.sites().end());
    bool metKeeper{}, reachedEntrance{};
    while (game.outcome() == Outcome::Playing && f.frame < ticks(80) && !f.record.recovered)
    {
        Pointf move = polar(f.frame * .023f);
        if (!world.scroll().visited)
        {
            const auto& from = world.rooms()[stone->room];
            const auto& to = world.rooms()[world.scroll().room];
            const auto exit = from.door(-1) + direction(from.door(-1)-from.center)*105;
            const int side = dot(to.door(1)-to.center, exit-to.center) > 0 ? 1 : -1;
            const auto entry = to.door(side) + direction(to.door(side)-to.center)*86;
            reachedEntrance |= (f.player.position-entry).norm() < 12;
            const auto goal = !world.scrollKnown() ? stone->position :
                from.distance(f.player.position) < 1.65f ? exit :
                reachedEntrance ? world.scroll().position : entry;
            move = goal - f.player.position;
        }
        takeFirstAndMove(game, {move, f.player.lastWound && f.frame - f.player.lastWound == 35});
        metKeeper |= std::ranges::contains(f.crowd.enemies, Kind::Keeper, &Enemy::kind);
    }
    REQUIRE(stone->visited);
    REQUIRE(metKeeper);
    REQUIRE(f.record.recovered);
    CHECK(game.notice() == Notice::Page);
    CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Keeper, &Enemy::kind));
    game.retreat();
    Profile profile;
    const auto reward = profile.settle(f.expedition, game.outcome(), f.record);
    CHECK(reward.newPage);
    CHECK(profile.pageCount() == 1);
    CHECK(profile.victories == 0);
    CHECK(profile.selectedPage() == Stage::Count);
}

TEST_CASE("A full Swarm run reaches all boss phases and wins through normal inputs", "[swarm][integration]")
{
    Game game({.seed = 124}, {}, TestHeads);
    const auto& f = game.fight();
    std::set<int> phases, styles, arrivals;
    while (game.outcome() == Outcome::Playing && f.frame < ticks(250))
    {
        if (const auto* boss = game.boss()) phases.insert(boss->phase);
        if (const auto* champion = game.champion(); champion && styles.insert(champion->style).second)
        {
            arrivals.insert(f.record.seconds);
            CHECK(champion->head == Champions[champion->style].head);
            CHECK(champion->style == game.championStyle(f.record.seconds));
        }
        takeFirstAndMove(game, {polar(f.frame * .0085f), f.player.lastWound && f.frame - f.player.lastWound == 35});
    }
    CHECK(arrivals == std::set<int>{45, 90, 135});
    CHECK(styles.size() == Champions.size());
    CHECK(f.record.champions == 3);
    CHECK(phases.size() == 3);
    CHECK(game.outcome() == Outcome::Victory);
    CHECK(f.record.seconds >= game.bossTime());
    CHECK(f.record.kills > 0);
    CHECK_FALSE(game.boss());
    auto less = f.record;
    less.champions = 0;
    const auto reward = Profile{}.settle(f.expedition, game.outcome(), f.record);
    CHECK(reward.base == Profile{}.settle(f.expedition, game.outcome(), less).base + 24);
}

TEST_CASE("Swarm profiles carry discoveries, one-time awards and training across sessions", "[swarm]")
{
    const auto path = std::filesystem::path("tmp") /
        std::format("swarm-profile-{}.json", std::chrono::steady_clock::now().time_since_epoch().count());
    auto profile = loadProfile(path);
    REQUIRE(profile);
    CHECK_FALSE(profile->unlocked(Hero::Healer));
    CHECK_FALSE(profile->train(Perk::Vigor));
    profile->equipped = id(Stage::Bamboo);
    CHECK_FALSE(profile->valid());
    profile->equipped = -1;
    const Record record{.kills = 110, .seconds = 130, .level = 15, .sites = 7, .recovered = true};
    const auto loss = profile->settle({}, Outcome::Defeat, record);
    CHECK(loss.achieved[id(Feat::First)]);
    CHECK(loss.newPage);
    CHECK(profile->pageCount() == 1);
    profile->equipped = id(Stage::Bamboo);
    CHECK(profile->unlocked(Hero::Healer));
    CHECK_FALSE(profile->unlocked(Hero::Prince));
    const int balance = profile->insight;
    REQUIRE(profile->train(Perk::Vigor));
    CHECK(profile->insight == balance - Profile::price(0));
    REQUIRE(saveProfile(path, *profile));
    const auto second = profile->settle({}, Outcome::Victory, record);
    CHECK_FALSE(second.newPage);
    CHECK_FALSE(second.achieved[id(Feat::First)]);
    CHECK(profile->unlocked(Hero::Prince));
    CHECK(profile->unlocked(Hero::Beggar));
    REQUIRE(saveProfile(path, *profile));
    auto loaded = loadProfile(path);
    REQUIRE(loaded);
    CHECK(loaded->insight == profile->insight);
    CHECK(loaded->perks == profile->perks);
    CHECK(loaded->feats == profile->feats);
    CHECK(loaded->stages[0].victories == 1);
    CHECK(loaded->stages[0].bestTier == 0);
    CHECK(loaded->runs == 2);
    CHECK(loaded->selectedPage() == Stage::Bamboo);
    CHECK(loaded->pageCount() == 1);
    for (int stage = 1; stage < id(Stage::Count); ++stage)
    {
        CHECK_FALSE(loaded->unlocked(Hero::Master));
        loaded->settle({.stage = Stage(stage)}, Outcome::Victory, record);
    }
    CHECK(loaded->unlocked(Hero::Master));
    CHECK(loaded->pageCount() == id(Stage::Count));
    loaded->perks[0] = -1;
    CHECK_FALSE(loaded->valid());
    std::string saved;
    {
        std::ifstream input(path);
        saved.assign(std::istreambuf_iterator<char>(input), {});
    }
    std::ofstream(path) << saved << " \n\t";
    CHECK(loadProfile(path));
    std::ofstream(path) << saved << "garbage";
    CHECK_FALSE(loadProfile(path));
    for (const auto* key : {"\"perks\"", "\"feats\"", "\"stages\""})
    {
        CAPTURE(key);
        auto shortened = saved;
        const auto start = shortened.find('[', shortened.find(key));
        REQUIRE(start != std::string::npos);
        const auto end = shortened.find(']', start);
        REQUIRE(end != std::string::npos);
        shortened.erase(start + 1, end - start - 1);
        std::ofstream(path) << shortened;
        CHECK_FALSE(loadProfile(path));
    }
    std::ofstream(path) << "{broken";
    CHECK_FALSE(loadProfile(path));
    std::filesystem::remove(path);
}
