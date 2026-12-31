#include "SwarmTestFixture.h"
#include "battle/BattleWaveGeometry.h"

#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <ranges>
#include <set>

using namespace KysChess::Swarm;

namespace
{
Combat& setup(TestGame& game)
{
    auto& fight = game.combat();
    fight.player.unit->invincible = ticks(60);
    for (const auto& e : fight.crowd.enemies) fight.battle.retire(*e.unit);
    fight.crowd.enemies.clear();
    return fight;
}

const Landmark& firstSite(const Combat& f, Source source)
{
    const auto it = std::ranges::find(f.world.sites(), source, &Landmark::source);
    REQUIRE(it != f.world.sites().end());
    return *it;
}

void enter(TestGame& game, Source source)
{
    auto& f = setup(game);
    const auto& site = firstSite(f, source);
    REQUIRE_FALSE(site.visited);
    REQUIRE_FALSE(game.offer());
    if (site.room == -1)
    {
        f.player.position = site.position;
        game.tick({});
    }
    else
    {
        // Start outside the entrance and walk in using the normal wall collision and pickup radii.
        const auto& room = f.world.rooms()[site.room];
        f.player.position = room.door(-1) + direction(room.door(-1)-room.center)*74;
        for (int i = 0; i < ticks(2) && !site.visited; ++i)
        {
            // A completed trial can pull in enough jade to level up en route.
            if (game.offer()) game.choose(0);
            else game.tick({site.position-f.player.position});
        }
    }
    CAPTURE(source, f.player.position.x, f.player.position.y, site.position.x, site.position.y);
    REQUIRE(site.visited);
}

void followTrial(TestGame& game, Source source)
{
    enter(game, source);
    REQUIRE(game.offer());
    game.choose(0);
    auto& f = game.combat();
    for (int t = 0; t < Trial::Duration && game.trial().remaining; ++t)
    {
        REQUIRE(game.trial().destination());
        f.player.position = *game.trial().destination();
        nextStep(game);
    }
    REQUIRE(game.trial().progress == game.trial().goal());
    choosePending(game);
}

void equipSet(Legacy& legacy, Suit suit, int rank = 1)
{
    for (int i = 0; i < id(Slot::Count); ++i)
    {
        const auto gear = pieceOf(suit, Slot(i));
        legacy.ranks[id(gear)] = rank;
        REQUIRE(legacy.equip(gear));
    }
}

struct SaveFile
{
    std::filesystem::path path = std::filesystem::path("tmp") /
        std::format("swarm-journey-{}.json", std::chrono::steady_clock::now().time_since_epoch().count());
    ~SaveFile() { std::error_code error; std::filesystem::remove(path, error); }
    std::string contents() const
    {
        std::ifstream input(path);
        return {std::istreambuf_iterator<char>(input), {}};
    }
};
}

TEST_CASE("A survey takes both clues in one painting and leads to the next journey", "[swarm][journey]")
{
    for (auto first : {Source::Stele, Source::Spring})
    {
        CAPTURE(first);
        TestGame game({.seed = 124});
        auto& f = setup(game);
        REQUIRE(f.expedition.legacy.nextArtifact() == Artifact::Map);
        CHECK(f.world.surveyTarget().source == Source::Stele);
        CHECK(game.progress(Quest::Travel) == 0);
        const auto tryDesk = [&] {
            f.player.position = f.world.map().position;
            nextStep(game);
            CHECK_FALSE(f.world.map().visited);
            CHECK_FALSE(game.owns(Artifact::Map));
        };
        tryDesk();
        enter(game, first);
        REQUIRE(game.offer());
        game.choose(0);
        CHECK(game.notice() == Notice::ArtifactClue);
        const auto second = first == Source::Stele ? Source::Spring : Source::Stele;
        CHECK(f.world.surveyTarget().source == second);
        tryDesk();
        CHECK(f.record.sites == 1);
        enter(game, second);
        REQUIRE(game.offer());
        game.choose(0);
        CHECK(&f.world.surveyTarget() == &f.world.map());
        enter(game, Source::Map);
        REQUIRE(game.owns(Artifact::Map));
        const auto discovery = f.player.cues.primary(f.frame);
        REQUIRE(discovery);
        CHECK(discovery->clip == BattleCommonVfx::CuePositive);
        CHECK(game.progress(Quest::Travel) == 1);
        CHECK(game.notice() == Notice::Map);
        CHECK_FALSE(f.world.visit(f.world.map().position));
        f.build.take({Gift::Gear, id(Gear::Silk), GearMax});
        f.player.position = f.world.post().position;
        nextStep(game);
        CHECK_FALSE(f.world.post().visited);
        CHECK_FALSE(game.owns(Artifact::Seal));
        Profile profile;
        const auto reward = profile.settle(f.expedition, Outcome::Retreat, f.record);
        CHECK(reward.journey.advanced[id(Quest::Travel)]);
        CHECK(profile.legacy.nextArtifact() == Artifact::Seal);
    }
}

TEST_CASE("Repeating a pool or splitting survey clues across runs leaves the desk dormant", "[swarm][journey]")
{
    TestGame game({.seed = 124});
    auto& f = setup(game);
    enter(game, Source::Spring);
    REQUIRE(game.offer());
    game.choose(0);
    const auto other = std::ranges::find_if(f.world.sites(), [](const Landmark& site) {
        return site.source == Source::Spring && !site.visited;
    });
    REQUIRE(other != f.world.sites().end());
    f.player.position = other->position;
    nextStep(game);
    CHECK(f.world.springsVisited() == 2);
    CHECK_FALSE(game.offer());
    CHECK_FALSE(f.world.marked(f.world.map(), false));
    Profile profile;
    game.retreat();
    profile.settle(f.expedition, game.outcome(), f.record);
    TestGame retry({.seed = 124, .legacy = profile.legacy});
    enter(retry, Source::Stele);
    const auto& world = retry.fight().world;
    CHECK(world.surveyTarget().source == Source::Spring);
    CHECK_FALSE(world.marked(world.map(), false));
}

TEST_CASE("A tempered coat opens the courier and survives defeat, reload and a change of hero", "[swarm][journey]")
{
    Profile p;
    p.legacy.artifacts = 1 << id(Artifact::Map);
    TestGame game({.seed = 124, .legacy = p.legacy});
    auto& f = setup(game);
    enter(game, Source::Arsenal);
    REQUIRE(game.offer());
    const auto before = *game.offer();
    REQUIRE(game.reroll());
    REQUIRE(game.offer());
    for (int i = 0; i < id(Slot::Count); ++i)
    {
        const auto card = game.offer()->cards[i];
        CHECK(card.gift == Gift::Gear);
        CHECK(card.ranks == 1);
        CHECK(slotOf(Gear(card.key)) == Slot(i));
        CHECK(card != before.cards[i]);
    }
    game.choose(id(Slot::Coat));
    auto piece = f.build.worn(Slot::Coat);
    REQUIRE(piece);
    CHECK(game.progress(Quest::Forge) == 1);
    CHECK_FALSE(game.ship(Slot::Coat));
    f.player.position = f.world.post().position;
    nextStep(game);
    CHECK_FALSE(f.world.post().visited);
    CHECK(game.deliveries() == 0);
    enter(game, Source::Forge);
    REQUIRE(game.offer());
    CHECK_FALSE(game.ship(Slot::Coat));
    REQUIRE(game.offer()->cards[0] == Choice{Gift::Temper, id(piece.gear), 2});
    game.choose(0);
    piece = f.build.worn(Slot::Coat);
    CHECK(piece.rank == 2);
    const auto gear = piece.gear;
    enter(game, Source::Courier);
    CHECK(game.owns(Artifact::Seal));
    CHECK(game.deliveries() == 1);
    CHECK_FALSE(game.canShip(Slot::Charm));
    f.player.unit->vitals.hp = 1;
    REQUIRE(game.ship(Slot::Coat));
    CHECK(f.player.unit->vitals.hp == 1);
    CHECK_FALSE(f.build.worn(Slot::Coat));
    CHECK(f.build.value(gear) == 0);
    CHECK(game.deliveries() == 0);
    CHECK_FALSE(game.ship(Slot::Coat));
    CHECK(f.record.finds.shipments() == 1);
    CHECK(f.expedition.legacy.ranks[id(gear)] == 0);
    f.player.unit->invincible = 0;
    f.hazard(f.player.position, 100, 1, 50);
    game.tick({});
    REQUIRE(game.outcome() == Outcome::Defeat);

    const auto reward = p.settle(f.expedition, game.outcome(), f.record);
    CHECK(reward.journey.returned[id(gear)] == 2);
    CHECK(reward.journey.advanced[id(Quest::Travel)]);
    CHECK(reward.journey.advanced[id(Quest::Forge)]);
    CHECK(p.legacy.collected() == 1);
    CHECK(p.legacy.nextArtifact() == Artifact::Compass);
    CHECK_FALSE(p.legacy.equipped(Slot::Coat));
    REQUIRE(p.legacy.equip(gear));
    SaveFile save;
    REQUIRE(saveProfile(save.path, p));
    auto loaded = loadProfile(save.path);
    REQUIRE(loaded);
    REQUIRE(loaded->legacy.equipped(Slot::Coat) == piece);
    TestGame next({.hero = Hero::Swordsman, .seed = 124, .legacy = loaded->legacy});
    const auto& retry = next.fight();
    CHECK(next.owns(Artifact::Map));
    CHECK(retry.world.map().visited);
    CHECK(next.owns(Artifact::Seal));
    CHECK(next.deliveries() == 1);
    CHECK(retry.build.worn(Slot::Coat) == piece);
    CHECK_FALSE(next.ship(Slot::Coat));
    CHECK(retry.build.value(gear) == Equipment[id(gear)].value(2));
    REQUIRE(f.world.sites().size() == retry.world.sites().size());
    for (int i = 0; i < int(f.world.sites().size()); ++i)
    {
        const auto& a = f.world.sites()[i];
        const auto& b = retry.world.sites()[i];
        CHECK(lengthSquared(a.position-b.position) == 0);
        CHECK(a.variation == b.variation);
        CHECK(a.source == b.source);
    }
    enter(next, Source::Courier);
    CHECK(next.deliveries() == 2);
    CHECK(next.notice() == Notice::Stamp);
    enter(next, Source::Forge);
    REQUIRE(next.offer());
    next.choose(0);
    REQUIRE(next.ship(Slot::Coat));
    CHECK(next.deliveries() == 1);
    enter(next, Source::Arsenal);
    REQUIRE(next.offer());
    next.choose(id(Slot::Weapon));
    REQUIRE(next.ship(Slot::Weapon));
    CHECK(next.deliveries() == 0);
    next.retreat();
    const auto gain = loaded->settle(retry.expedition, next.outcome(), retry.record);
    CHECK(gain.journey.returned[id(gear)] == GearMax);
    CHECK(loaded->legacy.stories[id(Quest::Forge)].step == 2);
    CHECK(loaded->legacy.equipped(Slot::Coat).rank == GearMax);
    CHECK(loaded->legacy.collected() == 2);
    CHECK_FALSE(loaded->legacy.equip(Gear::Flute));
    CHECK(loaded->legacy.equip(gear));
    CHECK_FALSE(loaded->legacy.equipped(Slot::Coat));
}

TEST_CASE("The compass listens for both drum and bell after the courier is unlocked", "[swarm][journey][slow]")
{
    for (const auto first : {Source::Drum, Source::Bell})
    {
        CAPTURE(first);
        Profile profile;
        profile.legacy.artifacts = (1 << id(Artifact::Map)) | (1 << id(Artifact::Seal));
        TestGame game({.seed = 124, .legacy = profile.legacy});
        auto& f = setup(game);
        followTrial(game, first);
        CHECK_FALSE(game.owns(Artifact::Compass));
        CHECK(game.notice() == Notice::ArtifactClue);
        followTrial(game, first == Source::Drum ? Source::Bell : Source::Drum);
        REQUIRE(game.owns(Artifact::Compass));
        CHECK(game.notice() == Notice::Compass);
        const auto reward = profile.settle(f.expedition, Outcome::Defeat, f.record);
        CHECK(reward.journey.artifacts == 1 << id(Artifact::Compass));
        CHECK(profile.legacy.nextArtifact() == Artifact::Count);
    }
}

TEST_CASE("Swarm equipment has a real opportunity cost and victory saves the best remaining upgrade", "[swarm][journey]")
{
    Legacy legacy;
    legacy.artifacts = 1 << id(Artifact::Seal);
    equipSet(legacy, Suit::Iron, 2);
    TestGame game({.tier = Tier::Veteran, .seed = 124, .legacy = legacy});
    auto& f = setup(game);
    CHECK(f.record.finds.largestSet == 3);
    CHECK(f.player.unit->vitals.hp == 143);
    CHECK_FALSE(game.ship(Slot::Coat));
    SECTION("Skipping a choice preserves the equipped set")
    {
        enter(game, Source::Arsenal);
        REQUIRE(game.offer());
        for (const auto card : game.offer()->cards)
        {
            CHECK(card.ranks == 2);
            CHECK(suitOf(Gear(card.key)) != Suit::Iron);
        }
        REQUIRE(game.passEquipment());
        CHECK_FALSE(game.passEquipment());
        CHECK(f.record.treasure == 8);
        CHECK(f.build.largestSet() == 3);
        CHECK(f.record.finds.acquired == 0);
    }
    SECTION("A late arsenal offers top grade and an injured hero can give away a vitality upgrade")
    {
        f.frame = ticks(90);
        enter(game, Source::Arsenal);
        REQUIRE(game.offer());
        for (const auto card : game.offer()->cards) CHECK(card.ranks == GearMax);
        game.choose(0);
        f.build.take({Gift::Temper, id(Gear::Crocodile), 3});
        f.player.unit->vitals.hp = 2;
        REQUIRE(game.ship(Slot::Coat));
        CHECK(f.player.unit->vitals.hp == 2);
        CHECK(f.build.stats().life == 110);
        CHECK(f.build.stats().protection == 0);
        CHECK(legacy.equipped(Slot::Coat) == Piece{Gear::Crocodile, 2});
    }
    SECTION("A victory and a retreat bank different items")
    {
        f.build.take({Gift::Gear, id(Gear::Rainbow), 1});
        f.build.take({Gift::Gear, id(Gear::Mercy), 2});
        f.build.take({Gift::Gear, id(Gear::Ring), 3});
        REQUIRE(game.ship(Slot::Charm));
        f.frame = ticks(float(game.bossTime())) - 1;
        game.tick({});
        REQUIRE(game.duel());
        REQUIRE(game.duel()->kind == Kind::Boss);
        game.duel()->unit->vitals.hp = 0;
        nextStep(game);
        REQUIRE(game.outcome() == Outcome::Victory);
        CHECK(f.record.finds.trophy == Piece{Gear::Mercy, 2});
        Profile win{.legacy = legacy}, loss{.legacy = legacy};
        win.settle(f.expedition, game.outcome(), f.record);
        loss.settle(f.expedition, Outcome::Retreat, f.record);
        CHECK(win.legacy.ranks[id(Gear::Mercy)] == 2);
        CHECK(win.legacy.ranks[id(Gear::Rainbow)] == 0);
        CHECK(loss.legacy.ranks[id(Gear::Mercy)] == 0);
        CHECK(win.legacy.ranks[id(Gear::Ring)] == 3);
        CHECK(loss.legacy.ranks[id(Gear::Ring)] == 3);
        CHECK(win.legacy.equipped(Slot::Coat) == Piece{Gear::Crocodile, 2});
        CHECK(win.legacy.valid());
    }
}

TEST_CASE("Surplus Swarm jade waits through the opening and between decisions", "[swarm][pacing]")
{
    TestGame game({.seed = 8});
    auto& f = setup(game);
    f.player.xp = 500;
    for (int i = 0; i < 5; ++i)
    {
        const int wait = i == 0 ? 15 : i < 4 ? 12 : 8;
        CAPTURE(i, f.frame);
        CHECK(game.levelWait() == ticks(float(wait)));
        // Jump near the deadline so combat drops cannot affect the test.
        f.frame += game.levelWait()-2;
        game.tick({});
        CHECK_FALSE(game.offer());
        const float expected = f.player.xp - game.experienceNeeded();
        game.tick({});
        REQUIRE(game.offer());
        CHECK(game.offer()->source == Source::Level);
        CHECK(f.player.level == i+2);
        CHECK(f.player.xp == expected);
        choosePending(game);
        CHECK(f.player.level == i+2);
    }
    f.drop(f.player.position, Loot::Chest, 2);
    game.tick({});
    CHECK_FALSE(game.offer());
    f.frame += ticks(5)-2;
    game.tick({});
    REQUIRE(game.offer());
    CHECK(game.offer()->source == Source::Chest);
    game.choose(0);
    CHECK_FALSE(game.offer());
}

