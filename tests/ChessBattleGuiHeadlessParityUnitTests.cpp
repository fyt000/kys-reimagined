#include "BattleReportCollector.h"
#include "ChessGameContentData.h"
#include "BattleSetupFactory.h"
#include "BattleSummaryBuilder.h"
#include "BattlefieldData.h"
#include "ChessCombo.h"
#include "ChessGuiBattleFlow.h"
#include "ChessBattleOverviewLayout.h"
#include "ChessCatalogQueries.h"
#include "ChessGameplayEffect.h"
#include "ChessPreparedBattleAnalysis.h"
#include "HeadlessBattleRunner.h"
#include "ScenePreloader.h"
#include "UiTestDriver.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

using namespace KysChess;

namespace
{

std::shared_ptr<const ChessGameContent> parityContent()
{
    ChessGameContentData data;
    for (int id : {10, 11, 20})
    {
        ChessRoleDefinition role;
        role.ID = id;
        role.Name = std::to_string(id);
        role.Cost = 1;
        role.MaxHP = 100;
        role.Attack = 10;
        role.Defence = 5;
        data.roles.emplace(id, role);
    }
    return std::make_shared<const ChessGameContent>(std::move(data));
}

}

TEST_CASE("initial battle camera converts the integer allied grid average to world coordinates",
          "[chess][battle][gui][camera][parity]")
{
    struct Unit
    {
        int id{};
        int team{};
        Point grid;
    };

    const std::vector<Unit> units{
        {2, 0, {10, 10}},
        {7, 0, {11, 12}},
        {20, 1, {40, 40}},
    };
    const BattlefieldData terrain;
    Point convertedGrid;
    const auto center = chessGuiInitialBattleCameraCenter(
        units,
        [&terrain, &convertedGrid](int x, int y) {
            convertedGrid = {x, y};
            return terrain.worldPosition(x, y);
        });

    CHECK(center.grid.x == 10);
    CHECK(center.grid.y == 11);
    CHECK(convertedGrid.x == center.grid.x);
    CHECK(convertedGrid.y == center.grid.y);
    CHECK(center.world.x == terrain.worldPosition(10, 11).x);
    CHECK(center.world.y == terrain.worldPosition(10, 11).y);

    const auto averagedWorld = (
        terrain.worldPosition(10, 10)
        + terrain.worldPosition(11, 12)) * 0.5;
    CHECK(center.world.x != averagedWorld.x);
    CHECK(center.world.y != averagedWorld.y);
}

TEST_CASE("prebattle rows follow repeated swaps with each character's equipment", "[chess][battle][gui][preview]")
{
    const ChessPreparedBattleUnitAnalysis a{.unitId = 7, .weaponItemId = 42};
    const ChessPreparedBattleUnitAnalysis b{.unitId = 3, .armorItemId = 16};
    const ChessPreparedBattleUnitAnalysis c{.unitId = 12};
    std::vector<const ChessPreparedBattleUnitAnalysis*> rows{&a, &b, &c};
    std::vector<std::pair<int, int>> swaps{{7, 3}};
    std::size_t applied{};
    applyBattleOverviewSwaps(rows, swaps, applied);
    CHECK(rows[0]->armorItemId == 16);
    CHECK(rows[1]->weaponItemId == 42);
    swaps.emplace_back(7, 12);
    swaps.emplace_back(12, 3);
    applyBattleOverviewSwaps(rows, swaps, applied);
    CHECK(rows[0] == &c);
    CHECK(rows[1] == &b);
    CHECK(rows[2] == &a);
    CHECK(applied == swaps.size());
}

TEST_CASE("prebattle swaps only target another occupied allied row", "[chess][battle][gui][preview][layout]")
{
    namespace Layout = ChessBattleOverviewLayout;
    for (int count = 2; count <= Layout::maximumUnits; ++count)
    {
        const auto at = [count](UiRect frame) {
            return Layout::swapTarget({float(frame.x + 1), float(frame.y + 1)}, 0, 2, count);
        };
        CHECK(at(Layout::row(0, 0, count)) == -1);
        CHECK(at(Layout::row(0, 1, count)) == 1);
        CHECK(at(Layout::equipment(Layout::row(0, 1, count), 1)) == 1);
        CHECK(at(Layout::row(1, 1, count)) == -1);
        if (count > 2) CHECK(at(Layout::row(0, 2, count)) == -1);
        CHECK(at(Layout::proceed) == -1);
    }
}

