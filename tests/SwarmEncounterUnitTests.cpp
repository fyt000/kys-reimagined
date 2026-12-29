#include "SwarmMusic.h"
#include "SwarmTestFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace KysChess::Swarm;

namespace
{
void step(Game& game, Pointf move = {})
{
    nextStep(game, {move});
}
}

TEST_CASE("SWARM rotates wave themes and reserves a distinct track for the boss spawn", "[swarm][music]")
{
    std::set<int> waves, bosses;
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        const auto stage = Stage(i);
        for (unsigned seed = 0; seed < 32; ++seed)
        {
            const Expedition run{.stage = stage, .seed = seed};
            const auto playlist = battlePlaylist(run);
            CHECK(playlist.front().second == 0);
            CHECK(playlist[2].second == crossover(stage));
            CHECK(playlist.back().second == Stages[i].seconds);
            CHECK(std::ranges::equal(playlist, battlePlaylist(run), {}, &MusicCue::track, &MusicCue::track));
            std::set<int> played{HubMusic};
            for (const auto& cue : playlist) CHECK(played.insert(cue.track).second);
            CHECK_FALSE((played.contains(10) && played.contains(48)));
            for (size_t j = 1; j < playlist.size(); ++j)
            {
                CHECK(playlist[j-1].second < playlist[j].second);
                waves.insert(playlist[j-1].track);
            }
            bosses.insert(playlist.back().track);
        }
    }
    CHECK(waves.size() > 3);
    CHECK(bosses.size() > 1);
    for (int boss : bosses) CHECK_FALSE(waves.contains(boss));
}

TEST_CASE("Each painted territory introduces its own trio before the full cast crosses over", "[swarm][encounters]")
{
    std::set<Sect> local;
    std::set<Formation> openings;
    std::set<int> officers, infantry;
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        const Stage stage = Stage(i);
        Roster roster(testCatalog());
        KysChess::ChessRunRandom random(317);
        const auto& territory = Territories[i];
        const std::set region{territory.home, territory.sword, territory.bell};
        REQUIRE(region.size() == 3);
        std::set<ChampionStyle> styles;
        for (auto sect : region)
        {
            REQUIRE(sect != Sect::Count);
            CHECK(local.insert(sect).second);
            const auto& info = Sects[id(sect)];
            styles.insert(info.style);
            const auto& units = testCatalog().garrisons[id(sect)];
            for (auto actor : units.ranks) infantry.insert(actor.fighter);
            infantry.insert(units.guard.fighter);
            const auto leader = roster.draw(sect, info.drill().point, random, true);
            for (const auto kind : {Kind::Foot,Kind::Guard,Kind::Runner,Kind::Echo,Kind::Rider,Kind::Archer})
                CHECK(leader != roster.draw(sect, kind, random));
            for (auto actor : {units.elite, units.champion})
            {
                CHECK_FALSE(std::ranges::contains(testCatalog().bosses, actor.fighter, &Appearance::fighter));
                CHECK(officers.insert(actor.fighter).second);
            }
        }
        CHECK(styles.size() == id(ChampionStyle::Count));
        openings.insert(Sects[id(territory.home)].formation);
        for (unsigned seed : {0u, 1u})
        {
            const Expedition run{.stage = stage, .seed = seed};
            std::set<Sect> commanders;
            for (int n = 1; n <= 3; ++n)
                commanders.insert(championSect(run, n * ChampionInterval));
            CHECK(commanders == region);
            CHECK(championSect(run, ChampionInterval) == territory.home);
            std::set<Sect> pool;
            for (int roll = 0; roll < 100; ++roll)
            {
                CHECK(reinforcements(run, ChampionInterval - 1, roll) == territory.home);
                pool.insert(reinforcements(run, crossover(stage)-1, roll));
            }
            CHECK(pool == region);
            int previous = 0;
            for (int seconds : {crossover(stage), (crossover(stage)+Stages[i].seconds)/2, Stages[i].seconds})
            {
                int wild{};
                for (int roll = 0; roll < 100; ++roll)
                    wild += reinforcements(run, seconds, roll) == Sect::Count;
                CHECK(wild > previous);
                CHECK(wild < 100);
                previous = wild;
            }
        }
    }
    CHECK(openings.size() == id(Formation::Count));
    CHECK(local.size() == id(Sect::Count));
    for (int fighter : officers) CHECK_FALSE(infantry.contains(fighter));
}

