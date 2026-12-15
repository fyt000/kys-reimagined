#include "BattleReportCollector.h"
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

TEST_CASE("prebattle overview keeps both teams, equipment, neigong and synergy pages clear of the action bar",
          "[chess][battle][gui][preview][layout]")
{
    namespace Layout = ChessBattleOverviewLayout;
    CHECK(Layout::rowHeight(6) > Layout::rowHeight(Layout::maximumUnits));
    CHECK(Layout::rowHeight(Layout::maximumUnits) >= 30);
    CHECK_FALSE(UiGeometry::intersection(Layout::team(0), Layout::team(1)));
    CHECK(Layout::proceed.y + Layout::proceed.h <= 720);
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

TEST_CASE("prebattle loading credits cached assets ahead of pending work and skips their loaders",
          "[chess][battle][gui][preview][loading]")
{
    ScenePreloader::LoadQueue queue;
    std::vector<int> loaded;
    const auto load = [&](int id) {
        return [&, id](bool) { loaded.push_back(id); return ScenePreloader::LoadProgress{1, 1}; };
    };
    queue.add("cached portrait", load(1), {1, 1});
    queue.add("missing equipment", load(2));
    queue.add("cached synergy", load(3), {1, 1});
    queue.add("missing animation", load(4));
    queue.add("cached audio", load(5), {1, 1});

    CHECK(loaded.empty());
    CHECK(queue.fraction() == Catch::Approx(3.0 / 5));
    CHECK(queue.currentLabel() == "missing equipment");
    queue.advance();
    CHECK(loaded == std::vector<int>{2});
    CHECK(queue.fraction() == Catch::Approx(4.0 / 5));
    CHECK(queue.currentLabel() == "missing animation");
    queue.advance();
    CHECK(loaded == std::vector<int>{2, 4});
    CHECK(queue.complete());
    CHECK(queue.fraction() == 1.0);
}

TEST_CASE("prebattle loading advances within partially cached animation groups",
          "[chess][battle][gui][preview][loading]")
{
    ScenePreloader::LoadQueue queue;
    std::size_t frame = 2;
    queue.add("animation", [&](bool) { return ScenePreloader::LoadProgress{++frame, 4}; }, {frame, 4});
    queue.add("cached portrait", [](bool) { FAIL("Cached portrait must not be loaded again"); return ScenePreloader::LoadProgress{}; }, {1, 1});

    CHECK(queue.fraction() == Catch::Approx(0.75));
    queue.advance();
    CHECK_FALSE(queue.complete());
    CHECK(queue.fraction() == Catch::Approx(0.875));
    queue.advance();
    CHECK(queue.complete());
    CHECK(queue.fraction() == 1.0);
}

TEST_CASE("prebattle loading discovers uncached groups incrementally without reducing progress",
          "[chess][battle][gui][preview][loading]")
{
    ScenePreloader::LoadQueue queue;
    std::size_t calls{};
    queue.add("cached icon", [](bool) { return ScenePreloader::LoadProgress{1, 1}; }, {1, 1});
    queue.add("undiscovered group", [&](bool) { return ScenePreloader::LoadProgress{calls++, 3}; });
    queue.add("empty group", [](bool) { return ScenePreloader::LoadProgress{0, 0}; });

    CHECK(queue.fraction() == Catch::Approx(1.0 / 3));
    queue.advance();
    CHECK(queue.fraction() == Catch::Approx(1.0 / 3));
    for (int frame = 1; frame <= 3; ++frame)
    {
        queue.advance();
        CHECK(queue.fraction() == Catch::Approx((1.0 + frame / 3.0) / 3));
    }
    CHECK(queue.currentLabel() == "empty group");
    queue.advance();
    CHECK(queue.complete());
    CHECK(queue.fraction() == 1.0);
}

TEST_CASE("a waiting or failed battle download preserves completed work for retry",
          "[chess][battle][gui][preview][loading]")
{
    using namespace ScenePreloader;
    LoadQueue queue;
    auto state = LoadState::Waiting;
    queue.add("loaded", [](bool) { return LoadProgress{1, 1}; });
    queue.add("battle effect", [&](bool retry) {
        if (retry) return LoadProgress{1, 1};
        if (state == LoadState::Waiting) return LoadProgress{.state = state};
        return LoadProgress{.state = state, .failedAsset = "effect.zip"};
    });

    REQUIRE(queue.advance() == LoadState::Advanced);
    CHECK(queue.advance() == LoadState::Waiting);
    CHECK(queue.fraction() == 0.5);
    state = LoadState::Failed;
    CHECK(queue.advance() == LoadState::Failed);
    CHECK(queue.failedAsset() == "effect.zip");
    CHECK(queue.fraction() == 0.5);
    CHECK(queue.advance(true) == LoadState::Advanced);
    CHECK(queue.complete());
    CHECK(queue.failedAsset().empty());
}

TEST_CASE("retrying a failed atlas strip does not retry the following preload task", "[chess][loading]")
{
    using namespace ScenePreloader;
    LoadQueue queue;
    bool uploadFails = true;
    queue.setPendingUploadHooks([&] { return uploadFails; }, [&](std::string& failed) {
        if (!uploadFails) return LoadState::Advanced;
        failed = "sprite-atlas";
        return LoadState::Failed;
    });
    queue.add("next group", [](bool retry) {
        CHECK_FALSE(retry);
        return LoadProgress{1, 1};
    });
    bool retry = false;
    REQUIRE(queue.advanceFrameStep(retry, true) == LoadState::Failed);
    uploadFails = false;
    retry = true;
    REQUIRE(queue.advanceFrameStep(retry, false) == LoadState::Advanced);
    REQUIRE_FALSE(queue.tasksComplete());
    CHECK(queue.advanceFrameStep(retry, false) == LoadState::Advanced);
    CHECK(queue.complete());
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
    CHECK(input.units[0].weaponId == 501);
    CHECK(input.units[0].armorId == 502);
    REQUIRE(input.units[0].actionPlan);
    CHECK(input.units[0].actionPlan->normalSkill.id == 101);
    CHECK(input.units[0].actionPlan->ultimateSkill.id == 102);
    CHECK(input.units[0].skillNames == "平招 絕招");

    const auto resolved = Battle::resolveBattleSetupCombos(input.setup.allyRoster, input.setup);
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
    input.setup.comboDefinitions.push_back(combo);

    const auto headless = HeadlessBattleRunner::run(input);
    CHECK(headless.finalRuntime.units.requireCore(1).shield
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

    const std::array<int, BattleSceneRenderMath::FightStyleCount> mixed{0, 0, 6, 8, 0};
    const auto indices = battleFightIdleFrameIndices(mixed);
    REQUIRE(indices.size() == 4);
    for (int facing = 0; facing < 4; ++facing)
    {
        CHECK(indices[facing] == BattleSceneRenderMath::calRenderUnitPic(
            mixed, BattleSceneRenderMath::realTowardsFromFaceTowards(facing), -1, 0));
    }
}

TEST_CASE("two-stage battle prep gates formation and StartBattle on queue completion, atlas flush and retry",
          "[chess][battle][gui][preload][stages]")
{
    using ScenePreloader::LoadProgress;
    using ScenePreloader::LoadQueue;
    using ScenePreloader::LoadState;

    LoadQueue formation;
    LoadQueue combat;

    int formationAtlasPending = 0;
    bool failFormationAtlasOnce = true;
    formation.setPendingUploadHooks(
        [&]() { return formationAtlasPending > 0; },
        [&](std::string& failed) {
            if (failFormationAtlasOnce)
            {
                failFormationAtlasOnce = false;
                failed = "sprite-atlas";
                return LoadState::Failed;
            }
            --formationAtlasPending;
            return LoadState::Advanced;
        });

    bool failTerrainOnce = true;
    formation.add("場景模組", [&](bool retry) -> LoadProgress {
        if (failTerrainOnce && !retry)
        {
            failTerrainOnce = false;
            return {.state = LoadState::Failed, .failedAsset = "biome/test"};
        }
        formationAtlasPending = 1;
        return {1, 1};
    });
    formation.add("棋子待機動作", [](bool) -> LoadProgress { return {1, 1}; });

    int& combatAtlasPending = formationAtlasPending; // Both queues share the renderer atlas.
    combat.setPendingUploadHooks(
        [&]() { return combatAtlasPending > 0; },
        [&](std::string&) {
            --combatAtlasPending;
            return LoadState::Advanced;
        });

    bool failVfxOnce = true;
    combat.add("武學特效", [&](bool retry) -> LoadProgress {
        if (failVfxOnce && !retry)
        {
            failVfxOnce = false;
            return {.state = LoadState::Failed, .failedAsset = "eft/vfx"};
        }
        combatAtlasPending = 1;
        return {1, 1};
    });
    combat.add("攻擊音效", [](bool) -> LoadProgress { return {1, 1}; });

    double lastFullFraction = chessBattleOverviewDisplayFraction(
        false, formation.fraction(), formation.complete(), combat.fraction(), combat.complete());
    CHECK(lastFullFraction == Catch::Approx(0.0));
    CHECK_FALSE(chessBattleOverviewReadyToProceed(true, formation.complete(), combat.complete()));
    CHECK_FALSE(chessBattleOverviewReadyToProceed(false, formation.complete(), combat.complete()));

    // First formation step fails and recovers on retry.
    bool retry = false;
    CHECK(formation.advanceFrameStep(retry, false) == LoadState::Failed);
    CHECK(formation.failedAsset() == "biome/test");
    retry = true;
    CHECK(formation.advanceFrameStep(retry, false) == LoadState::Advanced);
    CHECK(formation.failedAsset().empty());
    CHECK(formation.advanceFrameStep(retry, false) == LoadState::Advanced);
    REQUIRE(formation.tasksComplete());
    // Pending atlas upload still gates formation readiness.
    CHECK_FALSE(formation.complete());
    CHECK_FALSE(chessBattleOverviewReadyToProceed(true, formation.complete(), combat.complete()));
    CHECK(formation.advanceFrameStep(retry, false) == LoadState::Failed);
    CHECK(formation.failedAsset() == "sprite-atlas");
    CHECK_FALSE(formation.complete());
    retry = true;
    CHECK(formation.advanceFrameStep(retry, false) == LoadState::Advanced);
    REQUIRE(formation.complete());
    formation.retireIfComplete();

    // Formation is now ready while combat is still pending.
    CHECK(chessBattleOverviewReadyToProceed(true, formation.complete(), combat.complete()));
    CHECK_FALSE(chessBattleOverviewReadyToProceed(false, formation.complete(), combat.complete()));
    CHECK(chessBattleOverviewDisplayFraction(
        true, formation.fraction(), formation.complete(), combat.fraction(), combat.complete()) == Catch::Approx(1.0));
    const double midFraction = chessBattleOverviewDisplayFraction(
        false, formation.fraction(), formation.complete(), combat.fraction(), combat.complete());
    CHECK(midFraction >= lastFullFraction);
    CHECK(midFraction < 1.0);
    lastFullFraction = midFraction;

    // Combat stage fails, retries, and gates full readiness on its atlas flush.
    retry = false;
    CHECK(combat.advanceFrameStep(retry, false) == LoadState::Failed);
    CHECK(combat.failedAsset() == "eft/vfx");
    retry = true;
    CHECK(combat.advanceFrameStep(retry, false) == LoadState::Advanced);
    CHECK(combat.advanceFrameStep(retry, false) == LoadState::Advanced);
    REQUIRE(combat.tasksComplete());
    CHECK(formation.complete());
    CHECK(formation.fraction() == 1.0);
    CHECK_FALSE(combat.complete());
    CHECK_FALSE(chessBattleOverviewReadyToProceed(false, formation.complete(), combat.complete()));
    const double preFlushFraction = chessBattleOverviewDisplayFraction(
        false, formation.fraction(), formation.complete(), combat.fraction(), combat.complete());
    CHECK(preFlushFraction >= lastFullFraction);
    CHECK(preFlushFraction <= 0.99);

    CHECK(combat.advanceFrameStep(retry, false) == LoadState::Advanced);
    REQUIRE(combat.complete());
    CHECK(chessBattleOverviewReadyToProceed(false, formation.complete(), combat.complete()));
    CHECK(chessBattleOverviewDisplayFraction(
        false, formation.fraction(), formation.complete(), combat.fraction(), combat.complete()) == Catch::Approx(1.0));
}

TEST_CASE("management fighter prefetch selects bounded deployed fighters only and yields outside management",
          "[chess][battle][gui][preload][management]")
{
    ChessGameContentData data;
    const auto addRole = [&](int roleId, int headId) {
        ChessRoleDefinition role;
        role.ID = roleId;
        role.HeadID = headId;
        role.Name = std::to_string(roleId);
        role.Cost = 1;
        role.MaxHP = 100;
        data.roles.emplace(roleId, role);
    };
    addRole(1, 101);
    addRole(2, 102);
    addRole(3, 101); // duplicate headId
    addRole(4, 104);
    addRole(5, -1);  // invalid headId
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

    CHECK(chessBattleManagementPrefetchHeadIds(state, content) == std::vector<int>{104, 101, 102});
    CHECK(chessBattleManagementPrefetchHeadIds(state, content, 2) == std::vector<int>{104, 101});

    state.phase = ChessSessionPhase::BattlePreparation;
    CHECK(chessBattleManagementPrefetchHeadIds(state, content).empty());

    state.phase = ChessSessionPhase::RewardChoice;
    CHECK(chessBattleManagementPrefetchHeadIds(state, content).empty());
}