TEST_CASE("prebattle overview keeps both teams, equipment, neigong and synergy pages clear of the action bar",
          "[chess][battle][gui][preview][layout]")
{
    namespace Layout = ChessBattleOverviewLayout;
    CHECK(Layout::rowHeight(6) > Layout::rowHeight(Layout::maximumUnits));
    CHECK(Layout::rowHeight(Layout::maximumUnits) >= 30);
    CHECK_FALSE(UiGeometry::intersection(Layout::team(0), Layout::team(1)));
    CHECK(Layout::proceed.y + Layout::proceed.h <= 720);
    CHECK(Layout::proceed.x + Layout::proceed.w <= 1280);
    CHECK(Layout::mapFormation.x + Layout::mapFormation.w < Layout::proceed.x);
    CHECK(Layout::mapFormation.y == Layout::proceed.y);
    for (int count = 1; count <= Layout::maximumUnits; ++count)
    {
        for (int side = 0; side < 2; ++side)
        {
            CAPTURE(count, side);
            const auto team = Layout::team(side);
            const auto skills = Layout::neigong(side);
            CHECK(team.y + team.h < Layout::proceed.y);
            CHECK(UiGeometry::intersection(team, skills) == skills);
            CHECK(skills.y + skills.h <= Layout::rowsTop - 24);
            for (int index = 0; index < count; ++index)
            {
                const auto row = Layout::row(side, index, count);
                CHECK(UiGeometry::intersection(team, row) == row);
                CHECK(row.y + row.h <= Layout::synergyTopFor(count));
                if (index > 0) CHECK_FALSE(UiGeometry::intersection(Layout::row(side, index - 1, count), row));
                const auto weapon = Layout::equipment(row, 0);
                const auto armor = Layout::equipment(row, 1);
                CHECK(UiGeometry::intersection(row, weapon) == weapon);
                CHECK(UiGeometry::intersection(row, armor) == armor);
                CHECK_FALSE(UiGeometry::intersection(weapon, armor));
            }
            const auto pager = Layout::synergyPager(side, count);
            CHECK(UiGeometry::intersection(team, pager) == pager);
            for (int i = 0; i < Layout::synergiesPerPage; ++i)
            {
                const auto slot = Layout::synergy(side, i, count);
                CHECK(UiGeometry::intersection(team, slot) == slot);
                CHECK_FALSE(UiGeometry::intersection(slot, pager));
            }
        }
    }
}

TEST_CASE("long internal skill lists leave room for the hidden count on both teams", "[chess][battle][gui][layout]")
{
    namespace Layout = ChessBattleOverviewLayout;
    for (int side = 0; side < 2; ++side)
    {
        const auto button = Layout::neigong(side);
        const auto strip = Layout::neigongStrip(button);
        CHECK(UiGeometry::intersection(button, strip) == strip);
        for (const int count : {1, 9, 10, 11, 19, 41})
        {
            const int shown = Layout::neigongIcons(strip.w, count);
            CHECK(shown > 0);
            CHECK(shown <= count);
            CHECK(shown * Layout::skillStep + (shown < count ? 40 : 0) <= strip.w);
            if (count * Layout::skillStep <= strip.w) CHECK(shown == count);
        }
    }
}

TEST_CASE("prebattle loading credits cached steps and skips their work", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    std::vector<int> loaded;
    const auto load = [&](int id) {
        return [&, id](LoadQueue&) -> UiTask<void> {
            loaded.push_back(id);
            co_return;
        };
    };
    queue.add("cached portrait", load(1), 1.0);
    queue.add("missing equipment", load(2));
    queue.add("cached synergy", load(3), 1.0);
    queue.add("missing animation", load(4));
    queue.add("cached audio", load(5), 1.0);

    CHECK(loaded.empty());
    CHECK(queue.fraction() == Catch::Approx(3.0 / 5));
    CHECK(queue.currentLabel() == "missing equipment");
    runUi(loop, queue.runNext());
    CHECK(loaded == std::vector<int>{2});
    CHECK(queue.fraction() == Catch::Approx(4.0 / 5));
    CHECK(queue.currentLabel() == "missing animation");
    runUi(loop, queue.runNext());
    CHECK(loaded == std::vector<int>{2, 4});
    CHECK(queue.complete());
    CHECK(queue.fraction() == 1.0);
}

