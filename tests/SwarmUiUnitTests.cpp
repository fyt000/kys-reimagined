#include "Button.h"
#include "ChangelogView.h"
#include "ChessBattleEffectSemantics.h"
#include "ChessGlossaryUi.h"
#include "SwarmChart.h"
#include "SwarmChoices.h"
#include "SwarmCollection.h"
#include "SwarmStartup.h"
#include "SwarmTestFixture.h"
#include "SwarmInspection.h"
#include "SwarmPause.h"
#include "SwarmPlay.h"
#include "SwarmPerformance.h"
#include "SwarmRenderer.h"
#include "SystemSettings.h"
#include "UiControls.h"
#include "UiRegion.h"
#include "UiTestSupport.h"
#include "battle/BattleStatusSystem.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Swarm;
using namespace UiTests;

TEST_CASE("SWARM camera shake ignores routine hits and eases back on display time", "[swarm][ui]")
{
    CameraShake shake;
    shake.add(4.8f);
    CHECK(shake.offset(0, true).norm() == 0);
    CHECK(shake.offset(90, true).norm() == 0);

    shake.add(12);
    shake.add(7);
    CHECK(shake.offset(100, true).norm() == 0);
    CHECK(shake.offset(101, true).norm() < .01f);
    auto sparse = shake;
    for (int ms = 102; ms < 190; ++ms)
    {
        shake.add(12);
        CHECK(shake.offset(ms, true).norm() <= 2.5f);
    }
    const auto peak = shake.offset(190, true);
    CHECK(peak.norm() == 2.5f);
    CHECK((peak - sparse.offset(190, true)).norm() == 0);
    CHECK(shake.offset(279, true).norm() < .01f);
    CHECK(shake.offset(280, true).norm() == 0);

    sparse.add(12);
    CHECK(sparse.offset(200, false).norm() == 0);
    CHECK(sparse.offset(220, true).norm() == 0);
    sparse.add(12);
    CHECK(sparse.offset(300, false).norm() == 0);
    CHECK(sparse.offset(390, true).norm() == 0);
}

TEST_CASE("Swarm HUD ignores hit grace and reserves the count only for real overflow", "[swarm][ui]")
{
    KysChess::Battle::BattleRuntimeUnitRecord unit;
    HudBadges row;
    const auto measure = [](int amount) { return amount < 10 ? 8 : 16; };
    unit.damage.hurtInvincFrames = 22;
    for (int age : {0, 10, 21})
    {
        unit.invincible = 22 - age;
        row.layout(unit, 256, measure, age);
        CHECK(row.items.empty());
        CHECK(row.hidden == 0);
    }
    unit.invincible = 90;
    row.layout(unit, 256, measure, 0);
    REQUIRE(row.items.size() == 1);
    CHECK(row.items.front().badge.remainingFrames == 90);

    unit.shield = 23;
    unit.status.statusShield = 9;
    // A two-digit shield and two icons fit exactly with two gaps.
    row.layout(unit, 110, measure);
    REQUIRE(row.items.size() == 3);
    CHECK(row.items.front().badge.amount == 23);
    CHECK(row.hidden == 0);
    row.layout(unit, 109, measure);
    REQUIRE(row.items.size() == 1);
    CHECK(row.hidden == 2);
    unit.shield = 0;
    row.layout(unit, 109, measure);
    CHECK(row.items.size() == 2);
    CHECK(row.hidden == 0);
}

TEST_CASE("The SWARM chart only points out clues or deliberate discoveries, even without fog", "[swarm][map][ui]")
{
    Legacy legacy;
    legacy.artifacts = 1 << id(Artifact::Map);
    TestGame game({.seed = 124, .legacy = legacy});
    auto& f = game.combat();
    Sight sight;
    sight.update(f.world,{}, {}, false);
    Chart chart(game,sight);
    CHECK_FALSE(chart.target());
    for (const auto& site : f.world.sites()) CHECK_FALSE(chart.discovered(site));
    const auto& chest = *std::ranges::find(f.world.sites(),Source::Chest,&Landmark::source);
    const auto& hall = f.world.rooms()[chest.room];
    const auto approach = direction(hall.door(-1)-hall.center);
    REQUIRE_FALSE(f.world.visit(hall.center + approach*380));
    CHECK_FALSE(chart.discovered(chest));
    REQUIRE_FALSE(f.world.visit(hall.center + approach*210));
    CHECK(chart.discovered(chest));
    CHECK_FALSE(chart.target());
    REQUIRE(f.world.visit(chest.position) == &chest);
    CHECK_FALSE(chart.discovered(chest));
    const auto& stele = *std::ranges::find(f.world.sites(),Source::Stele,&Landmark::source);
    REQUIRE(f.world.visit(stele.position));
    CHECK(chart.target() == &f.world.scroll());
    CHECK(chart.discovered(f.world.scroll()));
}

