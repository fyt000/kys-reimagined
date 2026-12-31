#include "SwarmTestFixture.h"
#include "ChessBattleEffectParser.h"
#include "ChessBattleEffectSemantics.h"
#include <yaml-cpp/yaml.h>
#include "SwarmPerformance.h"
#include "SwarmSight.h"
#include "SwarmStartup.h"
#include "SwarmWarnings.h"

#include <boost/scope/scope_exit.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <utility>

using namespace KysChess::Swarm;

TEST_CASE("SWARM descriptions show whole percentages and round fractional values to one decimal", "[swarm][ui]")
{
    constexpr auto text = percentageText<"威力 +#%，減速 #%，會心率 +5%", 30, 26.829>;
    CHECK(std::string_view(text.data()) == "威力 +30%，減速 26.8%，會心率 +5%");
}

TEST_CASE("SWARM startup validates packaged, development and explicit data roots", "[swarm][path]")
{
    namespace fs = std::filesystem;
    const auto checkout = fs::absolute("tmp") /
        std::format("swarm-startup-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    REQUIRE(fs::create_directories(checkout));
    boost::scope::scope_exit cleanup([&] { fs::remove_all(checkout); });
    const auto touch = [](const fs::path& file) {
        fs::create_directories(file.parent_path());
        REQUIRE(std::ofstream(file).good());
    };
    const auto msbuild = checkout / "build/swarm/Release";
    const auto cmake = checkout / "build/preset/src/Debug";
    const auto chess = checkout / "build/content/game";
    const auto stage = checkout / "build/swarm/game";
    touch(checkout / ".git");
    fs::create_directories(msbuild);
    fs::create_directories(cmake);
    touch(chess / "config/chess_items.yaml");
    CHECK_FALSE(resolveDataRoot(msbuild));
    CHECK_FALSE(resolveDataRoot(cmake));

    for (const auto* file : {"config/swarm_effects.yaml", "resource/fight/swarm.zip",
             "resource/swarm/0.webp", "resource/swarm/effects.zip"})
        touch(stage / file);
    CHECK_FALSE(resolveDataRoot(msbuild));
    touch(stage / "resource/swarm/kit-world.zip");
    CHECK(resolveDataRoot(msbuild) == fs::canonical(stage));
    CHECK(resolveDataRoot(cmake / "") == fs::canonical(stage));
    CHECK_FALSE(resolveDataRoot(cmake, chess));
    CHECK_FALSE(resolveDataRoot(cmake, checkout / "missing"));

    const auto package = checkout / "package";
    fs::create_directories(package / "game");
    CHECK_FALSE(resolveDataRoot(package));
    fs::copy(stage, package / "game", fs::copy_options::recursive);
    CHECK(resolveDataRoot(package / "") == fs::canonical(package / "game"));
    CHECK(resolveDataRoot(package, stage) == fs::canonical(stage));
    CHECK_FALSE(resolveDataRoot(package, chess));

    const auto nested = checkout / "nested";
    touch(nested / ".git");
    fs::create_directories(nested / "bin");
    CHECK_FALSE(resolveDataRoot(nested / "bin"));
    CHECK(resolveDataRoot(nested / "bin", stage) == fs::canonical(stage));
    CHECK_FALSE(fs::exists(chess / "save"));
}

TEST_CASE("SWARM loads its dedicated changelog from a staged data root", "[swarm][path][changelog]")
{
    namespace fs = std::filesystem;
    const auto root = fs::absolute("tmp") /
        std::format("swarm-changelog-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    REQUIRE(fs::create_directories(root / "config"));
    boost::scope::scope_exit cleanup([&] { fs::remove_all(root); });

    const auto missing = loadChangelog(root);
    CHECK(missing.releases.empty());
    CHECK_FALSE(missing.error.empty());

    std::ofstream(root / "config/swarm_changelog.md")
        << "# 更新日誌\n\n## 2026-12-29 0.2.0\n\n### 戰鬥\n- 新增化勁護體與格擋\n\n## 2026-12-28 0.1.0\n- 初版\n";
    const auto loaded = loadChangelog(root);
    CHECK(loaded.error.empty());
    REQUIRE(loaded.releases.size() == 2);
    CHECK(loaded.releases[0].date == "2026-12-29");
    CHECK(loaded.releases[0].title == "0.2.0");
    REQUIRE(loaded.releases[0].lines.size() == 2);
    CHECK(loaded.releases[0].lines[0].kind == ChangelogLineKind::Category);
    CHECK(loaded.releases[0].lines[1].kind == ChangelogLineKind::Bullet);
    CHECK(loaded.releases[1].title == "0.1.0");
}

TEST_CASE("Threats share their perimeter but retain different timings and afflictions", "[swarm][vfx]")
{
    using KysChess::BattleStatusKind;
    Field a{.position = {}, .radius = 64, .life = 60, .hostile = true, .affliction = BattleStatusKind::Poison};
    auto b = a;
    std::array marks{Warning{&a}, Warning{&b}};
    const auto trace = [&] { for (auto& mark : marks) mark.trace(marks); };
    CHECK(marks[0].coincides(b));
    b.position.x = 80;
    CHECK_FALSE(marks[0].coincides(b));
    trace();
    CHECK(marks[0].glyph);
    CHECK_FALSE(marks[1].glyph);
    CHECK(marks[0].edge[0] == 0.f);
    CHECK(marks[1].edge[Warning::Segments/2] == 0.f);
    CHECK(marks[0].edge[Warning::Segments/2] == 1.f);
    CHECK(marks[1].edge[0] == 1.f);
    a.life = 2;
    trace();
    CHECK(marks[0].edge[0] > .8f);
    CHECK(marks[1].edge[Warning::Segments/2] == 0.f);
    b.affliction = BattleStatusKind::Bleed;
    trace();
    for (const auto& mark : marks)
    {
        CHECK(mark.glyph);
        CHECK(std::ranges::all_of(mark.edge, [](float alpha) { return alpha == 1.f; }));
    }
}

TEST_CASE("A single volley shares its local impact without hiding another attack", "[swarm][vfx]")
{
    TestCombat f;
    f.player.cooldown.fill(100);
    const auto blade = [&] { f.show(Visual::Impact, {10, 0}, Art::Blade, 30, 11); };
    blade();
    f.show(Visual::Impact, {13, 0}, Art::Blade, 30, 11);
    CHECK(f.effects.size() == 1);
    f.show(Visual::Impact, {90, 0}, Art::Blade, 30, 11);
    f.show(Visual::Impact, {13, 0}, Art::Count, 30, 11);
    CHECK(f.effects.size() == 3);
    for (int i = 0; i < 5; ++i) f.advance();
    blade();
    CHECK(f.effects.size() == 4);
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
    TestGame reference({.seed = 124});
    const Input move{{1, 0}};
    for (int i = 0; i < TickRate; ++i) nextStep(reference, move);
    for (int rate : {30, 60, 90, 120, 144, 165, 240})
    {
        CAPTURE(rate);
        DisplayClock clock;
        TestGame game({.seed = 124});
        const auto& f = game.fight();
        float last{};
        for (int i = 1; i <= rate; ++i)
        {
            for (int steps = clock.advance(1000./rate); steps > 0; --steps)
                nextStep(game, move);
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
    TestCombat f;
    f.crowd.index({});
    const Pointf from{90, 75};
    f.shoot(from, {240, 0}, 2);
    const FrameSample half{.5f};
    CHECK(half.position(f.missiles.front()).x == from.x);
    const auto& shot = f.missiles.front();
    CHECK(shot.visibleLength(half.position(shot)) == shot.radius);
    Missile fragment{from, {10, 0}, Art::Meridians, 10, 6};
    CHECK(fragment.visibleLength(half.position(fragment)) == 6);
    fragment.position += fragment.velocity;
    CHECK(fragment.visibleLength(half.position(fragment)) == 6);
    CHECK(fragment.visibleLength(fragment.position) == 10);
    fragment.distanceBeforeStep = 10;
    CHECK(fragment.visibleLength(half.position(fragment)) == 15);
    auto enemy = testTarget(f, 7, from);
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

    TestGame game({.seed = 124});
    auto& distant = const_cast<Enemy&>(game.fight().crowd.enemies.front());
    distant.position = {3000,3000};
    game.tick({});
    const auto& returned = game.fight().crowd.enemies.front();
    CHECK(lengthSquared(returned.position) < 1310*1310);
    CHECK(lengthSquared(half.position(returned)-returned.position) == 0);
}

TEST_CASE("The Bamboo survey and its landmarks remain accessible across run seeds", "[swarm][map]")
{
    World a({.seed = 31}), b({.seed = 32});
    REQUIRE(a.sites().size() < 20);
    REQUIRE(a.sites().size() == b.sites().size());
    REQUIRE_FALSE(a.visit(a.map().position));
    for (auto source : {Source::Stele, Source::Spring, Source::Map})
    {
        const auto& goal = a.surveyTarget();
        CHECK(goal.source == source);
        CHECK(a.visit(goal.position) == &goal);
    }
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
        if (site.visited) continue;
        if (site.source == Source::Shrine)
        {
            CHECK_FALSE(a.visit(position));
            CHECK_FALSE(a.marked(site,false));
            a.openShrine();
            CHECK(a.marked(site,false));
        }
        CHECK(a.visit(position) == &site);
        CHECK_FALSE(a.visit(position));
    }
    CHECK(kinds.size() == id(Source::Count)-1);
    CHECK(std::ranges::all_of(a.sites(), &Landmark::visited));
    Pointf position{30000, -30000};
    a.resolve(position, 13, {});
    CHECK(position.x == a.extent() - 13);
    CHECK(position.y == -a.extent() + 13);
}

TEST_CASE("A single hidden archive per Swarm stage can be found by clue or proximity", "[swarm][map][slow]")
{
    for (int stage = 0; stage < id(Stage::Count); ++stage)
    {
        CAPTURE(stage);
        World world({.stage = Stage(stage), .seed = 2718});
        World nearby = world;
        REQUIRE(std::ranges::count(world.sites(), Source::Scroll, &Landmark::source) == 1);
        REQUIRE(std::ranges::all_of(world.sites(), [&](const auto& site) { return world.trail(site.position) > .9f; }));
        CHECK_FALSE(world.scrollKnown());
        const auto& scroll = world.scroll();
        CHECK_FALSE(world.marked(scroll, false));
        CHECK(scroll.position.norm() > World::RevealRange);
        const auto stone = std::ranges::find(world.sites(), Source::Stele, &Landmark::source);
        REQUIRE(stone != world.sites().end());
        CHECK(world.visit(stone->position) == &*stone);
        CHECK(world.marked(scroll, false));
        CHECK(world.visit(scroll.position) == &scroll);
        CHECK_FALSE(world.marked(scroll, false));
        CHECK_FALSE(world.visit(scroll.position));

        const auto& hall = nearby.rooms()[nearby.scroll().room];
        const auto along = direction(hall.door(1)-hall.center);
        const auto across = direction(hall.sideDoor ? World::tile(1,0) : World::tile(0,1));
        CHECK_FALSE(nearby.visit(hall.center+along*(World::RevealRange+20)));
        CHECK_FALSE(nearby.scrollKnown());
        CHECK_FALSE(nearby.visit(hall.center+across*260));
        CHECK_FALSE(nearby.scrollKnown());
        CHECK_FALSE(nearby.visit(hall.center+along*260));
        CHECK(nearby.scrollKnown());
        const auto drum = std::ranges::find(nearby.sites(), Source::Drum, &Landmark::source);
        REQUIRE(drum != nearby.sites().end());
        CHECK_FALSE(nearby.visit(drum->position, true));
        CHECK_FALSE(nearby.marked(*drum, true));
        CHECK(nearby.visit(drum->position) == &*drum);
    }
}

TEST_CASE("SWARM stages keep their geography and garrisons when the painting changes", "[swarm][map][slow]")
{
    std::set<int> sizes;
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        World first({.stage = Stage(i), .seed = 5}), again({.stage = Stage(i), .seed = 519});
        REQUIRE(first.sites().size() == again.sites().size());
        REQUIRE(first.rooms().size() == again.rooms().size());
        REQUIRE(first.sites().size() <= 36);
        CHECK(first.enclosed() == (i >= id(Stage::Summit)));
        CHECK(first.post().position.x < 0);
        CHECK(first.post().position.y < 0);
        CHECK_FALSE(first.visit({}));
        CHECK(std::ranges::none_of(first.sites(), &Landmark::seen));
        sizes.insert(first.extent());
        Table<Source,int> counts{};
        int nearby{};
        for (std::size_t j = 0; j < first.sites().size(); ++j)
        {
            const auto& a = first.sites()[j];
            const auto& b = again.sites()[j];
            ++counts[id(a.source)];
            nearby += lengthSquared(a.position) < 900*900;
            CHECK(a.source == b.source);
            CHECK(lengthSquared(a.position-b.position) == 0);
            CHECK(a.specialty == b.specialty);
            CHECK((a.specialty != Suit::Count) == (a.source == Source::Arsenal));
            CHECK(a.treasure == b.treasure);
            if (a.treasure != Relic::Count) CHECK(a.source == Source::Chest);
            CHECK(a.sect == b.sect);
            CHECK(a.room == b.room);
            if (a.room >= 0)
            {
                const auto& hall = first.rooms()[a.room];
                for (const int side : {-1,1})
                {
                    CHECK(lengthSquared(hall.door(side)-again.rooms()[a.room].door(side)) == 0);
                    CHECK_FALSE(first.wallAt(hall.door(side),33));
                }
            }
        }
        CHECK(nearby <= (i == id(Stage::Bamboo) ? 2 : 0));
        for (int type = 1; type < id(Source::Count); ++type)
        {
            CAPTURE(type);
            CHECK(counts[type] >= 1);
            if (isChallenge(Source(type)) || Source(type) == Source::Scroll || Source(type) == Source::Shrine ||
                Source(type) == Source::Courier || Source(type) == Source::Map) CHECK(counts[type] == 1);
        }
        for (int j = 0; j < 3; ++j)
        {
            const auto& camp = first.camps()[j];
            REQUIRE(camp.name);
            CHECK(camp.sect == Territories[i].factions()[j]);
            CHECK(lengthSquared(camp.position-again.camps()[j].position) == 0);
            CHECK_FALSE(first.enterCamp(camp.position + Pointf{520,0}));
            CHECK(first.enterCamp(camp.position + Pointf{470,0}) == &camp);
            CHECK(first.localCamp(camp.position) == &camp);
            CHECK_FALSE(first.enterCamp(camp.position));
        }
    }
    CHECK(sizes.size() >= 6);
    CHECK(*sizes.rbegin() > 2*10240);
}

TEST_CASE("Every SWARM landmark and patrol is reachable through the physical map", "[swarm][map][slow]")
{
    // Walk the actual collision mesh, independently of the road plans. The
    // stride is smaller than a wall plus the player's diameter, so no crossing
    // can skip a locked edge. Treat solid props as obstacles too.
    constexpr int stride = 40;
    static_assert(2*Player::Radius+24 > stride);
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        World world({.stage = Stage(i), .seed = 31});
        const int middle = world.extent()/stride, width = middle*2+1;
        std::vector<int> distance(width*width, -1);
        const int origin = middle*width+middle;
        std::vector<int> pending{origin};
        distance[origin] = 0;
        for (std::size_t j = 0; j < pending.size(); ++j)
        {
            const int at = pending[j];
            for (int next : {at-1,at+1,at-width,at+width})
            {
                if (distance[next] != -1) continue;
                distance[next] = -2;
                const Pointf p{float((next%width-middle)*stride),float((next/width-middle)*stride)};
                auto placed = p;
                world.resolve(placed,Player::Radius,{});
                if (lengthSquared(placed-p) > .0001f) continue;
                if (!world.contains(p)) FAIL("Leak at " << p.x << ", " << p.y);
                distance[next] = distance[at]+1;
                pending.push_back(next);
            }
        }
        const auto walk = [&](Pointf p) {
            const int x = middle + int(std::round(p.x/stride)), y = middle + int(std::round(p.y/stride));
            const int steps = distance[y*width+x];
            CAPTURE(p.x,p.y);
            REQUIRE(steps > 0);
            return steps * stride;
        };
        for (const auto& site : world.sites())
        {
            CAPTURE(site.source);
            CHECK(walk(site.position) < Stages[i].seconds*152);
        }
        for (const auto& camp : world.camps()) CHECK(walk(camp.position) > 0);
        if (i == id(Stage::Temple))
        {
            CHECK(walk(world.scroll().position) > 20000);
            CHECK(walk(world.scroll().position) > world.scroll().position.norm()*1.4f);
        }
    }
}

TEST_CASE("SWARM patrols enter at a fixed camp and the local arsenal stocks a fixed set", "[swarm][map][encounters]")
{
    for (auto seed : {9u, 833u})
    {
        TestGame game({.stage = Stage::Palace, .seed = seed});
        auto& f = game.combat();
        const auto& camp = f.world.camps()[0];
        f.player.position = camp.position + Pointf{350,0};
        f.frame = 7;
        f.player.cooldown.fill(ticks(2));
        const auto last = f.crowd.enemies.back().serial;
        game.tick({});
        REQUIRE(camp.alerted);
        REQUIRE(game.localFaction() == camp.sect);
        const auto first = std::ranges::find(f.crowd.enemies,last+1,&Enemy::serial);
        REQUIRE(first != f.crowd.enemies.end());
        CHECK(first->sect == camp.sect);
        CHECK(first->kind == Sects[id(camp.sect)].drill().point);
        CHECK(lengthSquared(first->previous-camp.position) == 0);
        const auto& arsenal = *std::ranges::find(f.world.sites(),Source::Arsenal,&Landmark::source);
        f.player.position = arsenal.position;
        game.tick({});
        REQUIRE(game.offer());
        REQUIRE(game.offer()->source == Source::Arsenal);
        for (int slot = 0; slot < id(Slot::Count); ++slot)
            CHECK(game.offer()->cards[slot].key == id(pieceOf(arsenal.specialty,Slot(slot))));
        REQUIRE(game.reroll());
        for (const auto& card : game.offer()->cards) CHECK(suitOf(Gear(card.key)) != arsenal.specialty);
    }
}

TEST_CASE("Each SWARM stage has one signature treasure in a fixed chest", "[swarm][map][build]")
{
    std::set<Relic> treasures;
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        TestGame game({.stage = Stage(i), .seed = unsigned(800+i)});
        auto& f = game.combat();
        const auto& sites = f.world.sites();
        const auto special = [](const Landmark& site) { return site.treasure != Relic::Count; };
        REQUIRE(std::ranges::count_if(sites, special) == 1);
        const auto& chest = *std::ranges::find_if(sites, special);
        REQUIRE_FALSE(f.world.treasureGates().empty());
        for (const auto& gate : f.world.treasureGates())
        {
            const auto mid = (gate[0]+gate[1])*.5f;
            CHECK(f.world.trail(mid) > .9f);
            CHECK_FALSE(f.world.wallAt(mid, Player::Radius));
            CHECK(lengthSquared(mid-chest.position) > World::RevealRange*World::RevealRange);
        }
        CHECK(treasures.insert(chest.treasure).second);
        f.player.position = chest.position;
        game.tick({});
        REQUIRE(game.offer());
        REQUIRE(game.offer()->source == Source::Chest);
        const Choice treasure{Gift::Treasure,id(chest.treasure)};
        CHECK(game.offer()->cards.front() == treasure);
        CHECK(std::ranges::count(game.offer()->cards, treasure) == 1);
        REQUIRE(game.reroll());
        CHECK_FALSE(std::ranges::contains(game.offer()->cards, treasure));
    }
}