TEST_CASE("partially cached and empty groups report progress without advancing the publication milestone",
          "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    queue.add("animation", [](LoadQueue& loads) -> UiTask<void> {
        CHECK(loads.fraction() == Catch::Approx(0.75));
        loads.report(3, 4);
        co_await UiLoop::current().nextDisplayFrame();
        CHECK(loads.fraction() == Catch::Approx(0.875));
        CHECK_FALSE(loads.complete());
    }, 0.5);
    queue.add("cached portrait", [](LoadQueue&) -> UiTask<void> {
        FAIL("Cached portrait must not be loaded again");
        co_return;
    }, 1.0);
    runUi(loop, queue.runNext());
    CHECK(queue.complete());
    CHECK(queue.fraction() == 1.0);

    LoadQueue discovered;
    discovered.add("cached icon", {}, 1.0);
    discovered.add("undiscovered group", [](LoadQueue& loads) -> UiTask<void> {
        for (std::size_t frame = 0; frame <= 3; ++frame)
        {
            loads.report(frame, 3);
            CHECK(loads.fraction() == Catch::Approx((1.0 + frame / 3.0) / 3));
        }
        co_return;
    });
    discovered.add("empty group", [](LoadQueue& loads) -> UiTask<void> {
        loads.report(0, 0);
        co_return;
    });
    CHECK(discovered.fraction() == Catch::Approx(1.0 / 3));
    runUi(loop, discovered.runNext());
    CHECK(discovered.currentLabel() == "empty group");
    runUi(loop, discovered.runNext());
    CHECK(discovered.complete());
    CHECK(discovered.fraction() == 1.0);
}

TEST_CASE("early courtyard confirmation waits for sprites discovered after the map download", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    bool failUpload{};
    SECTION("successful publication") {}
    SECTION("publication fails") { failUpload = true; }
    queue.add("map", [&, label = std::string("courtyard atlas")](LoadQueue& loads) -> UiTask<void> {
        co_await loop.nextDisplayFrame();
        for (int i = 0; i < 64; ++i) loads.add("resident sprite", {}, 1.0);
        co_await loop.nextDisplayFrame();
        loads.add(label, [&](LoadQueue& atlas) -> UiTask<void> {
            co_await loop.nextDisplayFrame();
            if (failUpload) atlas.fail("sprite-atlas");
        });
    });
    auto confirm = [&]() -> UiTask<void> {
        REQUIRE(queue.running());
        REQUIRE(queue.end() == 1);
        co_await queue.waitFor();
        CHECK(queue.end() == 66);
        CHECK(queue.complete() == !failUpload);
        if (failUpload)
        {
            CHECK(queue.currentLabel() == "courtyard atlas");
            CHECK(queue.failedAsset() == "sprite-atlas");
        }
    };
    auto load = [&]() -> UiTask<void> {
        while (queue.running()) co_await queue.runNext();
    };
    auto run = [&]() -> UiTask<void> {
        co_await boost::cobalt::join(confirm(), load());
    };
    runUi(loop, run());
}

TEST_CASE("a failed required asset wakes early waiters without replaying completed work", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    int attempts{};
    queue.add("loaded", {}, 1.0);
    queue.add("battle effect", [&](LoadQueue& loads) -> UiTask<void> {
        ++attempts;
        co_await UiLoop::current().nextDisplayFrame();
        CHECK(loads.running());
        CHECK(loads.fraction() == 0.5);
        loads.fail("effect.zip");
    });
    auto wait = [&]() -> UiTask<void> {
        co_await queue.waitFor(queue.end());
        CHECK_FALSE(queue.running());
        CHECK_FALSE(queue.complete());
        CHECK(queue.failedAsset() == "effect.zip");
    };
    auto run = [&]() -> UiTask<void> {
        co_await boost::cobalt::join(wait(), queue.runNext());
        co_await wait();
    };
    runUi(loop, run());
    CHECK(attempts == 1);
    CHECK(queue.fraction() == 0.5);
}