namespace
{
void tap(Widget& view, UiPoint point)
{
    for (auto phase : {PointerPhase::ButtonDown, PointerPhase::ButtonUp})
        view.dispatchPointerEvent({.phase = phase, .source = PointerSource::Touch, .pointerId = 1,
            .button = SDL_BUTTON_LEFT, .uiPosition = point, .insidePresent = true});
}

template<class T = Button>
T* findControl(Widget& view, std::string_view prefix = {})
{
    for (const auto& child : view.children())
    {
        auto* control = dynamic_cast<T*>(child.get());
        if (!control || !control->getVisible()) continue;
        if constexpr (std::same_as<T,Button>)
            if (!control->text.starts_with(prefix)) continue;
        return control;
    }
    return nullptr;
}
}

TEST_CASE_METHOD(MemoryUi, "SWARM pause previews shake and music and cancels without resuming", "[swarm][ui][settings]")
{
    UiTestDrawing drawing;
    FrameBudget budget(144);
    TestGame game({.seed = 54});
    auto& settings = *SystemSettings::getInstance();
    const auto original = settings.snapshot();
    Button* opener{};
    int step{};
    onInput = [&](Widget& view) {
        switch (step++)
        {
        case 0:
            opener = findControl(view, "系統設定");
            REQUIRE(opener);
            tap(view, opener->bounds().center());
            break;
        case 1:
            tap(view, view.getChild(1)->bounds().center());
            break;
        case 2:
        {
            CHECK(settings.data().swarmScreenShake != original.swarmScreenShake);
            CHECK(settings.data().battleFogOfWar == original.battleFogOfWar);
            std::vector<UiRect> sliders;
            for (const auto& child : view.children())
                if (dynamic_cast<UiSlider*>(child.get())) sliders.push_back(child->bounds());
            REQUIRE(sliders.size() == 4);
            const auto music = sliders[2];
            tap(view, music.center());
            CHECK(settings.data().musicVolume > 0);
            tap(view, {float(music.x + 1), music.center().y});
            CHECK(settings.data().musicVolume == 0);
            CHECK(settings.data().soundVolume == original.soundVolume);
            key(view, SDLK_ESCAPE);
            break;
        }
        case 3:
            CHECK(settings.data() == original);
            CHECK(view.focusedChild() == opener);
            gamepad(view, SDL_GAMEPAD_BUTTON_START);
            break;
        default: FAIL("Settings did not return to pause");
        }
    };
    run(pauseRun(ui, game, budget));
    CHECK(step == 4);
    CHECK(game.fight().frame == 0);
    CHECK(game.outcome() == Outcome::Playing);
}

TEST_CASE_METHOD(MemoryUi, "SWARM pause keeps focus while backing out through an empty tab and equipment", "[swarm][ui]")
{
    UiTestDrawing drawing;
    FrameBudget budget(144);
    TestGame game({.seed = 54});
    Widget* pause{};
    Widget* section{};
    int step{};
    onInput = [&](Widget& view) {
        switch (step++)
        {
        case 0:
            pause = &view;
            REQUIRE(view.focusedChild() == findControl(view,"繼續戰鬥"));
            tap(view, {460,521});
            section = view.focusedChild();
            break;
        case 1:
            REQUIRE(&view != pause);
            REQUIRE(findControl(view,"內功"));
            CHECK(findControl(view,"內功")->selected);
            CHECK_FALSE(findControl<KysChess::ChessInspectorBody>(view));
            gamepad(view, SDL_GAMEPAD_BUTTON_EAST);
            break;
        case 2:
            REQUIRE(&view == pause);
            CHECK(view.focusedChild() == section);
            gamepad(view, SDL_GAMEPAD_BUTTON_NORTH);
            break;
        case 3:
            CHECK(&view != pause);
            gamepad(view, SDL_GAMEPAD_BUTTON_NORTH);
            break;
        case 4:
            REQUIRE(&view == pause);
            tap(view, {842,311});
            break;
        case 5:
            REQUIRE(findControl(view,"屬性"));
            CHECK(findControl(view,"屬性")->selected);
            tap(view, findControl(view,"戰況")->bounds().center());
            break;
        case 6:
            CHECK(findControl(view,"戰況")->selected);
            key(view, SDLK_ESCAPE);
            break;
        case 7:
            REQUIRE(&view == pause);
            gamepad(view, SDL_GAMEPAD_BUTTON_START);
            break;
        default: FAIL("A child screen did not return to its parent");
        }
    };
    run(pauseRun(ui, game, budget));
    CHECK(step == 8);
    CHECK(game.fight().frame == 0);
    CHECK(game.outcome() == Outcome::Playing);
}