TEST_CASE("SWARM signature offers obey collection, banishment and slot limits", "[swarm][map][build]")
{
    KysChess::ChessRunRandom rng(91);
    Build build(Hero::Wanderer, {});
    const auto chest = [&](Relic relic) { return build.draw(rng, Source::Chest, relic); };
    const auto excluded = [&](Relic relic) {
        const Choice item{Gift::Treasure, id(relic)};
        CHECK_FALSE(std::ranges::contains(chest(relic).cards, item));
    };
    excluded(Relic::Key);
    auto offer = chest(Relic::Snow);
    REQUIRE(build.banish(rng, offer, 0));
    excluded(Relic::Snow);
    build.take(chest(Relic::Jade).cards.front());
    excluded(Relic::Jade);
    while (build.relicCount() < RelicLimit)
    {
        const auto card = chest(Relic::Bow).cards.front();
        REQUIRE(card.gift == Gift::Treasure);
        build.take(card);
    }
    CHECK(chest(Relic::Gourd).cards.front().gift == Gift::Power);
    build.take({Gift::Gear, id(pieceOf(Suit::Iron,Slot(0))), GearMax});
    const auto stock = build.equipment(rng, Source::Arsenal, 1, Suit::Iron);
    CHECK(suitOf(Gear(stock.cards.front().key)) != Suit::Iron);
}

TEST_CASE("SWARM waves arrive inside maze walls even at a dead end", "[swarm][map][encounters]")
{
    for (int i = id(Stage::Summit); i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        World world({.stage = Stage(i), .seed = 31});
        const auto& plan = stageMap(Stage(i));
        const auto& room = world.rooms()[world.scroll().room];
        const auto corner = room.center + World::tile(-plan.pitch/2+3, -plan.pitch/2+3);
        for (auto from : {Pointf{}, room.center, corner})
        {
            world.resolve(from, Player::Radius, {});
            REQUIRE(world.contains(from));
            world.routeTo(from);
            for (int bearing = 0; bearing < 24; ++bearing)
            {
                const auto offset = polar(bearing * .261799388f);
                for (float range : {416.f, 870.f, 1250.f})
                {
                    auto entry = world.arrival(from, from + offset*range);
                    world.resolve(entry, 30, {});
                    CAPTURE(from.x,from.y,bearing,range,entry.x,entry.y);
                    REQUIRE(world.contains(entry));
                    REQUIRE_FALSE(world.wallAt(entry, 29));
                    CHECK((entry-from).norm() > range-80);
                }
            }
        }
    }
}

TEST_CASE("Swarm uses the connected subscene footprint for its floor, walls and both doors", "[swarm][map]")
{
    World world({.stage = Stage::Bamboo, .seed = 124});
    REQUIRE(world.rooms().size() >= 4);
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
    TestCombat f({.seed = 124});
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
    CHECK(f.player.unit->vitals.hp == f.build.stats().life);
    f.shoot(beyondDoor, -across*300, 20);
    for (int i = 0; i < 56; ++i) f.advance();
    CHECK(f.player.unit->vitals.hp == f.build.stats().life-20);

    const Pointf distant{float(f.world.extent()-64), float(-f.world.extent()+60)};
    sight.update(f.world, distant, {}, true);
    CHECK(sight.visible(distant));
    CHECK_FALSE(sight.visible(eye));
    CHECK(sight.known(eye));
    CHECK_FALSE(sight.known({-9000,7850}));
    sight.update(f.world, distant, {}, false);
    CHECK(sight.visible(eye));
    CHECK(sight.known({-9000,7850}));
}

TEST_CASE("Swarm weather is continuous, seeded and independent of the encounter clock", "[swarm][map][slow]")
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

TEST_CASE("Swarm keeps all four classic landing poses after the kick stops", "[swarm][combat]")
{
    TestCombat f;
    f.crowd.index({});
    auto target = testTarget(f, 7, {0, 90});
    target.finalDamage = 32;
    for (float x : {-1.f, 1.f})
        for (float y : {-1.f, 1.f})
        {
            target.impact = {x, y};
            f.knockAway(target);
            auto& body = f.bodies.back();
            // A blocked slide zeroes the horizontal velocity.
            body.velocity.x = body.velocity.y = 0;
            body.height = 1;
            body.velocity.z = -5;
            f.advance();
            REQUIRE(body.grounded == 1);
            CHECK(body.impact.headOnRight == (x > 0));
            CHECK(body.impact.classicAngle == (y > 0 ? x * 42 : 0));
        }
}

TEST_CASE("A fallen Swarm enemy flies along the impact, lands, lingers and fades", "[swarm][combat]")
{
    TestCombat f;
    f.crowd.index({});
    auto target = testTarget(f, 7, {0, 90});
    target.finalDamage = 32;
    target.impact = {-1,0};
    target.unit->fighterId = 35;
    f.knockAway(target);
    REQUIRE(f.bodies.size() == 1);
    const auto& body = f.bodies.front();
    CHECK_FALSE(body.impact.headOnRight);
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
        target.unit->fighterId = i;
        f.knockAway(target);
    }
    CHECK(std::ranges::all_of(f.bodies, [](const Fallen& b) { return b.fighter >= 2*Combat::BodyLimit; }));
    CHECK(f.bodies.size() == Combat::BodyLimit);
    CHECK(f.crowd.enemies.empty());
}

TEST_CASE("The first Swarm lesson and rerolls stay within the seven introductory arts", "[swarm][build]")
{
    KysChess::ChessRunRandom rng(91);
    for (const auto hero : {Hero::Wanderer, Hero::Swordsman})
    {
        Build build(hero, {});
        CHECK(build.opening());
        auto offer = build.draw(rng, Source::Level);
        for (int left = build.rerolls(); ; --left)
        {
            REQUIRE(left >= 0);
            for (const auto card : offer.cards)
            {
                CHECK(card.gift == Gift::Technique);
                CHECK(card.key <= id(Art::Frost));
            }
            if (!build.canReroll(offer)) break;
            build.reroll(rng, offer);
        }
        build.take({Gift::Inner, id(InnerSkill::Force)});
        CHECK_FALSE(build.opening());
    }
}