TEST_CASE("GUI battle captures completion after terminal presentation sets its result",
          "[chess][battle][gui][completion][lifecycle]")
{
    const auto verify = [](Battle::BattleOutcome outcome, int initialResult, int expectedResult) {
        ChessActionResult action;
        action.accepted = true;
        action.replaySequence = 42;
        std::optional<ChessActionResult> source{action};
        std::optional<ChessActionResult> destination;
        int presentationResult = initialResult;

        REQUIRE(captureChessGuiBattleCompletion(
            destination,
            source,
            outcome,
            presentationResult));

        CHECK_FALSE(source);
        REQUIRE(destination);
        CHECK(destination->accepted);
        CHECK(destination->replaySequence == 42);
        CHECK(presentationResult == expectedResult);
        CHECK_FALSE(captureChessGuiBattleCompletion(
            destination,
            source,
            outcome,
            presentationResult));
    };

    SECTION("terminal frame already set victory")
    {
        verify(Battle::BattleOutcome::PlayerVictory, 0, 0);
    }
    SECTION("terminal frame already set defeat")
    {
        verify(Battle::BattleOutcome::PlayerDefeat, 1, 1);
    }
    SECTION("timeout normalizes an unset presentation result to defeat")
    {
        verify(Battle::BattleOutcome::Timeout, -1, 1);
    }

    SECTION("aborted scene skips postbattle processing")
    {
        const std::optional<ChessActionResult> noCompletion;
        CHECK_FALSE(chessGuiBattleReadyForPostBattle(false, noCompletion));
    }

    SECTION("external exit after terminal action still skips postbattle processing")
    {
        ChessActionResult completed;
        completed.accepted = true;
        CHECK_FALSE(chessGuiBattleReadyForPostBattle(false, completed));
    }

    SECTION("completed scene enters postbattle processing")
    {
        ChessActionResult completed;
        completed.accepted = true;
        CHECK(chessGuiBattleReadyForPostBattle(true, completed));
    }
}