TEST_CASE("A Swarm forge crossing rank three queues one form choice before the next level", "[swarm][journey]")
{
    for (bool secret : {false, true})
    {
        CAPTURE(secret);
        Legacy legacy;
        if (secret) legacy.secrets = 1 << id(Stage::Bamboo);
        TestGame game({.seed = 8, .legacy = legacy});
        auto& f = setup(game);
        f.build.take({Gift::Technique, id(Art::Fist)});
        enter(game, Source::Forge);
        REQUIRE(game.offer());
        REQUIRE(game.offer()->cards[0] == Choice{Gift::Technique, id(Art::Fist), 2});
        f.player.xp = float(game.experienceNeeded());
        game.choose(0);
        REQUIRE(game.offer());
        CHECK(f.player.level == 1);
        CHECK(f.build.rank(Art::Fist) == 4);
        CHECK(game.offer()->count == (secret ? 3 : 2));
        CHECK_FALSE(game.reroll());
        CHECK_FALSE(game.passEquipment());
        CHECK(game.offer()->cards[0].gift == Gift::Form);
        game.choose(game.offer()->count - 1);
        CHECK(f.build.form(Art::Fist) == (secret ? Form::Hidden : Form::Second));
        CHECK(f.record.finds.forms == 1);
        CHECK_FALSE(game.offer());
        for (int i = game.levelWait(); i > 0; --i) game.tick({});
        CHECK(f.player.level == 2);
        REQUIRE(game.offer());
        CHECK(game.offer()->cards[0].gift != Gift::Form);
        CHECK(game.progress(Quest::Study) == 1);
        game.choose(0);
        CHECK(f.record.finds.forms == 1);
        CHECK_FALSE(game.offer());
    }
}

TEST_CASE("Swarm trait levels and rerolls respect learned stories", "[swarm][journey]")
{
    TestGame game({.seed = 124});
    auto& f = setup(game);
    for (int row = 0; row < int(TraitLevels.size()); ++row)
    {
        f.player.level = TraitLevels[row]-1;
        f.frame += game.levelWait();
        f.player.xp = float(game.experienceNeeded());
        game.tick({});
        REQUIRE(game.offer());
        CHECK(f.player.level == TraitLevels[row]);
        CHECK_FALSE(game.reroll());
        std::set<int> choices;
        for (auto card : game.offer()->cards)
        {
            REQUIRE(card.gift == Gift::Trait);
            CHECK(card.key / TraitPool == row);
            CHECK(card.key % TraitPool < 3);
            choices.insert(card.key);
        }
        CHECK(choices.size() == 3);
        const auto chosen = Trait(game.offer()->cards[0].key);
        game.choose(0);
        CHECK(f.build.trait(row) == chosen);
        CHECK(f.build.has(chosen));
        CHECK_FALSE(game.offer());
    }

    Legacy legacy;
    legacy.stories.fill({Chapters, 0});
    legacy.tracked = -1;
    REQUIRE(legacy.valid());
    KysChess::ChessRunRandom rng(17);
    Build build(Hero::Wanderer, {}, Stage::Count, legacy);
    for (int row = 0; row < int(TraitLevels.size()); ++row)
    {
        auto offer = build.traitChoice(rng, row);
        std::set<int> all;
        for (auto card : offer.cards) all.insert(card.key);
        REQUIRE(build.canReroll(offer));
        build.reroll(rng, offer);
        CHECK_FALSE(all.contains(offer.cards[0].key));
        CHECK_FALSE(all.contains(offer.cards[1].key));
        for (auto card : offer.cards) all.insert(card.key);
        CHECK(all.size() == TraitPool);
    }
}

TEST_CASE("Every named form remains useful with its matching mastery", "[swarm][journey][combat][slow]")
{
    std::set<std::string_view> names;
    for (int i = 0; i < id(Art::Count); ++i)
        for (auto path : {Form::First, Form::Second, Form::Hidden})
        {
            CAPTURE(i, path);
            const auto art = Art(i);
            CHECK(names.insert(formInfo(art, path).name).second);
            checkArtDamage(art, path);
        }
}

TEST_CASE("SWARM contact-based techniques count once toward Scholar bonuses and achievements", "[swarm][forms][journey]")
{
    for (auto path : {Form::First, Form::Second, Form::Hidden})
    {
        CAPTURE(path);
        Techniques links;
        links.skills.push_back({.name = "試霜", .art = Art::Frost});
        TestCombat f({.hero = Hero::Scholar}, {}, testCatalog(), std::move(links));
        f.build.take({Gift::Technique, id(Art::Frost), ArtMax});
        f.build.take({Gift::Form, id(Art::Frost), id(path)});
        f.build.take({Gift::Technique, id(Art::Meridians), FormRank});
        f.refreshBuild();
        REQUIRE(f.build.activeLinks() == 1);
        const auto power = f.build.stats().power;

        f.build.take({Gift::Form, id(Art::Meridians), id(Form::First)});
        f.refreshBuild();
        CHECK(f.build.activeLinks() == 2);
        CHECK(f.build.stats().power > power);
        f.build.take({Gift::Inner, id(Arts[id(Art::Frost)].pair)});
        f.refreshBuild();
        f.refreshBuild();
        CHECK(f.build.activeLinks() == 3);
        CHECK(f.record.activeLinks == 3);

        f.build.take({Gift::Technique, id(Art::Venom), ArtMax});
        f.build.take({Gift::Form, id(Art::Venom), id(path)});
        f.build.take({Gift::Inner, id(Arts[id(Art::Venom)].pair)});
        f.refreshBuild();
        Profile profile;
        const auto reward = profile.settle(f.expedition, Outcome::Victory, f.record);
        CHECK(reward.achieved[id(Feat::HeroScholarLinks)]);
        CHECK(reward.achieved[id(Feat::SecretSwimmingFish)]);
        CHECK(reward.achieved[id(Feat::BuildVenomFrost)]);
    }
}

TEST_CASE("SWARM forms keep their own mastery and function before it unlocks", "[swarm][combat][forms]")
{
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const auto art = Art(i);
        std::set<std::string_view> rewards;
        for (auto path : {Form::First, Form::Second, Form::Hidden})
        {
            CAPTURE(art, path);
            REQUIRE(rewards.insert(masteryEffect(art, path)).second);
            TestCombat f;
            f.build.take({Gift::Technique, i, FormRank - f.build.rank(art)});
            f.build.take({Gift::Form, i, id(path)});
            f.refreshBuild();
            for (int j = 0; j < 10; ++j) f.crowd.enemies.push_back(testTarget(f, j + 1, polar(j * .6f) * 100));
            if (art != Art::Fist) f.player.cooldown[id(Art::Fist)] = ticks(15);
            const auto play = [&] {
                const int damage = f.player.damage[i];
                for (int step = 0; step < ticks(5); ++step)
                {
                    ++f.frame;
                    f.beginStep();
                    f.player.previous = f.player.position;
                    f.player.position = step < 120 ? Pointf{} : polar(step * .055f) * 60;
                    f.crowd.index(f.player.position);
                    if (step == 60) f.guard();
                    if (f.player.guard) --f.player.guard;
                    if (step == 90) f.dash();
                    f.player.landed = f.player.dash && --f.player.dash == 0;
                    if (step == 150)
                    {
                        f.player.held = Counter::Mirror;
                        f.returnMove();
                    }
                    f.advance();
                }
                CHECK(f.player.damage[i] > damage);
            };
            CHECK_FALSE(f.build.evolved(art));
            play();
            f.build.take({Gift::Technique, i, ArtMax - FormRank});
            f.build.take({Gift::Inner, id(Arts[i].pair)});
            f.refreshBuild();
            CHECK(f.build.evolved(art));
            CHECK(f.build.form(art) == path);
            play();
        }
    }
}

TEST_CASE("SWARM form payoffs depend on timing and resources", "[swarm][forms][combat]")
{
    TestCombat f;
    auto& enemies = f.crowd.enemies;
    auto& hero = *f.player.unit;
    const auto learn = [&](Art art, Form path, bool master = true) {
        const auto i = id(art);
        f.build.take({Gift::Technique, i, ArtMax - f.build.rank(art)});
        f.build.take({Gift::Form, i, id(path)});
        if (master) f.build.take({Gift::Inner, id(Arts[i].pair)});
        if (art != Art::Fist) f.player.cooldown[id(Art::Fist)] = ticks(10);
        f.refreshBuild();
        enemies.push_back(testTarget(f, 1, {80, 0}));
        f.crowd.index({});
    };
    const auto cast = [&](Art art) {
        f.player.cooldown[id(art)] = 0;
        ++f.frame;
        f.advance();
    };
    SECTION("The third punch spends shield and mastery refunds a successful crowd hit")
    {
        learn(Art::Fist, Form::Second, false);
        hero.shield = 20;
        for (int i = 0; i < 3; ++i) cast(Art::Fist);
        CHECK(hero.shield == 10);
        f.build.take({Gift::Inner, id(InnerSkill::Force)});
        enemies.push_back(testTarget(f, 2, {0, 80}));
        enemies.push_back(testTarget(f, 3, {-80, 0}));
        f.crowd.index({});
        for (int i = 0; i < 3; ++i) cast(Art::Fist);
        CHECK(hero.shield == 10);
    }
    SECTION("A mobile poison cloud never appears on a mastered stationary pool")
    {
        learn(Art::Venom, Form::First);
        for (int i = 0; i < 4; ++i) cast(Art::Venom);
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields.front().effect == GroundEffect::PoisonPool);
        CHECK_FALSE(f.fields.front().follows);
        CHECK(f.fields.front().position.x == 80);
        enemies[0].position = {430, 0};
        f.crowd.index({});
        cast(Art::Venom);
        CHECK(f.fields.front().position.x == 430);
    }
    SECTION("A parasite feeds on direct hits and bites a solitary host every third hit")
    {
        learn(Art::Venom, Form::Hidden);
        for (int i = 0; i < 2; ++i) cast(Art::Venom);
        CHECK(f.hostSerial() == 1);
        CHECK(f.formMeter(Art::Venom) == "2/3");
        cast(Art::Venom);
        CHECK(f.formMeter(Art::Venom) == "0/3");
        CHECK(f.fields.empty());
        CHECK(std::ranges::any_of(f.effects, [](const auto& fx) { return fx.kind == Visual::Ring; }));
    }
    SECTION("A fallen host passes stored hits to the closest elite even after roster compaction")
    {
        learn(Art::Venom, Form::Hidden);
        cast(Art::Venom);
        cast(Art::Venom);
        auto& old = *enemies.front().unit;
        f.battle.retire(old);
        enemies.clear();
        enemies.push_back(testTarget(f, 2, {60, 0}));
        enemies.push_back(testTarget(f, 3, {-60, 0}));
        enemies.push_back(testTarget(f, 4, {130, 0}));
        enemies[1].kind = enemies[2].kind = Kind::Elite;
        f.crowd.index({});
        ++f.frame;
        f.advance();
        CHECK(f.hostSerial() == 4);
        CHECK(f.formMeter(Art::Venom) == "2/3");
        const int hp = enemies[0].unit->vitals.hp;
        cast(Art::Venom);
        CHECK(f.formMeter(Art::Venom) == "0/3");
        CHECK(enemies[0].unit->vitals.hp < hp);
    }
    SECTION("Guard empties the lotus in one volley")
    {
        learn(Art::Flames, Form::Hidden);
        cast(Art::Flames);
        cast(Art::Flames);
        CHECK(f.fireLayers() == 2);
        CHECK(f.missiles.empty());
        f.guard();
        CHECK(f.fireLayers() == 0);
        CHECK(f.missiles.size() == 12);
    }
    SECTION("A blood oath caps healing and a temporary shield expires even without being hit")
    {
        learn(Art::Blood, Form::First, false);
        hero.vitals.hp = 55;
        for (int i = 0; i < 7; ++i) cast(Art::Blood);
        CHECK(hero.vitals.hp == 44);
        f.restore(80);
        CHECK(hero.vitals.hp == 49);
        CHECK(hero.shield == 27);
        f.frame += ticks(3);
        f.player.cooldown[id(Art::Blood)] = 30;
        f.advance();
        CHECK(hero.shield == 0);
    }
    SECTION("Overhealing stores a finisher until an injured target is in front")
    {
        learn(Art::Blood, Form::Second);
        f.restore(40);
        cast(Art::Blood);
        CHECK(f.formMeter(Art::Blood) == "40");
        enemies[0].unit->vitals.hp = 3000;
        cast(Art::Blood);
        CHECK(f.formMeter(Art::Blood) == "0");
    }
    SECTION("A returning finger does no damage while travelling outward")
    {
        learn(Art::Meridians, Form::Hidden);
        f.manualAim = {1, 0};
        cast(Art::Meridians);
        f.player.cooldown[id(Art::Meridians)] = ticks(4);
        for (int j = 0; j < 40; ++j)
        {
            ++f.frame;
            f.advance();
        }
        CHECK(enemies[0].unit->vitals.hp == 10000);
        for (int j = 0; j < 50; ++j)
        {
            ++f.frame;
            f.advance();
        }
        CHECK(enemies[0].unit->vitals.hp < 10000);
    }
}

TEST_CASE("SWARM forms spend the right status at the right time", "[swarm][forms][contacts]")
{
    using namespace KysChess;
    const auto links = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試霜, 武功: 寒冰綿掌, 效果: [{類型: 命中禁療減速, 持續幀數: 120}]}
  - {名稱: 試刀, 武功: 胡家刀法, 效果: [{類型: 命中限時流血, 持續幀數: 120, 層數: 1, 目標層數上限: 3}]}
  - {名稱: 試毒, 武功: 五毒神掌, 效果: [{類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 2}]}
)"),
                                       testCatalog());
    TestCombat f({}, {}, testCatalog(), links);
    f.crowd.enemies.push_back(testTarget(f, 1, {80, 0}));
    auto& e = f.crowd.enemies.front();
    auto& status = e.unit->status;
    f.crowd.index({});
    f.player.cooldown.fill(ticks(15));
    const auto learn = [&](Art art, Form path, bool master = true) {
        f.build.take({Gift::Technique, id(art), ArtMax - f.build.rank(art)});
        f.build.take({Gift::Form, id(art), id(path)});
        if (master) f.build.take({Gift::Inner, id(Arts[id(art)].pair)});
        f.refreshBuild();
    };
    const auto advance = [&](int steps) {
        for (int i = 0; i < steps; ++i)
        {
            ++f.frame;
            f.beginStep();
            f.advance();
        }
    };
    const auto cast = [&](Art art) {
        f.player.cooldown[id(art)] = 0;
        advance(1);
        f.player.cooldown[id(art)] = ticks(15);
    };
    SECTION("A second wave freezes a target on the ice, standing on the patch does not")
    {
        learn(Art::Frost, Form::First);
        cast(Art::Frost);
        const int hp = e.unit->vitals.hp;
        advance(12);
        CHECK(e.unit->vitals.hp == hp);
        CHECK(status.has(BattleStatusKind::ColdPoison));
        CHECK_FALSE(status.has(BattleStatusKind::Ice));
        cast(Art::Frost);
        CHECK(status.has(BattleStatusKind::Ice));
    }
    SECTION("Shards from the same cast cannot spend the wave's chill")
    {
        learn(Art::Frost, Form::Second);
        cast(Art::Frost);
        advance(14);
        CHECK(status.has(BattleStatusKind::ColdPoison));
        CHECK(f.fields.empty());
        cast(Art::Frost);
        CHECK_FALSE(e.chilled());
        advance(14);
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields.front().effect == GroundEffect::IceCore);
        advance(4);
        CHECK(status.has(BattleStatusKind::Ice));
    }
    SECTION("The third strike in an occupied pool cashes out poison and the reopened pool reapplies it")
    {
        learn(Art::Venom, Form::First);
        cast(Art::Venom);
        cast(Art::Venom);
        REQUIRE(status.has(BattleStatusKind::Poison));
        const int hp = e.unit->vitals.hp;
        cast(Art::Venom);
        CHECK_FALSE(status.has(BattleStatusKind::Poison));
        CHECK(hp - e.unit->vitals.hp > 300);
        advance(1);
        CHECK(status.has(BattleStatusKind::Poison));
    }
    SECTION("A natural poison tick consumes the fire seed once and leaves the poison intact")
    {
        learn(Art::Venom, Form::First);
        learn(Art::Flames, Form::Second);
        cast(Art::Venom);
        advance(1);
        REQUIRE(status.has(BattleStatusKind::Poison));
        f.fields.clear();
        e.fireSeed = f.frame + ticks(2);
        advance(32);
        CHECK(e.fireSeed == 0);
        CHECK(status.has(BattleStatusKind::Poison));
        CHECK(f.player.damage[id(Art::Flames)] > 0);
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields.front().effect == GroundEffect::Embers);
        advance(32);
        CHECK(f.fields.size() == 1);
        CHECK(e.fireSeed == 0);
    }
    SECTION("The blade spends old stacks at the rim but preserves them in the center")
    {
        learn(Art::Blade, Form::First, false);
        cast(Art::Blade);
        cast(Art::Blade);
        REQUIRE(status.find(BattleStatusKind::Bleed));
        CHECK(status.find(BattleStatusKind::Bleed)->stacks == 2);
        e.position = {160, 0};
        f.crowd.index({});
        cast(Art::Blade);
        REQUIRE(status.find(BattleStatusKind::Bleed));
        CHECK(status.find(BattleStatusKind::Bleed)->stacks == 1);
    }
    SECTION("Meridian projectiles reserve an opening for a different art")
    {
        learn(Art::Meridians, Form::First);
        cast(Art::Meridians);
        advance(14);
        REQUIRE(e.exposedUntil > f.frame);
        cast(Art::Meridians);
        advance(14);
        CHECK(e.exposedUntil > f.frame);
        const auto crits = f.record.crits;
        cast(Art::Fist);
        CHECK(f.record.crits == crits + 1);
        CHECK(e.exposedUntil == 0);
    }
    SECTION("Greatsword chases the first ordinary enemy without needing mastery")
    {
        learn(Art::Swords, Form::First, false);
        cast(Art::Swords);
        advance(12);
        const int hp = e.unit->vitals.hp;
        REQUIRE(hp < 10000);
        advance(90);
        CHECK(e.unit->vitals.hp < hp);
    }
    SECTION("Placing stones cannot spend their own critical trigger")
    {
        learn(Art::Board, Form::Second);
        e.exposedUntil = ticks(5);
        cast(Art::Board);
        REQUIRE(f.record.crits == 1);
        REQUIRE(f.fields.size() == 2);
        CHECK(f.fields.front().life > 0);
        e.exposedUntil = ticks(5);
        const auto before = f.player.damage[id(Art::Board)];
        cast(Art::Fist);
        CHECK(f.player.damage[id(Art::Board)] > before);
        advance(1);
        CHECK(f.fields.empty());
    }
}