TEST_CASE("Swarm draws never overflow slots, offer duplicates or sell a useless reroll", "[swarm][build]")
{
    KysChess::ChessRunRandom rng(99);
    Build build(Hero::Wanderer, {});
    auto first = build.draw(rng, Source::Level);
    const auto original = first;
    build.reroll(rng, first);
    for (auto choice : first.cards) CHECK_FALSE(std::ranges::contains(original.cards, choice));
    CHECK(build.rerolls() == 4);
    for (int i = 0; i < 128; ++i)
    {
        const auto offer = build.draw(rng, Source::Level);
        const auto& cards = offer.cards;
        CHECK(cards[0] != cards[1]);
        CHECK(cards[1] != cards[2]);
        CHECK(cards[2] != cards[0]);
        build.take(cards[0]);
        REQUIRE(build.artCount() <= ArtLimit);
        REQUIRE(build.innerCount() <= InnerLimit);
    }
    CHECK(build.artCount() == ArtLimit);
    CHECK(build.innerCount() == InnerLimit);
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

TEST_CASE("Each Swarm art evolves with its own inner skill and damages real targets", "[swarm][combat]")
{
    for (int i = 0; i < id(Art::Count); ++i) checkArtDamage(Art(i), Form::None);
}

TEST_CASE("Swarm close-range arts wait for an enemy within the actual attack radius", "[swarm][combat]")
{
    for (const auto [art, distance] : {std::pair{Art::Blade, 153.f}, std::pair{Art::Stars, 246.f},
                                       std::pair{Art::Frost, 235.f}})
    {
        CAPTURE(art);
        TestCombat f;
        f.build.take({Gift::Technique, id(art)});
        f.crowd.enemies.push_back(testTarget(f, 1, {distance, 0}));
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

TEST_CASE("Swarm tracks each staff target once at the maximum chain length", "[swarm][combat]")
{
    TestCombat f({.hero = Hero::Prince});
    f.build.take({Gift::Technique, id(Art::Staff), ArtMax});
    f.build.take({Gift::Inner, id(InnerSkill::Precision)});
    f.build.take({Gift::Inner, id(InnerSkill::Volley), InnerMax});
    f.build.take({Gift::Treasure, id(Relic::Bow)});
    for (int i = 0; i < 40; ++i)
        f.crowd.enemies.push_back(testTarget(f, i + 1, {float((i + 1) * 20), 0}));
    f.crowd.index({});
    f.advance();
    std::set<float> targets;
    for (const auto& effect : f.effects)
        if (effect.kind == Visual::Chain) REQUIRE(targets.insert(effect.end.x).second);
    CHECK(targets.size() == 28);
}

TEST_CASE("Swarm grid includes large targets across cell boundaries and negative coordinates", "[swarm][combat]")
{
    TestCombat f;
    auto& crowd = f.crowd;
    for (int i = 0; i < Crowd::Capacity; ++i)
    {
        auto e = testTarget(f, i + 1, {float(i % 40 * 61 - 1250), float(i / 40 * 61 - 1250)});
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

TEST_CASE("Swarm choices freeze the clock and fixed input reproduces a run", "[swarm][combat]")
{
    const Expedition start{.seed = 1234};
    TestGame a(start), b(start);
    const auto& ranks = testCatalog().garrisons[id(Territories[id(start.stage)].home)].ranks;
    REQUIRE_FALSE(a.fight().crowd.enemies.empty());
    for (const auto& e : a.fight().crowd.enemies)
    {
        const Appearance look{e.unit->realRoleId, e.unit->headId, e.unit->fighterId};
        CHECK(std::ranges::contains(ranks, look));
    }
    a.approachChest();
    b.approachChest();
    CHECK(a.fight().frame < ticks(3));
    CHECK(a.fight().player.dashDelay > 0);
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
    CHECK(a.fight().player.unit->vitals.hp == b.fight().player.unit->vitals.hp);
    a.retreat();
    a.tick({});
    CHECK(a.outcome() == Outcome::Retreat);
}

TEST_CASE("Swarm damage respects invulnerability and a single revive", "[swarm][combat]")
{
    TestCombat f;
    f.build.take({Gift::Treasure, id(Relic::Snow)});
    f.dash();
    f.wound(1000);
    CHECK(f.player.unit->vitals.hp == f.build.stats().life);
    f.player.unit->invincible = 0;
    f.wound(1000);
    CHECK(f.player.revived);
    CHECK(f.player.unit->vitals.hp == f.build.stats().life / 2);
    f.player.unit->invincible = 0;
    f.wound(1000);
    CHECK(f.player.unit->vitals.hp <= 0);
}

TEST_CASE("Swarm manuscripts change actions independently of the equipped martial arts", "[swarm][combat]")
{
    SECTION("The bamboo counter fires only on landing and does not inflate sword statistics")
    {
        TestCombat f({.page = Stage::Bamboo});
        f.player.cooldown.fill(10);
        f.crowd.enemies.push_back(testTarget(f, 1, {70, 0}));
        f.crowd.index({});
        f.advance();
        auto& target = f.crowd.enemies.front();
        CHECK(target.unit->vitals.hp == target.unit->vitals.maxHp);
        f.player.landed = true;
        f.advance();
        CHECK(target.unit->vitals.hp < target.unit->vitals.maxHp);
        CHECK(target.momentum.x > 0);
        CHECK(f.player.damage[id(Art::Swords)] == 0);
    }
    SECTION("A peach page releases twelve independent projectiles")
    {
        TestCombat f({.page = Stage::Peach});
        f.frame = ticks(6) - 1;
        f.advance();
        CHECK(f.missiles.empty());
        ++f.frame;
        f.advance();
        CHECK(f.missiles.size() == 12);
        CHECK(std::ranges::none_of(f.missiles, &KysChess::Battle::BattleContactCast::valid, &Missile::cast));
    }
    SECTION("The summit page adds three pierces to normal attacks")
    {
        TestCombat base({.hero = Hero::Swordsman}),
            page({.hero = Hero::Swordsman, .page = Stage::Summit});
        for (auto* f : {&base, &page})
        {
            f->crowd.enemies.push_back(testTarget(*f, 1, {160, 0}));
            f->crowd.index({});
            f->advance();
            REQUIRE(f->missiles.size() == 2);
        }
        CHECK(page.missiles.front().pierce == base.missiles.front().pierce + 3);
    }
    SECTION("Snow freezes foot soldiers and cancels nearby incoming shots only")
    {
        TestCombat f({.page = Stage::Snow});
        f.spawn({.position = {100, 0}, .serial = 1, .radius = 12}, 10000);
        f.spawn({.position = {-90, 0}, .serial = 2, .kind = Kind::Elite, .radius = 12, .sect = Sect::Venoms}, 10000);
        f.spawn({.position = {400, 0}, .serial = 3, .radius = 12}, 10000);
        f.crowd.index({});
        for (auto x : {14.f, 120.f, 320.f}) f.shoot({x, 0}, {-60, 0}, 10);
        f.advance();
        CHECK(f.crowd.enemies[0].unit->status.remainingFrames(KysChess::BattleStatusKind::Ice) == ticks(1));
        CHECK_FALSE(f.crowd.enemies[1].unit->status.remainingFrames(KysChess::BattleStatusKind::Ice));
        CHECK_FALSE(f.crowd.enemies[2].unit->status.remainingFrames(KysChess::BattleStatusKind::Ice));
        CHECK(std::ranges::count(f.missiles, Art::Count, &Missile::art) == 1);
    }
    SECTION("The sanctuary page heals and burns only below half life")
    {
        TestCombat f({.page = Stage::Sanctum});
        f.frame = ticks(3);
        f.player.unit->vitals.hp /= 2;
        const auto half = f.player.unit->vitals.hp;
        f.advance();
        CHECK(f.player.unit->vitals.hp == half);
        --f.player.unit->vitals.hp;
        f.frame += ticks(3);
        f.crowd.enemies.push_back(testTarget(f, 1, {100, 0}));
        f.crowd.index({});
        f.advance();
        CHECK(f.player.unit->vitals.hp == half + 3);
        CHECK(f.crowd.enemies.front().unit->vitals.hp < 10000);
        CHECK(f.player.damage[id(Art::Flames)] == 0);
    }
    SECTION("Palace mastery still requires the correct inner skill")
    {
        Build build(Hero::Wanderer, {}, Stage::Palace);
        build.take({Gift::Technique, id(Art::Fist), 3});
        CHECK_FALSE(build.evolved(Art::Fist));
        build.take({Gift::Inner, id(InnerSkill::Force)});
        CHECK(build.evolved(Art::Fist));
    }
}

TEST_CASE("Swarm pickup compaction preserves value and the newest drop position", "[swarm][combat]")
{
    TestCombat f;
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

TEST_CASE("Jade clustering keeps a magnet sweep separate from new loot", "[swarm][combat]")
{
    TestCombat f;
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

TEST_CASE("Swarm enemy warnings survive saturated ground effects and relic hits are separate", "[swarm][combat]")
{
    TestCombat f;
    f.build.take({Gift::Treasure, id(Relic::Gourd)});
    for (int i = 0; i < 300; ++i) f.dash();
    f.hazard({}, 80, 1, 15);
    REQUIRE(f.fields.back().hostile);
    f.player.unit->invincible = 0;
    f.crowd.enemies.push_back(testTarget(f, 1, {100, 0}));
    f.crowd.index({});
    f.advance();
    CHECK(f.player.unit->vitals.hp == f.build.stats().life - 15);
    CHECK(f.crowd.enemies.front().unit->vitals.hp < 10000);
    CHECK(f.player.damage[id(Art::Venom)] == 0);
}

TEST_CASE("A Swarm drum trial rewards time in the circle and expires away from it", "[swarm][combat]")
{
    TestGame game({.seed = 124});
    const auto& f = game.fight();
    game.enterTrial(Source::Drum);
    REQUIRE(game.trial().remaining == Trial::Duration);
    REQUIRE(game.trial().destination());
    CHECK(lengthSquared(*game.trial().destination() - game.trial().position) == 0);
    SECTION("Hold the circle")
    {
        game.activeTrial().progress = Trial::Required - 2;
        nextStep(game);
        REQUIRE(game.trial().progress == Trial::Required - 1);
        REQUIRE(f.record.trials == 0);
        nextStep(game);
        CHECK(game.trial().remaining == 0);
        CHECK(game.trial().progress == Trial::Required);
        CHECK_FALSE(game.trial().destination());
        CHECK(f.record.trials == 1);
    }
    SECTION("Leave the circle")
    {
        game.combat().player.position.x += Trial::Radius + 24;
        game.activeTrial().remaining = 2;
        nextStep(game);
        REQUIRE(game.trial().remaining == 1);
        REQUIRE(game.trial().progress == 0);
        nextStep(game);
        CHECK(game.notice() == Notice::TrialLost);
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
    TestGame game({.hero = Hero::Beggar, .seed = 124}, trained, testCatalog());
    const auto& f = game.fight();
    const auto& trial = game.trial();
    SECTION("Three marked swordsmen must all fall")
    {
        game.enterTrial(Source::Sword);
        CHECK_FALSE(trial.destination());
        CHECK(std::ranges::count(f.crowd.enemies, Kind::Duelist, &Enemy::kind) == 3);
        advanceWhile([&] { return trial.remaining; }, trial.remaining,
            [&] { nextStep(game, {polar(f.frame*.038f)}); });
        CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Duelist, &Enemy::kind));
        CHECK(trial.progress == 3);
        CHECK(f.record.trials == 1);
    }

    SECTION("Only the lit seal counts, and a missed deadline earns no chest")
    {
        game.enterTrial(Source::Bell);
        for (int i = 0; i < ticks(2); ++i)
            nextStep(game, {trial.seals[2] - f.player.position});
        REQUIRE((trial.seals[2] - f.player.position).norm() < Trial::Touch);
        REQUIRE(trial.progress == 0);
        SECTION("Follow the sequence")
        {
            advanceWhile([&] { return trial.remaining; }, trial.remaining, [&] {
                REQUIRE(trial.destination());
                REQUIRE(lengthSquared(*trial.destination() - trial.seals[trial.progress]) == 0);
                nextStep(game, {*trial.destination() - f.player.position});
            });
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
            game.activeTrial().remaining = 1;
            nextStep(game);
            CHECK_FALSE(game.offer());
            REQUIRE(game.outcome() == Outcome::Playing);
            CHECK(f.record.trials == 0);
            CHECK(game.notice() == Notice::TrialLost);
        }
    }
}

TEST_CASE("Swarm can end in defeat from incoming attacks without a retreat", "[swarm][combat]")
{
    TestGame game({.tier = Tier::Abyss, .seed = 124});
    auto& f = game.combat();
    f.player.unit->vitals.hp = 1;
    f.player.unit->invincible = 0;
    f.hazard(f.player.position, 80, 1, 15);
    game.tick({});
    REQUIRE(game.outcome() == Outcome::Defeat);
    CHECK(game.fight().player.unit->vitals.hp <= 0);
    const auto frame = game.fight().frame;
    game.tick({{1, 0}, true});
    CHECK(game.fight().frame == frame);
}

TEST_CASE("Following a Swarm stele to its keeper earns the page even on retreat", "[swarm][combat]")
{
    TestGame game({.seed = 124});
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
        nextStep(game, {move, f.player.lastWound && f.frame - f.player.lastWound == 35});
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

TEST_CASE("Swarm champions arrive in order and each earns settlement insight", "[swarm][encounters][progress]")
{
    TestGame game({.seed = 124});
    auto& f = game.combat();
    std::set<ChampionStyle> styles;
    for (const int second : {45, 90, 135, 180, 225})
    {
        CAPTURE(second);
        REQUIRE(game.nextEncounter() == second);
        f.frame = ticks(float(second)) - 2;
        nextStep(game);
        REQUIRE_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Champion, &Enemy::kind));
        nextStep(game);
        const auto* opponent = game.duel();
        REQUIRE(opponent);
        REQUIRE(opponent->kind == Kind::Champion);
        CHECK(opponent->sect == championSect(f.expedition, second));
        const auto& champion = f.catalog.garrisons[id(opponent->sect)].champion;
        CHECK(opponent->unit->fighterId == champion.fighter);
        CHECK(opponent->unit->headId == champion.head);
        CHECK(game.opponent(opponent).head == champion.head);
        styles.insert(opponent->faction().style);
        if (second == 135) CHECK(styles.size() == id(ChampionStyle::Count));
        opponent->unit->vitals.hp = 0;
        nextStep(game);
        CHECK(f.record.champions == second / ChampionInterval);
    }
    CHECK(game.nextEncounter() == game.bossTime());
    auto less = f.record;
    less.champions = 0;
    const auto reward = Profile{}.settle(f.expedition, Outcome::Victory, f.record);
    CHECK(reward.base == Profile{}.settle(f.expedition, Outcome::Victory, less).base + 8*f.record.champions);
}

TEST_CASE("A full Swarm run reaches all boss phases and wins through normal inputs", "[swarm][integration][.]")
{
    Table<Perk, int> perks;
    perks.fill(2);
    TestGame game({.seed = 124}, perks);
    const auto& f = game.fight();
    const auto& stele = f.world.surveyTarget();
    REQUIRE(stele.source == Source::Stele);
    const auto score = [&](Choice card) {
        if (card.gift == Gift::Inner)
        {
            const auto art = f.build.partner(InnerSkill(card.key));
            if (art != Art::Count && f.build.rank(art) && !f.build.rank(InnerSkill(card.key)))
                return 10 + f.build.rank(art);
            return f.build.rank(InnerSkill(card.key)) ? 2 : 1;
        }
        if (card.gift == Gift::Technique)
        {
            const auto art = Art(card.key);
            return 3 + f.build.rank(art) + (f.build.rank(f.build.partner(art)) ? 2 : 0);
        }
        return 0;
    };
    std::set<int> phases;
    while (game.outcome() == Outcome::Playing && f.frame < ticks(float(game.bossTime()+90)))
    {
        const auto* opponent = game.duel();
        if (opponent && opponent->kind == Kind::Boss) phases.insert(opponent->phase);
        while (const auto& offer = game.offer())
        {
            const auto first = offer->cards.begin();
            const auto best = std::max_element(first, first + offer->count,
                [&](Choice a, Choice b) { return score(a) < score(b); });
            game.choose(int(best - first));
        }
        auto move = polar(f.frame * .0085f);
        bool crowded{};
        for (const auto& enemy : f.crowd.enemies)
        {
            const auto away = f.player.position - enemy.position;
            const float distance = away.norm();
            if (distance > 0 && distance < 128)
                move += away * ((128 - distance) / (56 * distance));
            if (distance < 52) crowded = true;
        }
        if (!stele.visited) move = stele.position - f.player.position;
        game.tick({move, f.player.lastWound && f.frame - f.player.lastWound == 35,
            f.player.held != Counter::Count, crowded && !f.player.guardDelay});
    }
    CHECK(stele.visited);
    CHECK(f.returns > 0);
    CHECK(f.record.champions == (game.bossTime()-ChampionCutoff)/ChampionInterval);
    CHECK(phases.size() == 3);
    CHECK(game.outcome() == Outcome::Victory);
    CHECK(f.record.seconds >= game.bossTime());
    CHECK(f.record.kills > 0);
    CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Boss, &Enemy::kind));
}

TEST_CASE("Swarm pressure costs insight only when opening a new rank", "[swarm][pressure]")
{
    Profile profile{.insight = 1000};
    CHECK_FALSE(profile.changePressure(1));
    profile.runs = 1;
    CHECK_FALSE(profile.changePressure(-1));
    CHECK_FALSE(profile.changePressure(2));
    profile.insight = Profile::price(0)-1;
    CHECK_FALSE(profile.changePressure(1));
    CHECK(profile.pressureLimit == 0);
    for (int i = 0; i < PressureMax; ++i)
    {
        profile.insight = Profile::price(i);
        REQUIRE(profile.changePressure(i+1));
        CHECK(profile.insight == 0);
        CHECK(profile.pressureLimit == i+1);
        CHECK(profile.changePressure(0));
        CHECK(profile.changePressure(i+1));
        CHECK(profile.valid());
    }
    CHECK_FALSE(profile.changePressure(PressureMax+1));
    CHECK(profile.pressure == PressureMax);
    const Record record{.treasure = 100};
    const auto extra = profile.settle({.pressure = profile.pressure}, Outcome::Defeat, record);
    CHECK(extra.base == Profile{}.settle({}, Outcome::Defeat, record).base + PressureMax * InsightBonus);
}

TEST_CASE("Swarm pressure adds pursuers without extra jade or chest rolls", "[swarm][pressure]")
{
    const auto inspect = [](int pressure) {
        TestGame game({.seed = 42, .pressure = pressure});
        auto& f = game.combat();
        const int initial = int(f.crowd.enemies.size());
        for (int i = 0; i < ticks(2); ++i) game.tick({});
        const int extra = int(std::ranges::count(f.crowd.enemies, true, &Enemy::pursuer));
        const int ordinary = int(f.crowd.enemies.size()) - initial - extra;
        CHECK(extra == ordinary * pressure * SpawnBonus / 100);
        for (auto& enemy : f.crowd.enemies)
            if (enemy.pursuer) enemy.unit->vitals.hp = 0;
        game.tick({});
        CHECK(f.record.kills == extra);
        CHECK(f.loot.empty());
        return int(f.crowd.enemies.size()) + extra;
    };
    CHECK(inspect(PressureMax) > inspect(0));
}

TEST_CASE("Swarm stages open through three distinct courts or victory, and unlock new studies", "[swarm][progress]")
{
    Profile profile;
    CHECK_FALSE(profile.unlocked(Stage::Peach));
    const auto first = profile.studies();
    Record record;
    record.finds.wonSword = true;
    CHECK(profile.settle({}, Outcome::Defeat, record).newCourts == 2);
    for (int i = 0; i < 2; ++i) CHECK(profile.settle({}, Outcome::Defeat, record).newCourts == 0);
    CHECK_FALSE(profile.unlocked(Stage::Peach));
    record = {};
    record.finds.wonBell = true;
    profile.settle({}, Outcome::Retreat, record);
    CHECK_FALSE(profile.unlocked(Stage::Peach));
    record = {};
    record.finds.wonDrum = true;
    profile.settle({}, Outcome::Defeat, record);
    REQUIRE(profile.unlocked(Stage::Peach));
    CHECK(profile.stages[0].victories == 0);
    CHECK_FALSE(first.stages[id(Stage::Peach)]);
    CHECK_FALSE(profile.studies().allows(taughtBy(Art::Taiji)));
    profile.settle({.stage = Stage::Peach}, Outcome::Victory, {});
    CHECK(profile.studies().allows(taughtBy(Art::Taiji)));
    CHECK_FALSE(profile.unlocked(Stage::Snow));
}

TEST_CASE("Swarm secondary inner skills need their teacher and work alongside the primary", "[swarm][build]")
{
    Studies all;
    all.heroes.fill(true);
    all.stages.fill(true);
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const auto art = Art(i);
        const auto inner = Harmonies[i].inner;
        CAPTURE(i, inner);
        CHECK(inner != Arts[i].pair);
        Build novice(Hero::Wanderer, {});
        CHECK_FALSE(novice.matches(art, inner));
        Build build(Hero::Wanderer, {}, Stage::Count, {}, all);
        CHECK(build.matches(art, inner));
        build.take({Gift::Inner, id(inner)});
        build.take({Gift::Technique, i, FormRank - 1 - build.rank(art)});
        CHECK_FALSE(build.harmonious(art));
        build.take({Gift::Technique, i});
        CHECK(build.harmonious(art));
        CHECK_FALSE(build.evolved(art));
        CHECK(build.partner(art) == inner);
        build.take({Gift::Technique, i, ArtMax - FormRank});
        CHECK(build.evolved(art));
        build.take({Gift::Inner, id(Arts[i].pair)});
        CHECK(build.harmonious(art));
        CHECK(build.evolvedCount() == 1);
    }
}

TEST_CASE("Swarm inner skills can turn absorbed arrows into a counter or a crowd into a shield", "[swarm][combat]")
{
    Studies studies;
    studies.heroes[id(Hero::Master)] = true;
    studies.stages[id(Stage::Summit)] = true;
    studies.stages[id(Stage::Sanctum)] = true;
    TestCombat f({.studies = studies});
    f.player.cooldown[id(Art::Fist)] = ticks(10);
    SECTION("The absorption ward lends a counter without replacing a move held in reserve")
    {
        f.build.take({Gift::Technique, id(Art::Taiji), FormRank});
        f.build.take({Gift::Inner, id(InnerSkill::Tenacity)});
        f.crowd.enemies.push_back(testTarget(f, 1, {65, 0}));
        f.crowd.index({});
        for (const auto held : {Counter::Count, Counter::Edge})
        {
            f.player.held = held;
            f.player.cooldown[id(Art::Taiji)] = 0;
            f.advance();
            REQUIRE(f.fields.size() == 1);
            f.shoot({65, 0}, {}, 1);
            for (int i = 0; i < ticks(.7f); ++i) f.advance();
            CHECK(f.player.held == (held == Counter::Count ? Counter::Mirror : held));
            CHECK(f.fields.empty());
        }
    }
    SECTION("The drain needs six enemies and never shrinks a larger shield")
    {
        f.build.take({Gift::Technique, id(Art::Stars), FormRank});
        f.build.take({Gift::Inner, id(InnerSkill::Breath)});
        for (int i = 1; i <= 6; ++i)
        {
            f.crowd.enemies.push_back(testTarget(f, i, {float(i*15), 0}));
            f.crowd.index({});
            f.player.cooldown[id(Art::Stars)] = 0;
            f.advance();
            CHECK(f.player.unit->shield == (i == 6 ? 8 : 0));
        }
        f.player.unit->shield = 12;
        f.player.cooldown[id(Art::Stars)] = 0;
        f.advance();
        CHECK(f.player.unit->shield == 12);
    }
}

TEST_CASE("Swarm fists punch forward twice before hitting the rear with a third blow", "[swarm][combat]")
{
    TestCombat f;
    f.crowd.enemies.push_back(testTarget(f, 1, {42,0}));
    f.crowd.enemies.push_back(testTarget(f, 2, {-82,0}));
    f.crowd.index({});
    const auto& front = f.crowd.enemies[0].unit->vitals;
    const auto& rear = f.crowd.enemies[1].unit->vitals;
    for (int punch = 1; punch <= 3; ++punch)
    {
        const int previous = front.hp;
        f.player.cooldown[id(Art::Fist)] = 0;
        f.advance();
        CHECK(front.hp < previous);
        CHECK((rear.hp < 10000) == (punch == 3));
        CHECK(f.missiles.empty());
    }
}

TEST_CASE("Swarm profiles carry discoveries, one-time awards and training across sessions", "[swarm][progress]")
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
        CHECK(loaded->unlocked(Hero::Master) == (stage >= Feats[id(Feat::Conqueror)].goal));
        loaded->settle({.stage = Stage(stage)}, Outcome::Victory, record);
    }
    CHECK(loaded->unlocked(Hero::Master));
    CHECK(loaded->pageCount() == id(Stage::Count));
    const auto exported = serializeProfile(*loaded);
    REQUIRE(exported);
    const auto imported = parseProfile(*exported);
    REQUIRE(imported);
    CHECK(serializeProfile(*imported) == exported);
    CHECK_FALSE(parseProfile(""));
    CHECK_FALSE(parseProfile("{}"));
    CHECK_FALSE(parseProfile(*exported + "garbage"));
    CHECK_FALSE(parseProfile(exported->substr(0, exported->size() / 2)));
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

TEST_CASE("Local contacts share chess health, phase floors, status ticks and attribution", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    using namespace KysChess::Battle;
    BattleContactSession session(2, 531);
    auto& source = session.enter(0, 200);
    auto& target = session.enter(1, 1000);
    const EffectSourceBinding venom{EffectSourceKind::Magic, 301, source.id, source.team};
    const EffectSourceBinding blade{EffectSourceKind::Magic, 302, source.id, source.team};
    session.bind(venom, hitPoisonRule(2, 10));
    session.bind(blade, hitBleedRule(1, 2, {}, 30));
    const auto cast = session.cast(source, 301, target.id);
    SECTION("Only the casting skill is credited and a poison tick never repeats an on-hit effect")
    {
        const auto hit = session.hit(target, {.cast = cast, .power = 100});
        CHECK(hit.result.finalHpDamage == 100);
        REQUIRE(target.status.has(BattleStatusKind::Poison));
        CHECK_FALSE(target.status.has(BattleStatusKind::Bleed));
        for (int i = 1; i < CanonicalPoisonIntervalFrames; ++i) CHECK(session.advance().empty());
        const auto ticks = session.advance();
        REQUIRE(ticks.size() == 1);
        CHECK(ticks.front().source == venom);
        CHECK(ticks.front().result.damageKind == BattleDamageKind::Poison);
        CHECK(ticks.front().result.finalHpDamage == 90);
        CHECK(target.vitals.hp == 810);
        REQUIRE(target.status.find(BattleStatusKind::Poison));
        CHECK(target.status.find(BattleStatusKind::Poison)->stacks == 1);
        for (int i = 1; i < CanonicalPoisonIntervalFrames; ++i) CHECK(session.advance().empty());
        REQUIRE(session.advance().size() == 1);
        CHECK(target.vitals.hp == 729);
        CHECK(target.status.statuses.empty());
    }
    SECTION("Life shields precede the floor and a timed bleed uses a single cadence")
    {
        const auto cut = session.cast(source, 302, target.id);
        target.setShield(50);
        auto blocked = session.hit(target, {.cast = cut, .power = 25});
        CHECK(blocked.result.shieldAbsorbed == 25);
        CHECK(blocked.result.finalHpDamage == 0);
        CHECK(target.status.statuses.empty());
        auto first = session.hit(target, {.cast = cut, .power = 35});
        CHECK(first.result.shieldAbsorbed == 25);
        CHECK(first.result.finalHpDamage == 10);
        REQUIRE(target.status.has(BattleStatusKind::Bleed));
        CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
        for (int i = 0; i < 6; ++i) CHECK(session.advance().empty());
        session.hit(target, {.cast = cut, .power = 20});
        session.hit(target, {.cast = cut, .power = 20});
        REQUIRE(target.status.find(BattleStatusKind::Bleed));
        CHECK(target.status.find(BattleStatusKind::Bleed)->stacks == 2);
        for (int i = 0; i < 3; ++i) CHECK(session.advance().empty());
        target.damage.minimumHp = 945;
        const auto periodic = session.advance();
        REQUIRE(periodic.size() == 1);
        CHECK(periodic.front().source == blade);
        CHECK(periodic.front().result.finalHpDamage == 5);
        CHECK(target.vitals.hp == 945);
        target.invincible = 12;
        for (int i = 0; i < 10; ++i) session.advance();
        CHECK(target.vitals.hp == 945);
        session.cleanse(target);
        CHECK(target.status.statuses.empty());
        CHECK(target.invincible == 2);
    }
    SECTION("An interleaved return hit cannot spend a mark twice, even across frames")
    {
        const auto returning = cast;
        const auto mark = [&]() {
            BattleStatusSystem::apply(target, {.status = BattleStatusKind::Exposed, .durationFrames = 15}, {});
        };
        mark();
        CHECK(session.hit(target, {.cast = cast, .power = 5}).criticalMultiplier == 200);
        CHECK_FALSE(target.status.has(BattleStatusKind::Exposed));
        const auto other = session.cast(source, 303, target.id);
        session.hit(target, {.cast = other, .power = 5});
        session.advance();
        mark();
        CHECK(session.hit(target, {.cast = returning, .power = 5}).criticalMultiplier == 0);
        CHECK(target.status.has(BattleStatusKind::Exposed));
        const auto next = session.cast(source, 301, target.id);
        CHECK(session.hit(target, {.cast = next, .power = 5}).criticalMultiplier == 200);
        session.retire(target);
        auto& replacement = session.enter(1, 100);
        BattleStatusSystem::apply(replacement, {.status = BattleStatusKind::Exposed, .durationFrames = 15}, {});
        CHECK(session.hit(replacement, {.cast = returning, .power = 5}).criticalMultiplier == 200);
    }
    SECTION("A recycled target loses timed damage modifiers without clearing the source's buffs")
    {
        const EffectSourceBinding curse{EffectSourceKind::Magic, 303, source.id, source.team};
        const auto modifier = [](DamageModifierPerspective side, int amount) {
            return ModifyDamageAction{.perspective = side, .stage = DamageModifierStage::Final,
                .channel = DamageChannel::All, .amount = {.flat = amount},
                .operation = DamageModifierOperation::FlatAdd, .durationFrames = 60};
        };
        session.bind(curse, {.id = EffectRuleId{4}, .event = EffectEvent::HitBeforeDamage,
            .selector = {EffectSelectorKind::Self}, .actions = {modifier(DamageModifierPerspective::Outgoing, 3)}});
        session.bind(curse, {.id = EffectRuleId{5}, .event = EffectEvent::HitBeforeDamage,
            .selector = {EffectSelectorKind::HitTarget}, .actions = {modifier(DamageModifierPerspective::Incoming, 7)}});
        session.hit(target, {.cast = session.cast(source, 303, target.id), .power = 5});
        const auto strike = [&]() { return session.hit(target, {.cast = session.singleHit(source), .power = 10}); };
        CHECK(strike().result.finalHpDamage == 20);
        session.retire(target);
        REQUIRE(&session.enter(1, 100) == &target);
        CHECK(strike().result.finalHpDamage == 13);
        for (int i = 0; i < 60; ++i) session.advance();
        CHECK(strike().result.finalHpDamage == 10);
    }
    SECTION("Recycled identities lose the previous occupant's effects and defenses")
    {
        session.hit(target, {.cast = cast, .power = 1});
        target.invincible = 90;
        target.setShield(82);
        target.damage.minimumHp = 120;
        const auto id = target.id;
        session.retire(target);
        auto& next = session.enter(1, 45);
        CHECK(next.id == id);
        CHECK(next.shield == 0);
        CHECK(next.invincible == 0);
        CHECK(next.damage.minimumHp == 0);
        CHECK(next.status.statuses.empty());
        for (int i = 0; i < 60; ++i) CHECK(session.advance().empty());
        CHECK(next.vitals.hp == 45);
    }
}

TEST_CASE("SWARM resolves the starting hero's move even when two variants share a painting", "[swarm][catalog]")
{
    using namespace KysChess;
    auto data = swarmTestData();
    const auto blade = testMagicId(Art::Blade);
    auto& original = data.magics.at(blade);
    original.BattleVisualEffectID = 803;
    auto& alternate = data.magics[42] = original;
    alternate.ID = 42;
    alternate.BattleVisualEffectID = 806;
    const auto fox = testCatalog().heroes[id(Hero::Fox)];
    auto& user = data.roles.at(fox.role);
    REQUIRE(user.MagicID[0] == blade);
    SECTION("The proper version follows the practitioner, independent of sort order")
    {
        const Catalog content{ChessGameContent(std::move(data))};
        CHECK(content.move(Art::Blade).ID == blade);
        CHECK(content.move(Art::Blade).BattleVisualEffectID == 803);
        CHECK(content.counter(Counter::Edge).ID == blade);
        CHECK(content.artForMagic(blade) == Art::Blade);
        CHECK(content.artForMagic(42) == Art::Count);
        CHECK(content.move(Art::Blade).IconID == content.chess.magic(42)->IconID);
    }
    SECTION("Several unused versions can precede the practitioner's move")
    {
        auto& extra = data.magics[43] = alternate;
        extra.ID = 43;
        const Catalog content{ChessGameContent(std::move(data))};
        CHECK(content.move(Art::Blade).ID == blade);
    }
    SECTION("The role can select the other version")
    {
        user.MagicID[0] = alternate.ID;
        const Catalog content{ChessGameContent(std::move(data))};
        CHECK(content.move(Art::Blade).ID == 42);
        CHECK(content.move(Art::Blade).BattleVisualEffectID == 806);
    }
    SECTION("An ambiguous role cannot silently pick one")
    {
        user.MagicID[1] = alternate.ID;
        REQUIRE_THROWS_AS(Catalog{ChessGameContent(std::move(data))}, std::invalid_argument);
    }
}

TEST_CASE("SWARM skill paintings need no teaching items and do not determine battle IDs", "[swarm][catalog]")
{
    using namespace KysChess;
    auto data = swarmTestData();
    REQUIRE(std::ranges::none_of(data.items, [](const auto& entry) { return entry.second.magicId >= 0; }));
    const auto magic = testMagicId(Art::Fist);
    const auto inner = testCatalog().inner(InnerSkill::Force).ID;
    const auto weapon = testCatalog().item(Equipment[id(Gear::Snake)].item).id;
    data.magics.at(magic).IconID = 8101;
    data.magics.at(inner).IconID = 8102;
    data.items.at(weapon).iconId = 8103;
    const Catalog content{ChessGameContent(std::move(data))};
    CHECK(content.move(Art::Fist).ID == magic);
    CHECK(content.move(Art::Fist).IconID == 8101);
    CHECK(content.inner(InnerSkill::Force).ID == inner);
    CHECK(content.inner(InnerSkill::Force).IconID == 8102);
    CHECK(content.chess.itemIconId(weapon) == 8103);
    CHECK(EquipmentLink{.gear = Gear::Snake}.source(content, 1, 0).sourceId == weapon);
    CHECK(content.chess.contentFingerprint() == testCatalog().chess.contentFingerprint());
    const Game game({.hero = Hero::Healer}, {}, content);
    const auto& actor = *game.fight().player.unit;
    const auto look = content.heroes[id(Hero::Healer)];
    CHECK(actor.realRoleId == look.role);
    CHECK(actor.headId == look.head);
    CHECK(actor.fighterId == look.fighter);
}

TEST_CASE("SWARM rejects missing and ambiguous catalog entries before preloading", "[swarm][catalog]")
{
    using namespace KysChess;
    auto data = swarmTestData();
    SECTION("Missing skill")
    {
        data.magics.erase(testCatalog().inner(InnerSkill::Vitality).ID);
    }
    SECTION("Missing picture")
    {
        data.magics.at(testMagicId(Art::Fist)).IconID = -1;
    }
    SECTION("Equipment names must identify a single item")
    {
        auto& duplicate = data.items[8123] = testCatalog().item(Equipment.front().item);
        duplicate.id = 8123;
    }
    SECTION("Hero cannot have two fighter banks")
    {
        auto& duplicate = data.roles[817] = data.roles.at(testCatalog().heroes.front().role);
        duplicate.ID = 817;
        duplicate.FighterID++;
    }
    REQUIRE_THROWS_AS(Catalog{ChessGameContent(std::move(data))}, std::invalid_argument);
}

TEST_CASE("Looking up a SWARM move never grants its chess effects implicitly", "[swarm][catalog][contacts]")
{
    using namespace KysChess;
    auto data = swarmTestData();
    const auto blade = testMagicId(Art::Blade);
    auto chessRules = YAML::Load(R"(
絕招:
  - 名稱: 試刀
    效果:
      - {類型: 低血機率處決, 機率百分比: 100, 生命門檻百分比: 50, 處決生命百分比: 100}
)");
    chessRules["絕招"][0]["武功"] = blade;
    REQUIRE(parseMagicEffects(chessRules, data.magicEffects, "試刀", {}));
    const Catalog content{ChessGameContent(std::move(data))};
    const auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - 名稱: 刀傷
    武功: 胡家刀法
    效果:
      - {類型: 命中限時流血, 持續幀數: 90, 層數: 1, 目標層數上限: 3}
)"), content);
    TestCombat fight({.hero = Hero::Fox}, {}, content, links);
    fight.spawn({.position = {45, 0}, .serial = 1, .radius = 12}, 1000);
    auto& hero = *fight.player.unit;
    auto& target = *fight.crowd.enemies.front().unit;
    target.vitals.hp = 250;
    const auto cast = fight.battle.cast(hero, content.move(Art::Blade).ID, target.id);
    REQUIRE(cast.provenance().magicId == blade);
    fight.battle.hit(target, {.cast = cast, .power = 10});
    CHECK(target.status.has(BattleStatusKind::Bleed));
    CHECK(target.vitals.hp > 0);
    CHECK(target.vitals.hp < 250);
}

