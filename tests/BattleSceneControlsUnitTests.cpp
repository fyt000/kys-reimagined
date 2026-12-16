#include "BattleSceneControls.h"
#include "BattleSceneTestRuntimeFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <array>

TEST_CASE("Map preview inspection never follows a unit or changes the combat camera setting", "[battle_controls][formation]")
{
    for (bool automatic : {false, true})
    {
        BattleViewFocus focus;
        focus.setAutoCenter(automatic);
        focus.inspect(7);
        focus.hover(3);
        CHECK(focus.unitId() == 7);
        CHECK(focus.pinned());
        CHECK_FALSE(focus.following());
        focus.inspect(3);
        CHECK(focus.unitId() == 3);
        CHECK_FALSE(focus.following());
        focus.inspect(-1);
        CHECK_FALSE(focus.pinned());
        CHECK(focus.autoCenter() == automatic);
    }
}

TEST_CASE("Map preview swaps by click or drag without turning camera pans into swaps", "[battle_controls][formation]")
{
    constexpr std::array allies{2, 5, 8};
    FormationGesture click{5, {20, 20}};
    click.move({23, 21});
    CHECK_FALSE(click.dragging);
    CHECK(click.swapSource(-1, 5, allies) == -1);
    CHECK(click.swapSource(2, 5, allies) == 2);
    CHECK(click.swapSource(5, 5, allies) == -1);
    CHECK(click.swapSource(7, 5, allies) == -1);
    CHECK(click.swapSource(2, 8, allies) == -1);

    FormationGesture drag{5, {20, 20}};
    drag.move({28, 20});
    REQUIRE(drag.dragging);
    CHECK(drag.swapSource(-1, 2, allies) == 5);
    CHECK(drag.swapSource(8, 2, allies) == 5);
    CHECK(drag.swapSource(8, 7, allies) == -1);
    CHECK(drag.swapSource(8, -1, allies) == -1);
    drag.move({20, 20});
    CHECK(drag.dragging);
    CHECK(drag.swapSource(8, 5, allies) == -1);

    for (const int source : {-1, 7})
    {
        FormationGesture pan{source, {20, 20}};
        pan.move({110, 140});
        CHECK(pan.swapSource(5, 2, allies) == -1);
    }
}

TEST_CASE("Clicking a fighter locks inspection and follow until a different battlefield click", "[battle_controls][battle_inspector]")
{
    for (const bool teamCamera : {false, true})
    {
        BattleViewFocus focus;
        focus.setAutoCenter(teamCamera);
        focus.hover(7);
        CHECK(focus.unitId() == 7);
        CHECK_FALSE(focus.pinned());
        CHECK_FALSE(focus.following());
        CHECK(focus.autoCenter() == teamCamera);
        focus.select(7);
        focus.hover(-1);
        focus.hover(2);
        focus.pinInspector();
        CHECK(focus.unitId() == 7);
        CHECK(focus.pinned());
        CHECK(focus.following());
        CHECK(focus.autoCenter());
        focus.select(2);
        CHECK(focus.unitId() == 2);
        CHECK(focus.following());
        focus.select(-1);
        CHECK(focus.unitId() == -1);
        CHECK_FALSE(focus.pinned());
        CHECK_FALSE(focus.following());
        CHECK(focus.autoCenter() == teamCamera);
    }
}

TEST_CASE("The camera follows the clicked identity through movement without following hit shake", "[battle_controls]")
{
    using namespace BattleSceneTest;
    StoreFixture fixture({makeSetupUnit(0, 0, 1, 2, {1000, 1200}),
        makeSetupUnit(1, 1, 3, 4, {1600, 1700})});
    BattleViewFocus focus;
    focus.hover(1);
    CHECK_FALSE(focus.followPosition(fixture.store).has_value());
    focus.select(1);
    const auto initial = focus.followPosition(fixture.store);
    REQUIRE(initial.has_value());
    CHECK(initial->x == 1600);
    fixture.session.swapSetupUnitPositions(0, 1);
    fixture.store.setUnitShake(1, 4);
    focus.hover(0);
    const auto center = focus.followPosition(fixture.store);
    REQUIRE(center.has_value());
    CHECK(center->x == 1000);
    CHECK(center->y == 1200);
    focus.select(-1);
    CHECK_FALSE(focus.followPosition(fixture.store).has_value());
}