TEST_CASE("Swarm branches change the direction, timing and behavior of attacks", "[swarm][journey][combat]")
{
    SECTION("A greatsword, a second origin or a reserve released on guard")
    {
        for (auto form : {Form::First, Form::Second, Form::Hidden})
        {
            TestCombat f({.hero = Hero::Swordsman});
            f.build.take({Gift::Technique, id(Art::Swords), 2});
            f.build.take({Gift::Form, id(Art::Swords), id(form)});
            f.crowd.enemies.push_back(testTarget(f, 1, {210, 0}));
            f.crowd.index({});
            f.frame = 1;
            f.advance();
            REQUIRE(f.missiles.size() == (form == Form::Second ? 3 : 1));
            if (form == Form::First)
            {
                CHECK(f.missiles[0].flight == Flight::GreatSword);
                CHECK(f.missiles[0].extra == 2);
            }
            if (form == Form::Second)
            {
                CHECK(f.missiles.front().position.y != f.missiles.back().position.y);
                CHECK(f.missiles.back().flight == Flight::CrossSword);
            }
            if (form == Form::Hidden)
            {
                CHECK(f.storedSwords() == 2);
                f.guard();
                CHECK(f.storedSwords() == 0);
                CHECK(f.missiles.size() == 3);
            }
        }
    }
    SECTION("Returning split shots and the landing reset coexist with a manuscript")
    {
        TestCombat f({.hero = Hero::Prince, .page = Stage::Summit});
        f.build.take({Gift::Technique, id(Art::Meridians), 4});
        f.build.take({Gift::Form, id(Art::Meridians), id(Form::Hidden)});
        f.build.take({Gift::Inner, id(InnerSkill::Volley)});
        f.build.take({Gift::Trait, id(Trait::Flow)});
        f.crowd.enemies.push_back(testTarget(f, 1, {320, 0}));
        f.crowd.index({});
        f.frame = 1;
        f.advance();
        const auto first = f.missiles.size();
        REQUIRE(first > 0);
        for (const auto& shot : f.missiles)
        {
            CHECK(shot.returning);
            CHECK_FALSE(shot.split);
            CHECK(shot.flight == Flight::Outward);
            CHECK(shot.pierce == 11);
        }
        f.player.landed = true;
        ++f.frame;
        f.advance();
        CHECK(f.missiles.size() == 2*first);
    }
    SECTION("Full wind gear deflects hostile arrows, and shipping a piece breaks the bonus")
    {
        Legacy legacy;
        equipSet(legacy, Suit::Wind);
        TestCombat f({.legacy = legacy});
        f.crowd.index({});
        CHECK(f.build.stats().dashDelay == ticks(2.7f));
        f.shoot({80, 0}, {}, 10);
        f.player.landed = true;
        f.frame = 1;
        f.advance();
        CHECK(std::ranges::count(f.missiles, Art::Count, &Missile::art) == 0);
        CHECK(std::ranges::count(f.missiles, Art::Meridians, &Missile::art) == 10);
        f.build.remove(Slot::Weapon);
        f.missiles.clear();
        f.shoot({80, 0}, {}, 10);
        ++f.frame;
        f.advance();
        CHECK(std::ranges::count(f.missiles, Art::Count, &Missile::art) == 1);
        CHECK(std::ranges::count(f.missiles, Art::Meridians, &Missile::art) == 5);
    }
    SECTION("Iron counters and the unlocked survival trait both respond to one wound")
    {
        Legacy legacy;
        equipSet(legacy, Suit::Iron);
        legacy.stories[id(Quest::Guard)].step = Chapters;
        TestCombat f({.legacy = legacy});
        f.build.take({Gift::Trait, id(Trait::Resolve)});
        f.crowd.enemies.push_back(testTarget(f, 1, {90, 0}));
        f.crowd.index({});
        f.player.dashDelay = 100;
        f.shoot({120, 0}, {}, 10);
        f.hazard({}, 100, 1, 10);
        f.frame = 1;
        f.advance();
        CHECK(f.player.unit->vitals.hp == 126);
        CHECK(f.player.dashDelay == 0);
        CHECK(f.crowd.enemies.front().unit->vitals.hp <= 10000-84);
        CHECK(std::ranges::none_of(f.missiles, [](const auto& shot) { return shot.art == Art::Count && shot.life > 0; }));
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields[0].art == Art::Flames);
        CHECK(f.fields[0].life == ticks(2));
    }
    SECTION("A fatal final poison tick still spreads the venom cloud")
    {
        Legacy legacy;
        equipSet(legacy, Suit::Venom, 3);
        auto rules = parseTechniques(YAML::Load(R"(
戰訣:
  - {名稱: 試招, 武功: 獨孤九劍, 效果: [{類型: 命中眩暈, 持續幀數: 10}]}
行裝:
  - 裝備: 金蛇劍
    效果: [{類型: 絕招暴擊施毒, 中毒次數: 6, 生命傷害百分比: 品階數值}]
)"), testCatalog());
        TestGame game({.hero = Hero::Maiden, .legacy = legacy}, {}, testCatalog(), rules);
        auto& f = setup(game);
        f.build.take({Gift::Inner, id(InnerSkill::Precision), InnerMax});
        f.build.take({Gift::Treasure, id(Relic::Needle)});
        f.build.take({Gift::Trait, id(Trait::Hawk)});
        CHECK(f.build.stats().critical == 100);
        f.crowd.enemies.push_back(testTarget(f, 432, {100, 0}));
        game.tick({});
        REQUIRE(f.crowd.enemies.size() == 1);
        auto& e = f.crowd.enemies.front();
        auto* poison = e.unit->status.find(KysChess::BattleStatusKind::Poison);
        REQUIRE(poison);
        CHECK(poison->remainingFrames == ticks(3));
        REQUIRE(poison->behaviorRuntime.size() == 1);
        e.unit->vitals.hp = 1;
        poison->stacks = poison->remainingFrames = poison->behaviorRuntime.front().intervalFramesRemaining = 1;
        game.tick({});
        CHECK(f.record.kills == 1);
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields[0].art == Art::Venom);
        CHECK_FALSE(f.fields[0].cast.valid());
    }
    SECTION("Staff immobilization cannot shorten a longer freeze")
    {
        Legacy legacy;
        equipSet(legacy, Suit::Snow);
        auto rules = parseTechniques(YAML::Load(R"(
戰訣:
  - 名稱: 試招
    武功: 打狗棒法
    分支: 點穴
    效果: [{類型: 命中眩暈, 持續幀數: 30}]
)"), testCatalog());
        TestCombat f({.page = Stage::Snow, .legacy = legacy}, {}, testCatalog(), rules);
        f.build.take({Gift::Technique, id(Art::Staff), 3});
        f.build.take({Gift::Form, id(Art::Staff), id(Form::Second)});
        f.refreshBuild();
        f.crowd.enemies.push_back(testTarget(f, 1, {90, 0}));
        f.crowd.index({});
        f.wound(10);
        f.frame = ticks(4);
        f.advance();
        const auto& status = f.crowd.enemies.front().unit->status;
        CHECK(status.remainingFrames(KysChess::BattleStatusKind::Stun) == 30);
        CHECK(status.remainingFrames(KysChess::BattleStatusKind::Ice) == ticks(1));
    }
}

TEST_CASE("Every stage rumor requires both its local condition and a visit to the awakened shrine", "[swarm][journey][slow]")
{
    for (int index = 0; index < id(Stage::Count); ++index)
    {
        CAPTURE(index);
        const auto stage = Stage(index);
        TestGame game({.stage = stage, .seed = stage == Stage::Snow ? 0u : 8u});
        auto& f = setup(game);
        auto& p = f.player;
        auto& world = f.world;
        CHECK_FALSE(world.shrineOpen());
        CHECK_FALSE(world.visit(world.shrine().position));
        CHECK_FALSE(world.marked(world.shrine(), false));
        CHECK_FALSE(f.record.finds.shrine);
        switch (stage)
        {
        case Stage::Bamboo:
        {
            bool inWater{};
            for (int i = -25; i <= 25 && !inWater; ++i)
                for (int j = -25; j <= 25 && !inWater; ++j)
                    if (world.surface(i,j) == Surface::Pond)
                    {
                        p.position = World::tile(i,j);
                        world.resolve(p.position, 13, {});
                        inWater = world.surfaceAt(p.position) == Surface::Pond;
                    }
            REQUIRE(inWater);
            REQUIRE(world.climate(f.frame, p.position).sky == Weather::Rain);
            for (int t = 0; t < ticks(2)-1; ++t) nextStep(game);
            CHECK_FALSE(world.shrineOpen());
            nextStep(game);
            break;
        }
        case Stage::Peach:
        case Stage::Pass:
        case Stage::Temple:
            if (stage == Stage::Pass) f.returns = 3;
            if (stage == Stage::Temple)
            {
                f.record.finds.wonDrum = true;
                f.record.finds.wonSword = true;
            }
            nextStep(game);
            CHECK_FALSE(world.shrineOpen());
            followTrial(game, Source::Bell);
            CHECK(f.record.finds.wonBell);
            CHECK_FALSE(game.owns(Artifact::Compass));
            break;
        case Stage::Summit:
            enter(game, Source::Sword);
            REQUIRE(game.offer());
            game.choose(0);
            for (auto& e : f.crowd.enemies)
                if (e.kind == Kind::Duelist) e.unit->vitals.hp = 0;
            nextStep(game);
            CHECK(f.record.finds.wonSword);
            break;
        case Stage::Snow:
            REQUIRE(world.climate(f.frame, p.position).sky == Weather::Snow);
            for (int i = 0; i < 3; ++i)
            {
                CHECK_FALSE(world.shrineOpen());
                int wait{};
                while (p.dashDelay > 1 && ++wait < ticks(5)) nextStep(game);
                nextStep(game, {{0, -1}, true});
                advanceWhile([&] { return p.dash; }, p.dash, [&] { nextStep(game); });
                REQUIRE(p.landed);
            }
            break;
        case Stage::Sanctum:
            enter(game, Source::Drum);
            REQUIRE(game.offer());
            game.choose(0);
            p.unit->vitals.hp = f.build.stats().life/2;
            for (int t = 0; t < ticks(3); ++t) nextStep(game);
            CHECK_FALSE(world.shrineOpen());
            --p.unit->vitals.hp;
            for (int t = 0; t < ticks(3); ++t) nextStep(game);
            break;
        case Stage::Palace:
            f.record.evolved = 2;
            game.tick({});
            CHECK_FALSE(world.shrineOpen());
            f.record.recovered = true;
            nextStep(game);
            break;
        default: FAIL("Unexpected stage");
        }
        REQUIRE(world.shrineOpen());
        CHECK(world.marked(world.shrine(), false));
        CHECK_FALSE(f.record.finds.shrine);
        Profile p0;
        CHECK_FALSE(p0.settle(f.expedition, Outcome::Retreat, f.record).journey.secret);
        choosePending(game);
        enter(game, Source::Shrine);
        REQUIRE(game.offer());
        CHECK(game.offer()->source == Source::Shrine);
        for (const auto& card : game.offer()->cards) CHECK(card.ranks == GearMax);
        CHECK(f.record.finds.shrine);
        CHECK_FALSE(world.marked(world.shrine(), false));
        game.choose(0);
        game.retreat();
        Profile profile;
        const auto first = profile.settle(f.expedition, game.outcome(), f.record);
        CHECK(first.journey.secret);
        CHECK(first.journey.insight >= 50);
        CHECK(profile.legacy.knows(stage));
        if (stage == Stage::Peach) CHECK_FALSE(profile.legacy.owns(Artifact::Compass));
        CHECK_FALSE(profile.settle(f.expedition, game.outcome(), f.record).journey.secret);
        int unlocked{};
        for (int i = 0; i < id(Art::Count); ++i) unlocked += profile.legacy.knows(secretFor(Art(i)));
        CHECK(unlocked == 2);
    }
}

TEST_CASE("The shrine can remain dormant after a successful but imperfect trial", "[swarm][journey]")
{
    SECTION("The third counter must precede the final bell seal at the pass")
    {
        TestGame game({.stage = Stage::Pass, .seed = 124});
        auto& f = setup(game);
        f.returns = 2;
        followTrial(game, Source::Bell);
        CHECK_FALSE(f.world.shrineOpen());
        ++f.returns;
        nextStep(game);
        CHECK_FALSE(f.world.shrineOpen());
    }
    SECTION("Repeated victories at two courts do not count for the temple's third gate")
    {
        TestGame game({.stage = Stage::Temple, .seed = 124});
        auto& f = setup(game);
        f.record.trials = 2;
        f.record.finds.wonDrum = true;
        followTrial(game, Source::Bell);
        CHECK(f.record.trials == 3);
        CHECK_FALSE(f.world.shrineOpen());
    }
    SECTION("A wound between seals invalidates the rumor but the bell trial still counts")
    {
        TestGame game({.stage = Stage::Peach, .seed = 124});
        auto& f = setup(game);
        enter(game, Source::Bell);
        REQUIRE(game.offer());
        game.choose(0);
        for (int i = 0; i < 3; ++i)
        {
            REQUIRE(game.trial().destination());
            f.player.position = *game.trial().destination();
            if (i == 1)
            {
                f.player.unit->invincible = 0;
                f.hazard(f.player.position, 60, 1, 10);
            }
            nextStep(game);
        }
        CHECK(f.record.finds.wonBell);
        CHECK_FALSE(game.owns(Artifact::Compass));
        CHECK_FALSE(game.trial().clean);
        CHECK_FALSE(f.world.shrineOpen());
    }
    SECTION("Dashing on the final duel kills the clean attempt")
    {
        TestGame game({.stage = Stage::Summit, .seed = 124});
        auto& f = setup(game);
        enter(game, Source::Sword);
        REQUIRE(game.offer());
        game.choose(0);
        for (auto& e : f.crowd.enemies)
            if (e.kind == Kind::Duelist) e.unit->vitals.hp = 0;
        nextStep(game, {{1,0}, true});
        CHECK(f.record.finds.wonSword);
        CHECK_FALSE(game.trial().clean);
        CHECK_FALSE(f.world.shrineOpen());
    }
    SECTION("Snow footwork resets its sequence on injury")
    {
        TestGame game({.stage = Stage::Snow});
        auto& f = setup(game);
        for (int i = 0; i < 4; ++i)
        {
            if (i == 1)
            {
                f.player.unit->invincible = 0;
                f.hazard(f.player.position, 64, 1, 1);
                nextStep(game);
            }
            f.player.dashDelay = 0;
            nextStep(game, {{0,-1}, true});
            advanceWhile([&] { return f.player.dash; }, f.player.dash, [&] { nextStep(game); });
            CHECK(f.world.shrineOpen() == (i == 3));
        }
    }
}