TEST_CASE("Swarm compiles named chess effects and unlocks linked upgrades once", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    auto data = swarmTestData();
    auto chessRules = YAML::Load(R"(
絕招:
  - 名稱: 試劍
    效果:
      - {類型: 御劍護身, 減傷百分比: 50, 持續幀數: 40}
  - 名稱: 試掌
    效果:
      - {類型: 出招疊加增傷減傷, 每次層數: 1, 層數上限: 2, 每層增傷百分比: 20, 每層承傷百分比: -10}
)");
    chessRules["絕招"][0]["武功"] = testMagicId(Art::Swords);
    chessRules["絕招"][1]["武功"] = testMagicId(Art::Dragon);
    REQUIRE(parseMagicEffects(chessRules, data.magicEffects, "試招", {}));
    const Catalog content{ChessGameContent(std::move(data))};
    const auto& catalog = content.chess.magicEffects();
    CHECK_THROWS(parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試劍, 武功: 獨孤九劍, 沿用: 御劍護身}
  - {名稱: 再試, 武功: 獨孤九劍, 重數: 2, 沿用: 御劍護身}
)"), content));
    auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 劍意, 武功: 獨孤九劍, 沿用: 御劍護身}
  - {名稱: 戰意, 武功: 降龍十八掌, 重數: 2, 沿用: 出招疊加增傷減傷}
  - 名稱: 劍毒
    武功: 獨孤九劍
    同修: 五毒神掌
    效果: [{類型: 命中施毒, 中毒次數: 2, 生命傷害百分比: 5}]
  - 名稱: 雙燕
    武功: 獨孤九劍
    分支: 雙燕
    心法: 紫霞神功
    絕學: true
    效果: [{類型: 命中單體破綻, 持續幀數: 50}]
)"), content);
    REQUIRE(links.skills.size() == 4);
    CHECK(links.skills[0].rules.front().id == catalog.front().rules.front().id);
    CHECK(links.skills[0].description.contains("自身下次直接承傷-50%"));
    const auto& guard = catalog.front().effects.front();
    CHECK(guard->describe(EffectDescriptionStyle::Compact).contains("御劍友軍"));
    const auto solo = EffectDescriptionContext::solo(EffectDescriptionStyle::Compact);
    CHECK(guard->describe(solo.withStyle(EffectDescriptionStyle::Full)).contains("自身獲得一層劍意護身"));
    TestCombat f({.hero = Hero::Swordsman}, {}, content, links);
    f.spawn({.position = {70, 0}, .serial = 1, .radius = 12}, 5000);
    auto& hero = *f.player.unit;
    auto& target = *f.crowd.enemies.front().unit;
    f.crowd.index({});
    f.advance();
    REQUIRE(hero.status.has(BattleStatusKind::SwordGuard));
    CHECK(hero.status.remainingFrames(BattleStatusKind::SwordGuard) == 40);
    REQUIRE(f.wound(20));
    CHECK(hero.vitals.hp == hero.vitals.maxHp - 10);
    CHECK_FALSE(hero.status.has(BattleStatusKind::SwordGuard));
    REQUIRE_FALSE(f.missiles.empty());
    const auto sword = f.missiles.front().cast;
    REQUIRE(sword.valid());
    CHECK(sword.provenance().magicId == f.catalog.move(Art::Swords).ID);
    f.battle.hit(target, {.cast = sword, .power = 20});
    CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
    f.build.take({Gift::Technique, id(Art::Venom)});
    f.build.take({Gift::Technique, id(Art::Dragon)});
    f.refreshBuild();
    f.refreshBuild();
    const auto palm = [&] { return f.battle.cast(hero, f.catalog.move(Art::Dragon).ID, target.id); };
    f.battle.hit(target, {.cast = palm(), .power = 10});
    CHECK_FALSE(hero.status.has(BattleStatusKind::BattleSpirit));
    CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
    f.battle.hit(target, {.cast = sword, .power = 10});
    REQUIRE(target.status.has(BattleStatusKind::Poison));
    CHECK_FALSE(links.skills.back().unlocked(f.build));
    f.build.take({Gift::Technique, id(Art::Dragon)});
    f.refreshBuild();
    auto bonus = f.battle.hit(target, {.cast = palm(), .power = 100});
    CHECK(bonus.result.finalHpDamage == 120);
    palm();
    palm();
    REQUIRE(hero.status.find(BattleStatusKind::BattleSpirit));
    CHECK(hero.status.find(BattleStatusKind::BattleSpirit)->stacks == 2);
    f.build.take({Gift::Technique, id(Art::Swords), ArtMax - 1});
    f.build.take({Gift::Form, id(Art::Swords), id(Form::Second)});
    CHECK_FALSE(links.skills.back().unlocked(f.build));
    f.build.take({Gift::Inner, id(InnerSkill::Haste)});
    REQUIRE(links.skills.back().unlocked(f.build));
    f.refreshBuild();
    f.battle.hit(target, {.cast = sword, .power = 10});
    REQUIRE(target.status.has(BattleStatusKind::Exposed));
    const auto crit = f.battle.hit(target, {.cast = palm(), .power = 100});
    CHECK(crit.criticalMultiplier == 200);
    CHECK(crit.result.finalHpDamage == 280);
    CHECK_FALSE(target.status.has(BattleStatusKind::Exposed));
}