TEST_CASE("Inspector and manual camera controls do not silently start following", "[battle_controls][battle_inspector]")
{
    BattleViewFocus focus;
    focus.hover(1);
    focus.pinInspector();
    focus.hover(2);
    CHECK(focus.unitId() == 1);
    CHECK_FALSE(focus.following());
    focus.select(3);
    focus.setAutoCenter(false);
    CHECK_FALSE(focus.autoCenter());
    CHECK_FALSE(focus.following());
    CHECK(focus.pinned());
    CHECK(focus.unitId() == 3);
}

TEST_CASE("Overlapping rows pick the last drawn bar before the closest body", "[battle_controls][battle_inspector]")
{
    const std::array bodies{BattleScenePieceHitTarget{3, {100, 100, 60, 100}},
        BattleScenePieceHitTarget{4, {140, 100, 60, 100}}};
    const std::array bars{BattleScenePieceHitTarget{5, {100, 125, 50, 8}},
        BattleScenePieceHitTarget{6, {120, 128, 50, 8}}};
    CHECK(battleScenePieceAtPoint(bodies, {130, 130}, bars) == 6);
    CHECK(battleScenePieceAtPoint(bodies, {110, 130}, bars) == 5);
    CHECK(battleScenePieceAtPoint(bodies, {130, 130}) == 3);
    CHECK(battleScenePieceAtPoint(bodies, {158, 160}, bars) == 4);
    CHECK(battleScenePieceAtPoint(bodies, {300, 300}, bars) == -1);
}

TEST_CASE("BattleSceneControls keeps a stable two-row top-right layout", "[battle_controls]")
{
    const auto running = makeBattleControlLayout(1280);
    CHECK(running.hitTest({1236, 20}) == BattleControlId::Pause);
    CHECK(running.hitTest({1164, 20}) == BattleControlId::Log);
    CHECK(running.hitTest({1092, 20}) == BattleControlId::Speed);
    CHECK(running.hitTest({1092, 92}) == BattleControlId::PaperView);
    CHECK(running.hitTest({1164, 92}) == BattleControlId::CameraMode);
    CHECK(running.hitTest({1236, 92}) == BattleControlId::Surrender);
    CHECK(running.rect(BattleControlId::Log).has_value());


}

TEST_CASE("BattleControlCapture activates only a matching down and up", "[battle_controls]")
{
    const auto layout = makeBattleControlLayout(1280);
    BattleControlCapture capture;
    const PointerIdentity pointer{PointerSource::Touch, 9, SDL_BUTTON_LEFT};

    CHECK(capture.onDown(pointer, {1236, 20}, layout) == BattleControlId::Pause);
    CHECK(capture.onUp(pointer, {1092, 20}, layout) == BattleControlId::None);

    CHECK(capture.onDown(pointer, {1236, 20}, layout) == BattleControlId::Pause);
    CHECK(capture.onUp(pointer, {1236, 20}, layout) == BattleControlId::Pause);
}

TEST_CASE("BattleControlCapture never turns a battlefield drag into a control activation", "[battle_controls]")
{
    const auto layout = makeBattleControlLayout(1280);
    BattleControlCapture capture;
    const PointerIdentity pointer{PointerSource::Touch, 3, SDL_BUTTON_LEFT};

    CHECK(capture.onDown(pointer, {500, 400}, layout) == BattleControlId::None);
    CHECK(capture.onUp(pointer, {1236, 20}, layout) == BattleControlId::None);
}