TEST_CASE("Named uniforms preserve roles and the late deck visits each distinct fighter once", "[swarm][encounters]")
{
    using KysChess::ChessRngStream;
    KysChess::ChessRunRandom random(774), mirror(774);
    auto data = swarmTestData();
    const auto first = data.roles.begin()->second;
    auto& alias = data.roles[810] = first;
    alias.ID = 810;
    auto& variant = data.roles[811] = first;
    variant.ID = 811;
    variant.Name = "同貌異招";
    variant.FighterID = 9999;
    std::set<int> expected;
    for (const auto& [_, actor] : data.roles) expected.insert(actor.FighterID);
    REQUIRE(expected.size() + 1 == data.roles.size());
    const Catalog content{KysChess::ChessGameContent(std::move(data))};
    REQUIRE(content.cast.size() == expected.size());
    Roster roster(content), second(content);
    for (int i = 0; i < id(Sect::Count); ++i)
    {
        const auto& units = content.garrisons[i];
        CHECK(roster.draw(Sect(i), Kind::Foot, random) == units.ranks[0]);
        CHECK(roster.draw(Sect(i), Kind::Guard, random) == units.guard);
        CHECK(roster.draw(Sect(i), Kind::Elite, random) == units.elite);
        CHECK(roster.draw(Sect(i), Kind::Keeper, random) == units.elite);
        CHECK(roster.draw(Sect(i), Kind::Champion, random) == units.champion);
    }
    CHECK(random.state() == mirror.state());
    for (int pass = 0; pass < 3; ++pass)
    {
        std::set<int> drawn;
        for (size_t i = 0; i < expected.size(); ++i)
        {
            const auto look = roster.draw(Sect::Count, Kind::Echo, random);
            CHECK(look == second.draw(Sect::Count, Kind::Foot, mirror));
            drawn.insert(look.fighter);
        }
        CHECK(drawn == expected);
    }
    const KysChess::ChessRunRandom untouched(774);
    for (auto stream : {ChessRngStream::Reward, ChessRngStream::Shop, ChessRngStream::MapSelection})
        CHECK(random.streamState(stream) == untouched.streamState(stream));
}

TEST_CASE("Court and gate patrols respect discovery, occupancy and one-time alerts", "[swarm][encounters][world][slow]")
{
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        const Expedition trip{.stage = Stage(i), .seed = 4242};
        const auto& region = Territories[i];
        World world(trip), twin(trip);
        const auto& scroll = world.scroll();
        CHECK_FALSE(world.outpost(scroll.position, 1));
        CHECK_FALSE(world.map().alerted);
        CHECK(world.map().sect == Sect::Count);
        CHECK(world.post().sect == Sect::Count);
        CHECK(world.shrine().sect == Sect::Count);
        REQUIRE(world.sites().size() == twin.sites().size());
        for (std::size_t j = 0; j < world.sites().size(); ++j)
        {
            const auto& site = world.sites()[j];
            CHECK(site.sect == twin.sites()[j].sect);
            if (site.sect == Sect::Count) continue;
            CHECK((site.sect == region.home || site.sect == region.sword || site.sect == region.bell));
            if (site.source == Source::Drum) CHECK(site.sect == region.home);
            if (site.source == Source::Sword) CHECK(site.sect == region.sword);
            if (site.source == Source::Bell) CHECK(site.sect == region.bell);
            if (site.source == Source::Forge || site.source == Source::Arsenal)
            {
                const auto court = std::ranges::min_element(world.sites(), {}, [&](const auto& other) {
                    return isChallenge(other.source) ? (site.position-other.position).norm() : 1e6f;
                });
                CHECK(site.sect == court->sect);
            }
        }
        for (auto source : {Source::Drum, Source::Sword, Source::Bell, Source::Arsenal})
        {
            const auto it = std::ranges::find(world.sites(), source, &Landmark::source);
            REQUIRE(it != world.sites().end());
            REQUIRE(world.outpost(it->position, 5) == &*it);
            const auto visitor = it->position + Pointf{380, 0};
            const auto gate = world.muster(*it, visitor);
            CHECK(lengthSquared(gate - visitor) > 380*380);
            CHECK_FALSE(world.wallAt(gate, 16));
            if (it->room >= 0)
            {
                const auto& hall = world.rooms()[it->room];
                CHECK(std::min((hall.door(-1)-gate).norm(), (hall.door(1)-gate).norm()) < 66);
            }
            int alerts{};
            for (auto remaining = world.sites().size(); const auto* site = world.alert(visitor); --remaining)
            {
                REQUIRE(remaining > 0);
                alerts += site == &*it;
            }
            CHECK(alerts == 1);
            CHECK(it->alerted);
            CHECK_FALSE(world.alert(visitor));
            CHECK(world.visit(it->position) == &*it);
            CHECK_FALSE(world.outpost(it->position, 5));
        }
    }
}