TEST_CASE("Swarm shield wording and recipients agree for a solo caster", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    const auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - 名稱: 護心
    武功: 野球拳
    效果: [{類型: 機率出招全隊護盾, 機率百分比: 100, 護盾點數: 8}]
)"), testCatalog());
    REQUIRE(links.skills.size() == 1);
    CHECK(links.skills.front().description == "出招時有100%機率讓自身的護盾至少達到8點");
    TestCombat f({.hero = Hero::Wanderer}, {}, testCatalog(), links);
    f.spawn({.serial = 1, .radius = 12}, 100);
    auto& hero = *f.player.unit;
    const auto& target = *f.crowd.enemies.front().unit;
    f.battle.cast(hero, f.catalog.move(Art::Fist).ID, target.id);
    CHECK(hero.shield == 8);
    CHECK(target.shield == 0);
    const auto changes = f.battle.changes();
    REQUIRE(changes.size() == 1);
    CHECK(changes.front().kind == Battle::BattleContactChange::Kind::Protected);
    CHECK(changes.front().unitId == hero.id);
    hero.setShield(13);
    f.battle.cast(hero, f.catalog.move(Art::Fist).ID, target.id);
    CHECK(hero.shield == 13);
    CHECK(f.battle.changes().empty());
}

TEST_CASE("Swarm boss control immunity survives attribute refreshes and poison damage", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    using namespace KysChess::Battle;
    const auto rules = parseTechniques(YAML::Load(R"(
戰訣:
  - 名稱: 試招
    武功: 野球拳
    效果:
      - {類型: 命中眩暈, 持續幀數: 15}
      - {類型: 命中冰封, 持續幀數: 15}
      - {類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 2}
)"), testCatalog());
    TestCombat f({.hero = Hero::Wanderer}, {}, testCatalog(), rules);
    f.spawn({.serial = 1, .kind = Kind::Boss, .radius = 24}, 3000);
    auto& boss = *f.crowd.enemies.front().unit;
    const auto strike = [&](BattleRuntimeUnitRecord& target) {
        auto cast = f.battle.cast(*f.player.unit, f.catalog.move(Art::Fist).ID, target.id);
        f.battle.hit(target, {.cast = cast, .power = 20});
    };
    strike(boss);
    CHECK_FALSE(boss.controlled());
    REQUIRE(boss.status.has(BattleStatusKind::Poison));
    auto events = f.battle.changes();
    CHECK(std::ranges::count(events, BattleContactChange::Kind::Protected, &BattleContactChange::kind) == 2);
    CHECK(std::ranges::count(events, BattleContactChange::Kind::Applied, &BattleContactChange::kind) == 1);
    for (int i = 0; i < CanonicalPoisonIntervalFrames; ++i) f.beginStep();
    REQUIRE(boss.vitals.hp < 2980);
    strike(boss);
    CHECK_FALSE(boss.controlled());
    f.battle.retire(boss);
    f.crowd.enemies.clear();
    f.spawn({.serial = 2, .kind = Kind::Foot, .radius = 12}, 1000);
    auto& foot = *f.crowd.enemies.front().unit;
    strike(foot);
    CHECK(foot.controlled());
    CHECK(foot.status.has(BattleStatusKind::Ice));
    CHECK(foot.status.has(BattleStatusKind::Stun));
    CHECK(foot.status.has(BattleStatusKind::Poison));
    CHECK(f.battle.changes().size() == 3);
    strike(foot);
    CHECK(f.battle.changes().empty());
}

TEST_CASE("Simultaneous periodic hits cannot skip a Swarm boss phase", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    TestCombat f;
    f.spawn({.position = {120, 0}, .serial = 5, .kind = Kind::Boss, .radius = 24}, 3000);
    auto& boss = f.crowd.enemies.front();
    auto& target = *boss.unit;
    auto& hero = *f.player.unit;
    const auto venom = f.catalog.move(Art::Venom).ID, blade = f.catalog.move(Art::Blade).ID;
    f.battle.bind({EffectSourceKind::Magic, venom, hero.id, hero.team}, hitPoisonRule(4, 10));
    f.battle.bind({EffectSourceKind::Magic, blade, hero.id, hero.team}, hitBleedRule(1, 3, {}, 120));
    f.battle.hit(target, {.cast = f.battle.cast(hero, venom, target.id), .power = 1});
    f.battle.hit(target, {.cast = f.battle.cast(hero, blade, target.id), .power = 1});
    const auto step = [&] { ++f.frame; f.beginStep(); };
    for (int i = 1; i < CanonicalPoisonIntervalFrames; ++i) step();
    CHECK(boss.phase == 0);
    REQUIRE(target.status.has(BattleStatusKind::Bleed));
    REQUIRE(target.status.has(BattleStatusKind::Poison));
    target.vitals.hp = 2010;
    const int before = f.player.damage[id(Art::Blade)] + f.player.damage[id(Art::Venom)];
    step();
    CHECK(boss.phase == 1);
    CHECK(target.damage.minimumHp == 1000);
    CHECK(target.vitals.hp == 2000);
    CHECK(f.player.damage[id(Art::Blade)] + f.player.damage[id(Art::Venom)] == before + 10);
    REQUIRE(target.invincible > CanonicalPoisonIntervalFrames);
    for (int i = 0; i < CanonicalPoisonIntervalFrames; ++i) step();
    CHECK(boss.phase == 1);
    CHECK(target.vitals.hp == 2000);
}

TEST_CASE("A paired damage bonus applies to its own art against poisoned targets", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    const auto rules = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試毒, 武功: 五毒神掌, 效果: [{類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 1}]}
  - {名稱: 試火, 武功: 火焰刀法, 同修: 五毒神掌, 效果: [{類型: 對中毒敵人增傷, 百分比: 50}]}
)"), testCatalog());
    TestCombat f({}, {}, testCatalog(), rules);
    f.build.take({Gift::Technique, id(Art::Flames)});
    f.build.take({Gift::Technique, id(Art::Venom)});
    f.refreshBuild();
    auto& target = f.battle.enter(1, 10000);
    const auto strike = [&](int skill) {
        const auto cast = f.battle.cast(*f.player.unit, skill, target.id);
        return f.battle.hit(target, {.cast = cast, .power = 100}).result.finalHpDamage;
    };
    CHECK(strike(testMagicId(Art::Flames)) == 100);
    CHECK(strike(testMagicId(Art::Venom)) == 100);
    REQUIRE(target.status.has(BattleStatusKind::Poison));
    CHECK(strike(testMagicId(Art::Flames)) == 150);
    CHECK(strike(testMagicId(Art::Blade)) == 100);
    CHECK(strike(testMagicId(Art::Venom)) == 100);
    f.battle.cleanse(target);
    CHECK(strike(testMagicId(Art::Flames)) == 100);
}