TEST_CASE("Parallel stories turn in only their active chapter and teach all six advanced traits", "[swarm][journey]")
{
    Profile profile;
    Record record{.level = 25, .sites = 10, .evolved = 2, .champions = 2, .untouched = 30, .recovered = true};
    auto& found = record.finds;
    found.artifacts = 1 << id(Artifact::Map);
    found.acquired = found.largestSet = 3;
    found.shipped[id(Gear::Flute)] = found.shipped[id(Gear::Rainbow)] = 1;
    found.forms = 1;
    found.shrine = found.wonBell = true;
    auto settle = [&](Stage stage, Outcome outcome = Outcome::Victory) {
        Expedition run{.stage = stage, .tier = Tier::Veteran, .legacy = profile.legacy};
        return profile.settle(run, outcome, record).journey;
    };
    for (auto story : Quests) CHECK_FALSE(profile.legacy.knows(story.teaches));
    auto reward = settle(Stage::Bamboo, Outcome::Defeat);
    CHECK(reward.insight == 50 + id(Quest::Count)*ChapterRewards[0]);
    for (int i = 0; i < id(Quest::Count); ++i)
    {
        CHECK(reward.advanced[i]);
        CHECK(profile.legacy.stories[i].step == 1);
        CHECK(profile.legacy.stories[i].progress == 0);
    }
    record.sites = 3;
    found.wonBell = false;
    found.wonDrum = found.wonSword = true;
    reward = settle(Stage::Peach, Outcome::Retreat);
    CHECK_FALSE(reward.advanced[id(Quest::Travel)]);
    CHECK(profile.legacy.stories[id(Quest::Travel)].progress == 3);
    CHECK(reward.insight == 50 + (id(Quest::Count)-1)*ChapterRewards[1]);
    record.sites = 7;
    found.shipped.fill(0);
    found.revived = true;
    record.level = 19;
    reward = settle(Stage::Summit);
    CHECK(reward.advanced[id(Quest::Travel)]);
    CHECK_FALSE(reward.advanced[id(Quest::Guard)]);
    CHECK_FALSE(reward.advanced[id(Quest::Study)]);
    CHECK(reward.advanced[id(Quest::Mystery)]);
    CHECK(profile.legacy.knows(Trait::Echo));
    CHECK(profile.legacy.stories[id(Quest::Study)].progress == 19);
    record.level = 6;
    CHECK(objectiveProgress({.legacy = profile.legacy},record,Quest::Study,Outcome::Playing) == 6);
    reward = settle(Stage::Summit, Outcome::Defeat);
    CHECK_FALSE(reward.secret);
    CHECK_FALSE(reward.advanced[id(Quest::Study)]);
    CHECK(profile.legacy.stories[id(Quest::Study)].progress == 19);
    CHECK(profile.legacy.stories[id(Quest::Travel)].progress == 1);
    record.level = 25;
    found.revived = false;
    reward = settle(Stage::Summit);
    CHECK(reward.advanced[id(Quest::Travel)]);
    CHECK(reward.advanced[id(Quest::Study)]);
    CHECK(reward.advanced[id(Quest::Guard)]);
    CHECK(profile.legacy.tracked == -1);
    for (auto story : Quests) CHECK(profile.legacy.knows(story.teaches));
    CHECK(settle(Stage::Summit).insight == 0);
    CHECK(profile.valid());
    SaveFile save;
    REQUIRE(saveProfile(save.path, profile));
    const auto restored = loadProfile(save.path);
    REQUIRE(restored);
    CHECK(restored->legacy.secrets == profile.legacy.secrets);
    CHECK(restored->legacy.tracked == -1);
    for (auto story : Quests) CHECK(restored->legacy.knows(story.teaches));
}

TEST_CASE("Swarm migrates six-stage profiles without discarding equipment or granting new progress", "[swarm][journey]")
{
    SaveFile save;
    std::filesystem::create_directories(save.path.parent_path());
    // Historical files are independent of the current serializer and array sizes.
    constexpr auto base = R"(
        "insight":91,"runs":2,"victories":1,"equipped":5,
        "stages":[
            {"bestKills":110,"bestSeconds":97,"victories":0,"bestTier":-1,"page":false},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false},
            {"bestKills":319,"bestSeconds":260,"victories":1,"bestTier":2,"page":true}],
        "perks":[1,0,0,0,0,2],"feats":[100,319,7,1,0,120,1,0,13,35,0,1])";
    constexpr auto collection = R"(,"legacy":{
        "artifacts":5,"secrets":32,"deeds":2,
        "ranks":[2,0,0,0,0,0,0,0,1,0,0,0],"worn":[0,-1,8],"tracked":0,
        "stories":[{"step":1,"progress":2},{"step":0,"progress":0},{"step":0,"progress":0},
                   {"step":0,"progress":0},{"step":0,"progress":0},{"step":0,"progress":0}]})";
    const auto previous = [&](int version, std::string_view extra = {}) {
        return std::format(R"({{"version":{},{}{} }})", version, base, extra);
    };
    const auto read = [&](const std::string& data) {
        std::ofstream(save.path) << data;
        return loadProfile(save.path);
    };
    for (int version : {1,2})
    {
        CAPTURE(version);
        const auto old = previous(version, version == 1 ? "" : collection);
        auto migrated = read(old);
        REQUIRE(migrated);
        CHECK(save.contents() == old);
        CHECK(migrated->version == Profile::Version);
        CHECK(migrated->victories == 1);
        CHECK(migrated->perks[id(Perk::Destiny)] == 2);
        CHECK(migrated->feats[id(Feat::Hunter)] == 319);
        CHECK(migrated->insight == 91);
        CHECK(migrated->selectedPage() == Stage::Palace);
        CHECK(migrated->unlocked(Stage::Pass));
        CHECK_FALSE(migrated->unlocked(Stage::Temple));
        CHECK(migrated->pressureLimit == 0);
        CHECK(migrated->pressure == 0);
        CHECK(migrated->stages[id(Stage::Palace)].bestTier == id(Tier::Veteran));
        CHECK(migrated->stages[id(Stage::Pass)].bestTier == -1);
        for (const auto& stage : migrated->stages) CHECK(stage.courts == 0);
        REQUIRE(migrated->changePressure(1));
        migrated->stages[id(Stage::Pass)].courts = 5;
        REQUIRE(saveProfile(save.path, *migrated));
        const auto restored = loadProfile(save.path);
        REQUIRE(restored);
        CHECK(restored->pressureLimit == 1);
        CHECK(restored->pressure == 1);
        CHECK(restored->stages[id(Stage::Pass)].courts == 5);
        const auto& legacy = restored->legacy;
        CHECK(legacy.owns(Artifact::Map) == (version == 2));
        CHECK(legacy.owns(Artifact::Compass) == (version == 2));
        CHECK(legacy.knows(Stage::Palace) == (version == 2));
        CHECK(legacy.achieved(Deed::Trials) == (version == 2));
        CHECK(legacy.collected() == (version == 2 ? 2 : 0));
        CHECK(legacy.stories[id(Quest::Travel)].progress == (version == 2 ? 2 : 0));
        if (version == 2) CHECK(legacy.equipped(Slot::Weapon) == Piece{Gear::Rainbow,2});
    }
    const auto current = save.contents();
    CHECK_FALSE(read(previous(1, collection)));
    CHECK_FALSE(read(previous(2)));
    CHECK_FALSE(read(previous(3, collection)));
    const auto replace = [](std::string data, std::string_view from, std::string_view to) {
        const auto index = data.find(from);
        REQUIRE(index != std::string::npos);
        data.replace(index, from.size(), to);
        return data;
    };
    CHECK_FALSE(read(previous(2, replace(collection, "\"secrets\":32", "\"secrets\":64"))));
    CHECK_FALSE(read(previous(1, replace(collection, "[2,0,0,0,0,0,0,0,1,0,0,0]", "[]"))));
    for (const auto& data : {previous(2, collection), current})
    for (const auto* key : {"\"ranks\"", "\"worn\"", "\"stories\"", "\"stages\""})
    {
        CAPTURE(key);
        auto broken = data;
        const auto begin = broken.find('[', broken.find(key));
        const auto end = broken.find(']', begin);
        REQUIRE(begin < end);
        broken.erase(begin+1, end-begin-1);
        CHECK_FALSE(read(broken));
    }
}

TEST_CASE("Swarm rejects corrupt collections", "[swarm][journey]")
{
    Legacy bad;
    bad.ranks[id(Gear::Rainbow)] = GearMax;
    bad.worn[id(Slot::Coat)] = id(Gear::Rainbow);
    CHECK_FALSE(bad.valid());
    bad = {};
    bad.worn[0] = id(Gear::Count);
    CHECK_FALSE(bad.valid());
    bad = {};
    bad.artifacts = 1 << id(Artifact::Count);
    CHECK_FALSE(bad.valid());
    bad = {};
    bad.secrets = -1;
    CHECK_FALSE(bad.valid());
    bad = {};
    bad.deeds = 1 << id(Deed::Count);
    CHECK_FALSE(bad.valid());
    bad = {};
    bad.stories[0] = {Chapters+1, 0};
    CHECK_FALSE(bad.valid());
    bad.stories[0] = {Chapters, 0};
    CHECK_FALSE(bad.valid());
    bad.tracked = -1;
    CHECK(bad.valid());
}

TEST_CASE("Hidden accomplishments add one treasure each to later chests, even after a reload", "[swarm][journey]")
{
    const auto possible = [](const Legacy& legacy) {
        KysChess::ChessRunRandom rng(123);
        Build build(Hero::Swordsman, {}, Stage::Count, legacy);
        std::set<Relic> seen;
        for (int i = 0; i < 200; ++i)
            for (auto card : build.draw(rng, Source::Chest).cards) seen.insert(Relic(card.key));
        return seen;
    };
    Profile p;
    const auto base = possible(p.legacy);
    CHECK(base.size() == 12);
    for (const auto& deed : Deeds) CHECK_FALSE(base.contains(deed.treasure));
    for (int i = 0; i < id(Deed::Count); ++i)
    {
        CAPTURE(i);
        Record record;
        auto& found = record.finds;
        switch (Deed(i))
        {
        case Deed::SwiftPage: found.earlyPage = true; break;
        case Deed::Trials: found.wonSword = found.wonDrum = found.wonBell = true; break;
        case Deed::Courier:
            found.shipped[id(Gear::Rainbow)] = found.shipped[id(Gear::Silk)] = 2;
            break;
        case Deed::Elements: found.elements = true; break;
        case Deed::TwinForms: found.hiddenForms = 2; break;
        case Deed::Rebirth: found.revived = true; break;
        default: FAIL("Unexpected discovery");
        }
        Expedition run{.legacy = p.legacy};
        if (Deed(i) == Deed::Courier || Deed(i) == Deed::Rebirth)
            CHECK(p.settle(run,Outcome::Defeat,record).journey.deeds == 0);
        const auto reward = p.settle(run,Outcome::Victory,record).journey;
        CHECK(reward.deeds == (1 << i));
        CHECK(reward.insight >= DeedReward);
        CHECK_FALSE(run.legacy.unlocked(Deeds[i].treasure));
        CHECK(p.legacy.unlocked(Deeds[i].treasure));
        CHECK(p.settle(run,Outcome::Victory,record).journey.deeds == 0);
        const auto pool = possible(p.legacy);
        CHECK(pool.size() == base.size()+i+1);
        CHECK(pool.contains(Deeds[i].treasure));
        REQUIRE(p.valid());
    }
    SaveFile save;
    REQUIRE(saveProfile(save.path, p));
    const auto reloaded = loadProfile(save.path);
    REQUIRE(reloaded);
    CHECK(reloaded->legacy.deeds == p.legacy.deeds);
    CHECK(possible(reloaded->legacy).size() == id(Relic::Count));
}

TEST_CASE("The new Swarm treasures change movement, exploration and combat", "[swarm][journey][combat]")
{
    Legacy legacy;
    legacy.deeds = (1 << id(Deed::Count))-1;
    const Expedition run{.seed = 18, .legacy = legacy};
    SECTION("Key and horse trigger on visits and actual jade value")
    {
        TestGame game(run);
        auto& f = setup(game);
        f.build.take({Gift::Treasure,id(Relic::Key)});
        f.build.take({Gift::Treasure,id(Relic::Horse)});
        const int rerolls = f.build.rerolls();
        enter(game,Source::Spring);
        REQUIRE(game.offer());
        game.choose(0);
        CHECK(f.build.rerolls() == rerolls+1);
        f.player.dashDelay = 150;
        f.player.level = 25;
        f.drop(f.player.position,Loot::Jade,39);
        game.tick({});
        CHECK(f.player.dashDelay == 149);
        f.drop(f.player.position,Loot::Jade,1);
        game.tick({});
        CHECK(f.player.dashDelay == 0);
        CHECK(f.build.rerolls() == rerolls+1);
    }
    SECTION("The seal clears only close missiles and a frozen victim leaves a fire patch")
    {
        TestGame game(run);
        auto& f = setup(game);
        f.build.take({Gift::Treasure,id(Relic::Signet)});
        f.build.take({Gift::Treasure,id(Relic::IceWine)});
        f.record.kills = 39;
        f.shoot({95,0}, {}, 5);
        f.shoot({260,0}, {}, 5);
        f.crowd.enemies.push_back(testTarget(f, 50,{70,0}));
        f.crowd.enemies.push_back(testTarget(f, 51,{115,0}));
        auto& dead = f.crowd.enemies.back();
        KysChess::Battle::BattleStatusSystem::apply(*dead.unit,
            {.status = KysChess::BattleStatusKind::Ice, .durationFrames = 6}, {});
        dead.unit->vitals.hp = 0;
        game.tick({});
        CHECK(f.record.kills == 40);
        CHECK(f.crowd.enemies.front().unit->vitals.hp < 10000);
        CHECK(f.crowd.enemies.front().momentum.x > 0);
        CHECK(std::ranges::count(f.missiles, Art::Count, &Missile::art) == 1);
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields.front().art == Art::Flames);
        CHECK_FALSE(f.fields.front().cast.valid());
    }
    SECTION("The emergency pill has a real cooldown and cannot replace a revival")
    {
        TestCombat f(run,{}, testCatalog());
        f.build.take({Gift::Treasure,id(Relic::Pill)});
        f.wound(90);
        CHECK(f.player.unit->vitals.hp == 55);
        f.player.unit->invincible = 0;
        f.wound(30);
        CHECK(f.player.unit->vitals.hp == 25);
        f.frame = ticks(25);
        f.player.unit->invincible = 0;
        f.wound(5);
        CHECK(f.player.unit->vitals.hp == 55);
        f.frame += ticks(25);
        f.player.unit->invincible = 0;
        f.wound(60);
        CHECK(f.player.unit->vitals.hp <= 0);
    }
    SECTION("A double cast neither procs itself nor advances the fifth-cast trait")
    {
        auto trained = run;
        trained.legacy.stories[id(Quest::Mystery)].step = Chapters;
        TestCombat f(trained,{}, testCatalog());
        f.build.take({Gift::Trait,id(Trait::Echo)});
        f.build.take({Gift::Treasure,id(Relic::Twins)});
        f.crowd.enemies.push_back(testTarget(f, 50,{92,0}));
        f.crowd.index({});
        for (int i = 1; i <= 10; ++i)
        {
            f.missiles.clear();
            f.player.cooldown.fill(0);
            ++f.frame;
            f.advance();
            const auto punches = std::ranges::count_if(f.effects, [](const Effect& effect) {
                return effect.art == Art::Fist && effect.kind != Visual::Impact && effect.life == effect.duration;
            });
            CHECK(punches == (i%4 ? 1 : 2));
            CHECK(std::ranges::count(f.missiles, Art::Bell, &Missile::art) == (i%5 ? 0 : 8));
        }
    }
}