TEST_CASE_METHOD(MemoryUi, "SWARM exposes every rumor without turning the final two stages into quests", "[swarm][ui]")
{
    UiTestDrawing drawing;
    Legacy legacy;
    legacy.secrets = 1 << id(Stage::Temple);
    int step{};
    onInput = [&](Widget& view) {
        std::vector<UiRect> cards;
        for (const auto& child : view.children())
        {
            if (!child->getVisible() || !dynamic_cast<UiRegion*>(child.get())) continue;
            const auto box = child->bounds();
            if (box.x < 95 || box.x >= 763 || box.y < 128 || box.y >= 523) continue;
            CHECK(box.y + box.h <= 523);
            cards.push_back(box);
        }
        const auto press = [&](const char* name) {
            auto* button = findControl(view,name);
            REQUIRE(button);
            tap(view,button->bounds().center());
        };
        switch (step++)
        {
        case 0:
            REQUIRE(cards.size() == id(Quest::Count));
            tap(view,cards.back().center());
            break;
        case 1: press("八境隱聞"); break;
        case 2:
            REQUIRE(cards.size() == id(Stage::Count));
            CHECK_FALSE(findControl(view,"追蹤此帖"));
            tap(view,cards[id(Stage::Pass)].center());
            break;
        case 3: tap(view,cards.at(id(Stage::Temple)).center()); break;
        case 4: press("江湖帖"); break;
        case 5:
            CHECK(cards.size() == id(Quest::Count));
            press("追蹤此帖");
            break;
        case 6: press("完成"); break;
        default: FAIL("The journal did not close");
        }
    };
    bool accepted{};
    const auto journal = [&]() -> UiTask<> { accepted = co_await chooseStory(ui, legacy, Stage::Bamboo, testCatalog()); };
    run(journal());
    CHECK(accepted);
    CHECK(legacy.tracked == id(Quest::Mystery));
}

TEST_CASE_METHOD(MemoryUi, "SWARM expedition opens the local formation guide without advancing a wave", "[swarm][ui]")
{
    UiTestDrawing drawing;
    const Expedition trip{.stage = Stage::Summit, .seed = 7};
    TestGame game(trip);
    const auto before = game.fight().random.state();
    Widget* progress{};
    int step{};
    const auto name = [&](int index) { return Sects[id(championSect(trip, index*ChampionInterval))].name; };
    onInput = [&](Widget& view) {
        switch (step++)
        {
        case 0:
            progress = &view;
            REQUIRE(findControl(view,"門派情報"));
            tap(view,findControl(view,"門派情報")->bounds().center());
            break;
        case 1:
            REQUIRE(&view != progress);
            for (int i = 1; i <= 3; ++i) REQUIRE(findControl(view,name(i)));
            CHECK(findControl(view,name(1))->selected);
            tap(view,findControl(view,name(3))->bounds().center());
            break;
        case 2:
            CHECK(findControl(view,name(3))->selected);
            CHECK_FALSE(findControl(view,name(1))->selected);
            gamepad(view, SDL_GAMEPAD_BUTTON_EAST);
            break;
        case 3:
            REQUIRE(&view == progress);
            CHECK(view.focusedChild() == findControl(view,"門派情報"));
            key(view, SDLK_ESCAPE);
            break;
        default: FAIL("Formation guide failed to return to expedition");
        }
    };
    run(inspectExpedition(ui, game));
    CHECK(step == 4);
    CHECK(game.fight().random.state() == before);
    CHECK(game.fight().frame == 0);
}

TEST_CASE("SWARM gear comparisons count only active set thresholds after a swap", "[swarm][ui][gear]")
{
    Build build(Hero::Wanderer, {});
    const auto preview = [&](Gear gear, int rank = 1) {
        auto next = build;
        next.take({Gift::Gear, id(gear), rank});
        return compareGear(build, next, slotOf(gear));
    };
    const auto empty = preview(Gear::Rainbow);
    CHECK_FALSE(empty.current);
    CHECK_FALSE(empty.activates());
    CHECK(empty.piecesAfter == 1);
    CHECK(empty.lostThreshold == 0);

    build.take({Gift::Gear, id(Gear::Rainbow)});
    REQUIRE(preview(Gear::Silk).activates());
    build.take({Gift::Gear, id(Gear::Silk)});
    SECTION("Completing three pieces unlocks the final set effect")
    {
        const auto third = preview(Gear::Flute);
        CHECK(third.piecesBefore == 2);
        CHECK(third.piecesAfter == 3);
        CHECK(third.activates());
        CHECK(third.lostThreshold == 0);
        CHECK_FALSE(build.worn(Slot::Charm));
    }
    SECTION("An upgrade retains both set bonuses")
    {
        build.take({Gift::Gear, id(Gear::Flute)});
        const auto up = preview(Gear::Rainbow, 3);
        CHECK(up.upgrade());
        CHECK(up.piecesBefore == 3);
        CHECK(up.piecesAfter == 3);
        CHECK_FALSE(up.activates());
        CHECK(up.lostThreshold == 0);
        CHECK(build.worn(Slot::Weapon).rank == 1);
        CHECK(preview(Gear::Moon).lostThreshold == 3);
    }
    SECTION("The same swap can break and activate different two-piece bonuses")
    {
        build.take({Gift::Gear, id(Gear::Ring)});
        const auto swap = preview(Gear::Moon);
        CHECK_FALSE(swap.upgrade());
        CHECK(swap.activates());
        CHECK(swap.lostThreshold == 2);
        CHECK(swap.piecesAfter == 2);
        CHECK(build.pieces(Suit::Snow) == 1);
        CHECK(build.pieces(Suit::Wind) == 2);
    }
}