TEST_CASE("Even the widest patrol assembles in pairs outside the far gate", "[swarm][encounters][world][slow]")
{
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        TestGame game({.stage = Stage(i), .tier = Tier::Abyss, .seed = 71});
        auto& f = game.combat();
        const auto arsenal = std::ranges::find(f.world.sites(), Source::Arsenal, &Landmark::source);
        REQUIRE(arsenal != f.world.sites().end());
        REQUIRE(arsenal->room >= 0);
        const auto& hall = f.world.rooms()[arsenal->room];
        f.player.cooldown.fill(ticks(10));
        f.player.position = hall.center + direction(hall.door(1)-hall.center)*248;
        const auto across = direction(hall.door(-1) - hall.center);
        const auto muster = f.world.muster(*arsenal,f.player.position);
        int first{};
        for (int frame = 0; !arsenal->alerted && frame < ticks(1); ++frame)
        {
            first = f.crowd.enemies.back().serial;
            step(game);
        }
        REQUIRE(arsenal->alerted);
        int guards{};
        for (const auto& e : f.crowd.enemies)
        {
            if (e.serial <= first || !e.post.captain) continue;
            ++guards;
            CHECK(e.sect == arsenal->sect);
            CHECK(dot(e.position-muster,across) >= -5);
            CHECK(std::abs(dot(e.position-muster,perpendicular(across))) < 25);
            CHECK_FALSE(f.world.wallAt(e.position,e.radius));
        }
        CHECK(guards == 7);
    }
}

TEST_CASE("SWARM stations rotate with their captain and leave room for every rank", "[swarm][encounters]")
{
    for (int i = 0; i < id(Formation::Count); ++i)
    {
        const auto formation = Formation(i);
        CAPTURE(i);
        for (int j = 0; j < 13; ++j)
        {
            const auto slot = station(formation,j);
            const auto forward = direction({3,4});
            const auto offset = formationOffset(forward,slot);
            CHECK(std::abs(dot(offset,forward)+slot.y) < .001f);
            CHECK(std::abs(dot(offset,perpendicular(forward))-slot.x) < .001f);
            for (int k = 0; k < j; ++k)
                CHECK(lengthSquared(slot-station(formation,k)) >= 33*33);
        }
    }
}

TEST_CASE("Moving patrols keep their ranks and a fallen captain only stuns its own escorts", "[swarm][encounters][slow]")
{
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        TestGame game({.stage = Stage(i), .seed = 34});
        const auto& f = game.fight();
        const auto& crowd = f.crowd.enemies;
        const auto sect = Territories[i].home;
        REQUIRE(crowd.size() == 12);
        const auto officer = crowd.front().serial;
        REQUIRE(crowd.front().captain());
        const auto start = crowd.front().position;
        for (const auto& e : crowd)
        {
            REQUIRE(e.sect == sect);
            const Appearance look{e.unit->realRoleId, e.unit->headId, e.unit->fighterId};
            CHECK(std::ranges::contains(f.catalog.garrisons[id(sect)].ranks, look));
            e.unit->invincible = ticks(1);
        }
        for (int tick = 0; tick < 20; ++tick) step(game,{1,0});
        REQUIRE(crowd.front().serial == officer);
        CHECK((crowd.front().position-start).norm() > 10);
        const auto forward = direction(f.player.position-crowd.front().position);
        int active{};
        for (const auto& e : crowd)
        {
            if (e.post.captain != officer || e.captain()) continue;
            ++active;
            const auto goal = crowd.front().position + formationOffset(forward,e.post.offset);
            CHECK((goal-e.position).norm() < 62);
        }
        REQUIRE(active >= 3);
        auto* retired = crowd.front().unit;
        retired->vitals.hp = 0;
        step(game);
        CHECK_FALSE(retired->alive);
        int stunned{};
        for (const auto& e : crowd)
        {
            CHECK(e.post.captain != officer);
            if (!e.unit->status.has(KysChess::BattleStatusKind::Stun)) continue;
            CHECK(e.post.captain == 0);
            CHECK(e.serial <= 5);
            ++stunned;
        }
        CHECK(stunned == active);
    }
}