TEST_CASE("A fast keeper kill and two learned paths register in a live expedition", "[swarm][journey]")
{
    Legacy legacy;
    legacy.secrets = (1 << id(Stage::Count))-1;
    TestGame game({.seed = 12, .legacy = legacy});
    auto& f = setup(game);
    enter(game,Source::Scroll);
    REQUIRE(std::ranges::count(f.crowd.enemies,Kind::Keeper,&Enemy::kind) == 1);
    for (auto& e : f.crowd.enemies)
        if (e.kind == Kind::Keeper) e.unit->vitals.hp = 0;
    nextStep(game);
    CHECK(f.record.finds.earlyPage);
    CHECK(f.record.recovered);
    f.build.take({Gift::Technique,id(Art::Frost),ArtMax});
    f.build.take({Gift::Technique,id(Art::Flames),ArtMax});
    f.build.take({Gift::Inner,id(InnerSkill::Precision)});
    f.build.take({Gift::Inner,id(InnerSkill::SacredFire)});
    auto& offer = const_cast<std::optional<Offer>&>(game.offer());
    offer = f.build.formChoice(Art::Frost,true);
    game.choose(2);
    CHECK(f.record.finds.elements);
    CHECK(f.record.finds.hiddenForms == 1);
    offer = f.build.formChoice(Art::Flames,true);
    game.choose(2);
    CHECK(f.record.finds.hiddenForms == 2);
    game.retreat();
    Profile p{.legacy = legacy};
    const auto gain = p.settle(f.expedition, game.outcome(), f.record);
    CHECK(gain.journey.deeds == ((1 << id(Deed::SwiftPage)) | (1 << id(Deed::Elements)) | (1 << id(Deed::TwinForms))));
}

TEST_CASE("A dash borrows exactly one incoming attack and holds it across decisions", "[swarm][counter]")
{
    TestGame game({.seed = 124});
    auto& f = setup(game);
    auto& p = f.player;
    p.unit->invincible = 0;
    p.cooldown.fill(ticks(8));
    const int life = p.unit->vitals.hp;
    SECTION("Contact grants a cut without retaliation or consumption on the same input")
    {
        auto guard = testTarget(f, 401, {16, 0});
        guard.power = 13;
        f.crowd.enemies.push_back(guard);
        game.tick({{1, 0}, true, true});
        CHECK(p.unit->vitals.hp == life);
        CHECK_FALSE(p.lastWound);
        CHECK(p.held == Counter::Edge);
        CHECK(p.borrowedPower == guard.power);
        REQUIRE(p.cues.primary(f.frame));
        CHECK(p.cues.primary(f.frame)->clip == BattleCommonVfx::StatusMana);
        CHECK(p.cues.primary(f.frame)->frame == 0);
        CHECK(lengthSquared(f.crowd.enemies.front().momentum) == 0);
        CHECK_FALSE(f.wave);
        f.hazard(p.position, 60, 1, 19);
        game.tick({});
        CHECK(p.held == Counter::Edge);
        CHECK(p.borrowedPower == guard.power);
        REQUIRE(p.cues.primary(f.frame));
        CHECK(p.cues.primary(f.frame)->clip == BattleCommonVfx::StatusMana);
        CHECK(p.cues.primary(f.frame)->frame == 1);
        f.hazard(p.position, 60, 1, 21);
        game.tick({.counter = true});
        REQUIRE(f.wave);
        CHECK(f.wave->move == Counter::Edge);
        CHECK(p.held == Counter::Count);
        CHECK(f.returns == 1);
        CHECK(p.unit->vitals.hp == life);
    }
    SECTION("Only an actual step, including the last one, grants a move")
    {
        const int landing = ticks(.23f);
        f.hazard({92, 0}, 180, landing, 18);
        f.hazard({92, 0}, 180, landing+1, 50);
        for (int i = 1; i <= landing; ++i)
        {
            REQUIRE(p.held == Counter::Count);
            game.tick({{1, 0}, i == 1});
        }
        CHECK(p.landed);
        CHECK(p.held == Counter::Quake);
        CHECK(p.borrowedPower == 18);
        game.tick({.counter = true});
        CHECK_FALSE(p.landed);
        CHECK(p.unit->invincible > 0);
        CHECK(p.held == Counter::Count);
        CHECK(p.unit->vitals.hp == life);
    }
    SECTION("Immunity from a choice or landing alone cannot prime a counter")
    {
        p.unit->invincible = ticks(1);
        f.shoot({10, 0}, {-120, 0}, 27);
        f.hazard({}, 48, 1, 15);
        game.tick({});
        CHECK_FALSE(f.wound(9));
        CHECK(p.held == Counter::Count);
        CHECK(p.unit->vitals.hp == life);
        p.unit->invincible = 0;
        f.shoot({-43, 0}, {90.f*TickRate, 0}, 11);
        game.tick({});
        CHECK(p.unit->vitals.hp < life);
        CHECK(p.held == Counter::Count);
    }
    SECTION("A swept arrow can be caught, and a pending choice cannot spend it")
    {
        f.shoot({62, 0}, {-132.f*TickRate, 0}, 17);
        f.frame += game.levelWait();
        p.xp = float(game.experienceNeeded());
        game.tick({{1, 0}, true});
        REQUIRE(game.offer());
        CHECK(p.held == Counter::Mirror);
        CHECK(p.borrowedPower == 17);
        CHECK(p.unit->vitals.hp == life);
        CHECK(f.missiles.empty());
        const int frame = f.frame;
        game.tick({.counter = true});
        CHECK(f.frame == frame);
        CHECK(p.held == Counter::Mirror);
        CHECK_FALSE(f.wave);
        game.choose(0);
        nextStep(game, {.counter = true});
        REQUIRE(f.wave);
        CHECK(f.wave->move == Counter::Mirror);
        CHECK(f.wave->age == 1);
        CHECK(p.held == Counter::Count);
    }
}

TEST_CASE("Returning an attack uses the battlefield's arc, sweep and falloff", "[swarm][counter]")
{
    using namespace KysChess::Battle;
    BattleAttackTagConfig tags;
    tags.fan.slope = .17f;
    tags.fan.travelDecayPct = 50;
    tags.fan.ultimateExtraTravelUnits = 180;
    tags.ring.normalRadiusUnits = 168;
    tags.ring.ultimateRadiusUnits = 350;
    auto data = swarmTestData();
    data.attackTags = tags;
    const Catalog content{KysChess::ChessGameContent(std::move(data))};
    TestCombat f({}, {}, content);
    auto& enemies = f.crowd.enemies;
    f.player.cooldown.fill(ticks(10));
    const auto cast = [&](Counter move) {
        f.crowd.index(f.player.position);
        f.dash();
        CHECK_FALSE(f.wound(17, move));
        f.returnMove();
        REQUIRE(f.wave);
    };
    const auto step = [&] {
        ++f.frame;
        f.advance();
    };
    SECTION("The nearest elite determines the fan, which hits each body only once through compaction")
    {
        enemies = {testTarget(f, 1, {-41, 0}), testTarget(f, 2, {80, 0}), testTarget(f, 3, {85, 49}), testTarget(f, 4, {430, 0})};
        enemies.back().kind = Kind::Elite;
        f.player.heading = {-1, 0};
        cast(Counter::Edge);
        REQUIRE(f.wave->form() == BattleAttackForm::Fan);
        CHECK(f.wave->forward.x == 1);
        CHECK(f.wave->slope == tags.fan.slope);
        CHECK(f.wave->range == 480);
        for (int i = 0; i < 4; ++i) step();
        CHECK(f.wave->radius({0}) == 60);
        CHECK(f.wave->radius({.5f}) == 70);
        CHECK(f.wave->radius() == 80);
        CHECK(enemies[0].unit->vitals.hp == enemies[0].unit->vitals.maxHp);
        const auto damage = enemies[1].unit->vitals.maxHp - enemies[1].unit->vitals.hp;
        const int expected = int(battleTravelStrength(f.wave->power, tags.fan.travelDecayPct, 4, f.wave->duration));
        CHECK((damage == expected || damage == expected*2));
        f.battle.retire(*enemies.front().unit);
        enemies.erase(enemies.begin());
        f.crowd.index({});
        step();
        CHECK(enemies[0].unit->vitals.maxHp - enemies[0].unit->vitals.hp == damage);
        advanceWhile([&] { return f.wave.has_value(); }, ticks(2), step);
        CHECK(enemies[0].unit->vitals.maxHp - enemies[0].unit->vitals.hp == damage);
        CHECK(enemies[1].unit->vitals.hp == enemies[1].unit->vitals.maxHp);
        CHECK(enemies[2].unit->vitals.hp < enemies[2].unit->vitals.maxHp);
        CHECK(std::ranges::all_of(f.player.damage, [](int n) { return !n; }));
    }
    SECTION("A crossing projectile turns once at the simultaneous intersection and strikes its sender")
    {
        enemies = {testTarget(f, 1, {138, 0})};
        cast(Counter::Mirror);
        CHECK(f.wave->range == tags.ring.ultimateRadiusUnits);
        for (int i = 0; i < 5; ++i) step();
        const auto hp = f.player.unit->vitals.hp;
        f.player.unit->invincible = f.player.dash = 0;
        f.shoot({110, 0}, {-230.f*TickRate, 0}, 11);
        f.shoot({0, 134}, {0, -60}, 9);
        const auto hit = battleRingIntercept({}, 50, 60, {110, 0}, {-120, 0});
        REQUIRE(hit);
        step();
        REQUIRE(f.missiles.size() == 2);
        const auto& arrow = f.missiles.front();
        CHECK(arrow.art == Art::Meridians);
        CHECK_FALSE(arrow.cast.valid());
        CHECK(arrow.velocity.x > 0);
        CHECK(lengthSquared(arrow.position - *hit) < .001f);
        CHECK(lengthSquared(arrow.previous - *hit) < .001f);
        CHECK(f.missiles.back().art == Art::Count);
        CHECK(f.player.unit->vitals.hp == hp);
        for (int i = 0; i < 10; ++i) step();
        CHECK(f.missiles.front().hits == 1);
        CHECK(enemies[0].unit->vitals.hp < enemies[0].unit->vitals.maxHp);
        CHECK(f.player.damage[id(Art::Meridians)] == 0);
        CHECK(f.player.held == Counter::Count);
    }
    SECTION("The quake stays anchored, respects resistance and does not shorten an existing freeze")
    {
        f.spawn({.position = {79, 0}, .serial = 1, .radius = 12}, 10000);
        f.spawn({.position = {-90, 0}, .serial = 2, .kind = Kind::Champion, .radius = 12, .sect = Sect::Venoms}, 10000);
        f.spawn({.position = {0, 104}, .serial = 3, .radius = 12}, 10000);
        f.spawn({.position = {0, 200}, .serial = 4, .radius = 12}, 10000);
        BattleStatusSystem::apply(*enemies[2].unit,
            {.status = KysChess::BattleStatusKind::Ice, .durationFrames = ticks(3)}, {});
        cast(Counter::Quake);
        CHECK(f.wave->range == tags.ring.normalRadiusUnits);
        f.player.previous = f.player.position = {400, 0};
        advanceWhile([&] { return f.wave.has_value(); }, ticks(2), step);
        CHECK(enemies[0].unit->status.remainingFrames(KysChess::BattleStatusKind::Stun) > 0);
        CHECK(enemies[0].momentum.x > 0);
        CHECK(enemies[1].momentum.x < 0);
        CHECK(enemies[2].momentum.x == 0);
        CHECK(enemies[1].unit->vitals.hp < enemies[1].unit->vitals.maxHp);
        CHECK(enemies[1].unit->status.remainingFrames(KysChess::BattleStatusKind::Stun) == 0);
        CHECK(enemies[2].unit->status.remainingFrames(KysChess::BattleStatusKind::Ice) == ticks(3));
        CHECK(enemies[3].unit->vitals.hp == enemies[3].unit->vitals.maxHp);
    }
}

TEST_CASE("SWARM disciplines reward distinct positioning and timing", "[swarm][journey][combat]")
{
    TestCombat f;
    f.player.cooldown[id(Art::Fist)] = ticks(10);
    auto& enemies = f.crowd.enemies;
    const auto learn = [&](Art art, Form path) {
        f.build.take({Gift::Technique, id(art), ArtMax});
        f.build.take({Gift::Form, id(art), id(path)});
        f.build.take({Gift::Inner, id(Arts[id(art)].pair)});
        REQUIRE(f.build.evolved(art));
    };
    const auto advance = [&](int steps) {
        f.crowd.index(f.player.position);
        for (int i = 0; i < steps; ++i)
        {
            ++f.frame;
            f.advance();
        }
    };
    SECTION("Cloud hands follow the hero, absorb arrows, then release their stored force once")
    {
        learn(Art::Taiji, Form::First);
        f.player.unit->vitals.hp = 70;
        enemies.push_back(testTarget(f, 1, {100, 0}));
        advance(1);
        REQUIRE(f.fields.size() == 1);
        CHECK(enemies[0].momentum.x < 0);
        const int opening = f.player.damage[id(Art::Taiji)];
        f.player.position = {240, 0};
        for (int i = 0; i < 4; ++i) f.shoot({315, 0}, {}, 1);
        advance(ticks(.7f) - 1);
        CHECK(f.missiles.empty());
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields[0].position.x == 240);
        CHECK(f.fields[0].absorbed == 3);
        CHECK(f.player.damage[id(Art::Taiji)] == opening);
        CHECK(f.player.unit->vitals.hp == 70);
        advance(1);
        CHECK(f.fields.empty());
        CHECK(f.player.damage[id(Art::Taiji)] > 2 * opening);
        CHECK(f.player.unit->vitals.hp == 76);
    }
    SECTION("A cursor-aimed charged sun beam crosses the elite and detonates along its path, movement breaks the charge")
    {
        learn(Art::Sun, Form::Second);
        enemies = {testTarget(f, 1, {0, 80}), testTarget(f, 2, {320, 0}), testTarget(f, 3, {430, 0})};
        enemies[1].kind = Kind::Elite;
        f.manualAim = enemies[1].position - f.player.position;
        advance(ticks(.5f)-1);
        CHECK(f.player.damage[id(Art::Sun)] == 0);
        advance(1);
        CHECK(f.sunCharge() == 1);
        CHECK(f.missiles.empty());
        CHECK(enemies[0].unit->vitals.hp == 10000);
        CHECK(enemies[1].unit->vitals.hp < 10000);
        CHECK(enemies[2].unit->vitals.hp < 10000);
        REQUIRE(f.fields.size() == 6);
        CHECK(std::ranges::count(f.fields,GroundEffect::SunMark,&Field::effect) == 3);
        CHECK(f.fields[0].position.x < f.fields[2].position.x);
        f.player.previous = {-1, 0};
        f.player.cooldown[id(Art::Sun)] = 0;
        const int before = enemies[1].unit->vitals.hp;
        advance(1);
        CHECK(f.sunCharge() == 0);
        CHECK(enemies[1].unit->vitals.hp == before);
        CHECK(f.player.cooldown[id(Art::Sun)] == 0);
    }
    SECTION("Blood marks only pay out when crossed on landing")
    {
        learn(Art::Blood, Form::Hidden);
        f.player.unit->vitals.hp = 50;
        enemies = {testTarget(f, 1, {90, 0}), testTarget(f, 2, {-100, 0})};
        advance(1);
        CHECK(enemies[0].bloodMark > f.frame);
        CHECK(enemies[1].unit->vitals.hp == 10000);
        CHECK(f.player.unit->vitals.hp == 50);
        const int hp = enemies[0].unit->vitals.hp;
        f.dash();
        f.player.position = {170,0};
        f.player.landed = true;
        advance(1);
        CHECK(enemies[0].unit->vitals.hp < hp);
        CHECK(enemies[0].bloodMark == 0);
        CHECK(f.player.unit->vitals.hp == 54);
    }
    SECTION("Eight-way capture uses occupied positions and shares the targets between both boards")
    {
        learn(Art::Board, Form::Hidden);
        enemies = {testTarget(f, 1, {100,0}), testTarget(f,2,{120,90}), testTarget(f,3,{250,95})};
        advance(ticks(.5f));
        REQUIRE(f.fields.size() == 2);
        CHECK(f.fields[0].actors.size() + f.fields[1].actors.size() == 3);
        CHECK(f.player.damage[id(Art::Board)] == 0);
        advance(1);
        CHECK(f.fields.empty());
        for (auto& enemy : enemies) CHECK(enemy.unit->vitals.hp < 10000);
    }
    SECTION("Fast stones hold their attack until a critical hit")
    {
        learn(Art::Board, Form::Second);
        enemies = {testTarget(f, 1, {320,0}), testTarget(f,2,{320,100})};
        advance(1);
        REQUIRE(f.fields.size() == 2);
        CHECK(f.fields[0].effect == GroundEffect::Stone);
        CHECK(enemies[1].unit->vitals.hp == 10000);
        f.build.take({Gift::Technique,id(Art::Staff),3});
        f.build.take({Gift::Form,id(Art::Staff),id(Form::Hidden)});
        f.build.take({Gift::Inner,id(InnerSkill::Precision),3});
        f.build.take({Gift::Trait,id(Trait::Hawk)});
        advanceWhile([&]{ return !f.fields.empty(); },ticks(6),[&]{advance(1);});
        CHECK(f.record.crits > 0);
        CHECK(enemies[1].unit->vitals.hp < 10000);
    }
    SECTION("An evolved outward palm sweeps back after the first crest finishes")
    {
        learn(Art::Dragon, Form::Second);
        enemies = {testTarget(f, 1, {240, 0}), testTarget(f, 2, {-300, 0}), testTarget(f, 3, {320, 65})};
        advance(1);
        REQUIRE(f.palms.size() == 1);
        CHECK(f.player.damage[id(Art::Dragon)] == 0);
        advance(ticks(.25f));
        CHECK(f.palms[0].radius() == 237.5f);
        CHECK(enemies[0].momentum.x > 0);
        CHECK(enemies[2].unit->vitals.hp == 10000);
        advance(ticks(.25f));
        REQUIRE(f.palms.size() == 2);
        CHECK(f.palms.back().returning);
        CHECK(f.palms.back().forward.x < 0);
        CHECK(enemies[1].unit->vitals.hp == 10000);
        CHECK(enemies[2].unit->vitals.hp < 10000);
    }
}