TEST_CASE("SWARM learns mixed pairs by collection size and applies them only while worn", "[swarm][gear]")
{
    Table<Gear,int> used{};
    for (int i = 0; i < id(Pairing::Count); ++i)
    {
        const auto& pair = Pairings[i];
        CAPTURE(pair.name);
        CHECK(slotOf(pair.first) != slotOf(pair.second));
        CHECK(suitOf(pair.first) != suitOf(pair.second));
        for (auto gear : {pair.first, pair.second})
        {
            CHECK(pairingOf(gear) == Pairing(i));
            ++used[id(gear)];
        }
        Legacy legacy;
        std::fill_n(legacy.ranks.begin(), pair.required - 1, GearMax);
        Build locked(Hero::Wanderer, {}, Stage::Count, legacy);
        locked.take({Gift::Gear, id(pair.first)});
        locked.take({Gift::Gear, id(pair.second)});
        CHECK(locked.pairing() == Pairing::Count);

        legacy.ranks[pair.required - 1] = 1;
        Build current(Hero::Wanderer, {}, Stage::Count, legacy);
        current.take({Gift::Gear, id(pair.second)});
        auto next = current;
        next.take({Gift::Gear, id(pair.first)});
        const auto change = compareGear(current, next, slotOf(pair.first));
        CHECK(change.gainedPair == Pairing(i));
        CHECK(change.lostPair == Pairing::Count);
        CHECK(current.pairing() == Pairing::Count);
        CHECK(next.pairing() == Pairing(i));
        next.remove(slotOf(pair.second));
        CHECK(next.pairing() == Pairing::Count);
    }
    for (int count : used) CHECK(count == 1);
}

TEST_CASE("SWARM compares simultaneous set and pairing changes without dropping other healing", "[swarm][gear][ui]")
{
    Legacy legacy;
    legacy.ranks.fill(1);
    for (auto gear : {Gear::Rainbow, Gear::Mercy, Gear::Needles}) REQUIRE(legacy.equip(gear));
    Build current(Hero::Healer, {}, Stage::Count, legacy);
    CHECK(current.pairing() == Pairing::Rain);
    CHECK(current.stats().bonus == 2);
    CHECK(current.stats().power == .82f);
    CHECK(current.pieces(Suit::Venom) == 2);
    CHECK(current.stats().regeneration == 7);
    auto next = current;
    next.take({Gift::Gear, id(Gear::Ring)});
    const auto swap = compareGear(current, next, Slot::Charm);
    CHECK(swap.lostThreshold == 2);
    CHECK(swap.lostPair == Pairing::Rain);
    CHECK(swap.gainedPair == Pairing::Focus);
    CHECK(next.stats().bonus == 0);
    CHECK(next.stats().power == 1.f);
    CHECK(next.stats().regeneration == 5);
    CHECK(next.stats().rate == 1.1f);
    auto tempered = next;
    tempered.take({Gift::Temper, id(Gear::Mercy), 2});
    const auto upgrade = compareGear(next, tempered, Slot::Coat);
    CHECK(upgrade.lostPair == Pairing::Count);
    CHECK(upgrade.gainedPair == Pairing::Count);
    CHECK(tempered.stats().rate == 1.15f);
    tempered.remove(Slot::Charm);
    CHECK(tempered.stats().regeneration == 8);
    CHECK(tempered.stats().rate == 1.f);
}

TEST_CASE("SWARM mixed gear changes dash timing, placement and conditional hits", "[swarm][gear][combat]")
{
    using KysChess::Battle::BattleStatusSystem;
    using KysChess::BattleStatusKind;
    Expedition trip;
    trip.legacy.ranks.fill(1);
    TestCombat f(trip);
    const auto wear = [&](Gear gear) { f.build.take({Gift::Gear, id(gear)}); };
    f.spawn({.position = {144,0}, .serial = 1}, 1000);
    f.spawn({.position = {145,0}, .serial = 2}, 1000);
    f.crowd.index({});
    auto& first = *f.crowd.enemies[0].unit;
    auto& second = *f.crowd.enemies[1].unit;
    SECTION("Rime applies ice at landing, not takeoff")
    {
        const int delay = f.build.stats().dashDelay;
        wear(Gear::Moon);
        wear(Gear::Flute);
        f.dash();
        CHECK(f.player.dashDelay == delay + ticks(.5f));
        CHECK_FALSE(first.status.has(BattleStatusKind::Ice));
        f.player.dash = 0;
        f.player.landed = true;
        f.player.cooldown.fill(100);
        f.advance();
        CHECK(first.status.remainingFrames(BattleStatusKind::Ice) == ticks(1));
    }
    SECTION("Blaze leaves a stationary fire on takeoff")
    {
        wear(Gear::Silk);
        const auto speed = f.build.stats().speed;
        wear(Gear::Seal);
        CHECK(f.build.stats().speed < speed);
        f.dash();
        REQUIRE(f.fields.size() == 1);
        CHECK(f.fields.front().art == Art::Flames);
        CHECK(f.fields.front().life == ticks(2));
        CHECK_FALSE(f.fields.front().follows);
    }
    SECTION("Only hits within four zhang or against poisoned enemies receive their bonus")
    {
        for (auto& enemy : f.crowd.enemies)
            BattleStatusSystem::apply(*enemy.unit, {.status = BattleStatusKind::Exposed, .durationFrames = 15}, {});
        SECTION("Brawl includes the boundary")
        {
            wear(Gear::Pestle);
            wear(Gear::Fur);
            CHECK(f.build.stats().size == .85f);
            f.explode({144,0});
            CHECK(first.vitals.hp == 1000 - 60*2);
            CHECK(second.vitals.hp == 1000 - 45*2);
        }
        SECTION("Venom exchanges ordinary damage for poisoned damage")
        {
            wear(Gear::Snake);
            wear(Gear::Crocodile);
            BattleStatusSystem::apply(first, KysChess::poisonApplication(3,2),
                {.binding = {.ownerUnitId = f.player.unit->id}, .ruleId = KysChess::EffectRuleId{1}});
            f.explode({144,0});
            CHECK(first.vitals.hp == 1000 - 56*2);
            CHECK(second.vitals.hp == 1000 - 40*2);
        }
    }
}