TEST_CASE("Swarm equipment binds only its current grade and preserves applied effects", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    const auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試劍, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}
行裝:
  - 裝備: 金蛇劍
    效果: [{類型: 絕招暴擊施毒, 中毒次數: 3, 生命傷害百分比: 品階數值}]
  - 珍寶: 冰魄銀針
    效果: [{類型: 暴擊禁療減速, 持續幀數: 45}]
  - 套裝: 寒江
    件數: 2
    效果: [{類型: 暴擊禁療減速, 持續幀數: 80}]
)"), testCatalog());
    TestCombat f({}, {}, testCatalog(), links);
    auto& hero = *f.player.unit;
    auto& target = f.battle.enter(1, 10000);
    const auto attack = [&](int crit = 100, int skill = testMagicId(Art::Fist)) {
        const auto cast = f.battle.singleHit(hero, skill);
        return f.battle.hit(target, {.cast = cast, .power = 5, .criticalChancePct = crit});
    };
    f.build.take({Gift::Gear, id(Gear::Snake), 1});
    f.build.take({Gift::Treasure, id(Relic::Needle)});
    f.refreshBuild();
    f.refreshBuild();

    SECTION("Only a direct critical martial hit triggers the weapon")
    {
        CHECK(attack(0).criticalMultiplier == 0);
        CHECK(target.status.statuses.empty());
        CHECK(attack(100, -1).criticalMultiplier == 200);
        CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
        CHECK(target.status.remainingFrames(BattleStatusKind::ColdPoison) == 45);
        attack();
        const auto* poison = target.status.find(BattleStatusKind::Poison);
        REQUIRE(poison);
        CHECK(poison->source.binding.kind == EffectSourceKind::Equipment);
        CHECK(poison->source.binding.sourceId == f.catalog.item("金蛇劍").id);
        CHECK(Battle::poisonDamagePercent(poison->behavior) == 2);
        for (int i = 0; i < CanonicalPoisonIntervalFrames; ++i) f.battle.advance();
        CHECK(target.status.remainingFrames(BattleStatusKind::ColdPoison) == 45 - CanonicalPoisonIntervalFrames);
        CHECK(target.status.find(BattleStatusKind::Poison)->stacks == 2);
    }

    SECTION("Tempering or removing a weapon does not rewrite an existing poison")
    {
        attack();
        f.build.take({Gift::Temper, id(Gear::Snake), 3});
        f.refreshBuild();
        auto strength = [&] {
            const auto* poison = target.status.find(BattleStatusKind::Poison);
            REQUIRE(poison);
            return Battle::poisonDamagePercent(poison->behavior);
        };
        CHECK(strength() == 2);
        attack();
        CHECK(strength() == 4);
        f.build.remove(Slot::Weapon);
        f.refreshBuild();
        for (int i = 0; i < CanonicalPoisonIntervalFrames; ++i) f.battle.advance();
        CHECK(strength() == 4);
        f.battle.cleanse(target);
        attack();
        CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
        CHECK(target.status.has(BattleStatusKind::ColdPoison));
    }

    SECTION("Changing a set removes the set trigger and retains the relic")
    {
        f.build.take({Gift::Gear, id(Gear::Moon), 2});
        f.build.take({Gift::Gear, id(Gear::Fur), 1});
        f.refreshBuild();
        attack();
        CHECK(target.status.remainingFrames(BattleStatusKind::ColdPoison) == 80);
        CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
        f.build.remove(Slot::Coat);
        f.refreshBuild();
        f.battle.cleanse(target);
        attack();
        CHECK(target.status.remainingFrames(BattleStatusKind::ColdPoison) == 45);
    }
}