TEST_CASE("surrender requires its own matching press and release", "[battle_controls][surrender]")
{
    const auto layout = makeBattleControlLayout(1280);
    BattleControlCapture capture;
    const PointerIdentity pointer{PointerSource::Mouse, 0, SDL_BUTTON_LEFT};
    CHECK(capture.onDown(pointer, {1236, 20}, layout) == BattleControlId::Pause);
    CHECK(capture.onUp(pointer, {1236, 92}, layout) == BattleControlId::None);
    CHECK(capture.onDown(pointer, {1236, 92}, layout) == BattleControlId::Surrender);
    capture.cancel(pointer);
    CHECK(capture.onUp(pointer, {1236, 92}, layout) == BattleControlId::None);
    CHECK(capture.onDown(pointer, {1236, 92}, layout) == BattleControlId::Surrender);
    CHECK(capture.onUp(pointer, {1236, 92}, layout) == BattleControlId::Surrender);
}

TEST_CASE("Battle inspector grows upward while preserving bottom and summary positions", "[battle_controls][battle_inspector]")
{
    const auto empty = makeBattleInspectorLayout({}, 0);
    const auto small = makeBattleInspectorLayout(std::array{78}, 0);
    const auto larger = makeBattleInspectorLayout(std::array{78, 98, 118}, 0);
    CHECK(empty.effects.y > small.effects.y);
    CHECK(small.effects.y > larger.effects.y);
    for (const auto& layout : {empty, small, larger})
    {
        CHECK(layout.effects.y + layout.effects.h == 704);
        CHECK(layout.effects.x + layout.effects.w + 12 == BattleInspectorLayout::summary.x);
        REQUIRE(layout.pages.size() == 1);
    }
}

TEST_CASE("Battle inspector pagination keeps complete variable-height cards and clamps expired pages", "[battle_controls][battle_inspector]")
{
    const std::array heights{78, 98, 118, 158, 78, 98, 118, 78, 98, 138, 118, 98, 78};
    const auto layout = makeBattleInspectorLayout(heights, 99);
    REQUIRE(layout.pages.size() > 1);
    CHECK(layout.page == int(layout.pages.size()) - 1);
    CHECK(layout.effects.y >= battleClockTop + battleClockHeight);
    CHECK(layout.effects.y + layout.effects.h == 704);
    int nextRow = 0;
    for (const auto& page : layout.pages)
    {
        CHECK(page.firstRow == nextRow);
        REQUIRE(page.rowCount > 0);
        CHECK(page.height <= BattleInspectorLayout::effectCapacity);
        nextRow += page.rowCount;
    }
    CHECK(nextRow == heights.size());
    CHECK(makeBattleInspectorLayout(std::array{78}, layout.page).page == 0);
    CHECK(makeBattleInspectorLayout({}, layout.page).page == 0);
    const auto exact = makeBattleInspectorLayout(std::array{BattleInspectorLayout::effectCapacity}, 0);
    CHECK(exact.pages.size() == 1);
    CHECK(exact.effects.y >= battleClockTop + battleClockHeight);
    CHECK(exact.pages.front().rowCount == 1);
}

TEST_CASE("Battle inspector panels capture input without swallowing their controls or the board", "[battle_controls][battle_inspector]")
{
    auto controls = makeBattleControlLayout(1280);
    const auto inspector = makeBattleInspectorLayout(std::array{300, 300, 300}, 0);
    addBattleInspectorControls(controls, inspector);
    CHECK(controls.hitTest({50, 200}) == BattleControlId::InspectorEffects);
    CHECK(controls.hitTest({700, 600}) == BattleControlId::InspectorBody);
    CHECK(controls.hitTest({1236, 548}) == BattleControlId::None);
    CHECK(controls.hitTest({124, 674}) == BattleControlId::InspectorPrevious);
    CHECK(controls.hitTest({260, 674}) == BattleControlId::InspectorNext);
    CHECK(controls.hitTest({500, 400}) == BattleControlId::None);
    CHECK(controls.hitTest({296, 600}) == BattleControlId::None);
    CHECK(controls.hitTest({1236, 20}) == BattleControlId::Pause);

    BattleControlCapture capture;
    const PointerIdentity pointer{PointerSource::Touch, 7, SDL_BUTTON_LEFT};
    CHECK(capture.onDown(pointer, {50, 200}, controls) == BattleControlId::InspectorEffects);
    CHECK(capture.onUp(pointer, {1236, 20}, controls) == BattleControlId::None);
}