TEST_CASE_METHOD(MemoryUi, "SWARM equipment details do not spend the reward or change the run", "[swarm][ui][gear]")
{
    UiTestDrawing drawing;
    FrameBudget budget(144);
    TestGame game({.seed = 54});
    auto& f = game.combat();
    const auto& sites = f.world.sites();
    const auto site = std::ranges::find(sites, Source::Arsenal, &Landmark::source);
    REQUIRE(site != sites.end());
    f.player.position = site->position;
    f.player.unit->invincible = ticks(5);
    game.tick({});
    REQUIRE(game.offer());
    REQUIRE(game.offer()->cards.front().gift == Gift::Gear);
    const auto options = game.offer()->cards;
    const auto rng = f.random.state();
    const int frame = f.frame;
    int step{};
    Widget* choices{};
    Widget* details{};
    onInput = [&](Widget& view) {
        REQUIRE(game.offer());
        CHECK(game.offer()->cards == options);
        CHECK(f.random.state() == rng);
        CHECK(f.frame == frame);
        CHECK_FALSE(f.build.worn(Slot::Weapon));
        switch (step++)
        {
        case 0:
            choices = &view;
            details = findControl(view, "查看套裝");
            REQUIRE(details);
            tap(view, details->bounds().center());
            break;
        case 1:
            REQUIRE(&view != choices);
            gamepad(view, SDL_GAMEPAD_BUTTON_EAST);
            break;
        case 2:
            REQUIRE(&view == choices);
            CHECK(view.focusedChild() == details);
            key(view, SDLK_1);
            break;
        default: FAIL("Equipment inspection did not return to the original selection");
        }
    };
    run(chooseReward(ui, game, budget));
    CHECK(step == 3);
    CHECK(f.build.worn(Slot::Weapon) == Piece{Gear(options[0].key), options[0].ranks});
    CHECK(f.frame == frame);
}

TEST_CASE_METHOD(MemoryUi, "SWARM reward inspection and pause preserve the pending offer and RNG", "[swarm][ui]")
{
    UiTestDrawing drawing;
    FrameBudget budget(144);
    const Expedition start{.seed = 1234};
    TestGame game(start), control(start);
    game.approachChest();
    control.approachChest();
    REQUIRE(control.reroll());
    const auto original = game.offer()->cards;
    const auto seed = game.fight().random.state();
    const auto frame = game.fight().frame;
    int step{};
    Widget* choices{};
    Widget* eye{};
    onInput = [&](Widget& view) {
        REQUIRE(game.offer());
        CHECK(game.fight().frame == frame);
        CHECK(game.fight().build.relicCount() == 0);
        if (step < 5)
        {
            CHECK(game.offer()->cards == original);
            CHECK(game.fight().random.state() == seed);
        }
        else
        {
            CHECK(game.offer()->cards == control.offer()->cards);
            CHECK(game.fight().random.state() == control.fight().random.state());
        }
        switch (step++)
        {
        case 0:
            choices = &view;
            eye = findControl(view,"查看詳情");
            REQUIRE(eye);
            tap(view, eye->bounds().center());
            break;
        case 1:
            REQUIRE(findControl(view,"珍寶"));
            CHECK(findControl(view,"珍寶")->selected);
            gamepad(view, SDL_GAMEPAD_BUTTON_EAST);
            break;
        case 2:
            REQUIRE(&view == choices);
            CHECK(view.focusedChild() == eye);
            key(view, SDLK_ESCAPE);
            break;
        case 3:
            REQUIRE(findControl(view,"返回選擇"));
            key(view);
            break;
        case 4:
            REQUIRE(&view == choices);
            CHECK(view.focusedChild() == eye);
            key(view, SDLK_R);
            break;
        case 5:
            REQUIRE(&view == choices);
            tap(view, eye->bounds().center());
            break;
        case 6:
            REQUIRE(&view != choices);
            key(view, SDLK_ESCAPE);
            break;
        case 7:
            REQUIRE(&view == choices);
            key(view, SDLK_2);
            break;
        default: FAIL("Confirmation did not complete the offer");
        }
    };
    run(chooseReward(ui, game, budget));
    CHECK(step == 8);
    const auto target = Relic(control.offer()->cards[1].key);
    control.choose(1);
    CHECK(game.fight().build.has(target));
    CHECK(game.fight().random.state() == control.fight().random.state());
    CHECK(game.fight().frame == frame);
}