TEST_CASE("Swarm migrates v3 saves with 12 feats", "[swarm][journey]")
{
    SaveFile save;
    std::filesystem::create_directories(save.path.parent_path());
    constexpr auto v3 = R"({
        "version":3,"insight":210,"runs":5,"victories":3,"equipped":2,
        "stages":[
            {"bestKills":520,"bestSeconds":270,"victories":1,"bestTier":1,"page":true,"courts":7},
            {"bestKills":600,"bestSeconds":300,"victories":1,"bestTier":1,"page":false,"courts":3},
            {"bestKills":710,"bestSeconds":330,"victories":1,"bestTier":2,"page":true,"courts":5},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false,"courts":0},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false,"courts":0},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false,"courts":0},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false,"courts":0},
            {"bestKills":0,"bestSeconds":0,"victories":0,"bestTier":-1,"page":false,"courts":0}
        ],
        "perks":[2,1,0,1,0,1],
        "feats":[100,500,12,4,2,120,1,0,25,60,2,3],
        "legacy":{
            "artifacts":3,"secrets":5,"deeds":1,
            "ranks":[1,0,0,0,0,0,0,0,0,0,0,0],"worn":[0,-1,-1],"tracked":0,
            "stories":[{"step":1,"progress":0},{"step":0,"progress":0},{"step":0,"progress":0},
                       {"step":0,"progress":0},{"step":0,"progress":0},{"step":0,"progress":0}]
        },
        "pressureLimit":2,"pressure":1
    })";
    std::ofstream(save.path) << v3;
    const auto migrated = loadProfile(save.path);
    REQUIRE(migrated);
    CHECK(migrated->version == Profile::Version);
    CHECK(migrated->insight == 210);
    CHECK(migrated->pressureLimit == 2);
    CHECK(migrated->pressure == 1);
    CHECK(migrated->achieved(Feat::First));
    CHECK(migrated->achieved(Feat::Vanquisher));
    CHECK(migrated->feats[id(Feat::Conqueror)] == 3);
    CHECK(migrated->feats[id(Feat::SecretInnRare)] == 0);
    CHECK(migrated->achievedCount() == 10);
    CHECK(migrated->unlocked(Hero::Beggar));
    CHECK_FALSE(migrated->unlocked(Hero::Trickster));
    REQUIRE(saveProfile(save.path, *migrated));
    const auto reloaded = loadProfile(save.path);
    REQUIRE(reloaded);
    CHECK(reloaded->feats == migrated->feats);
}

TEST_CASE("The Foshan challenge requires the right hero, stage and a deliberate refusal", "[swarm][journey][encounters]")
{
    for (const auto run : {Expedition{.hero = Hero::Fox, .stage = Stage::Peach},
        Expedition{.hero = Hero::Fox, .stage = Stage::Snow}, Expedition{.stage = Stage::Peach}})
    {
        CAPTURE(run.hero, run.stage);
        TestGame game(run);
        auto& f = game.combat();
        f.world.openShrine();
        enter(game, Source::Shrine);
        if (run.hero == Hero::Fox && run.stage == Stage::Peach)
        {
            REQUIRE(f.world.hiddenSite());
            CHECK_FALSE(f.hiddenMark());
            game.choose(0);
            f.player.position = *f.world.hiddenSite();
            nextStep(game, {.guard = true});
            CHECK_FALSE(f.hiddenMark());
        }
        else
        {
            CHECK_FALSE(f.hiddenMark());
            REQUIRE(game.passEquipment());
        }
        CHECK_FALSE(f.secretFound);
        CHECK(std::ranges::count(f.crowd.enemies, Kind::FengGuard, &Enemy::kind) == 0);
    }
}

TEST_CASE("Foshan's first battle hides behind the Fox declining the Peach shrine", "[swarm][journey][encounters]")
{
    TestGame game({.hero = Hero::Fox, .stage = Stage::Peach, .seed = 124});
    auto& f = game.combat();
    followTrial(game, Source::Bell);
    REQUIRE(f.world.shrineOpen());
    enter(game, Source::Shrine);
    REQUIRE(game.passEquipment());
    CHECK_FALSE(game.passEquipment());
    CHECK(f.record.finds.shrine);
    CHECK(f.record.treasure >= 8);
    REQUIRE(f.hiddenMark());
    CHECK_FALSE(game.duel());
    f.player.position = *f.hiddenMark();
    nextStep(game);
    CHECK_FALSE(f.secretFound);
    nextStep(game, {.guard = true});
    CHECK_FALSE(f.hiddenMark());
    CHECK(game.notice() == Notice::FengGuards);
    REQUIRE(game.duel());
    CHECK(std::string_view(game.opponent(game.duel()).name) == "鳳府家丁");
    CHECK(game.nextEncounter() == ChampionInterval);
    auto& enemies = f.crowd.enemies;
    REQUIRE(std::ranges::count(enemies, Kind::FengGuard, &Enemy::kind) == 4);
    auto guards = enemies | std::views::filter([](const Enemy& e) { return e.kind == Kind::FengGuard; });
    for (const auto& e : guards)
    {
        CHECK(e.strong());
        CHECK(e.charges());
        CHECK(e.unit->vitals.hp >= 26000);
        CHECK(e.unit->headId == f.catalog.garrisons[id(FengUniform)].ranks[0].head);
        CHECK_FALSE(f.world.wallAt(e.position, e.radius));
    }
    SECTION("A telegraphed charge can be caught and returned to patch the whole party")
    {
        f.player.cooldown.fill(ticks(10));
        f.player.guard = f.player.guardDelay = 0;
        auto& first = guards.front();
        const int serial = first.serial;
        first.position = f.player.position + Pointf{105,0};
        first.cooldown = 1;
        nextStep(game);
        REQUIRE(first.winding > 0);
        CHECK(std::ranges::count_if(guards, [](const Enemy& e) { return e.winding > 0; }) == 1);
        advanceWhile([&] { return first.winding > 1; }, ticks(1), [&] { nextStep(game); });
        nextStep(game, {.guard = true});
        advanceWhile([&] { return f.player.held == Counter::Count; }, 15, [&] { nextStep(game); });
        REQUIRE(f.player.held == Counter::Edge);
        CHECK(f.player.borrowedPower == 150);
        CHECK_FALSE(f.fengPatched);
        nextStep(game, {.counter = true});
        advanceWhile([&] { return !f.fengPatched; }, ticks(.5f), [&] { nextStep(game); });
        CHECK(game.notice() == Notice::FengPatch);
        const auto other = std::ranges::find_if(enemies, [serial](const Enemy& e) {
            return e.kind == Kind::FengGuard && e.serial != serial;
        });
        REQUIRE(other != enemies.end());
        other->position = f.player.position + Pointf{34,0};
        other->aim = {-1,0};
        other->winding = 0;
        other->charging = 10;
        f.player.held = Counter::Count;
        nextStep(game, {.move = {1,0}, .dash = true});
        CHECK(f.player.held == Counter::Edge);
        CHECK(f.player.borrowedPower < 150);
    }
    SECTION("The fourth kill awards equipment once and the dream lord still decides victory")
    {
        for (auto& guard : guards) guard.unit->vitals.hp = 0;
        nextStep(game);
        CHECK(f.record.fengGuardsDefeated == 4);
        CHECK(f.record.champions == 0);
        CHECK_FALSE(f.record.recovered);
        CHECK(game.outcome() == Outcome::Playing);
        CHECK(game.notice() == Notice::FengDefeated);
        f.frame += ticks(5);
        nextStep(game);
        REQUIRE(game.offer());
        CHECK(game.offer()->cards[0].gift == Gift::Gear);
        REQUIRE(game.passEquipment());
        f.frame = ticks(float(game.bossTime()))-1;
        nextStep(game);
        REQUIRE(game.duel());
        CHECK(game.duel()->kind == Kind::Boss);
        Profile profile;
        CHECK(profile.settle(f.expedition, Outcome::Retreat, f.record).achieved[id(Feat::SecretFoshan)]);
        CHECK_FALSE(profile.settle(f.expedition, Outcome::Retreat, f.record).achieved[id(Feat::SecretFoshan)]);
    }
    SECTION("The dream lord takes priority even if every guard survives")
    {
        f.frame = ticks(float(game.bossTime())) - 1;
        nextStep(game);
        REQUIRE(game.duel());
        CHECK(game.duel()->kind == Kind::Boss);
        CHECK(std::ranges::count(enemies, Kind::FengGuard, &Enemy::kind) == 4);
        CHECK(game.outcome() == Outcome::Playing);
    }
}

namespace
{
constexpr std::array HiddenStages{
    std::pair{Stage::Bamboo, Tier::Veteran}, std::pair{Stage::Summit, Tier::Veteran},
    std::pair{Stage::Sanctum, Tier::Abyss}, std::pair{Stage::Pass, Tier::Abyss}
};

void performRitual(TestGame& game)
{
    auto& f = game.combat();
    REQUIRE(f.hiddenMark());
    const auto mark = *f.hiddenMark();
    const auto walk = [&](Pointf offset) {
        const auto target = mark + offset;
        advanceWhile([&] { return lengthSquared(target-f.player.position) > 4*4; }, ticks(1),
            [&] { nextStep(game, {.move = target-f.player.position}); });
    };
    f.player.position = mark;
    switch (f.expedition.stage)
    {
    case Stage::Bamboo:
        for (int i = 0; i < ticks(3); ++i) nextStep(game);
        break;
    case Stage::Summit:
        walk({-35,0});
        walk({35,0});
        walk({-35,0});
        break;
    case Stage::Sanctum:
        walk({0,-52});
        walk({52,0});
        walk({0,52});
        walk({-52,0});
        walk({0,-52});
        break;
    case Stage::Pass:
        f.player.position = mark + Pointf{0,150};
        nextStep(game, {.move = {0,-1}, .dash = true});
        advanceWhile([&] { return f.player.dash > 0; }, ticks(1), [&] { nextStep(game); });
        break;
    default: FAIL("Stage has no solo ritual");
    }
}
}

TEST_CASE("Uncharted encounters need the whole ritual in a remote reachable spot", "[swarm][map][encounters]")
{
    for (auto [stage, tier] : HiddenStages)
        for (auto seed : {31u, 124u})
        {
            CAPTURE(stage, seed);
            TestGame game({.stage = stage, .tier = tier, .seed = seed});
            auto& f = setup(game);
            REQUIRE(f.hiddenMark());
            const auto mark = *f.hiddenMark();
            CHECK(f.world.contains(mark));
            CHECK_FALSE(f.world.wallAt(mark, 92));
            CHECK(lengthSquared(mark) > 2000*2000);
            for (const auto& site : f.world.sites()) CHECK(lengthSquared(site.position-mark) > 400*400);
            f.player.position = mark;
            for (int i = 0; i < ticks(3)-1; ++i) nextStep(game);
            CHECK_FALSE(f.secretFound);
            f.player.position = mark + Pointf{30,0};
            nextStep(game, {.move = {1,0}});
            CHECK_FALSE(f.secretFound);
            f.player.position = mark + Pointf{0,125};
            nextStep(game);
            performRitual(game);
            REQUIRE(f.secretFound);
            CHECK_FALSE(f.hiddenMark());
            REQUIRE(game.duel());
            CHECK(game.duel()->kind == Kind::HiddenBoss);
            CHECK_FALSE(f.world.wallAt(game.duel()->position, game.duel()->radius-1));
            CHECK(f.world.contains(game.duel()->position));
            CHECK(game.duel()->unit->headId == f.catalog.hiddenBosses[id(stage)].head);
            CHECK(std::string_view(game.opponent(game.duel()).name) == HiddenFights[id(stage)].foe.name);
        }
}

TEST_CASE("Only eligible difficulties generate a secret site, even with pressure or a known map", "[swarm][map][encounters]")
{
    for (auto [stage, first] : HiddenStages)
        for (auto tier : {Tier::Story, Tier::Normal, Tier::Veteran, Tier::Abyss})
        {
            CAPTURE(stage, tier);
            Expedition run{.stage = stage, .tier = tier, .seed = 124};
            run.pressure = PressureMax;
            run.legacy.artifacts = 1 << id(Artifact::Map);
            TestGame game(run);
            const auto& f = game.fight();
            CHECK(f.world.hiddenSite().has_value() == (tier >= first));
            CHECK(f.hiddenMark().has_value() == (tier >= first));
        }
}

TEST_CASE("Foshan is open at every difficulty but the upper tiers require the counter", "[swarm][encounters]")
{
    for (auto tier : {Tier::Story, Tier::Normal, Tier::Veteran, Tier::Abyss})
    {
        CAPTURE(tier);
        TestGame game({.hero = Hero::Fox, .stage = Stage::Peach, .tier = tier, .seed = 124});
        auto& f = game.combat();
        f.world.openShrine();
        enter(game, Source::Shrine);
        REQUIRE(game.passEquipment());
        REQUIRE(f.hiddenMark());
        f.player.position = *f.hiddenMark();
        f.player.cooldown.fill(ticks(10));
        nextStep(game, {.guard = true});
        auto guards = f.crowd.enemies | std::views::filter([](const Enemy& e) { return e.kind == Kind::FengGuard; });
        REQUIRE(std::ranges::distance(guards) == 4);
        for (auto& guard : guards)
        {
            f.explode(guard.position);
            CHECK((guard.unit->vitals.hp == guard.unit->vitals.maxHp) == (tier >= Tier::Veteran));
        }
        f.player.held = Counter::Edge;
        nextStep(game, {.counter = true});
        advanceWhile([&] { return !f.fengPatched; }, ticks(1), [&] { nextStep(game); });
        nextStep(game);
        nextStep(game);
        for (auto& guard : guards)
        {
            const int hp = guard.unit->vitals.hp;
            f.explode(guard.position);
            CHECK(guard.unit->vitals.hp < hp);
        }
    }
}

TEST_CASE("The last punch of the secret combo locks on late and leaves time to dodge", "[swarm][encounters]")
{
    TestGame game({.stage = Stage::Summit, .tier = Tier::Veteran, .seed = 124});
    auto& f = setup(game);
    f.player.cooldown.fill(ticks(12));
    performRitual(game);
    REQUIRE(game.duel());
    const auto& enemy = *game.duel();
    for (int combo = 1; combo <= 3; ++combo)
    {
        advanceWhile([&] { return enemy.winding == 0; }, ticks(3), [&] { nextStep(game); });
        const auto start = f.player.position;
        advanceWhile([&] { return enemy.winding > 0; }, ticks(1), [&] {
            nextStep(game, {.move = {float(combo%2 ? -1 : 1),0}});
        });
        const auto shock = std::ranges::find(f.fields, enemy.power*(combo == 3 ? 3 : 2), &Field::damage);
        REQUIRE(shock != f.fields.end());
        CHECK(shock->hostile);
        CHECK(shock->life >= ticks(.45f));
        CHECK((shock->position-start).norm() > 50);
        CHECK((shock->position-f.player.position).norm() < 1);
        CHECK(shock->radius == (combo == 3 ? 196.f : 112.f));
    }
}