TEST_CASE("Stage elites lead their escorts and telegraph the attack shown by their profile", "[swarm][encounters][slow]")
{
    using KysChess::BattleStatusKind;
    for (int i = 0; i < id(Stage::Count); ++i)
    {
        CAPTURE(i);
        const auto sect = Territories[i].home;
        const auto& info = Sects[id(sect)];
        TestGame game({.stage = Stage(i), .seed = 314});
        auto& f = game.combat();
        f.player.cooldown.fill(ticks(30));
        f.frame = ticks(FirstElite)-1;
        step(game);
        REQUIRE(game.notice() == Notice::Elite);
        CHECK(game.announcedSect() == sect);
        auto& enemies = f.crowd.enemies;
        auto it = std::ranges::find(enemies, Kind::Elite, &Enemy::kind);
        REQUIRE(it != enemies.end());
        REQUIRE(it->captain());
        const auto serial = it->serial;
        CHECK(it->sect == sect);
        CHECK(it->unit->fighterId == f.catalog.garrisons[id(sect)].elite.fighter);
        CHECK(game.opponent(&*it).head == it->unit->headId);
        CHECK(game.opponent(&*it).hint == info.drill().eliteMove);
        CHECK(std::ranges::count_if(enemies,[&](const Enemy& e) {
            return e.post.captain == serial && e.sect == sect && e.kind == info.drill().escort;
        }) == 2);
        const bool armored = info.formation == Formation::Wall;
        CHECK((it->unit->shield > 0) == armored);
        it->position = {0,-235};
        it->cooldown = 0;
        step(game);
        REQUIRE(it->pattern == 1);
        const auto hazards = [&](BattleStatusKind effect) {
            return std::ranges::count_if(f.fields, [&](const Field& field) {
                return field.hostile && field.affliction == effect && field.life > 30;
            });
        };
        switch (info.formation)
        {
        case Formation::Serpent:
            CHECK(hazards(BattleStatusKind::Poison) == 3);
            CHECK(f.fields.front().life < f.fields.back().life);
            break;
        case Formation::Pincer:
            CHECK(hazards(BattleStatusKind::Bleed) == 4);
            CHECK(std::ranges::all_of(f.fields, [](const Field& field) {
                return std::abs(field.position.x) > field.radius + Player::Radius;
            }));
            break;
        case Formation::Wall:
            CHECK(hazards(BattleStatusKind::Count) == 3);
            CHECK(f.fields.front().life < f.fields.back().life);
            break;
        case Formation::Wedge:
            CHECK(hazards(BattleStatusKind::Count) == 2);
            REQUIRE(it->charges());
            CHECK(it->volleySpread() == 0);
            CHECK(it->winding > f.fields.front().life);
            break;
        case Formation::Cross:
        case Formation::Fan:
        {
            REQUIRE_FALSE(it->charges());
            REQUIRE(it->winding > 0);
            const int spread = it->volleySpread();
            const auto left = it->shotDirection(-spread);
            const auto right = it->shotDirection(spread);
            advanceWhile([&] { return it->winding; }, it->winding, [&] { step(game); });
            REQUIRE(f.missiles.size() == 2*spread+1);
            CHECK(lengthSquared(direction(f.missiles.front().velocity)-left) < .00001f);
            CHECK(lengthSquared(direction(f.missiles.back().velocity)-right) < .00001f);
            it->cooldown = 0;
            step(game);
            CHECK(it->pattern == 2);
            CHECK(it->charges() == (info.formation == Formation::Cross));
            break;
        }
        case Formation::Count: FAIL("Missing elite formation");
        }
    }
}