TEST_CASE("prebattle presentation facts come from the shared initialized battle setup", "[chess][battle][gui][preview][parity]")
{
    ChessGameContentData data;
    data.balance.starHPMult = 0.5;
    data.balance.starAtkMult = 0.5;
    data.balance.starDefMult = 0.5;
    data.balance.starSpdMult = 0.25;
    data.balance.starFlatHP = 10;
    data.balance.starFlatAtk = 5;
    data.balance.starFlatDef = 2;

    ChessRoleDefinition ally;
    ally.ID = 10;
    ally.HeadID = 77;
    ally.FighterID = 177;
    ally.Name = "測試俠客";
    ally.Cost = 3;
    ally.MaxHP = 100;
    ally.MaxMP = 50;
    ally.Attack = 20;
    ally.Defence = 10;
    ally.Speed = 8;
    ally.MagicID[2] = 102;
    ally.MagicPower[2] = 200;
    ally.MagicID[3] = 101;
    ally.MagicPower[3] = 100;
    data.roles.emplace(ally.ID, ally);

    ChessRoleDefinition enemy;
    enemy.ID = 20;
    enemy.HeadID = 88;
    enemy.FighterID = 188;
    enemy.Name = "測試敵手";
    enemy.Cost = 1;
    enemy.MaxHP = 100;
    enemy.Attack = 10;
    enemy.Defence = 5;
    enemy.Speed = 5;
    data.roles.emplace(enemy.ID, enemy);

    ChessMagicDefinition normal;
    normal.ID = 101;
    normal.Name = "平招";
    data.magics.emplace(normal.ID, normal);
    ChessMagicDefinition ultimate;
    ultimate.ID = 102;
    ultimate.Name = "絕招";
    data.magics.emplace(ultimate.ID, ultimate);
    data.items.emplace(501, ChessItemDefinition{.id = 501, .name = "測試劍"});
    data.items.emplace(502, ChessItemDefinition{.id = 502, .name = "測試護甲"});

    const auto temporaryBonus = YAML::Load("[{類型: 出招臨時屬性加成, 屬性: 攻擊, 百分比: 20, 持續幀數: 60}]");
    std::uint64_t nextRuleId{};
    ChessMagicEffectDefinition magicEffects{.magicId = ultimate.ID};
    REQUIRE(parseGameplayEffects(temporaryBonus, magicEffects.effects, magicEffects.rules, nextRuleId, "測試武學"));
    data.magicEffects.push_back(std::move(magicEffects));

    ComboDef combo;
    combo.id = 7;
    combo.name = "星級羈絆";
    combo.memberRoleIds = {10};
    combo.starSynergyBonus = true;
    combo.thresholds.push_back({2, "初階", {}});
    combo.thresholds.push_back({3, "高階", {}});
    auto& firstThreshold = combo.thresholds.front();
    REQUIRE(parseGameplayEffects(temporaryBonus, firstThreshold.effects, firstThreshold.rules, nextRuleId, "測試羈絆"));
    data.combos.push_back(combo);

    const ChessGameContent content(std::move(data));
    const auto selectedMagics = chessRoleMagicsForStar(content, *content.role(10), 2);
    REQUIRE(selectedMagics.size() == 2);
    CHECK(selectedMagics[0].first->ID == 101);
    CHECK(selectedMagics[1].first->ID == 102);

    PreparedChessBattle prepared;
    prepared.kind = PreparedChessBattleKind::Standalone;
    prepared.chosenMapId = -1;
    prepared.battleSeed = 123;
    prepared.units.push_back({.unitId = 1, .chessInstanceId = 1, .roleId = 10, .team = 0,
        .star = 2, .weaponItemId = 501, .armorItemId = 502, .tier = 3});
    prepared.units.push_back({.unitId = 2, .roleId = 20, .team = 1, .tier = 1});
    const auto input = BattleSetupFactory::build(prepared, content, kChessBattleFrameLimit);
    REQUIRE(input.units.size() == 2);
    CHECK(input.units[0].headId == 77);
    CHECK(input.units[0].fighterId == 177);
    CHECK(input.units[0].weaponId == 501);
    CHECK(input.units[0].armorId == 502);
    REQUIRE(input.units[0].actionPlan);
    CHECK(input.units[0].actionPlan->normalSkill.id == 101);
    CHECK(input.units[0].actionPlan->ultimateSkill.id == 102);
    CHECK(input.units[0].skillNames == "平招 絕招");

    const auto resolved = Battle::resolveBattleSetupCombos(input, 0);
    REQUIRE(resolved.size() == 1);
    const auto progress = chessComboProgress(content.combos().front(), resolved.front());
    CHECK(progress.physicalCount == 1);
    CHECK(progress.effectiveCount == 2);
    CHECK(progress.activeThresholdIndex == 0);
    CHECK(progress.nextThresholdIndex == 1);
    CHECK(formatChessComboProgressCount(progress) == "1+1/3 ✓");

    auto initialized = Battle::BattleRuntimeSession::createInitialized(input);
    const auto& runtime = initialized.session.requireRuntimeUnit(1);
    CHECK(runtime.headId == 77);
    CHECK(runtime.fighterId == 177);
    CHECK(runtime.skillNames == "平招 絕招");
    CHECK(runtime.weaponId == 501);
    CHECK(runtime.armorId == 502);
    CHECK(runtime.vitals.maxHp == 160);
    CHECK(runtime.stats.attack == 35);
    CHECK(runtime.stats.defence == 17);
    CHECK(runtime.stats.speed == 10);

    const auto overview = analyzePreparedChessBattle(prepared, content, kChessBattleFrameLimit, EffectDescriptionStyle::Full);
    REQUIRE(overview.combatInitialized);
    REQUIRE(overview.units.front().abilities.size() == 2);
    const auto& ability = overview.units.front().abilities.back();
    const auto* effectDefinition = content.magicEffect(ability.magicId);
    REQUIRE(effectDefinition);
    REQUIRE(overview.allySynergies.size() == 1);
    const auto& synergy = overview.allySynergies.front();
    REQUIRE(synergy.activeThresholdIndex == 0);
    const auto& thresholdDefinition = content.combos().front().thresholds.front();
    constexpr auto refreshRule = "重複施加刷新時間";
    CHECK(joinEffectDescriptionRows(ability.effects).contains(refreshRule));
    CHECK(joinEffectDescriptionRows(synergy.thresholds[synergy.activeThresholdIndex].effects).contains(refreshRule));
    CHECK_FALSE(joinEffectDescriptionRows(describeGameplayEffects(
        effectDefinition->effects, EffectDescriptionStyle::Compact)).contains(refreshRule));
    CHECK_FALSE(joinEffectDescriptionRows(describeGameplayEffectsAndManagementRules(
        thresholdDefinition.effects, thresholdDefinition.managementRules,
        EffectDescriptionStyle::Compact)).contains(refreshRule));
}