TEST_CASE("Only the item emitting a cloud can apply its configured poison", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試劍, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}
行裝:
  - 珍寶: 五寶花蜜酒
    觸發: 毒霧
    效果: [{類型: 命中施毒, 中毒次數: 2, 生命傷害百分比: 4}]
  - 套裝: 百花
    件數: 3
    觸發: 毒霧
    效果: [{類型: 命中施毒, 中毒次數: 5, 生命傷害百分比: 3}]
)"), testCatalog());
    TestCombat f({}, {}, testCatalog(), std::move(links));
    for (auto gear : {Gear::Snake, Gear::Mercy, Gear::Needles})
        f.build.take({Gift::Gear, id(gear), 1});
    f.build.take({Gift::Treasure, id(Relic::Gourd)});
    f.refreshBuild();
    const Pointf other{285, 0};
    f.crowd.enemies.push_back(testTarget(f, 1, {}));
    f.crowd.enemies.push_back(testTarget(f, 2, other));
    f.crowd.index({});
    f.player.cooldown.fill(90);
    f.dash();
    f.spill(other, Art::Venom);
    f.advance();
    const auto* gourd = f.crowd.enemies[0].unit->status.find(BattleStatusKind::Poison);
    const auto* set = f.crowd.enemies[1].unit->status.find(BattleStatusKind::Poison);
    REQUIRE(gourd);
    REQUIRE(set);
    CHECK(gourd->source.binding.kind == EffectSourceKind::Equipment);
    CHECK(gourd->source.binding.sourceId == f.catalog.item("五寶花蜜酒").id);
    CHECK(gourd->stacks == 2);
    CHECK(Battle::poisonDamagePercent(gourd->behavior) == 4);
    CHECK(set->source.binding.kind == EffectSourceKind::EquipmentSynergy);
    CHECK(set->source.binding.sourceId == id(Suit::Venom));
    CHECK(set->stacks == 5);
    CHECK(Battle::poisonDamagePercent(set->behavior) == 3);
    CHECK(f.player.damage[id(Art::Venom)] == 0);
    auto& untouched = f.battle.enter(1, 1000);
    f.battle.hit(untouched, {.cast = f.battle.singleHit(*f.player.unit, f.catalog.move(Art::Fist).ID), .power = 10});
    CHECK(untouched.status.statuses.empty());
    const auto gourdSource = gourd->source.binding, setSource = set->source.binding;
    for (int i = 0; i < CanonicalPoisonIntervalFrames-1; ++i) f.battle.advance();
    const auto ticks = f.battle.advance();
    REQUIRE(ticks.size() == 2);
    CHECK(std::ranges::any_of(ticks, [&](const auto& tick) { return tick.source == gourdSource; }));
    CHECK(std::ranges::any_of(ticks, [&](const auto& tick) { return tick.source == setSource; }));
}

TEST_CASE("Swarm uses shared defenses and status clocks for stage traps", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    const auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試劍, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}
毒陣:
  - {類型: 命中造成傷害施毒, 中毒次數: 4, 生命傷害百分比: 3}
血陣:
  - {類型: 命中限時流血, 持續幀數: 60, 層數: 1, 目標層數上限: 2}
)"), testCatalog());
    TestCombat f({}, {}, testCatalog(), links);
    auto& hero = *f.player.unit;
    const auto poison = [&] { return f.wound(10, Counter::Quake, BattleStatusKind::Poison); };
    const auto step = [&] { ++f.frame; f.beginStep(); };

    SECTION("A completely shielded hit has no poison or health loss")
    {
        f.build.take({Gift::Inner, id(InnerSkill::Tenacity), 2});
        f.refreshBuild();
        CHECK(hero.shield == 20);
        CHECK_FALSE(poison());
        CHECK(hero.shield > 0);
        CHECK(hero.shield < 20);
        CHECK(hero.vitals.hp == hero.vitals.maxHp);
        CHECK(hero.status.statuses.empty());
        const auto remaining = hero.shield;
        while (f.frame < ticks(6) - 1) step();
        CHECK(hero.shield == remaining);
        step();
        CHECK(hero.shield == 20);
    }
    SECTION("Shield grants and breaks play once, partial absorption only changes the badge")
    {
        f.build.take({Gift::Inner, id(InnerSkill::Tenacity), 2});
        f.refreshBuild();
        const auto guard = f.player.cues.primary(f.frame);
        REQUIRE(guard);
        CHECK(guard->clip == BattleCommonVfx::StatusGuard);
        while (f.frame < guard->durationFrames) step();
        CHECK_FALSE(f.player.cues.primary(f.frame));
        CHECK_FALSE(f.wound(10));
        CHECK(f.player.lastHpLoss == 0);
        CHECK(hero.shield > 0);
        CHECK_FALSE(f.player.cues.primary(f.frame));
        advanceWhile([&] { return hero.invincible; }, hero.invincible, step);
        const int before = hero.vitals.hp;
        CHECK(f.wound(45));
        CHECK(f.player.lastHpLoss == before - hero.vitals.hp);
        const auto broken = f.player.cues.primary(f.frame);
        REQUIRE(broken);
        CHECK(broken->clip == BattleCommonVfx::StatusBreak);
        CHECK(hero.shield == 0);
        for (int i = 0; i < broken->durationFrames; ++i) step();
        CHECK_FALSE(f.player.cues.primary(f.frame));
        CHECK(f.effects.empty());
    }
    SECTION("Dash status protection spends only the blocked duration")
    {
        f.build.take({Gift::Treasure, id(Relic::Robe)});
        f.dash();
        CHECK_FALSE(poison());
        CHECK(hero.status.statusShield == 90);
        advanceWhile([&] { return hero.invincible; }, hero.invincible, step);
        CHECK(f.wound(10, Counter::Quake, BattleStatusKind::Bleed));
        CHECK(hero.status.statusShield == 30);
        CHECK_FALSE(hero.status.has(BattleStatusKind::Bleed));
        advanceWhile([&] { return hero.invincible; }, hero.invincible, step);
        CHECK(poison());
        CHECK(hero.status.statusShield == 0);
        CHECK(hero.status.remainingFrames(BattleStatusKind::Poison) == 4 * CanonicalPoisonIntervalFrames - 30);
    }
    SECTION("Medicine clears adverse statuses while retaining beneficial ones")
    {
        CHECK(poison());
        CHECK(hero.status.has(BattleStatusKind::Poison));
        CHECK_FALSE(hero.status.has(BattleStatusKind::Bleed));
        const int grace = hero.invincible;
        REQUIRE(grace > 0);
        f.medicine(2);
        CHECK(hero.status.statuses.empty());
        CHECK(hero.invincible == grace);
        const auto hp = hero.vitals.hp;
        for (int i = 0; i < 5 * CanonicalPoisonIntervalFrames; ++i) step();
        CHECK(hero.vitals.hp == hp);
        CHECK_FALSE(hero.invincible);
    }
}

TEST_CASE("Swarm hero movement and cooldowns follow the shared control clock", "[swarm][battle][contacts]")
{
    using namespace KysChess;
    auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試劍, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}
毒陣:
  - {類型: 命中眩暈, 持續幀數: 2}
  - {類型: 命中禁療減速, 持續幀數: 3}
)"), testCatalog());
    TestGame game({.seed = 124}, {}, testCatalog(), std::move(links));
    auto& f = game.combat();
    auto& player = f.player;
    const auto start = player.position;
    const auto step = f.build.stats().speed / TickRate;
    player.cooldown.fill(5);
    player.held = Counter::Edge;
    f.missiles.push_back({start, {4, 0}, Art::Swords, 10, 3, 50, 1});
    REQUIRE(f.wound(1, Counter::Quake, BattleStatusKind::Poison));
    REQUIRE(player.unit->controlled());
    game.tick({{1, 0}, true, true});
    CHECK(player.position.x == start.x);
    CHECK(player.dash == 0);
    CHECK(player.held == Counter::Edge);
    CHECK(player.cooldown[id(Art::Fist)] == 5);
    REQUIRE(f.missiles.size() == 1);
    CHECK(f.missiles.front().position.x == start.x + 4);
    game.tick({{1, 0}});
    CHECK_FALSE(player.unit->controlled());
    CHECK(player.cooldown[id(Art::Fist)] == 4);
    CHECK(std::abs(player.position.x - start.x - step * .75f) < .001f);
    const auto slowed = player.position;
    game.tick({{1, 0}});
    CHECK(std::abs(player.position.x - slowed.x - step) < .001f);
}

TEST_CASE("Swarm technique configuration rejects unusable definitions", "[swarm][contacts]")
{
    using namespace KysChess;
    const auto valid = "戰訣: [{名稱: 試劍, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}]\n";
    for (const auto field : {
        "毒陣: [{類型: 出招淨化自身}]",
        "血陣: [{類型: 出招淨化自身}]",
        "行裝: [{珍寶: 五寶花蜜酒, 觸發: 毒霧, 效果: [{類型: 出招淨化自身}]}]",
        "行裝: [{珍寶: 冰魄銀針, 觸發: 毒霧, 效果: [{類型: 命中眩暈, 持續幀數: 5}]}]"})
    {
        CAPTURE(field);
        REQUIRE_THROWS(parseTechniques(YAML::Load(std::string(valid) + field), testCatalog()));
    }
    for (const auto entry : {
        "{名稱: 錯, 武功: 獨孤九劍, 沿用: 御劍護身}",
        "{名稱: 錯, 武功: 獨孤九劍, 同修: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 5}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 重數: 0, 效果: [{類型: 命中眩暈, 持續幀數: 5}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 分支: 錯, 效果: [{類型: 命中眩暈, 持續幀數: 5}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 效果: [{類型: 出招全體眩暈, 持續幀數: 10}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 效果: [{類型: 命中限時流血, 持續幀數: 12, 層數: 4, 目標層數上限: 1}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 效果: [{類型: 命中施毒, 中毒次數: 3}]}",
        "{名稱: 錯, 武功: 獨孤九劍, 效果: []}"})
    {
        CAPTURE(entry);
        REQUIRE_THROWS(parseTechniques(YAML::Load(std::format("戰訣: [{}]", entry)), testCatalog()));
    }
}

TEST_CASE("Swarm banishing removes a card permanently and skipping preserves open slots", "[swarm][build]")
{
    KysChess::ChessRunRandom rng(307);
    Build build(Hero::Wanderer, {});
    REQUIRE(build.banishes() == 3);
    REQUIRE(build.skips() == 3);
    auto offer = build.draw(rng, Source::Level);
    const auto banned = offer.cards[0];
    REQUIRE(build.canBanish(offer, 0));
    REQUIRE(build.banish(rng, offer, 0));
    CHECK(build.banishes() == 2);
    CHECK(offer.cards[0] != banned);
    for (int i = 0; i < 40; ++i)
    {
        const auto next = build.draw(rng, Source::Level);
        for (int c = 0; c < next.count; ++c) CHECK(next.cards[c] != banned);
    }

    TestGame game({.seed = 307});
    auto& f = game.combat();
    f.frame += game.levelWait();
    f.player.xp = float(game.experienceNeeded());
    f.player.unit->vitals.hp -= 20;
    f.player.unit->invincible = ticks(5);
    game.tick({});
    REQUIRE(game.offer());
    const int hpBefore = f.player.unit->vitals.hp;
    const int artsBefore = f.build.artCount();
    REQUIRE(game.skipOffer());
    CHECK_FALSE(game.offer());
    CHECK(f.build.artCount() == artsBefore);
    CHECK(f.player.unit->vitals.hp == hpBefore + 10);
    CHECK(f.player.xp > 0);

    SECTION("Banishing all seven introductory arts exits the opening pool instead of soft-locking level-ups")
    {
        Table<Perk, int> rich{};
        rich[id(Perk::Destiny)] = PerkMax;
        Build opened(Hero::Wanderer, rich);
        REQUIRE(opened.opening());
        REQUIRE(opened.banishes() >= id(Art::Frost) + 1);
        auto intro = opened.draw(rng, Source::Level);
        for (int n = 0; n <= id(Art::Frost); ++n)
        {
            int slot = -1;
            for (int c = 0; c < intro.count; ++c)
                if (intro.cards[c].gift == Gift::Technique && intro.cards[c].key <= id(Art::Frost))
                {
                    slot = c;
                    break;
                }
            REQUIRE(slot >= 0);
            REQUIRE(opened.banish(rng, intro, slot));
        }
        CHECK_FALSE(opened.opening());
        const auto after = opened.draw(rng, Source::Level);
        for (int c = 0; c < after.count; ++c)
        {
            CHECK(after.cards[c].gift != Gift::Power);
            if (after.cards[c].gift == Gift::Technique) CHECK(after.cards[c].key > id(Art::Frost));
        }
    }
}