TEST_CASE("An occupied court sends its own soldiers and elite before the general reinforcements", "[swarm][encounters]")
{
    for (int i = 0; i < id(Tier::Count); ++i)
    {
        CAPTURE(i);
        const Expedition run{.stage = Stage::Snow, .tier = Tier(i), .seed = 314};
        const auto& territory = Territories[id(run.stage)];
        TestGame game(run);
        auto& f = game.combat();
        f.player.cooldown.fill(ticks(60));
        const auto post = std::ranges::find(f.world.sites(), Source::Sword, &Landmark::source);
        const auto& enemies = f.crowd.enemies;
        f.player.position = post->position + Pointf{0,365};
        const int first = enemies.back().serial;
        f.frame = 7;
        step(game);
        REQUIRE(post->alerted);
        const auto guard = std::ranges::find_if(enemies, [&](const Enemy& e) {
            return e.serial > first && e.sect == territory.sword;
        });
        REQUIRE(guard != enemies.end());
        CHECK(guard->captain());
        CHECK(lengthSquared(guard->position-f.world.muster(*post,f.player.position)) < 25);
        f.frame = ticks(FirstElite)-1;
        step(game);
        const auto officer = std::ranges::find(enemies, Kind::Elite, &Enemy::kind);
        REQUIRE(officer != enemies.end());
        CHECK(officer->sect == territory.sword);
        const auto next = game.opponent(nullptr);
        CHECK(next.head == f.catalog.garrisons[id(territory.home)].champion.head);
        f.frame = ticks(ChampionInterval)-1;
        step(game);
        REQUIRE(game.duel());
        CHECK(game.duel()->kind == Kind::Champion);
        CHECK(game.duel()->unit->headId == next.head);
        CHECK(game.duel()->sect == territory.home);
        CHECK(game.nextEncounter() == 2 * ChampionInterval);
    }
}

TEST_CASE("The encounter bar follows the active fight when several officers overlap", "[swarm][encounters]")
{
    TestGame game({.seed = 314});
    auto& f = game.combat();
    f.player.cooldown.fill(ticks(50));
    f.player.unit->invincible = ticks(50);
    f.frame = ticks(FirstElite)-1;
    step(game);
    REQUIRE_FALSE(game.duel());
    const auto it = std::ranges::find(f.crowd.enemies, Kind::Elite, &Enemy::kind);
    REQUIRE(it != f.crowd.enemies.end());
    it->position = {0,-235};
    it->cooldown = 0;
    step(game);
    REQUIRE(game.duel() == &*it);
    const auto scroll = f.world.scroll().position;
    f.player.position = scroll;
    it->position = scroll + Pointf{0,-110};
    step(game);
    REQUIRE(game.duel());
    CHECK(game.duel()->kind == Kind::Keeper);
    f.frame = ticks(ChampionInterval)-1;
    step(game);
    REQUIRE(game.duel());
    CHECK(game.duel()->kind == Kind::Champion);
    f.frame = ticks(float(game.bossTime()))-1;
    step(game);
    REQUIRE(game.duel());
    CHECK(game.duel()->kind == Kind::Boss);
    CHECK(battlePlaylist(f.expedition).back().second == f.record.seconds);
    CHECK(game.opponent(game.duel()).head == f.catalog.bosses[id(f.expedition.stage)].head);
}

TEST_CASE("SWARM timed attacks and the full cast stay deterministic at the world boundary", "[swarm][encounters][slow][stress]")
{
    const Expedition trip{.stage = Stage::Peach, .tier = Tier::Abyss, .seed = 123};
    TestGame a(trip), b(trip);
    for (auto* game : {&a,&b})
    {
        auto& f = const_cast<Combat&>(game->fight());
        const auto extent = float(f.world.extent());
        f.player.position = {extent-15, -extent+15};
        f.player.cooldown.fill(ticks(100));
        f.player.unit->invincible = ticks(100);
        f.frame = ticks(7)-1;
        step(*game);
        for (const auto& e : f.crowd.enemies)
        {
            CHECK(std::abs(e.position.x)+e.radius <= extent);
            CHECK(std::abs(e.position.y)+e.radius <= extent);
            CHECK(lengthSquared(e.position-f.player.position) > 340*340);
            if (e.serial <= 12) CHECK(lengthSquared(e.previous-e.position) == 0);
        }
        f.frame = ticks(float(crossover(trip.stage)))-1;
        step(*game);
        REQUIRE(game->notice() == Notice::Crossover);
        for (int n = 0; n < ticks(5); ++n) step(*game);
        CHECK(std::ranges::any_of(f.crowd.enemies, [](const Enemy& e) { return e.sect == Sect::Count; }));
    }
    REQUIRE(a.fight().crowd.enemies.size() == b.fight().crowd.enemies.size());
    CHECK(a.fight().random.state() == b.fight().random.state());
    for (std::size_t i = 0; i < a.fight().crowd.enemies.size(); ++i)
    {
        const auto& left = a.fight().crowd.enemies[i];
        const auto& right = b.fight().crowd.enemies[i];
        CHECK(left.unit->fighterId == right.unit->fighterId);
        CHECK(left.unit->headId == right.unit->headId);
        CHECK(left.sect == right.sect);
        CHECK(lengthSquared(left.position-right.position) == 0);
    }
}