TEST_CASE_METHOD(MemoryUi, "SWARM confirms withdrawal without taking a pending reward", "[swarm][ui]")
{
    UiTestDrawing drawing;
    FrameBudget budget(144);
    TestGame game({.seed = 1234});
    game.approachChest();
    const auto original = game.offer()->cards;
    const auto seed = game.fight().random.state();
    Widget* pause{};
    Widget* leave{};
    int step{};
    onInput = [&](Widget& view) {
        CHECK(game.outcome() == Outcome::Playing);
        switch (step++)
        {
        case 0:
            gamepad(view, SDL_GAMEPAD_BUTTON_START);
            break;
        case 1:
            pause = &view;
            REQUIRE(findControl(view,"返回選擇"));
            tap(view, {912,549});
            leave = view.focusedChild();
            REQUIRE(leave);
            break;
        case 2:
            REQUIRE(findControl(view,"取消"));
            CHECK(view.focusedChild() == findControl(view,"取消"));
            key(view);
            break;
        case 3:
            REQUIRE(&view == pause);
            REQUIRE(view.focusedChild() == leave);
            key(view);
            break;
        case 4:
            REQUIRE(findControl(view,"撤離結算"));
            tap(view, findControl(view,"撤離結算")->bounds().center());
            break;
        default: FAIL("Withdrawing must leave both pause and the pending offer");
        }
    };
    run(chooseReward(ui, game, budget));
    CHECK(step == 5);
    CHECK(game.outcome() == Outcome::Retreat);
    CHECK(game.fight().build.relicCount() == 0);
    CHECK(game.fight().random.state() == seed);
    REQUIRE(game.offer());
    CHECK(game.offer()->cards == original);
}