TEST_CASE("equal-power magic tie uses the same highest-ID ultimate in runtime and UI",
          "[chess][battle][gui][preview][parity][magic]")
{
    ChessGameContentData data;
    ChessRoleDefinition role;
    role.ID = 10;
    role.Cost = 1;
    role.MaxHP = 100;
    role.MagicID[0] = 101;
    role.MagicPower[0] = 200;
    role.MagicID[1] = 102;
    role.MagicPower[1] = 200;
    data.roles.emplace(role.ID, role);

    ChessMagicDefinition lowerId;
    lowerId.ID = 101;
    lowerId.Name = "較低識別碼";
    data.magics.emplace(lowerId.ID, lowerId);
    ChessMagicDefinition higherId;
    higherId.ID = 102;
    higherId.Name = "較高識別碼";
    data.magics.emplace(higherId.ID, higherId);

    const ChessGameContent content(std::move(data));
    const auto selected = chessRoleMagicsForStar(content, *content.role(10), 1);
    REQUIRE(selected.size() == 2);
    CHECK(selected.front().first->ID == 101);
    CHECK(selected.back().first->ID == 102);

    PreparedChessBattle prepared;
    prepared.kind = PreparedChessBattleKind::Standalone;
    prepared.chosenMapId = -1;
    prepared.units.push_back({.unitId = 1, .chessInstanceId = 1, .roleId = 10, .team = 0, .tier = 1});
    const auto input = BattleSetupFactory::build(prepared, content, kChessBattleFrameLimit);
    REQUIRE(input.units.size() == 1);
    REQUIRE(input.units.front().actionPlan);
    CHECK(input.units.front().actionPlan->normalSkill.id == 101);
    CHECK(input.units.front().actionPlan->ultimateSkill.id == 102);

    const auto abilities = chessAbilitiesForRoleStar(content, *content.role(10), 1);
    REQUIRE(abilities.size() == 2);
    CHECK(abilities.front().magicId == input.units.front().actionPlan->normalSkill.id);
    CHECK(abilities.back().magicId == input.units.front().actionPlan->ultimateSkill.id);
}