TEST_CASE("Swarm active guard, perfect parry and flat armor provide layered defense", "[swarm][combat][defense]")
{
    TestCombat f;
    f.player.cooldown.fill(ticks(60));
    f.spawn({.position = {80, 0}, .serial = 1, .radius = 12}, 5000);
    f.shoot({60, 0}, {-180, 0}, 15);
    f.crowd.index({});

    SECTION("Activating guard raises Qi shield and clears nearby hostile projectiles")
    {
        f.guard();
        CHECK(f.player.guard == Player::GuardDuration);
        CHECK(f.player.guardDelay == f.build.stats().guardDelay);
        CHECK(f.player.unit->shield >= 25);
        CHECK(std::ranges::all_of(f.missiles, [](const Missile& m) { return m.life == 0; }));
    }
    SECTION("Taking a hit inside the Perfect Parry window negates damage, stuns foes and primes a counter")
    {
        const int hpBefore = f.player.unit->vitals.hp;
        f.guard();
        const int fullDelay = f.player.guardDelay;
        CHECK_FALSE(f.wound(40, Counter::Edge));
        CHECK(f.player.unit->vitals.hp == hpBefore);
        CHECK(f.player.guard == 0);
        CHECK(f.player.guardDelay == fullDelay / 2);
        CHECK(f.player.held == Counter::Edge);
        CHECK(f.player.parryBuffUntil == f.frame + Player::ParryBuffDuration);
        CHECK(f.feedback.parry);
        CHECK(f.crowd.enemies[0].unit->status.has(KysChess::BattleStatusKind::Stun));
    }
    SECTION("Flat armor reduces chip damage cleanly to at least 1")
    {
        f.build.take({Gift::Inner, id(InnerSkill::Vitality), 2});
        f.refreshBuild();
        CHECK(f.build.stats().armor == 4);
        const int hpBefore = f.player.unit->vitals.hp;
        CHECK(f.wound(6, Counter::Edge));
        CHECK(f.player.unit->vitals.hp == hpBefore - 2);
        f.player.unit->invincible = 0;
        CHECK(f.wound(3, Counter::Edge));
        CHECK(f.player.unit->vitals.hp == hpBefore - 3);
    }
    SECTION("Activating guard right after enemy death compaction refreshes the spatial index safely")
    {
        for (bool killLast : {true, false})
        {
            CAPTURE(killLast);
            TestGame game({.seed = 124});
            auto& g = game.combat();
            g.player.cooldown.fill(ticks(60));
            for (const auto& e : g.crowd.enemies) g.battle.retire(*e.unit);
            g.crowd.enemies.clear();
            g.spawn({.position = g.player.position + Pointf{60, 0}, .serial = 501, .radius = 12}, 100);
            g.spawn({.position = g.player.position + Pointf{-60, 0}, .serial = 502, .radius = 12}, 100);
            g.crowd.index(g.player.position);
            // Kill either the final or middle enemy so fatalities() compacts crowd.enemies.
            g.crowd.enemies[killLast ? 1 : 0].unit->vitals.hp = 0;
            game.tick({});
            REQUIRE(g.crowd.enemies.size() == 1);
            const int survivor = g.crowd.enemies.front().serial;
            CHECK(survivor == (killLast ? 501 : 502));
            // Next tick activates guard before advanceCrowd() runs.
            game.tick({.guard = true});
            CHECK(g.player.guard == Player::GuardDuration);
            CHECK(lengthSquared(g.crowd.enemies.front().momentum) > 0);
        }
    }
}

TEST_CASE("Swarm cross-art combos, trajectories, homing and manual aim visibly change combat", "[swarm][combat][combo]")
{
    SECTION("Combo table covers all 16 arts and Scholar lowers rank requirements")
    {
        Table<Art, bool> covered{};
        std::set<std::string_view> names;
        for (int i = 0; i < id(Combo::Count); ++i)
        {
            const auto& c = Combos[i];
            CHECK(c.primary != c.partner);
            CHECK(c.rank >= 1);
            CHECK(names.insert(c.name).second);
            covered[id(c.primary)] = true;
            covered[id(c.partner)] = true;
        }
        CHECK(std::ranges::all_of(covered, [](bool ok) { return ok; }));
        Build wanderer(Hero::Wanderer, {}), scholar(Hero::Scholar, {});
        CHECK(wanderer.comboRank(Combo::FrostSword) == 2);
        CHECK(scholar.comboRank(Combo::FrostSword) == 1);
    }
    SECTION("Sword + Frost combo emits a chilling aura on cast and shatters chilled foes on hit")
    {
        TestCombat f({.hero = Hero::Swordsman});
        f.build.take({Gift::Technique, id(Art::Swords), 1}); // Rank 2 Swords
        f.build.take({Gift::Technique, id(Art::Frost), 1});
        REQUIRE(f.build.comboActive(Combo::FrostSword));
        f.player.cooldown[id(Art::Frost)] = ticks(60);
        f.spawn({.position = {110, 0}, .serial = 1, .radius = 12}, 5000);
        f.spawn({.position = {220, 0}, .serial = 2, .radius = 12}, 5000);
        f.crowd.index({});
        f.advance();
        // Aura chills nearby enemy immediately upon casting Swords.
        CHECK(f.crowd.enemies[0].chilled());
        // Advance missiles to hit the chilled enemy and trigger shatter nova (Ice).
        for (int i = 0; i < 25; ++i)
        {
            ++f.frame;
            f.advance();
        }
        CHECK(f.crowd.enemies[0].unit->status.has(KysChess::BattleStatusKind::Ice));
    }
    SECTION("Meridians + Venom fires homing venom needles that steer toward moving targets")
    {
        TestCombat f({.hero = Hero::Prince});
        f.build.take({Gift::Technique, id(Art::Meridians), 1}); // Rank 2 Meridians
        f.build.take({Gift::Technique, id(Art::Venom), 1});
        REQUIRE(f.build.comboActive(Combo::MeridianVenom));
        f.player.cooldown[id(Art::Venom)] = ticks(60);
        f.spawn({.position = {80, 0}, .serial = 1, .radius = 12}, 5000);
        f.spawn({.position = {190, 90}, .serial = 2, .radius = 12}, 5000);
        KysChess::Battle::BattleStatusSystem::apply(*f.crowd.enemies[0].unit,
            KysChess::poisonApplication(3, 2), {.binding = {.ownerUnitId = f.player.unit->id}, .ruleId = KysChess::EffectRuleId{1}});
        f.crowd.index({});
        f.advance();
        bool spawnedNeedle{};
        for (int t = 0; t < 35; ++t)
        {
            ++f.frame;
            // Move the secondary target laterally so straight-line shots would miss.
            f.crowd.enemies[1].position.y += 1.5f;
            f.crowd.index({});
            f.advance();
            for (const auto& m : f.missiles)
                if (m.art == Art::Venom && m.targetSerial == 2) spawnedNeedle = true;
        }
        CHECK(spawnedNeedle);
        CHECK(f.player.damage[id(Art::Venom)] > 0);
    }
    SECTION("Thunder chooses the nearest enemy to the hero or cursor within cast range")
    {
        TestCombat f({.hero = Hero::Prince});
        f.build.take({Gift::Technique, id(Art::Thunder), 1});
        f.player.cooldown.fill(ticks(60));
        f.player.cooldown[id(Art::Thunder)] = 0;
        f.spawn({.position = {80, 0}, .serial = 1, .radius = 12}, 5000);
        f.spawn({.position = {0, 180}, .serial = 2, .kind = Kind::Elite, .radius = 12, .sect = Sect::Venoms}, 5000);
        f.spawn({.position = {0, 1500}, .serial = 3, .radius = 12}, 5000);
        f.crowd.index({});
        SECTION("A distant elite does not override proximity")
        {
            f.advance();
            CHECK(f.player.facing.x > .99f);
        }
        SECTION("An out-of-range cursor selects the closest reachable enemy")
        {
            f.manualAim = {0, 1500};
            f.advance();
            CHECK(f.player.facing.y > .99f);
            CHECK(f.crowd.enemies[1].unit->vitals.hp < 5000);
            CHECK(f.crowd.enemies[2].unit->vitals.hp == 5000);
        }
    }
    SECTION("Manual aim overrides nearest enemy direction")
    {
        TestCombat f({.hero = Hero::Prince});
        f.spawn({.position = {160, 0}, .serial = 1, .radius = 12}, 5000);
        f.crowd.index({});
        f.manualAim = {0, -1};
        f.advance();
        REQUIRE_FALSE(f.missiles.empty());
        CHECK(f.missiles.front().velocity.y < 0);
    }
    SECTION("Six Meridians ricochets to a non-collinear second target without repeating the first")
    {
        TestCombat f({.hero = Hero::Prince});
        f.player.cooldown.fill(ticks(60));
        f.spawn({.position = {100, 0}, .serial = 1, .radius = 12}, 5000);
        f.spawn({.position = {100, 120}, .serial = 2, .radius = 12}, 5000);
        f.crowd.index({});
        Missile bolt{{0, 0}, {560.f / TickRate, 0}, Art::Meridians, 40, 18, 80, 4};
        bolt.bounces = 1;
        bolt.cast = f.battle.multiHit(*f.player.unit, f.catalog.move(Art::Meridians).ID);
        f.missiles.push_back(bolt);
        bool turned{};
        int hp1AfterFirstHit{};
        for (int t = 0; t < 40; ++t)
        {
            ++f.frame;
            f.advance();
            if (!turned && f.crowd.enemies[0].unit->vitals.hp < 5000)
            {
                hp1AfterFirstHit = f.crowd.enemies[0].unit->vitals.hp;
                REQUIRE_FALSE(f.missiles.empty());
                CHECK(f.missiles.front().velocity.y > 0);
                CHECK(f.missiles.front().bounces == 0);
                turned = true;
            }
        }
        REQUIRE(turned);
        CHECK(f.crowd.enemies[0].unit->vitals.hp == hp1AfterFirstHit);
        CHECK(f.crowd.enemies[1].unit->vitals.hp < 5000);
    }
    SECTION("Simultaneous combo awakenings report all combos and survive mandatory form selection")
    {
        TestGame game({.seed = 124});
        auto& f = game.combat();
        f.build.take({Gift::Technique, id(Art::Flames), 1});
        f.build.take({Gift::Technique, id(Art::Meridians), 2});
        // Pick Venom via offer: awakens both FlameVenom and MeridianVenom at once!
        auto& offer = const_cast<std::optional<Offer>&>(game.offer());
        offer = Offer{.source = Source::Level, .cards = {Choice{Gift::Technique, id(Art::Venom)}, Choice{Gift::Power}, Choice{Gift::Power}}, .count = 3};
        game.choose(0);
        CHECK(game.hasCustomNotice());
        CHECK(game.customNotice().contains(Combos[id(Combo::FlameVenom)].name));
        CHECK(game.customNotice().contains(Combos[id(Combo::MeridianVenom)].name));

        // Awaken FrostSword while simultaneously crossing FormRank (rank 3) on Swords.
        TestGame formGame({.hero = Hero::Swordsman, .seed = 124});
        auto& fg = formGame.combat();
        fg.build.take({Gift::Technique, id(Art::Frost), 1});
        auto& formOffer = const_cast<std::optional<Offer>&>(formGame.offer());
        formOffer = Offer{.source = Source::Forge, .cards = {Choice{Gift::Technique, id(Art::Swords), 2}}, .count = 1};
        formGame.choose(0);
        REQUIRE(formGame.offer());
        REQUIRE(formGame.offer()->cards[0].gift == Gift::Form);
        formGame.choose(0);
        CHECK(formGame.hasCustomNotice());
        CHECK(formGame.customNotice().contains(Combos[id(Combo::FrostSword)].name));
    }
}

TEST_CASE("Swarm DisplayClock hitstop pauses identically across display refresh rates", "[swarm][timing]")
{
    for (const int triggerTick : {9, 10})
    {
        CAPTURE(triggerTick);
        int expected = -1;
        for (const int rate : {30, 60, 144, 240})
        {
            CAPTURE(rate);
            DisplayClock clock;
            int ticksRun{};
            for (int frame = 0; frame < rate; ++frame)
            {
                clock.feed(1000. / rate);
                while (clock.step())
                {
                    ++ticksRun;
                    if (ticksRun == triggerTick) clock.pause(50.0);
                }
            }
            if (expected < 0) expected = ticksRun;
            CHECK(ticksRun == expected);
        }
        CHECK(expected == 57);
    }
}