TEST_CASE("The trigram needs a clockwise circuit before the dream lord arrives", "[swarm][encounters]")
{
    TestGame game({.stage = Stage::Sanctum, .tier = Tier::Abyss, .seed = 124});
    auto& f = setup(game);
    REQUIRE(f.hiddenMark());
    const auto mark = *f.hiddenMark();
    const auto step = [&](Pointf offset) {
        f.player.position = mark+offset;
        nextStep(game);
        REQUIRE_FALSE(f.secretFound);
    };
    for (auto offset : {Pointf{0,-50}, {-50,0}, {0,50}, {50,0}, {0,-50}}) step(offset);
    step({0,0});
    for (auto offset : {Pointf{0,-50}, {50,0}, {0,50}, {-50,0}}) step(offset);
    f.frame = ticks(float(game.bossTime()))-1;
    step({0,-50});
    CHECK_FALSE(f.hiddenMark());
    REQUIRE(game.duel());
    CHECK(game.duel()->kind == Kind::Boss);
}

TEST_CASE("Hidden fights punish standing still at their first available tier and leave the lord's clock running", "[swarm][encounters]")
{
    for (auto [stage, tier] : HiddenStages)
    DYNAMIC_SECTION("Stage " << id(stage))
    {
        CAPTURE(stage);
        TestGame game({.stage = stage, .tier = tier, .seed = 124});
        auto& f = setup(game);
        performRitual(game);
        REQUIRE(game.duel());
        const auto* enemy = game.duel();
        REQUIRE(enemy->kind == Kind::HiddenBoss);
        CHECK(enemy->power >= 80);
        CHECK(enemy->unit->vitals.maxHp >= 120000);
        advanceWhile([&] { return !enemy->pattern; }, ticks(2), [&] { nextStep(game); });
        CHECK(std::ranges::any_of(f.fields, [](const Field& field) { return field.hostile && field.life > 0; }));
        if (stage == Stage::Bamboo)
            CHECK(std::ranges::count(f.crowd.enemies, Kind::Star, &Enemy::kind) == 36);
        if (stage == Stage::Pass || stage == Stage::Summit) CHECK(enemy->winding > 0);
        if (stage == Stage::Sanctum) CHECK(f.missiles.size() >= 10);
        SECTION("No passive early clear")
        {
            f.player.unit->invincible = 0;
            advanceWhile([&] { return game.outcome() == Outcome::Playing; }, ticks(12), [&] { nextStep(game); });
            CHECK(game.outcome() == Outcome::Defeat);
            CHECK(f.record.hiddenVictory == Feat::Count);
        }
        SECTION("The lord takes the bar")
        {
            f.frame = ticks(float(game.bossTime()))-1;
            nextStep(game);
            REQUIRE(game.duel());
            CHECK(game.duel()->kind == Kind::Boss);
            CHECK(std::ranges::count(f.crowd.enemies, Kind::HiddenBoss, &Enemy::kind) == 1);
        }
    }
}

TEST_CASE("A packed field delays star arrivals without skipping any of them", "[swarm][encounters][stress]")
{
    TestGame game({.stage = Stage::Bamboo, .tier = Tier::Veteran, .seed = 124});
    auto& f = setup(game);
    f.player.cooldown.fill(ticks(60));
    f.player.position = *f.hiddenMark();
    for (int i = 1; i < ticks(3); ++i) nextStep(game);
    for (int i = int(f.crowd.enemies.size()); i < Crowd::Capacity-2; ++i)
        f.spawn({.position = f.player.position + Pointf{float(35*(i%40-20)), float(35*(i/40-20))},
            .serial = 10000+i, .radius = 11, .pursuer = true}, 100);
    nextStep(game);
    REQUIRE(game.duel());
    CHECK(game.duel()->unit->invincible > 0);
    CHECK_FALSE(std::ranges::contains(f.crowd.enemies, Kind::Star, &Enemy::kind));
    for (auto& enemy : f.crowd.enemies)
        if (enemy.serial >= 10000) enemy.unit->vitals.hp = 0;
    nextStep(game);
    nextStep(game);
    CHECK(std::ranges::count(f.crowd.enemies, Kind::Star, &Enemy::kind) == 36);
    CHECK(f.starsDefeated == 0);
}

TEST_CASE("Tower keys stay distinct and reachable inside halls and at the edge of the map", "[swarm][encounters][map]")
{
    World world({.stage = Stage::Sanctum, .tier = Tier::Abyss, .seed = 124});
    const auto check = [&](Pointf from) {
        world.resolve(from, Player::Radius, {});
        world.routeTo(from);
        for (auto seal : TowerSeals)
        {
            TowerGate gate{seal};
            gate.place(world, from);
            for (int i = 0; i < 3; ++i)
            {
                auto p = gate.keys[i];
                CAPTURE(from.x, from.y, seal.floor, i, p.x, p.y);
                CHECK(world.contains(p));
                CHECK_FALSE(world.wallAt(p, Player::Radius-1));
                CHECK((world.arrival(from,p)-p).norm() < 1);
                CHECK((p-gate.door).norm() > 2*TowerGate::Touch);
                CHECK((p-gate.keys[(i+1)%3]).norm() > 2*TowerGate::Touch);
            }
        }
    };
    check(*world.hiddenSite());
    check(*world.hiddenSite()+Pointf{0,-48});
    for (const auto& room : world.rooms())
    {
        check(room.center);
        check(room.door(1));
    }
}

TEST_CASE("The tower asks for a matching key and a return trip before the seal breaks", "[swarm][encounters]")
{
    TestGame game({.stage = Stage::Sanctum, .tier = Tier::Abyss, .seed = 124});
    auto& f = setup(game);
    f.player.cooldown.fill(ticks(60));
    performRitual(game);
    REQUIRE(game.duel());
    auto& target = *game.duel()->unit;
    const int limit = target.damage.minimumHp;
    target.vitals.hp = limit+1;
    f.explode(game.duel()->position);
    REQUIRE(f.tower);
    const auto gate = *f.tower;
    REQUIRE(gate.seal.floor == 2);
    for (int i = 0; i < 3; ++i)
    {
        CHECK(f.world.contains(gate.keys[i]));
        CHECK_FALSE(f.world.wallAt(gate.keys[i], Player::Radius-1));
        CHECK_FALSE(f.world.wallAt(gate.keys[i]+Pointf{0,106}, TowerGate::Touch));
        CHECK((gate.keys[i]-gate.keys[(i+1)%3]).norm() > 2*TowerGate::Touch);
    }
    const auto wrong = (gate.seal.color+1)%3;
    f.player.position = gate.keys[wrong];
    nextStep(game);
    REQUIRE(f.tower);
    CHECK(f.tower->taken[wrong]);
    CHECK_FALSE(f.tower->hasKey());
    CHECK(std::ranges::any_of(f.fields, [&](const Field& field) {
        return field.hostile && lengthSquared(field.position-gate.keys[wrong]) < 1;
    }));
    f.player.position = gate.door;
    for (int i = 0; i < ticks(1); ++i) nextStep(game);
    f.explode(game.duel()->position);
    CHECK(target.vitals.hp == limit);
    const auto walk = [&](Pointf to) {
        advanceWhile([&] { return (to-f.player.position).norm() > 5; }, ticks(2),
            [&] { nextStep(game, {.move = to-f.player.position}); });
    };
    walk(gate.keys[gate.seal.color]);
    REQUIRE(f.tower);
    CHECK(f.tower->hasKey());
    walk(gate.door);
    REQUIRE_FALSE(f.tower);
    CHECK(target.invincible == 0);
    f.explode(game.duel()->position);
    CHECK(target.vitals.hp < limit);
}

TEST_CASE("Secret phase floors, equipment and achievements require the last capture", "[swarm][encounters][journey]")
{
    Profile profile;
    for (auto [stage, tier] : HiddenStages)
    {
        CAPTURE(stage);
        TestGame game({.stage = stage, .tier = tier, .seed = 124});
        auto& f = setup(game);
        f.player.cooldown.fill(ticks(60));
        performRitual(game);
        const auto& secret = HiddenFights[id(stage)];
        REQUIRE(game.duel());
        const auto& enemy = *game.duel();
        REQUIRE(enemy.kind == Kind::HiddenBoss);
        REQUIRE(enemy.phases == secret.phases);
        if (stage == Stage::Pass) CHECK(enemy.phases == 7);
        if (stage == Stage::Sanctum) CHECK(enemy.phases == 15);
        if (stage == Stage::Summit) CHECK(std::string_view(game.opponent(&enemy).name) == "小蝦米");
        auto& target = *enemy.unit;
        std::vector<int> sealedFloors;
        std::set<int> fighters{target.fighterId};
        for (int phase = 0; phase < enemy.phases; ++phase)
        {
            CAPTURE(phase);
            REQUIRE(enemy.phase == phase);
            CHECK(f.record.hiddenVictory == Feat::Count);
            if (stage == Stage::Bamboo)
            {
                const int count = phase == 2 ? 35 : 36;
                REQUIRE(std::ranges::count(f.crowd.enemies, Kind::Star, &Enemy::kind) == count);
                const int hp = target.vitals.hp;
                f.explode(enemy.position);
                CHECK(target.vitals.hp == hp);
                for (auto& e : f.crowd.enemies)
                    if (e.kind == Kind::Star)
                    {
                        CHECK(fighters.insert(e.unit->fighterId).second);
                        e.unit->vitals.hp = 0;
                    }
                nextStep(game);
                CHECK(f.starsDefeated == starTarget(phase));
                // The test explodes the boss between ticks, after the stars were removed.
                f.crowd.index(f.player.position);
            }
            if (f.tower)
            {
                const auto gate = *f.tower;
                sealedFloors.push_back(gate.seal.floor);
                f.player.position = gate.keys[gate.seal.color];
                nextStep(game);
                REQUIRE(f.tower);
                REQUIRE(f.tower->hasKey());
                f.player.position = gate.door;
                nextStep(game);
                REQUIRE_FALSE(f.tower);
            }
            target.invincible = 0;
            const int floor = target.damage.minimumHp;
            target.vitals.hp = floor + 1;
            f.explode(enemy.position);
            REQUIRE(target.vitals.hp == floor);
            if (floor)
            {
                REQUIRE(target.invincible > 0);
                f.explode(enemy.position);
                CHECK(target.vitals.hp == floor);
                CHECK(target.damage.minimumHp < floor);
                nextStep(game);
                CHECK(enemy.pattern > 0);
            }
        }
        nextStep(game);
        if (stage == Stage::Bamboo) CHECK(f.starsDefeated+1 == 108);
        if (stage == Stage::Sanctum) CHECK(sealedFloors == std::vector<int>{2,10,11,12,13});
        CHECK(f.record.hiddenVictory == secret.feat);
        CHECK(game.outcome() == Outcome::Playing);
        CHECK(f.record.champions == 0);
        CHECK_FALSE(f.hiddenMark());
        REQUIRE(game.offer());
        REQUIRE(game.offer()->cards.front().gift == Gift::Gear);
        REQUIRE(game.passEquipment());
        CHECK_FALSE(game.offer());
        CHECK(profile.settle(f.expedition, Outcome::Retreat, f.record).achieved[id(secret.feat)]);
        CHECK_FALSE(profile.settle(f.expedition, Outcome::Retreat, f.record).achieved[id(secret.feat)]);
    }
}

TEST_CASE("The prequel companions brew medicine at the next pool after tempering", "[swarm][journey]")
{
    TestGame game({.seed = 124});
    auto& f = game.combat();
    enter(game, Source::Spring);
    choosePending(game);
    f.build.take({Gift::Gear, id(Gear::Silk), 1});
    enter(game, Source::Forge);
    REQUIRE(game.offer()->cards[0].gift == Gift::Temper);
    game.choose(0);
    f.player.unit->vitals.hp = 1;
    const auto pool = std::ranges::find_if(f.world.sites(), [](const Landmark& site) {
        return site.source == Source::Spring && !site.visited;
    });
    REQUIRE(pool != f.world.sites().end());
    f.player.position = pool->position;
    nextStep(game);
    CHECK(f.record.brewedMedicine);
    CHECK(game.notice() == Notice::Medicine);
    CHECK(f.player.unit->vitals.hp == f.build.stats().life);
    Profile profile;
    CHECK(profile.settle(f.expedition, Outcome::Retreat, f.record).achieved[id(Feat::SecretPrequel)]);
}

TEST_CASE("Iron Heart secrets distinguish a single expedition from four signed manuscripts", "[swarm][journey]")
{
    Profile profile;
    for (const auto stage : {Stage::Peach, Stage::Snow, Stage::Sanctum, Stage::Peach, Stage::Temple})
        CHECK_FALSE(profile.settle({.stage = stage}, Outcome::Defeat, {.recovered = true}).achieved[id(Feat::SecretDream)]);
    CHECK(profile.feats[id(Feat::SecretDream)] == 3);
    CHECK(profile.settle({.stage = Stage::Pass}, Outcome::Defeat, {.recovered = true}).achieved[id(Feat::SecretDream)]);
    const Record partial{.fengGuardsDefeated = 3};
    for (int i = 0; i < 2; ++i)
        CHECK_FALSE(profile.settle({}, Outcome::Defeat, partial).achieved[id(Feat::SecretFoshan)]);
    Record escort;
    escort.finds.wonBell = true;
    escort.finds.shipped[id(Gear::Silk)] = 2;
    Expedition run{.stage = Stage::Summit, .tier = Tier::Veteran};
    CHECK_FALSE(profile.settle(run, Outcome::Retreat, escort).achieved[id(Feat::SecretEscort)]);
    escort.finds.shipped[id(Gear::Rainbow)] = 2;
    run.tier = Tier::Normal;
    CHECK_FALSE(profile.settle(run, Outcome::Retreat, escort).achieved[id(Feat::SecretEscort)]);
    run.tier = Tier::Veteran;
    CHECK(profile.settle(run, Outcome::Retreat, escort).achieved[id(Feat::SecretEscort)]);
}

TEST_CASE("Swarm imports exactly 100 v4 or 104 v5 feats without shifting unlocks", "[swarm][journey]")
{
    for (const auto [version, count] : {std::pair{4, 100}, std::pair{5, 104}})
    {
        CAPTURE(version, count);
        Profile old{.insight = 317, .pressureLimit = 3, .pressure = 2};
        old.feats[id(Feat::First)] = 47;
        old.feats[id(Feat::SecretBloodCity)] = 1;
        if (version == 5) old.feats[id(Feat::SecretPrequel)] = 1;
        old.stages[id(Stage::Peach)].page = true;
        const auto current = serializeProfile(old);
        REQUIRE(current);
        auto data = *current;
        const auto end = data.find(']', data.find("\"feats\""));
        auto last = end;
        for (int i = count; i < id(Feat::Count); ++i) last = data.rfind(',', last-1);
        data.erase(last, end-last);
        CHECK_FALSE(parseProfile(data));
        data[data.find_first_of("0123456789", data.find("\"version\""))] = char('0'+version);
        const auto migrated = parseProfile(data);
        REQUIRE(migrated);
        CHECK(serializeProfile(*migrated) == current);
        CHECK(migrated->unlocked(Hero::Outcast));
        const auto previous = data.rfind(',', last-1);
        data.erase(previous, last-previous);
        CHECK_FALSE(parseProfile(data));
    }
}