TEST_CASE("incremental GUI drain and headless runner consume identical shared input", "[chess][battle][gui][parity][determinism]")
{
    const auto content = parityContent();
    PreparedChessBattle prepared;
    prepared.kind = PreparedChessBattleKind::Standalone;
    prepared.chosenMapId = -1;
    prepared.battleSeed = 2;
    prepared.units.push_back({.unitId = 1, .chessInstanceId = 1, .roleId = 10, .team = 0, .tier = 1});
    prepared.units.push_back({.unitId = 2, .chessInstanceId = 2, .roleId = 11, .team = 0, .tier = 1});
    prepared.units.push_back({.unitId = 3, .roleId = 20, .team = 1, .tier = 1});
    prepared.formationSwaps.emplace_back(1, 2);
    SECTION("zero luck") {}
    SECTION("partial luck") { prepared.units.front().lethalRecovery = Battle::BattleLethalRecovery{40, 1, 120}; }
    SECTION("full luck") { prepared.units.front().lethalRecovery = Battle::BattleLethalRecovery{100, 1, 120}; }
    auto input = BattleSetupFactory::build(prepared, *content, 1);
    Battle::BattleSetupComboDefinition combo;
    combo.id = 23;
    combo.name = "琴棋書畫";
    combo.memberRoleIds = {10};
    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount.flat = 10;
    EffectRule rule;
    rule.id = {1};
    rule.event = EffectEvent::FrameAdvanced;
    rule.selector.kind = EffectSelectorKind::Self;
    rule.chancePct = 30;
    rule.actions = {{shield}};
    combo.thresholds.push_back({.count = 1, .rules = {rule}});
    input.comboDefinitions.push_back(combo);

    const auto headless = HeadlessBattleRunner::run(input);
    CHECK(headless.finalRuntime.units.require(1).shield
        == (prepared.units.front().lethalRecovery ? 10 : 0));
    auto creation = Battle::BattleRuntimeSession::createInitialized(input);
    BattleReportCollector collector;
    collector.consumeInitialization(creation.initialization, creation.session);
    std::vector<Battle::BattleDigestEvent> guiDigest;
    while (!creation.session.runtime().result.ended)
    {
        const auto frame = creation.session.runFrame();
        collector.consumeFrame(frame, creation.session);
        const auto digest = Battle::battleDigestEvents(frame);
        guiDigest.insert(guiDigest.end(), digest.begin(), digest.end());
    }
    const auto guiSummary = BattleSummaryBuilder::build(creation.session, collector.report());

    CHECK(guiDigest == headless.digestEvents);
    CHECK(guiSummary.outcome == headless.summary.outcome);
    CHECK(guiSummary.endFrame == headless.summary.endFrame);
    CHECK(guiSummary.survivors == headless.summary.survivors);
    CHECK(collector.report().battleResult() == headless.report.battleResult());
    CHECK(collector.report().battleEndFrame() == headless.report.battleEndFrame());
    CHECK(collector.report().events().size() == headless.report.events().size());
    HeadlessBattleResult gui;
    gui.digestEvents = std::move(guiDigest);
    gui.report = collector.report();
    gui.summary = guiSummary;
    gui.finalRuntime = creation.session.runtime();
    CHECK(HeadlessBattleRunner::digest(gui) == headless.digest);
    CHECK(HeadlessBattleRunner::run(input).digest == headless.digest);
}

TEST_CASE("dynamic battle fight idle frame indices derive all four facings from fightframe counts",
          "[chess][battle][gui][preload][idle]")
{
    CHECK(battleFightIdleFrameIndices({0, 7, 5, 0, 0}) == std::vector<int>{0, 7, 14, 21});
    CHECK(battleFightIdleFrameIndices({4, 0, 6, 0, 0}) == std::vector<int>{0, 4, 8, 12});
    CHECK(battleFightIdleFrameIndices({0, 0, 0, 0, 9}) == std::vector<int>{0, 9, 18, 27});
    CHECK(battleFightIdleFrameIndices({0, 0, 0, 0, 0}) == std::vector<int>{0, 1, 2, 3});

    const BattleFightLayout mixed{{0, 0, 6, 8, 0}};
    CHECK(battleFightIdleFrameIndices({{0, 7, 0, 0, 9}, 4}) == std::vector<int>{28, 37, 46, 55});
    const auto indices = battleFightIdleFrameIndices(mixed);
    REQUIRE(indices.size() == 4);
    for (int facing = 0; facing < 4; ++facing)
    {
        CHECK(indices[facing] == BattleSceneRenderMath::calRenderUnitPic(
            mixed, BattleSceneRenderMath::realTowardsFromFaceTowards(facing), -1, 0));
    }
}

TEST_CASE("the overview allows formation editors before direct battle start", "[chess][loading]")
{
    constexpr std::size_t formation = 3;
    constexpr std::size_t combat = 9;
    CHECK(battleOverviewGoal(BattleOverviewAction::Map, formation, combat) == formation);
    CHECK(battleOverviewGoal(BattleOverviewAction::Start, formation, combat) == combat);
}