TEST_CASE("A saturated SWARM leaves room for every officer, the manuscript keeper and the trial", "[swarm][encounters][slow][stress]")
{
    const Expedition run{.stage = Stage::Palace, .tier = Tier::Abyss, .seed = 314};
    TestGame game(run);
    auto& f = game.combat();
    f.player.cooldown.fill(ticks(500));
    f.player.unit->invincible = ticks(500);
    const auto& enemies = f.crowd.enemies;
    int champions{}, elites{};
    for (int t = ChampionInterval; t <= game.bossTime()-ChampionCutoff; t += ChampionInterval) ++champions;
    for (int t = FirstElite; t < game.bossTime(); t += eliteInterval(run.tier)) ++elites;
    const int ordinary = Crowd::Capacity - champions - elites - 1 - 1 - 3;
    for (int i = int(enemies.size()); i < ordinary; ++i)
        f.spawn({.position = {float(40*(i%40-20)),float(40*(i/40-20))}, .serial = 10000+i, .radius = 11}, 100);
    f.frame = ticks(7)-1;
    step(game);
    CHECK(enemies.size() == ordinary);
    f.player.position = f.world.scroll().position;
    step(game);
    REQUIRE(std::ranges::count(enemies, Kind::Keeper, &Enemy::kind) == 1);
    const auto sword = std::ranges::find(f.world.sites(), Source::Sword, &Landmark::source);
    f.player.position = sword->position;
    step(game);
    REQUIRE(game.offer());
    game.choose(0);
    REQUIRE(game.trial().remaining > 0);
    // Visit every officer deadline, including simultaneous arrivals.
    for (int second = FirstElite; second <= game.bossTime(); ++second)
    {
        const bool elite = (second - FirstElite) % eliteInterval(run.tier) == 0;
        const bool champion = second % ChampionInterval == 0 && second <= game.bossTime() - ChampionCutoff;
        if (!elite && !champion && second != game.bossTime()) continue;
        f.frame = ticks(float(second))-1;
        step(game);
    }
    CHECK(enemies.size() == Crowd::Capacity);
    CHECK(std::ranges::count(enemies, Kind::Duelist, &Enemy::kind) == 3);
    CHECK(std::ranges::count(enemies, Kind::Elite, &Enemy::kind) == elites);
    CHECK(std::ranges::count(enemies, Kind::Champion, &Enemy::kind) == champions);
    REQUIRE(game.duel());
    CHECK(game.duel()->kind == Kind::Boss);
}

TEST_CASE("Losing the sword court retires all three contact records without paying out kills", "[swarm][encounters]")
{
    TestGame game({.seed = 314});
    auto& f = game.combat();
    f.player.cooldown.fill(ticks(50));
    f.player.unit->invincible = ticks(50);
    const auto sword = std::ranges::find(f.world.sites(), Source::Sword, &Landmark::source);
    f.player.position = sword->position;
    step(game);
    REQUIRE(game.offer());
    game.choose(0);
    std::set<int> records;
    for (const auto& e : f.crowd.enemies)
        if (e.kind == Kind::Duelist)
        {
            records.insert(e.unit->id);
            CHECK(e.sect == sword->sect);
        }
    REQUIRE(records.size() == 3);
    game.activeTrial().remaining = 1;
    step(game);
    CHECK(game.notice() == Notice::TrialLost);
    CHECK(f.record.trials == 0);
    CHECK(f.record.kills == 0);
    CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Duelist, &Enemy::kind));
    for (int i = 0; i < 3; ++i) CHECK(records.erase(f.battle.enter(1,100).id) == 1);
}