TEST_CASE("Swarm achievements unlock all 8 hidden heroes, Easter eggs and global XP bonus", "[swarm][journey]")
{
    REQUIRE(id(Feat::Count) == 108);
    Profile complete;
    for (int i = 0; i < id(Feat::Count); ++i) complete.feats[i] = Feats[i].goal;
    CHECK(complete.achievedCount(FeatGroup::Secrets) == 26);
    CHECK(std::abs(complete.masteryXpBonus() - .54f) < .001f);
    std::set<Feat> heroUnlocks;
    for (int i = 0; i < id(Hero::Count); ++i)
    {
        const auto& hero = Heroes[i];
        CHECK(*hero.name);
        CHECK(*hero.powerName);
        CHECK(*hero.powerDesc);
        if (hero.hidden)
        {
            REQUIRE(hero.requirement != Feat::Count);
            CHECK(Feats[id(hero.requirement)].hidden());
            CHECK(heroUnlocks.insert(hero.requirement).second);
        }
    }
    CHECK(heroUnlocks.size() == id(Hero::Count) - HeroCoreCount);
    for (int i = 0; i < id(Feat::Count); ++i)
    {
        const auto& feat = Feats[i];
        CHECK(*feat.name);
        CHECK(*feat.description);
        CHECK(feat.goal > 0);
        if (feat.hidden())
        {
            CHECK(*feat.clue);
            CHECK(*feat.flavor);
            CHECK(feat.rewardInsight() == 35);
        }
        else CHECK(feat.rewardInsight() == 25);
    }

    Profile p;
    CHECK(p.achievedCount() == 0);
    CHECK(p.masteryXpBonus() == 0.f);
    for (int i = HeroCoreCount; i < id(Hero::Count); ++i)
        CHECK_FALSE(p.unlocked(Hero(i)));

    // 1996 KYS (韋小寶 & 周伯通 & 河洛老客 & 十重返璞 & 東海霹靂)
    {
        Expedition run{.hero = Hero::Wanderer, .legacy = p.legacy};
        run.legacy.artifacts |= 1 << id(Artifact::Map);
        Record rec{.kills = 520, .thornHits = 10, .bombBursts = 20, .artsLearned = 1,
            .hasTwinsRelic = true, .hasKeyAndBomb = true};
        const auto r = p.settle(run, Outcome::Victory, rec);
        CHECK(r.achieved[id(Feat::SecretFistOnly)]);
        CHECK(r.achieved[id(Feat::SecretInnRare)]);
        CHECK(r.achieved[id(Feat::SecretLowAptitude)]);
        CHECK(r.achieved[id(Feat::SecretBlindMap)]);
        CHECK(r.achieved[id(Feat::SecretThunderIsle)]);
        CHECK(p.unlocked(Hero::Trickster));
        CHECK(p.unlocked(Hero::Imp));
    }

    // 鐵血丹心 (王語嫣 & 蒼龍逐日 & 鐵血丹心 & 草莽江湖)
    {
        Expedition run{.hero = Hero::Beggar, .stage = Stage::Pass, .tier = Tier::Veteran, .pressure = 3};
        Record rec{.kills = 517, .activeLinks = 3, .evolvedMask = 1 << id(Art::Dragon),
            .hasPairing = true, .hasFullSuit3 = false, .hasNineYang = true};
        const auto r = p.settle(run, Outcome::Victory, rec);
        CHECK(r.achieved[id(Feat::SecretSwimmingFish)]);
        CHECK(r.achieved[id(Feat::SecretAzureDragon)]);
        CHECK(r.achieved[id(Feat::SecretIronHeart)]);
        CHECK(r.achieved[id(Feat::SecretGrassroots)]);
        CHECK(p.unlocked(Hero::Scholar));
    }

    // scarsty / 機器貓 / bttt (阿青 & 見招拆招 & 蒼炎重鑄 & 百寶靈囊)
    {
        Expedition run{.hero = Hero::Swordsman, .stage = Stage::Sanctum, .page = Stage::Bamboo};
        Record rec{.relics = RelicLimit, .counters = 10, .counterMask = 0b111, .tempers = 2, .hasAllGearSlots = true};
        const auto r = p.settle(run, Outcome::Victory, rec);
        CHECK(r.achieved[id(Feat::SecretPoetryBlade)]);
        CHECK(r.achieved[id(Feat::SecretParryTrio)]);
        CHECK(r.achieved[id(Feat::SecretForgeReborn)]);
        CHECK(r.achieved[id(Feat::SecretPocketCat)]);
        CHECK(p.unlocked(Hero::Swordmaiden));
    }

    // Legendary hidden hero unlocks (掃地老僧, 東方不敗, 石破天, 狄雲)
    {
        p.settle({.stage = Stage::Temple, .tier = Tier::Normal}, Outcome::Victory, {});
        p.settle({.stage = Stage::Palace}, Outcome::Victory, {.reflected = 10});
        p.settle({}, Outcome::Victory, {.rerollsUsed = 0, .hasTaixuanMax = true});
        p.settle({}, Outcome::Victory, {.halfHpBossKill = true, .hasBloodArt = true});
        CHECK(p.unlocked(Hero::Monk));
        CHECK(p.unlocked(Hero::Invincible));
        CHECK(p.unlocked(Hero::Simpleton));
        CHECK(p.unlocked(Hero::Outcast));
    }

    // Global XP mastery bonus scales with achieved feats.
    const Build base(Hero::Wanderer, {});
    const Build mastered(Hero::Wanderer, {}, Stage::Count, {}, {}, p.achievedCount());
    CHECK(mastered.stats().experience > base.stats().experience);
    CHECK(std::abs((mastered.stats().experience - base.stats().experience) - p.masteryXpBonus()) < .001f);
}

TEST_CASE("Every Swarm hero carries a distinct mechanical signature power", "[swarm][combat]")
{
    SECTION("Swordsman counter resets dash cooldown and grants SwordGuard")
    {
        TestCombat f({.hero = Hero::Swordsman});
        f.dash();
        REQUIRE(f.player.dashDelay > 0);
        f.player.held = Counter::Edge;
        f.returnMove();
        CHECK(f.player.dashDelay == 0);
        CHECK(f.player.unit->status.has(KysChess::BattleStatusKind::SwordGuard));
        CHECK(f.record.counters == 1);
        CHECK(f.record.counterMask == (1 << id(Counter::Edge)));
    }
    SECTION("Prince dash dodge fires 3 meridian bolts and speeds up")
    {
        TestCombat f({.hero = Hero::Prince});
        f.crowd.enemies = {testTarget(f, 1, {200, 0})};
        f.dash();
        CHECK_FALSE(f.wound(10, Counter::Mirror));
        CHECK(f.player.held == Counter::Mirror);
        CHECK(f.missiles.size() == 3);
        CHECK(f.heroMoveMultiplier() > 1.2f);
    }
    SECTION("Trickster smoke escape prevents lethal damage without consuming Snow Lotus")
    {
        TestCombat f({.hero = Hero::Trickster});
        f.build.take({Gift::Treasure, id(Relic::Snow)});
        f.refreshBuild();
        CHECK(f.build.rerolls() == 6);
        CHECK(f.build.banishes() == 4);
        CHECK(f.wound(9999, Counter::Edge));
        CHECK(f.player.unit->alive);
        CHECK(f.player.unit->vitals.hp > 0);
        CHECK_FALSE(f.player.revived);
        CHECK(f.player.dash > 0);
    }
    SECTION("Scholar unlocks harmonies and technique links one rank earlier and gains power")
    {
        Studies all;
        all.heroes.fill(true);
        all.stages.fill(true);
        Build scholar(Hero::Scholar, {}, Stage::Count, {}, all);
        scholar.take({Gift::Technique, id(Art::Fist), 2});
        scholar.take({Gift::Inner, id(InnerSkill::Vitality), 1});
        CHECK(scholar.harmonious(Art::Fist));
        const float basePower = scholar.stats().power;
        scholar.setActiveLinks(3);
        CHECK(scholar.stats().power > basePower + .2f);
    }
    SECTION("Monk golden wall deflects hostile projectiles and tracks wallDeflects")
    {
        TestCombat f({.hero = Hero::Monk});
        f.shoot({80, 0}, {-100, 0}, 10);
        f.crowd.index(f.player.position);
        f.advance();
        CHECK(f.record.wallDeflects == 1);
        CHECK(f.missiles.empty());
    }
    SECTION("Invincible dash unleashes 6 piercing needles")
    {
        TestCombat f({.hero = Hero::Invincible});
        f.dash();
        CHECK(f.record.needleDashes == 1);
        CHECK(f.missiles.size() == 6);
    }
    SECTION("Imp triggers bonus dual-cast on every 3rd art cast")
    {
        TestCombat f({.hero = Hero::Imp});
        f.crowd.enemies = {testTarget(f, 1, {100, 0})};
        f.crowd.index(f.player.position);
        for (int cast = 0; cast < 3; ++cast)
        {
            f.player.cooldown.fill(0);
            f.advance();
        }
        CHECK(f.record.twinProcs == 1);
    }
    SECTION("Outcast revives once via innate Shenzhao without needing Snow Lotus")
    {
        TestCombat f({.hero = Hero::Outcast});
        f.crowd.enemies = {testTarget(f, 1, {90, 0})};
        f.crowd.index(f.player.position);
        CHECK(f.wound(9999, Counter::Edge));
        CHECK(f.player.unit->alive);
        CHECK(f.player.unit->vitals.hp > 0);
        CHECK_FALSE(f.player.revived);
        CHECK(f.crowd.enemies[0].unit->vitals.hp < 10000);
    }
    SECTION("Swordmaiden halves life and amplifies critical strikes")
    {
        const Build wanderer(Hero::Wanderer, {});
        const Build aqing(Hero::Swordmaiden, {});
        CHECK(aqing.stats().life == wanderer.stats().life / 2);
        CHECK(aqing.stats().critical == wanderer.stats().critical + 30);
    }
    SECTION("Fox can dash safely on the very first frame and after enemy compaction")
    {
        TestGame game({.hero = Hero::Fox, .seed = 124});
        game.tick({.move = {1, 0}, .dash = true});
        CHECK(game.fight().record.dashes == 1);
        auto& f = setup(game);
        f.crowd.enemies.push_back(testTarget(f, 99, f.player.position + Pointf{40, 0}));
        f.crowd.enemies.back().unit->vitals.hp = 0;
        f.player.dashDelay = 0;
        f.player.dash = 0;
        game.tick({.move = {1, 0}, .dash = true});
        CHECK(game.fight().record.dashes == 2);
    }
    SECTION("Healer poison chain death still settles an earlier-indexed Boss victory")
    {
        TestGame game({.hero = Hero::Healer, .seed = 124});
        auto& f = setup(game);
        f.player.cooldown.fill(ticks(60));
        Enemy boss = testTarget(f, 1, f.player.position + Pointf{50, 0});
        boss.kind = Kind::Boss;
        boss.unit->vitals.hp = 1;
        Enemy poisoned = testTarget(f, 2, f.player.position + Pointf{60, 0});
        poisoned.unit->vitals.hp = 0;
        poisoned.diedPoisoned = true;
        f.crowd.enemies = {boss, poisoned};
        f.crowd.index(f.player.position);
        game.tick({});
        CHECK(game.outcome() == Outcome::Victory);
    }
    SECTION("Master shield-break triggers Taiji pulse even when shield absorbs all damage")
    {
        TestCombat f({.hero = Hero::Master});
        f.player.cooldown.fill(ticks(60));
        f.crowd.enemies = {testTarget(f, 1, {80, 0})};
        f.crowd.index(f.player.position);
        f.advance(); // Grants 18 shield on frame 0
        REQUIRE(f.player.unit->shield == 18);
        const int hpBefore = f.player.unit->vitals.hp;
        // Master has +3 flat armor and 25% damage reduction, so 27 raw damage reduces to 18 and breaks shield cleanly.
        CHECK_FALSE(f.wound(27, Counter::Edge));
        CHECK(f.player.unit->vitals.hp == hpBefore);
        CHECK(f.player.unit->shield == 0);
        CHECK(f.crowd.enemies[0].unit->vitals.hp < 10000);
    }
    SECTION("Prince dodging a hostile missile defers newly launched bolts safely during updateMissiles")
    {
        TestCombat f({.hero = Hero::Prince});
        f.player.cooldown.fill(ticks(60));
        f.crowd.enemies = {testTarget(f, 1, {200, 0})};
        f.crowd.index(f.player.position);
        f.dash();
        f.shoot({5, 0}, {-300, 0}, 10);
        f.advance();
        CHECK(f.player.held == Counter::Mirror);
        CHECK(f.missiles.size() == 3);
    }
    SECTION("Maiden requires continuous 2s movement and resets charge if stopped early")
    {
        TestCombat f({.hero = Hero::Maiden});
        f.player.cooldown.fill(ticks(60));
        f.crowd.enemies = {testTarget(f, 1, {120, 0})};
        f.crowd.index(f.player.position);
        for (int i = 0; i < ticks(1); ++i)
        {
            f.player.previous = f.player.position;
            f.player.position.x += 2;
            f.crowd.enemies[0].position = f.player.position + Pointf{120, 0};
            f.crowd.index(f.player.position);
            f.advance();
        }
        // Stop early — should reset without firing frost ring.
        f.player.previous = f.player.position;
        f.advance();
        CHECK_FALSE(f.crowd.enemies[0].unit->status.has(KysChess::BattleStatusKind::Ice));
        // Move only 1s more — still below 2s continuous requirement.
        for (int i = 0; i < ticks(1); ++i)
        {
            f.player.previous = f.player.position;
            f.player.position.x += 2;
            f.crowd.enemies[0].position = f.player.position + Pointf{120, 0};
            f.crowd.index(f.player.position);
            f.advance();
        }
        f.player.previous = f.player.position;
        f.advance();
        CHECK_FALSE(f.crowd.enemies[0].unit->status.has(KysChess::BattleStatusKind::Ice));
        // Move full 2s continuously — stopping now triggers the frost ring.
        for (int i = 0; i < ticks(2); ++i)
        {
            f.player.previous = f.player.position;
            f.player.position.x += 2;
            f.crowd.enemies[0].position = f.player.position + Pointf{120, 0};
            f.crowd.index(f.player.position);
            f.advance();
        }
        f.player.previous = f.player.position;
        f.advance();
        CHECK(f.crowd.enemies[0].unit->status.has(KysChess::BattleStatusKind::Ice));
    }
    SECTION("Hero revivals count as revival for SecretZenMaster while preserving Snow Lotus")
    {
        TestCombat f({.hero = Hero::Outcast});
        f.crowd.enemies = {testTarget(f, 1, {90, 0})};
        f.crowd.index(f.player.position);
        CHECK(f.wound(9999, Counter::Edge));
        CHECK(f.record.anyRevived);
        CHECK_FALSE(f.player.revived);
        Profile p;
        p.settle({.stage = Stage::Temple, .tier = Tier::Normal}, Outcome::Victory, f.record);
        CHECK_FALSE(p.achieved(Feat::SecretZenMaster));
        CHECK_FALSE(p.unlocked(Hero::Monk));
    }
    SECTION("Low-HP boss kill is captured before Blood healing crosses 50% HP")
    {
        TestCombat f({.hero = Hero::Outcast});
        f.build.take({Gift::Technique, id(Art::Blood), ArtMax - 1});
        f.build.take({Gift::Inner, id(InnerSkill::Breath)});
        const int cap = f.build.stats().life;
        f.player.unit->vitals.hp = cap / 2 - 1;
        Enemy boss = testTarget(f, 1, {90, 0});
        boss.kind = Kind::Boss;
        boss.unit->vitals.hp = 1;
        f.crowd.enemies = {boss};
        f.crowd.index(f.player.position);
        f.player.cooldown.fill(0);
        f.advance();
        CHECK_FALSE(f.crowd.enemies[0].unit->alive);
        CHECK(f.player.unit->vitals.hp * 2 >= cap); // Healed across the 50% threshold!
        CHECK(f.record.halfHpBossKill);
    }
    SECTION("Deferred missiles clear their staging buffer so later launches use freed capacity")
    {
        TestCombat f({.hero = Hero::Prince});
        f.player.cooldown.fill(ticks(60));
        f.crowd.enemies = {testTarget(f, 1, {200, 0})};
        f.crowd.index(f.player.position);
        // Fill near MissileLimit (640): 635 passive projectiles + 1 hostile projectile = 636.
        for (int i = 0; i < 635; ++i) f.shoot({900, 900}, {0, 0}, 1);
        f.dash();
        f.shoot({5, 0}, {-300, 0}, 10);
        f.advance(); // Dodges hostile shot -> 3 deferred bolts moved into missiles (total 638).
        REQUIRE(f.missiles.size() == 638);
        // Without clearing fragments_, 638 + 3 >= 640 would reject every subsequent launch.
        f.player.cooldown[id(Art::Meridians)] = 0;
        f.advance();
        CHECK(f.missiles.size() == 640);
    }
    SECTION("Invincible counts both takeoff and landing needle volleys only when projectiles emit")
    {
        TestCombat f({.hero = Hero::Invincible});
        f.player.cooldown.fill(ticks(60));
        f.dash();
        CHECK(f.record.needleDashes == 1);
        f.player.landed = true;
        f.advance();
        CHECK(f.record.needleDashes == 2);
        // A saturated missile pool must not falsely credit an unemitted volley.
        for (auto i = f.missiles.size(); i < 640; ++i) f.shoot({900, 900}, {0, 0}, 1);
        REQUIRE(f.missiles.size() == 640);
        f.player.dashDelay = 0;
        f.dash();
        CHECK(f.record.needleDashes == 2);
    }
}
