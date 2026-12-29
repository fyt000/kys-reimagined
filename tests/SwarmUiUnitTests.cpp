#include "Button.h"
#include "ChessGameContent.h"
#include "ChessGameContentData.h"
#include "ChessGlossaryUi.h"
#include "SwarmChoices.h"
#include "SwarmGame.h"
#include "SwarmInspection.h"
#include "SwarmPause.h"
#include "SwarmPerformance.h"
#include "UiTestSupport.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Swarm;
using namespace UiTests;

namespace
{
constexpr std::array heads{5, 7, 11, 13, 21, 27, 35, 102, 250, 399, 553, 899};

KysChess::ChessGameContent catalog()
{
    KysChess::ChessGameContentData data;
    for (const auto& art : Arts) data.magics[art.magic].Name = "演武";
    for (const auto& manual : Manuals) data.items[manual.item].name = "心經";
    for (const auto& relic : Relics) data.items[relic.item].name = "玉佩";
    return KysChess::ChessGameContent(std::move(data));
}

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

TEST_CASE_METHOD(MemoryUi, "SWARM pause keeps focus while backing out through an empty tab and equipment", "[swarm][ui]")
{
    UiTestDrawing drawing;
    const auto content = catalog();
    FrameBudget budget(144);
    Game game({.seed = 54}, {}, heads);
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
    run(pauseRun(ui, game, content, budget));
    CHECK(step == 8);
    CHECK(game.fight().frame == 0);
    CHECK(game.outcome() == Outcome::Playing);
}

TEST_CASE_METHOD(MemoryUi, "SWARM expedition opens the local formation guide without advancing a wave", "[swarm][ui]")
{
    UiTestDrawing drawing;
    const Expedition trip{.stage = Stage::Summit, .seed = 7};
    Game game(trip, {}, heads);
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

TEST_CASE_METHOD(MemoryUi, "SWARM reward inspection and pause preserve the pending offer and RNG", "[swarm][ui]")
{
    UiTestDrawing drawing;
    const auto content = catalog();
    FrameBudget budget(144);
    const Expedition start{.seed = 1234};
    Game game(start, {}, heads), control(start, {}, heads);
    for (int i = 0; i < 240; ++i)
    {
        const Input input{{1,.33f},i == 0};
        game.tick(input);
        control.tick(input);
    }
    REQUIRE(game.offer());
    REQUIRE(game.offer()->source == Source::Chest);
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
    run(chooseReward(ui, game, content, budget));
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
    const auto content = catalog();
    FrameBudget budget(144);
    Game game({.seed = 1234}, {}, heads);
    for (int i = 0; i < 240; ++i) game.tick({{1,.33f},i == 0});
    REQUIRE(game.offer());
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
    run(chooseReward(ui, game, content, budget));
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
    const auto content = catalog();
    Techniques links;
    for (int i = 0; i < 6; ++i)
        links.skills.push_back({.name = "同修", .art = i ? Art::Fist : Art::Venom,
            .partner = i ? Art::Venom : Art::Count, .description = "命中時有 20% 機率使目標眩暈。"});
    // A locked third branch must not be revealed by a link on its partner.
    links.skills.push_back({.name = "祕傳", .art = Art::Fist, .partner = Art::Venom, .form = Form::Hidden});
    Combat fight({.seed = 101}, {}, {}, std::move(links));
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
    run(previewChoice(ui, content, fight, {Gift::Technique, id(Art::Venom)}));
    CHECK(step == 5);
    CHECK(fight.build.rank(Art::Venom) == 0);
    CHECK(fight.random.state() == seed);
    CHECK(fight.frame == 0);
}

TEST_CASE_METHOD(MemoryUi, "SWARM only reveals a hidden link once the corresponding shrine is known", "[swarm][ui]")
{
    UiTestDrawing drawing;
    const auto content = catalog();
    Techniques links;
    links.skills.push_back({.name = "祕傳", .art = Art::Fist, .form = Form::Hidden, .description = "震退近敵。"});
    Expedition start{.stage = secretFor(Art::Fist), .seed = 567};
    bool visited = false;
    SECTION("still undiscovered") {}
    SECTION("learned in an earlier expedition") { start.legacy.secrets = 1 << id(start.stage); }
    SECTION("found during this run") { visited = true; }
    Combat fight(start, {}, {}, std::move(links));
    fight.record.finds.shrine = visited;
    onInput = [&](Widget& view) {
        CHECK((findControl(view,"戰訣") != nullptr) == (visited || start.legacy.knows(start.stage)));
        key(view, SDLK_ESCAPE);
    };
    run(inspectKit(ui, content, fight, {Section::Arts,id(Art::Fist)}));
}
