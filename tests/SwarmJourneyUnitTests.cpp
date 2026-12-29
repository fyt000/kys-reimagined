#include "SwarmGame.h"
#include "SwarmTestCatalog.h"
#include "battle/BattleWaveGeometry.h"

#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>

using namespace KysChess::Swarm;

namespace
{
Combat& setup(Game& game)
{
    auto& fight = const_cast<Combat&>(game.fight());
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

void enter(Game& game, Source source)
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

void nextStep(Game& game, Input input = {})
{
    while (game.offer()) game.choose(0);
    game.tick(input);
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

Enemy target(Combat& f, int serial, Pointf position)
{
    return {.position = position, .serial = serial, .radius = 12, .unit = &f.battle.enter(1, 10000)};
}
}

TEST_CASE("Finding the survey and sending a coat home survives defeat, reload and a change of hero", "[swarm][journey]")
{
    Game game({.seed = 124}, {}, testCatalog());
    auto& f = setup(game);
    REQUIRE_FALSE(game.owns(Artifact::Map));
    REQUIRE_FALSE(f.world.map().visited);
    CHECK(game.progress(Quest::Travel) == 0);
    for (int i = 0; i < ticks(3) && !game.owns(Artifact::Map); ++i)
        game.tick({f.world.map().position-f.player.position});
    REQUIRE(game.owns(Artifact::Map));
    const auto discovery = f.player.cues.primary(f.frame);
    REQUIRE(discovery);
    CHECK(discovery->clip == BattleCommonVfx::CuePositive);
    CHECK(game.progress(Quest::Travel) == 1);
    CHECK(game.notice() == Notice::Map);
    CHECK_FALSE(f.world.visit(f.world.map().position));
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
    enter(game, Source::Courier);
    CHECK(game.owns(Artifact::Seal));
    CHECK(game.deliveries() == 1);
    CHECK_FALSE(game.canShip(Slot::Charm));
    enter(game, Source::Forge);
    REQUIRE(game.offer());
    CHECK_FALSE(game.ship(Slot::Coat));
    REQUIRE(game.offer()->cards[0] == Choice{Gift::Temper, id(piece.gear), 2});
    game.choose(0);
    piece = f.build.worn(Slot::Coat);
    CHECK(piece.rank == 2);
    const auto gear = piece.gear;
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

    Profile p;
    const auto reward = p.settle(f.expedition, game.outcome(), f.record);
    CHECK(reward.journey.returned[id(gear)] == 2);
    CHECK(reward.journey.advanced[id(Quest::Travel)]);
    CHECK(reward.journey.advanced[id(Quest::Forge)]);
    CHECK(p.legacy.collected() == 1);
    CHECK_FALSE(p.legacy.equipped(Slot::Coat));
    REQUIRE(p.legacy.equip(gear));
    SaveFile save;
    REQUIRE(saveProfile(save.path, p));
    auto loaded = loadProfile(save.path);
    REQUIRE(loaded);
    REQUIRE(loaded->legacy.equipped(Slot::Coat) == piece);
    Game next({.hero = Hero::Swordsman, .seed = 124, .legacy = loaded->legacy}, {}, testCatalog());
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

TEST_CASE("Swarm equipment has a real opportunity cost and victory saves the best remaining upgrade", "[swarm][journey]")
{
    Legacy legacy;
    legacy.artifacts = 1 << id(Artifact::Seal);
    equipSet(legacy, Suit::Iron, 2);
    Game game({.tier = Tier::Veteran, .seed = 124, .legacy = legacy}, {}, testCatalog());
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

TEST_CASE("A Swarm forge crossing rank three queues one form choice before the next level", "[swarm][journey]")
{
    for (bool secret : {false, true})
    {
        CAPTURE(secret);
        Legacy legacy;
        if (secret) legacy.secrets = 1 << id(Stage::Bamboo);
        Game game({.seed = 8, .legacy = legacy}, {}, testCatalog());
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
    Game game({.seed = 124}, {}, testCatalog());
    auto& f = setup(game);
    for (int row = 0; row < int(TraitLevels.size()); ++row)
    {
        f.player.level = TraitLevels[row]-1;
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

TEST_CASE("Every one of the 36 named forms remains useful with its matching mastery", "[swarm][journey][combat]")
{
    std::set<std::string_view> names;
    for (int i = 0; i < id(Art::Count); ++i)
        for (auto path : {Form::First, Form::Second, Form::Hidden})
        {
            CAPTURE(i, path);
            const auto art = Art(i);
            CHECK(names.insert(formInfo(art, path).name).second);
            Combat f({}, {}, testCatalog());
            f.build.take({Gift::Technique, i, ArtMax-f.build.rank(art)});
            f.build.take({Gift::Form, i, id(path)});
            f.build.take({Gift::Inner, id(Arts[i].pair)});
            CHECK(f.build.evolved(art));
            CHECK(f.build.form(art) == path);
            for (int j = 0; j < 32; ++j)
                f.crowd.enemies.push_back(target(f, j+1, polar(j*.2f)*88));
            f.crowd.index({});
            for (int frame = 1; frame <= ticks(2); ++frame)
            {
                f.frame = frame;
                f.advance();
            }
            CHECK(f.player.damage[i] > 0);
        }
}

TEST_CASE("Swarm branches change the direction, timing and behavior of attacks", "[swarm][journey][combat]")
{
    SECTION("Sword fans, rear guard and the hidden ring")
    {
        for (auto form : {Form::First, Form::Second, Form::Hidden})
        {
            Combat f({.hero = Hero::Swordsman}, {}, testCatalog());
            f.build.take({Gift::Technique, id(Art::Swords), 2});
            f.build.take({Gift::Form, id(Art::Swords), id(form)});
            f.crowd.enemies.push_back(target(f, 1, {210, 0}));
            f.crowd.index({});
            f.frame = 1;
            f.advance();
            const auto backward = std::ranges::count_if(f.missiles, [](const auto& shot) { return shot.velocity.x < 0; });
            CHECK(f.missiles.size() == (form == Form::First ? 5 : form == Form::Second ? 6 : 11));
            CHECK(backward == (form == Form::First ? 0 : form == Form::Second ? 3 : 4));
        }
    }
    SECTION("Returning split shots and the landing reset coexist with a manuscript")
    {
        Combat f({.hero = Hero::Prince, .page = Stage::Summit}, {}, testCatalog());
        f.build.take({Gift::Technique, id(Art::Meridians), 4});
        f.build.take({Gift::Form, id(Art::Meridians), id(Form::Hidden)});
        f.build.take({Gift::Inner, id(InnerSkill::Volley)});
        f.build.take({Gift::Trait, id(Trait::Flow)});
        f.crowd.enemies.push_back(target(f, 1, {320, 0}));
        f.crowd.index({});
        f.frame = 1;
        f.advance();
        const auto first = f.missiles.size();
        REQUIRE(first > 0);
        for (const auto& shot : f.missiles)
        {
            CHECK(shot.returning);
            CHECK(shot.split);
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
        Combat f({.legacy = legacy}, {}, testCatalog());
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
        Combat f({.legacy = legacy}, {}, testCatalog());
        f.build.take({Gift::Trait, id(Trait::Resolve)});
        f.crowd.enemies.push_back(target(f, 1, {90, 0}));
        f.crowd.index({});
        f.player.dashDelay = 100;
        f.shoot({120, 0}, {}, 10);
        f.hazard({}, 100, 1, 10);
        f.frame = 1;
        f.advance();
        CHECK(f.player.unit->vitals.hp == 123);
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
        Game game({.hero = Hero::Maiden, .legacy = legacy}, {}, testCatalog(), rules);
        auto& f = setup(game);
        f.build.take({Gift::Inner, id(InnerSkill::Precision), InnerMax});
        f.build.take({Gift::Treasure, id(Relic::Needle)});
        f.build.take({Gift::Trait, id(Trait::Hawk)});
        CHECK(f.build.stats().critical == 100);
        f.crowd.enemies.push_back(target(f, 432, {100, 0}));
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
        Combat f({.page = Stage::Snow, .legacy = legacy}, {}, testCatalog(), rules);
        f.build.take({Gift::Technique, id(Art::Staff), 3});
        f.build.take({Gift::Form, id(Art::Staff), id(Form::Second)});
        f.refreshBuild();
        f.crowd.enemies.push_back(target(f, 1, {90, 0}));
        f.crowd.index({});
        f.wound(10);
        f.frame = ticks(4);
        f.advance();
        const auto& status = f.crowd.enemies.front().unit->status;
        CHECK(status.remainingFrames(KysChess::BattleStatusKind::Stun) == 30);
        CHECK(status.remainingFrames(KysChess::BattleStatusKind::Ice) == ticks(1));
    }
}

TEST_CASE("Every stage rumor requires both its local condition and a visit to the awakened shrine", "[swarm][journey]")
{
    for (int index = 0; index < id(Stage::Count); ++index)
    {
        CAPTURE(index);
        const auto stage = Stage(index);
        Game game({.stage = stage, .seed = stage == Stage::Snow ? 0u : 8u}, {}, testCatalog());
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
            enter(game, Source::Bell);
            REQUIRE(game.offer());
            game.choose(0);
            for (int i = 0; i < 3; ++i)
            {
                REQUIRE(game.trial().destination());
                p.position = *game.trial().destination();
                nextStep(game);
            }
            CHECK(f.record.finds.wonBell);
            CHECK(game.owns(Artifact::Compass));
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
                while (p.dash) nextStep(game);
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
        while (game.offer()) game.choose(0);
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
        if (stage == Stage::Peach) CHECK(profile.legacy.owns(Artifact::Compass));
        CHECK_FALSE(profile.settle(f.expedition, game.outcome(), f.record).journey.secret);
        int unlocked{};
        for (int i = 0; i < id(Art::Count); ++i) unlocked += profile.legacy.knows(secretFor(Art(i)));
        CHECK(unlocked == 2);
    }
}

TEST_CASE("The shrine can remain dormant after a successful but imperfect trial", "[swarm][journey]")
{
    SECTION("A wound between seals invalidates the rumor, not the compass")
    {
        Game game({.stage = Stage::Peach, .seed = 124}, {}, testCatalog());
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
        CHECK(game.owns(Artifact::Compass));
        CHECK_FALSE(game.trial().clean);
        CHECK_FALSE(f.world.shrineOpen());
    }
    SECTION("Dashing on the final duel kills the clean attempt")
    {
        Game game({.stage = Stage::Summit, .seed = 124}, {}, testCatalog());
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
        Game game({.stage = Stage::Snow}, {}, testCatalog());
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
            while (f.player.dash) nextStep(game);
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

TEST_CASE("Swarm migrates the original profile and rejects corrupt or truncated collections", "[swarm][journey]")
{
    SaveFile save;
    Profile original;
    original.settle({}, Outcome::Victory, {.kills = 110, .seconds = 201, .level = 8, .recovered = true});
    original.equipped = 0;
    REQUIRE(original.train(Perk::Vigor));
    REQUIRE(saveProfile(save.path, original));
    const auto current = save.contents();
    const auto legacy = current.find("\"legacy\"");
    const auto version = current.find('2', current.find("\"version\""));
    REQUIRE(legacy != std::string::npos);
    REQUIRE(version < legacy);
    auto old = current.substr(0, current.rfind(',', legacy)) + "\n}";
    std::ofstream(save.path) << old;
    CHECK_FALSE(loadProfile(save.path));
    old[version] = '1';
    std::ofstream(save.path) << old;
    auto migrated = loadProfile(save.path);
    REQUIRE(migrated);
    CHECK(migrated->version == 2);
    CHECK(migrated->victories == 1);
    CHECK(migrated->perks == original.perks);
    CHECK(migrated->feats == original.feats);
    CHECK(migrated->insight == original.insight);
    CHECK(migrated->selectedPage() == Stage::Bamboo);
    CHECK_FALSE(migrated->legacy.owns(Artifact::Map));
    CHECK(migrated->legacy.collected() == 0);
    REQUIRE(saveProfile(save.path, *migrated));
    REQUIRE(loadProfile(save.path));
    for (const auto* key : {"\"ranks\"", "\"worn\"", "\"stories\""})
    {
        CAPTURE(key);
        auto broken = current;
        const auto begin = broken.find('[', broken.find(key));
        const auto end = broken.find(']', begin);
        REQUIRE(begin < end);
        broken.erase(begin+1, end-begin-1);
        std::ofstream(save.path) << broken;
        CHECK_FALSE(loadProfile(save.path));
    }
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
        Game game(run, {}, testCatalog());
        auto& f = setup(game);
        f.build.take({Gift::Treasure,id(Relic::Key)});
        f.build.take({Gift::Treasure,id(Relic::Horse)});
        const int rerolls = f.build.rerolls();
        enter(game,Source::Map);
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
        Game game(run, {}, testCatalog());
        auto& f = setup(game);
        f.build.take({Gift::Treasure,id(Relic::Signet)});
        f.build.take({Gift::Treasure,id(Relic::IceWine)});
        f.record.kills = 39;
        f.shoot({95,0}, {}, 5);
        f.shoot({260,0}, {}, 5);
        f.crowd.enemies.push_back(target(f, 50,{70,0}));
        f.crowd.enemies.push_back(target(f, 51,{115,0}));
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
        Combat f(run,{}, testCatalog());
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
        Combat f(trained,{}, testCatalog());
        f.build.take({Gift::Trait,id(Trait::Echo)});
        f.build.take({Gift::Treasure,id(Relic::Twins)});
        f.crowd.enemies.push_back(target(f, 50,{290,0}));
        f.crowd.index({});
        for (int i = 1; i <= 10; ++i)
        {
            f.missiles.clear();
            f.player.cooldown.fill(0);
            ++f.frame;
            f.advance();
            CHECK(std::ranges::count(f.missiles, Art::Fist, &Missile::art) == (i%4 ? 1 : 2));
            CHECK(std::ranges::count(f.missiles, Art::Bell, &Missile::art) == (i%5 ? 0 : 8));
        }
    }
}

TEST_CASE("A fast keeper kill and two learned paths register in a live expedition", "[swarm][journey]")
{
    Legacy legacy;
    legacy.secrets = (1 << id(Stage::Count))-1;
    Game game({.seed = 12, .legacy = legacy}, {}, testCatalog());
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
    f.build.take({Gift::Inner,id(InnerSkill::Step)});
    f.build.take({Gift::Inner,id(InnerSkill::Breath)});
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
    Game game({.seed = 124}, {}, testCatalog());
    auto& f = setup(game);
    auto& p = f.player;
    p.unit->invincible = 0;
    p.cooldown.fill(ticks(8));
    const int life = p.unit->vitals.hp;
    SECTION("Contact grants a cut without retaliation or consumption on the same input")
    {
        auto guard = target(f, 401, {16, 0});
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
    Combat f({}, {}, content);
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
        enemies = {target(f, 1, {-41, 0}), target(f, 2, {80, 0}), target(f, 3, {85, 49}), target(f, 4, {430, 0})};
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
        while (f.wave) step();
        CHECK(enemies[0].unit->vitals.maxHp - enemies[0].unit->vitals.hp == damage);
        CHECK(enemies[1].unit->vitals.hp == enemies[1].unit->vitals.maxHp);
        CHECK(enemies[2].unit->vitals.hp < enemies[2].unit->vitals.maxHp);
        CHECK(std::ranges::all_of(f.player.damage, [](int n) { return !n; }));
    }
    SECTION("A crossing projectile turns once at the simultaneous intersection and strikes its sender")
    {
        enemies = {target(f, 1, {138, 0})};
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
        while (f.wave) step();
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