TEST_CASE("formation opens only after publication and later combat uploads cannot reopen it", "[chess][loading]")
{
    using namespace ScenePreloader;
    UiLoop loop([] {});
    LoadQueue queue;
    UiSignal enteredFormation;
    queue.add("idle poses", {}, 1.0);
    const auto formation = queue.end() + 1;
    queue.add("formation atlas", [&](LoadQueue& loads) -> UiTask<void> {
        loads.report(1, 2);
        CHECK_FALSE(loads.reached(formation));
        CHECK(loads.fraction(0, formation) == 0.75);
        co_await loop.nextDisplayFrame();
    });
    queue.add("combat frames", [&](LoadQueue&) -> UiTask<void> {
        co_await enteredFormation.wait();
    });
    bool uploadFailure{};
    SECTION("published formation stays ready while combat uploads finish") {}
    SECTION("a failed intermediate upload blocks combat") { uploadFailure = true; }
    queue.add("combat atlas", [&](LoadQueue& loads) -> UiTask<void> {
        CHECK(loads.reached(formation));
        CHECK(loads.fraction(formation, loads.end()) == 0.5);
        if (uploadFailure) loads.fail("sprite-atlas");
        co_return;
    });
    auto play = [&]() -> UiTask<void> {
        co_await queue.waitFor(formation);
        CHECK(queue.reached(formation));
        CHECK_FALSE(queue.complete());
        CHECK(queue.fraction(formation, queue.end()) == 0);
        CHECK(queue.fraction() == 0.5);
        enteredFormation.notify();
        co_await queue.waitFor(queue.end());
        CHECK(queue.reached(formation));
        CHECK(queue.fraction(0, formation) == 1);
    };
    auto load = [&]() -> UiTask<void> {
        while (queue.running()) co_await queue.runNext();
    };
    auto run = [&]() -> UiTask<void> {
        co_await boost::cobalt::join(play(), load());
    };
    runUi(loop, run());
    CHECK(queue.complete() == !uploadFailure);
    if (uploadFailure) CHECK(queue.failedAsset() == "sprite-atlas");
    else CHECK(queue.fraction() == 1);
}

TEST_CASE("management fighter prefetch selects bounded deployed fighters only and yields outside management",
          "[chess][battle][gui][preload][management]")
{
    ChessGameContentData data;
    const auto addRole = [&](int roleId, int fighterId) {
        ChessRoleDefinition role;
        role.ID = roleId;
        role.HeadID = roleId;
        role.FighterID = fighterId;
        role.Name = std::to_string(roleId);
        role.Cost = 1;
        role.MaxHP = 100;
        data.roles.emplace(roleId, role);
    };
    addRole(1, 101);
    addRole(2, 102);
    addRole(3, 101); // shared fighter, distinct portrait
    addRole(4, 104);
    addRole(5, -1);  // invalid fighter
    addRole(6, 106); // bench
    addRole(7, 107); // shop candidate
    const ChessGameContent content(std::move(data));

    ChessSessionState state;
    state.phase = ChessSessionPhase::Management;
    state.roster.emplace(10, ChessSessionPiece{.instanceId = 10, .roleId = 1, .deployed = true});
    state.roster.emplace(20, ChessSessionPiece{.instanceId = 20, .roleId = 2, .deployed = true});
    state.roster.emplace(30, ChessSessionPiece{.instanceId = 30, .roleId = 3, .deployed = true});
    state.roster.emplace(40, ChessSessionPiece{.instanceId = 40, .roleId = 4, .deployed = true});
    state.roster.emplace(50, ChessSessionPiece{.instanceId = 50, .roleId = 5, .deployed = true});
    state.roster.emplace(60, ChessSessionPiece{.instanceId = 60, .roleId = 6, .deployed = false});
    state.formationSlots = {40, -1, 10, 30, 50, 20};
    state.shop.push_back({.roleId = 7});

    CHECK(chessBattleManagementPrefetchFighterIds(state, content) == std::vector<int>{104, 101, 102});
    CHECK(chessBattleManagementPrefetchFighterIds(state, content, 2) == std::vector<int>{104, 101});

    state.phase = ChessSessionPhase::BattlePreparation;
    CHECK(chessBattleManagementPrefetchFighterIds(state, content).empty());

    state.phase = ChessSessionPhase::RewardChoice;
    CHECK(chessBattleManagementPrefetchFighterIds(state, content).empty());
}