TEST_CASE_METHOD(MemoryUi, "SWARM previews all newly activated links including other arts and scrolls them without learning", "[swarm][ui]")
{
    UiTestDrawing drawing;
    Techniques links;
    for (int i = 0; i < 6; ++i)
        links.skills.push_back({.name = "同修", .art = i ? Art::Fist : Art::Venom,
            .partner = i ? Art::Venom : Art::Count, .description = "命中時有 20% 機率使目標眩暈。"});
    // A locked third branch must not be revealed by a link on its partner.
    links.skills.push_back({.name = "祕傳", .art = Art::Fist, .partner = Art::Venom, .form = Form::Hidden});
    TestCombat fight({.seed = 101}, {}, testCatalog(), std::move(links));
    const auto seed = fight.random.state();
    int step{};
    onInput = [&](Widget& view) {
        auto* body = findControl<KysChess::ChessInspectorBody>(view);
        REQUIRE(body);
        if (step != 3) REQUIRE(findControl(view,"戰訣"));
        switch (step++)
        {
        case 0:
            CHECK(findControl(view,"戰訣")->selected);
            CHECK(findControl(view,"戰訣")->text.ends_with("6"));
            REQUIRE(body->maximum().y > 0);
            body->focus();
            gamepad(view, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
            CHECK(body->offset().y > 0);
            key(view, SDLK_END, SDL_EVENT_KEY_DOWN);
            break;
        case 1:
            CHECK(body->offset().y == body->maximum().y);
            tap(view, findControl(view,"修習")->bounds().center());
            break;
        case 2:
            CHECK(findControl(view,"修習")->selected);
            CHECK(body->offset().y == 0);
            tap(view, findControl(view,"圖譜")->bounds().center());
            break;
        case 3:
            CHECK_FALSE(findControl(view,"修習"));
            gamepad(view, SDL_GAMEPAD_BUTTON_EAST);
            break;
        case 4:
            CHECK(findControl(view,"修習")->selected);
            CHECK(view.focusedChild() == findControl(view,"圖譜"));
            key(view, SDLK_ESCAPE);
            break;
        default: FAIL("Skill inspection did not close");
        }
    };
    run(previewChoice(ui, fight, {Gift::Technique, id(Art::Venom)}));
    CHECK(step == 5);
    CHECK(fight.build.rank(Art::Venom) == 0);
    CHECK(fight.random.state() == seed);
    CHECK(fight.frame == 0);
}

TEST_CASE_METHOD(MemoryUi, "SWARM only reveals a hidden link once the corresponding shrine is known", "[swarm][ui]")
{
    UiTestDrawing drawing;
    Techniques links;
    links.skills.push_back({.name = "祕傳", .art = Art::Fist, .form = Form::Hidden, .description = "震退近敵。"});
    Expedition start{.stage = secretFor(Art::Fist), .seed = 567};
    bool visited = false;
    SECTION("still undiscovered") {}
    SECTION("learned in an earlier expedition") { start.legacy.secrets = 1 << id(start.stage); }
    SECTION("found during this run") { visited = true; }
    TestCombat fight(start, {}, testCatalog(), std::move(links));
    fight.record.finds.shrine = visited;
    onInput = [&](Widget& view) {
        CHECK((findControl(view,"戰訣") != nullptr) == (visited || start.legacy.knows(start.stage)));
        key(view, SDLK_ESCAPE);
    };
    run(inspectKit(ui, fight, {Section::Arts,id(Art::Fist)}));
}

TEST_CASE_METHOD(MemoryUi, "SWARM rewards ignore movement and keyboard confirmation but allow explicit shortcuts", "[swarm][ui]")
{
    struct GuardClock : Engine::FrameSink
    {
        GuardClock() { Engine::setFrameSink(this); }
        ~GuardClock() override { Engine::setFrameSink(nullptr); }
        void present(SDL_Renderer*) override {}
    } clock;
    UiTestDrawing drawing;
    FrameBudget budget(144);
    TestGame game({.seed = 54});
    auto& f = game.combat();
    f.frame += game.levelWait();
    f.player.xp = float(game.experienceNeeded());
    f.player.unit->invincible = ticks(5);
    game.tick({});
    REQUIRE(game.offer());
    REQUIRE(game.offer()->source == Source::Level);
    const auto initialFirst = game.offer()->cards[0];
    const int initialBanishes = f.build.banishes();
    const int initialSkips = f.build.skips();
    int step{};
    onInput = [&](Widget& view) {
        switch (step++)
        {
        case 0:
            // Repeated Space taps from combat dashing must never select a card.
            key(view, SDLK_SPACE, SDL_EVENT_KEY_DOWN);
            key(view, SDLK_SPACE, SDL_EVENT_KEY_UP);
            key(view, SDLK_SPACE, SDL_EVENT_KEY_DOWN);
            key(view, SDLK_SPACE, SDL_EVENT_KEY_UP);
            // Press Enter, Gamepad South and card-0 pointer during the 380 ms guard window (no release yet).
            key(view, SDLK_RETURN, SDL_EVENT_KEY_DOWN);
            gamepad(view, SDL_GAMEPAD_BUTTON_SOUTH, true);
            view.dispatchPointerEvent({.phase = PointerPhase::ButtonDown, .source = PointerSource::Mouse,
                .pointerId = 0, .button = SDL_BUTTON_LEFT, .uiPosition = {260, 300}, .insidePresent = true});
            break;
        case 1:
            REQUIRE(game.offer());
            CHECK(game.offer()->cards[0] == initialFirst);
            // Release after the guard even on slow debug builds.
            clock.milliseconds += 410;
            key(view, SDLK_RETURN, SDL_EVENT_KEY_UP);
            gamepad(view, SDL_GAMEPAD_BUTTON_SOUTH, false);
            view.dispatchPointerEvent({.phase = PointerPhase::ButtonUp, .source = PointerSource::Mouse,
                .pointerId = 0, .button = SDL_BUTTON_LEFT, .uiPosition = {260, 300}, .insidePresent = true});
            break;
        case 2:
        {
            REQUIRE(game.offer());
            CHECK(game.offer()->cards[0] == initialFirst);
            const auto* focus = view.focusedChild();
            REQUIRE(focus);
            for (auto code : {SDLK_RIGHT, SDLK_DOWN, SDLK_LEFT, SDLK_UP, SDLK_D, SDLK_S, SDLK_A, SDLK_W,
                              SDLK_TAB, SDLK_SPACE, SDLK_RETURN, SDLK_E, SDLK_Q})
            {
                CAPTURE(code);
                key(view, code, SDL_EVENT_KEY_DOWN);
                key(view, code, SDL_EVENT_KEY_UP);
                CHECK(view.focusedChild() == focus);
            }
            break;
        }
        case 3:
            REQUIRE(game.offer());
            key(view, SDLK_B);
            break;
        case 4:
            REQUIRE(game.offer());
            key(view, SDLK_1);
            break;
        case 5:
            REQUIRE(game.offer());
            CHECK(f.build.banishes() == initialBanishes - 1);
            CHECK(game.offer()->cards[0] != initialFirst);
            key(view, SDLK_X);
            break;
        default: FAIL("Skip did not close the offer");
        }
    };
    run(chooseReward(ui, game, budget));
    CHECK(step == 6);
    CHECK_FALSE(game.offer());
    CHECK(f.build.skips() == initialSkips - 1);
    CHECK(f.player.xp > 0);

    SECTION("Fresh post-guard clicks and Gamepad South still confirm a card")
    {
        for (bool useGamepad : {false, true})
        {
            CAPTURE(useGamepad);
            f.frame += game.levelWait();
            f.player.xp = float(game.experienceNeeded());
            game.tick({});
            REQUIRE(game.offer());
            int confirmStep{};
            onInput = [&](Widget& view) {
                if (confirmStep++ == 0)
                {
                    clock.milliseconds += 410;
                    if (useGamepad)
                    {
                        gamepad(view, SDL_GAMEPAD_BUTTON_SOUTH, true);
                        gamepad(view, SDL_GAMEPAD_BUTTON_SOUTH, false);
                    }
                    else click(view, {260, 300});
                }
                else FAIL("Fresh post-guard confirm did not complete the offer");
            };
            run(chooseReward(ui, game, budget));
            CHECK(confirmStep == 1);
            CHECK_FALSE(game.offer());
        }
    }
}

TEST_CASE_METHOD(MemoryUi, "SWARM changelog viewer renders parsed releases and closes on back", "[swarm][ui][changelog]")
{
    UiTestDrawing drawing;
    const auto data = parseChangelog("# 更新日誌\n## 2026-12-29 0.2.0\n### 戰鬥\n- 新增化勁護體\n## 2026-12-28 0.1.0\n- 初版\n");
    REQUIRE(data.releases.size() == 2);
    ChangelogView view(data);
    int step{};
    onInput = [&](Widget& screen) {
        if (step++ == 0) key(screen, SDLK_ESCAPE);
        else FAIL("ChangelogView did not close on Escape");
    };
    run([&]() -> UiTask<> { co_await ui.run(view); }());
    CHECK(step == 1);
}

TEST_CASE_METHOD(MemoryUi, "Widget right-click-back opt-out handles gameplay right-click alone and during left drag", "[swarm][ui]")
{
    struct ArenaLike final : UiScreen<int>
    {
        bool dragging{};
        int rightClicks{};
        int backs{};
        explicit ArenaLike(bool rightClickBack) : UiScreen(UiLayer::World)
        {
            setFrame({0, 0, 1280, 720});
            setRightClickBack(rightClickBack);
            onBack([this] { ++backs; complete(1); });
        }
        PointerResult onPointerEvent(const PointerEvent& event) override
        {
            if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_RIGHT && event.insidePresent)
            {
                ++rightClicks;
                return PointerResult::Handled;
            }
            if (event.phase == PointerPhase::ButtonDown && event.button == SDL_BUTTON_LEFT && event.insidePresent)
            {
                dragging = true;
                return PointerResult::Captured;
            }
            if (event.phase == PointerPhase::ButtonUp && event.button == SDL_BUTTON_LEFT)
                dragging = false;
            return PointerResult::Ignored;
        }
    };

    const auto send = [](Widget& target, PointerPhase phase, std::uint8_t button) {
        target.dispatchPointerEvent({.phase = phase, .source = PointerSource::Mouse, .pointerId = 0,
            .button = button, .uiPosition = {640, 360}, .insidePresent = true});
    };

    // Control: default screen with an active UiPresentation triggers back_action_ on right-button up.
    {
        ArenaLike defaultScreen(true);
        onInput = [&](Widget& view) {
            send(view, PointerPhase::ButtonDown, SDL_BUTTON_RIGHT);
            send(view, PointerPhase::ButtonUp, SDL_BUTTON_RIGHT);
        };
        CHECK(show(defaultScreen) == 1);
        CHECK(defaultScreen.backs == 1);
    }

    // Opt-out screen (like Arena): standalone RMB and RMB during LMB drag never fire back_action_.
    {
        ArenaLike arena(false);
        int step{};
        onInput = [&](Widget& view) {
            switch (step++)
            {
            case 0:
                send(view, PointerPhase::ButtonDown, SDL_BUTTON_RIGHT);
                send(view, PointerPhase::ButtonUp, SDL_BUTTON_RIGHT);
                break;
            case 1:
                CHECK(arena.rightClicks == 1);
                CHECK(arena.backs == 0);
                send(view, PointerPhase::ButtonDown, SDL_BUTTON_LEFT);
                REQUIRE(arena.dragging);
                REQUIRE(arena.hasPointerCapture());
                send(view, PointerPhase::ButtonDown, SDL_BUTTON_RIGHT);
                send(view, PointerPhase::ButtonUp, SDL_BUTTON_RIGHT);
                break;
            case 2:
                CHECK(arena.rightClicks == 2);
                CHECK(arena.backs == 0);
                CHECK(arena.dragging);
                CHECK(arena.hasPointerCapture());
                send(view, PointerPhase::ButtonUp, SDL_BUTTON_LEFT);
                CHECK_FALSE(arena.dragging);
                CHECK_FALSE(arena.hasPointerCapture());
                arena.complete(0);
                break;
            default: FAIL("ArenaLike did not complete");
            }
        };
        CHECK(show(arena) == 0);
        CHECK(step == 3);
        CHECK(arena.backs == 0);
    }
}
