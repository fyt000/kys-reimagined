#include "BattleSceneHud.h"
#include "BattleSceneControls.h"
#include "BattleSceneRenderMath.h"
#include "BattleSceneUnitStore.h"
#include "BattleSceneTestRuntimeFixture.h"

#include "ChessBattleEffectSemantics.h"
#include "ChessBattleEffectTypes.h"
#include "ChessBattleTerms.h"
#include "ChessUiStyle.h"
#include "battle/BattleStatusSystem.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

using BattleSceneTest::StoreFixture;
using BattleSceneTest::makeSetupUnit;

TEST_CASE("A battle walk starts on sustained travel with room for a step", "[battle][scene_unit_store][walk]")
{
    using namespace KysChess::Battle;
    BattleRuntimeState runtime;
    runtime.movement.config.tileWidth = 48;
    BattleRuntimeUnitRecord enemy;
    enemy.id = 4;
    enemy.team = 1;
    enemy.motion.position = {400, 0};
    runtime.units.append(std::move(enemy));
    BattleRuntimeUnitRecord unit;
    unit.movement.targetId = 4;
    unit.reach = 100;
    BattleWalkCycle cycle;
    const auto advance = [&](float dx) {
        unit.motion.position.x += dx;
        unit.stride.advance({dx, 0}, runtime.movement.config.tileWidth);
        cycle.update(unit, runtime);
    };
    const auto pause = [&] {
        unit.stride.pause();
        cycle.update(unit, runtime);
    };

    SECTION("Short, opposing, and separated corrections do not add up to a walk")
    {
        for (int i = 0; i < 10; ++i)
        {
            advance(8);
            advance(-8);
            CHECK(cycle.phase < 0);
        }
        advance(16);
        pause();
        advance(16);
        CHECK(cycle.phase < 0);
        advance(8);
        CHECK(cycle.phase == 0);
    }
    SECTION("An in-range backstep stays in guard even over a full tile")
    {
        for (int i = 0; i < 10; ++i)
        {
            unit.motion.position.x -= 6;
            pause();
            CHECK(cycle.phase < 0);
        }
    }
    SECTION("Approaching the edge of attack range cannot trigger a last-tick run")
    {
        runtime.units.require(4).motion.position.x = 144;
        for (int i = 0; i < 6; ++i)
        {
            advance(8);
            CHECK(cycle.phase < 0);
        }
    }
    SECTION("An incoming rush needs more room than a stationary target")
    {
        auto& target = runtime.units.require(4);
        target.motion.position.x = 184;
        advance(8);
        target.motion.position.x -= 8;
        advance(8);
        target.motion.position.x -= 8;
        advance(8);
        CHECK(cycle.phase < 0);
        target.motion.position.x += 8;
        advance(8);
        CHECK(cycle.phase >= 0);
    }
    SECTION("Pursuing a retreating target can be a long walk just outside reach")
    {
        auto& target = runtime.units.require(4);
        target.motion.position.x = 108;
        for (int i = 0; i < 6; ++i)
        {
            target.motion.position.x += 8;
            advance(8);
            CHECK((cycle.phase >= 0) == (i == 5));
        }
        CHECK(cycle.phase == Catch::Approx(.0625));
    }
    SECTION("A single retreating tick near attack range does not start a walk")
    {
        auto& target = runtime.units.require(4);
        target.motion.position.x = 140;
        advance(8);
        advance(8);
        advance(8);
        target.motion.position.x += 8;
        advance(8);
        CHECK(cycle.phase < 0);
        advance(8);
        CHECK(cycle.phase < 0);
    }
    SECTION("Distance drives the cycle, including dash travel, and a stop clears it")
    {
        advance(12);
        CHECK(cycle.phase < 0);
        advance(12);
        CHECK(cycle.phase == 0);
        runtime.units.require(4).motion.position.x = 140;
        advance(16);
        CHECK(cycle.phase == Catch::Approx(.125));
        unit.motion.movementDashFrames = 5;
        pause();
        CHECK(cycle.phase == Catch::Approx(.125));
        unit.stride = {{16, 0}};
        unit.motion.position.x += 16;
        cycle.update(unit, runtime);
        CHECK(cycle.phase == Catch::Approx(.25));
        unit.motion.movementDashFrames = 0;
        for (int i = 0; i < 6; ++i) advance(16);
        CHECK(cycle.phase == Catch::Approx(0));
        pause();
        pause();
        CHECK(cycle.phase < 0);
        advance(8);
        CHECK(cycle.phase < 0);
    }
    SECTION("Combat, displacement, and death interrupt the walk without a grace frame")
    {
        advance(12);
        advance(12);
        REQUIRE(cycle.phase >= 0);
        SECTION("windup") { unit.pendingCast.emplace(); }
        SECTION("attack") { unit.animation.actType = 0; }
        SECTION("attack dash") { unit.animation.operation = BattleOperationType::Dash; }
        SECTION("forced movement") { unit.motion.knockbackFrames = 1; }
        SECTION("recovery") { unit.motion.postDashRetreatFrames = 1; }
        SECTION("airborne") { unit.motion.position.z = 8; }
        SECTION("feigned death") { unit.alive = false; unit.feignedDeathFrames = 5; }
        SECTION("death") { unit.alive = false; }
        pause();
        CHECK(cycle.phase < 0);
    }
}

TEST_CASE("Paper facing remembers both quadrant boundaries and holds a committed swing", "[battle][paper]")
{
    PaperFacingState pose;
    const Pointf forward{0,1,0}, right{1,0,0};
    CHECK(pose.update({1,1,0}, forward, right, -1, 0) == Towards_RightUp);
    CHECK(pose.update({-.05f,1,0}, forward, right, -1, 0) == Towards_RightUp);
    CHECK(pose.update({-1,1,0}, forward, right, -1, 0) == Towards_LeftUp);
    CHECK(pose.update({-1,-.05f,0}, forward, right, 1, 0) == Towards_LeftUp);
    CHECK(pose.update({-1,1,0}, -forward, -right, 1, 2) == Towards_LeftUp);
    CHECK(pose.update({-1,1,0}, -forward, -right, -1, 0) == Towards_RightDown);
}

TEST_CASE("Returning to Paper starts a fresh facing lock for the same swing type", "[battle][paper]")
{
    StoreFixture fixture({makeSetupUnit(0, 0, 0, 0, {})});
    auto& facing = fixture.store.requirePresentation(0).paperFacing;
    const Pointf forward{0, 1, 0}, right{1, 0, 0};
    CHECK(facing.update({1, 1, 0}, forward, right, 1, 1) == Towards_RightUp);
    fixture.store.resetPaperFacing();
    CHECK(facing.update({1, 1, 0}, -forward, -right, 1, 2) == Towards_LeftDown);
}

TEST_CASE("Battle ending moves corpses without advancing feigned death or canonical state", "[battle][scene_unit_store]")
{
    using namespace KysChess::Battle;
    BattleRuntimeState runtime;
    runtime.result.ended = true;
    runtime.movement.config.tileWidth = 100;
    runtime.movement.terrain.resize(64);
    for (int id = 0; id < 3; ++id)
    {
        BattleRuntimeUnitRecord record;
        record.id = id;
        record.alive = id == 2;
        record.feignedDeathFrames = id == 1 ? 17 : 0;
        record.motion.position = {3200.0f + id * 100, 3200, 36};
        record.motion.velocity = {10, 0, 6};
        runtime.units.append(std::move(record));
    }
    BattleRuntimeSession session(std::move(runtime));
    BattleSceneUnitStore store;
    store.initialize(session);
    const auto corpse = session.requireRuntimeUnit(0).motion.position;
    const auto feigned = session.requireRuntimeUnit(1).motion.position;
    const auto survivor = session.requireRuntimeUnit(2).motion.position;
    for (int i = 0; i < 4; ++i) store.advancePostBattleMotion();
    CHECK(store.presentationPosition(0).x > corpse.x);
    CHECK(session.requireRuntimeUnit(0).motion.position.x == corpse.x);
    CHECK(session.requireRuntimeUnit(0).motion.position.z == corpse.z);
    CHECK(store.presentationPosition(1).x == feigned.x);
    CHECK(store.presentationPosition(1).z == feigned.z);
    CHECK(session.requireRuntimeUnit(1).feignedDeathFrames == 17);
    CHECK(store.presentationPosition(2).x == survivor.x);
    CHECK_FALSE(store.requirePresentation(1).postBattleMotion);
    CHECK_FALSE(store.requirePresentation(2).postBattleMotion);
    CHECK(session.runtime().movement.frame == 0);
}

TEST_CASE("Combat participants stay revealed through windup and projectile flight", "[battle][fog][scene_unit_store]")
{
    using namespace KysChess::Battle;
    BattleRuntimeState runtime;
    for (int id = 0; id < 5; ++id)
    {
        BattleRuntimeUnitRecord record;
        record.id = id;
        record.team = id == 0 ? 0 : 1;
        record.alive = id != 4;
        record.animation.actType = id == 1 || id == 4 ? 0 : -1;
        runtime.units.append(std::move(record));
    }
    BattlePendingCastAction cast;
    cast.targetUnitId = 2;
    runtime.units.require(0).pendingCast = cast;
    BattleRuntimeSession session(std::move(runtime));
    BattleSceneUnitStore store;
    store.initialize(session);
    for (int i = 0; i < 40; ++i) store.updateCombatVisibility({});
    CHECK(store.combatVisible(1));
    CHECK(store.combatVisible(2));
    CHECK_FALSE(store.combatVisible(3));
    CHECK_FALSE(store.combatVisible(4));

    BattleRuntimeState flying;
    for (const auto& unit : session.runtimeUnits()) flying.units.append(unit);
    flying.units.require(1).animation.actType = -1;
    BattleAttackPayload projectile(BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::Combat, BattleAttackReflectionLineageKind::Ordinary);
    projectile.attackSourceUnitId = 0;
    projectile.preferredTargetUnitId = 2;
    flying.attacks.active.emplace_back(projectile);
    projectile.attackSourceUnitId = 1;
    projectile.preferredTargetUnitId = 0;
    flying.attacks.active.emplace_back(projectile);
    BattleRuntimeSession flightSession(std::move(flying));
    store.initialize(flightSession);
    for (int i = 0; i < 40; ++i) store.updateCombatVisibility({});
    CHECK(store.combatVisible(1));
    CHECK(store.combatVisible(2));
    CHECK_FALSE(store.combatVisible(3));
}

TEST_CASE("Combat reveal lingers briefly after a hit without revealing other enemies", "[battle][fog][scene_unit_store]")
{
    using namespace KysChess::Battle;
    StoreFixture fixture({makeSetupUnit(0, 0, 1, 2, {10, 20}),
        makeSetupUnit(1, 1, 8, 2, {400, 20}), makeSetupUnit(2, 1, 8, 3, {400, 30})});
    const std::array events{BattleGameplayEvent{
        .type = BattleGameplayEventType::ProjectileHit, .sourceUnitId = 1, .targetUnitId = 0}};
    fixture.store.updateCombatVisibility(events);
    CHECK(fixture.store.combatVisible(1));
    CHECK_FALSE(fixture.store.combatVisible(2));
    for (int i = 0; i < 17; ++i) fixture.store.updateCombatVisibility({});
    CHECK(fixture.store.combatVisible(1));
    fixture.store.updateCombatVisibility({});
    CHECK_FALSE(fixture.store.combatVisible(1));
}

namespace
{

KysChess::EffectRule cloneGenerationRule()
{
    KysChess::EffectRule rule;
    rule.event = KysChess::EffectEvent::BattleInitialized;
    rule.actions.push_back({ KysChess::GenerateClonesAction{ 1 } });
    return rule;
}

}

TEST_CASE("BattleSceneUnitStore_InitializesDenseRowsAndRequiresByUnitId", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    units.push_back(makeSetupUnit(0, 0, 1, 2, { 10, 20, 0 }));
    units.push_back(makeSetupUnit(1, 1, 5, 6, { 30, 40, 0 }));

    StoreFixture fixture(std::move(units));

    CHECK(fixture.store.requirePresentation(0).unitId == 0);
    CHECK(fixture.store.requirePresentation(1).unitId == 1);
    CHECK(fixture.session.requireRuntimeUnit(0).identity().realRoleId == 1000);
    CHECK(fixture.session.requireRuntimeUnit(1).identity().team == 1);
}

TEST_CASE("BattleSceneUnitStore_IndexesPresentationByNonZeroUnitId", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    units.push_back(makeSetupUnit(1, 0, 1, 2, { 10, 20, 0 }));
    units.push_back(makeSetupUnit(2, 1, 5, 6, { 30, 40, 0 }));

    StoreFixture fixture(std::move(units));

    CHECK(fixture.store.requirePresentation(1).unitId == 1);
    CHECK(fixture.store.requirePresentation(2).unitId == 2);
}

TEST_CASE("BattleSceneUnitStore_IndexesPresentationByNonContiguousUnitId", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    units.push_back(makeSetupUnit(2, 0, 1, 2, { 10, 20, 0 }));
    units.push_back(makeSetupUnit(7, 1, 5, 6, { 30, 40, 0 }));

    StoreFixture fixture(std::move(units));

    CHECK(fixture.store.requirePresentation(2).unitId == 2);
    CHECK(fixture.store.requirePresentation(7).unitId == 7);
}

TEST_CASE("BattleSceneUnitStore_ReadsRuntimeFieldsFromSession", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    auto unit = makeSetupUnit(0, 0, 1, 2, { 10, 20, 0 });
    unit.vitals = { 75, 100, 4, 10 };
    unit.stats = { 30, 40, 50 };
    unit.motion = {KysChess::Battle::BattleUnitMotion{ { 10, 20, 0 }, { 1, 2, 3 }, { 0, 0, 9 }, { 1, 0, 0 } }};
    unit.animation = { 3, 5, 7, 9 };
    units.push_back(unit);

    StoreFixture fixture(std::move(units));

    const auto& stored = fixture.store.requireRuntimeUnit(0);
    CHECK(stored.vitals.maxHp == 100);
    CHECK(stored.stats.attack == 30);
    CHECK(stored.motion.position.x == 10);
    CHECK(stored.animation.actFrame == 7);
}

TEST_CASE("Melee and dash sprites reach contact on the cast commit tick", "[battle][scene_unit_store]")
{
    using namespace KysChess::Battle;
    const auto operation = GENERATE(BattleOperationType::Melee, BattleOperationType::Dash);
    for (const int castFrame : { 4, 24, 25, 26 })
    {
        BattleRuntimeState runtime;
        BattleRuntimeUnitRecord record;
        record.id = 0;
        record.animation.operation = operation;
        record.animation.actType = 1;
        record.pendingCast.emplace().castFrame = castFrame;
        runtime.units.append(std::move(record));
        BattleRuntimeSession session(std::move(runtime));
        BattleSceneUnitStore store;
        store.initialize(session);
        store.setFightFrames(0, {0, 13, 0, 0, 0}, {});
        const auto& pose = store.requirePresentation(0);
        auto actor = store.requireRuntimeUnit(0);
        int previous = 0;
        for (int age = 0; age <= castFrame; ++age)
        {
            actor.animation.actFrame = age;
            const int sprite = pose.fightFrame(actor);
            CHECK(sprite >= previous);
            CHECK(sprite < 5);
            previous = sprite;
        }
        actor.animation.actFrame = castFrame + 1;
        CHECK(pose.fightFrame(actor) == 5);
        ++actor.animation.actFrame;
        CHECK(pose.fightFrame(actor) == 6);
        CHECK(store.requireRuntimeUnit(0).animation.actFrame == 0);
    }
}

TEST_CASE("Melee timing uses the resolved strip's contact marker and leaves other actions alone",
    "[battle][scene_unit_store]")
{
    StoreFixture fixture({makeSetupUnit(0, 0, 0, 0, {})});
    fixture.store.setFightFrames(0, {0, 0, 0, 0, 7}, "\r\n\n4, 4\r\n");
    auto& pose = fixture.store.requirePresentation(0);
    auto actor = fixture.store.requireRuntimeUnit(0);
    actor.animation.actType = 1;
    actor.animation.actFrame = 12;
    CHECK(pose.fightFrame(actor) == 12);
    pose.meleeReleaseFrame = 12;
    CHECK(pose.fightFrame(actor) == 4);
    fixture.store.synchronizeRuntimeUnits();
    CHECK_FALSE(pose.meleeReleaseFrame);
    CHECK(pose.fightFrame(actor) == 12);
}

TEST_CASE("Two-image swings reserve their second pose for contact", "[battle][scene_unit_store]")
{
    StoreFixture fixture({makeSetupUnit(0, 0, 0, 0, {})});
    const std::array counts{0, 2, 0, 0, 0};
    for (const auto text : {"1", "5, 1", "1, 0", "1, 2", "3, 1", "1, 1\n1, 1", "1, 1x", "bad"})
        CHECK_THROWS_AS(fixture.store.setFightFrames(0, counts, text), std::invalid_argument);
    fixture.store.setFightFrames(0, counts, {});
    auto& pose = fixture.store.requirePresentation(0);
    pose.meleeReleaseFrame = 18;
    auto actor = fixture.store.requireRuntimeUnit(0);
    actor.animation.actType = 1;
    actor.animation.actFrame = 17;
    CHECK(pose.fightFrame(actor) == 0);
    actor.animation.actFrame = 18;
    CHECK(pose.fightFrame(actor) == 1);
}

TEST_CASE("BattleSceneUnitStore_OwnsPresentationFightFrames", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    units.push_back(makeSetupUnit(3, 0, 1, 2, {10, 20, 0}));
    StoreFixture fixture(std::move(units));

    fixture.store.setFightFrames(3, {2, 4, 6, 8, 10}, {});

    CHECK(fixture.store.requirePresentation(3).fightFrames == std::array<int, 5>{2, 4, 6, 8, 10});
    CHECK(fixture.store.requireRuntimeUnit(3).fightFrames == std::array<int, 5>{});
}

TEST_CASE("BattleRuntimeSession_SwapsSetupPositionInsideRuntime", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    units.push_back(makeSetupUnit(0, 0, 1, 2, { 10, 20, 0 }));
    units.push_back(makeSetupUnit(1, 0, 3, 4, { 30, 40, 0 }));

    StoreFixture fixture(std::move(units));
    fixture.session.swapSetupUnitPositions(0, 1);

    const auto& first = fixture.session.runtime().units.require(0);
    const auto& second = fixture.session.runtime().units.require(1);
    CHECK(first.grid.x == 3);
    CHECK(first.grid.y == 4);
    CHECK(first.motion.position.x == 30);
    CHECK(first.motion.position.y == 40);
    CHECK(second.grid.x == 1);
    CHECK(second.grid.y == 2);
    CHECK(second.motion.position.x == 10);
    CHECK(second.motion.position.y == 20);
}

TEST_CASE("BattleSceneUnitStore_InitializesSummonedClonePlacementAndSummary", "[battle][scene_unit_store]")
{
    std::vector<KysChess::Battle::BattleSetupUnit> units;
    auto source = makeSetupUnit(0, 0, 1, 2, { 10, 20, 0 }, 120);
    source.stats = { 30, 40, 50 };
    source.cost = 3;
    units.push_back(source);

    auto input = BattleSceneTest::makeSessionInput(std::move(units));
    input.units.front().actionPlan = KysChess::Battle::BattleActionPlanSeed{};
    input.neigongDefinitions.push_back({ 9001, { cloneGenerationRule() } });
    input.obtainedNeigongMagicIdsByTeam[0].push_back(9001);
    input.cloneCells.push_back({ 3, 4, true, false });

    auto creation = KysChess::Battle::BattleRuntimeSession::createInitialized(input);
    auto session = std::move(creation.session);
    BattleSceneUnitStore store;
    store.initialize(session);

    const auto cloneUnitId = 1;
    const auto& cloneUnit = session.runtime().units.require(cloneUnitId);
    CHECK(cloneUnit.cloneSourceUnitId == 0);
    CHECK(cloneUnit.vitals.maxHp > 0);
    CHECK(cloneUnit.stats.attack > 0);
    CHECK(cloneUnit.grid.x == 3);
    CHECK(cloneUnit.grid.y == 4);

    const auto summary = store.makePostBattleSummary(0);
    REQUIRE(summary.allies.size() == 2);
    CHECK(summary.allies[0].tier == 3);
    CHECK(summary.allies[1].identity.battleId == cloneUnitId);
    CHECK(summary.allies[1].tier == 3);
    CHECK(summary.allies[1].hp == cloneUnit.vitals.maxHp);
    CHECK(summary.allies[1].attack == cloneUnit.stats.attack);
    CHECK(summary.allies[1].defence == cloneUnit.stats.defence);
    CHECK(summary.allies[1].speed == cloneUnit.stats.speed);
}

TEST_CASE("BattleSceneUnitStore tracks HP damage trails and MP full flashes", "[battle][scene_unit_store]")
{
    using namespace KysChess::Battle;
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.alive = true;
    record.vitals = {1000, 1000, 50, 100};
    runtime.units.append(std::move(record));

    BattleRuntimeSession session(std::move(runtime));
    BattleSceneUnitStore store;
    store.initialize(session);

    auto& state = store.requirePresentation(0);
    CHECK(state.hpTrail == Catch::Approx(1000.0f));
    CHECK(state.mpFullFlashFrames == 0);

    // Taking damage starts the hold timer and preserves the previous HP on the trail.
    state.updateHudMetrics(600, 1000, 100, 100);
    CHECK(state.hpTrail == Catch::Approx(1000.0f));
    CHECK(state.hpTrailHoldFrames == BattleSceneUnitPresentationState::HpTrailHoldFrames);
    CHECK(state.mpFullFlashFrames == BattleSceneUnitPresentationState::MpFullFlashFrames);

    // During the hold window, hpTrail does not drain while mpFullFlashFrames decays.
    for (int i = 0; i < BattleSceneUnitPresentationState::HpTrailHoldFrames; ++i)
        state.advanceHudMetrics(600, 1000);
    CHECK(state.hpTrail == Catch::Approx(1000.0f));
    CHECK(state.hpTrailHoldFrames == 0);
    CHECK(state.mpFullFlashFrames == 0);

    // Once hold expires, hpTrail drains smoothly toward current HP.
    state.advanceHudMetrics(600, 1000);
    CHECK(state.hpTrail == Catch::Approx(975.0f));

    // A follow-up hit keeps the higher trail and refreshes the hold window.
    state.updateHudMetrics(400, 1000, 100, 100);
    CHECK(state.hpTrail == Catch::Approx(975.0f));
    CHECK(state.hpTrailHoldFrames == BattleSceneUnitPresentationState::HpTrailHoldFrames);

    // Partial healing during the hold window snaps hpTrail immediately.
    state.updateHudMetrics(550, 1000, 100, 100);
    CHECK(state.hpTrail == Catch::Approx(550.0f));
    CHECK(state.hpTrailHoldFrames == 0);

    // Partial healing during the drain phase also snaps hpTrail cleanly.
    state.updateHudMetrics(300, 1000, 100, 100);
    for (int i = 0; i < BattleSceneUnitPresentationState::HpTrailHoldFrames + 2; ++i)
        state.advanceHudMetrics(300, 1000);
    CHECK(state.hpTrail == Catch::Approx(500.0f));
    state.updateHudMetrics(420, 1000, 100, 100);
    CHECK(state.hpTrail == Catch::Approx(420.0f));
    CHECK(state.hpTrailHoldFrames == 0);

    // Dropping below max MP clears full state so the next fill flashes again.
    state.updateHudMetrics(420, 1000, 0, 100);
    state.updateHudMetrics(420, 1000, 100, 100);
    CHECK(state.mpFullFlashFrames == BattleSceneUnitPresentationState::MpFullFlashFrames);

    // Reviving from 0 HP snaps hpTrail instead of leaving a stale damage bar.
    state.updateHudMetrics(0, 1000, 100, 100);
    state.updateHudMetrics(500, 1000, 100, 100);
    CHECK(state.hpTrail == Catch::Approx(500.0f));
    CHECK(state.hpTrailHoldFrames == 0);
}

TEST_CASE("Bleed preview projects exact stacked fractional and minimum tick damage", "[battle][scene_unit_store]")
{
    using namespace KysChess;
    using namespace KysChess::Battle;

    BattleStatusSource source;
    source.binding = {.ownerUnitId = 0};
    source.ruleId = EffectRuleId{1};

    // Stacked fractional bleed: 150 * 1% * 3 stacks = 4.5 -> 4 per tick * 6 ticks = 24.
    BattleRuntimeUnitRecord fractional;
    fractional.id = 0;
    fractional.alive = true;
    fractional.vitals = {150, 150, 0, 100};
    BattleStatusSystem::apply(fractional, {
        .status = BattleStatusKind::Bleed, .stacks = 3, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    CHECK(previewBleedDamage(fractional, BattleTerms::battleTicksPerSecond) == 24);
    // Tick boundary: firstTick = 10 -> 1 tick at horizon 10, 0 ticks at horizon 9.
    CHECK(previewBleedDamage(fractional, 10) == 4);
    CHECK(previewBleedDamage(fractional, 9) == 0);

    // Minimum damage = 1 per tick even when maxHp * 1% < 1.
    BattleRuntimeUnitRecord lowMaxHp;
    lowMaxHp.id = 1;
    lowMaxHp.alive = true;
    lowMaxHp.vitals = {50, 50, 0, 100};
    BattleStatusSystem::apply(lowMaxHp, {
        .status = BattleStatusKind::Bleed, .stacks = 1, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    CHECK(previewBleedDamage(lowMaxHp, BattleTerms::battleTicksPerSecond) == 6);

    // Uncapped bleed exceeding current HP + shield: 100/1000 HP, 100 shield, 5 stacks -> 300 raw, 100 net HP loss.
    BattleRuntimeUnitRecord bleedBreaksShield;
    bleedBreaksShield.id = 2;
    bleedBreaksShield.alive = true;
    bleedBreaksShield.vitals = {100, 1000, 0, 100};
    bleedBreaksShield.shield = 100;
    BattleStatusSystem::apply(bleedBreaksShield, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    CHECK(previewBleedDamage(bleedBreaksShield, BattleTerms::battleTicksPerSecond) == 300);
    const auto bleedDot = previewDamageOverTimeHpLoss(bleedBreaksShield, BattleTerms::battleTicksPerSecond);
    CHECK(bleedDot.bleedHpLoss == 100);
    CHECK(bleedDot.poisonHpLoss == 0);

    // Shielded percentage poison: 1000 HP, 190 shield, two 10% ticks -> tick 1 hits shield (100),
    // tick 2 still bases 10% on 1000 HP (100), breaking remaining 90 shield for 10 net HP loss.
    BattleRuntimeUnitRecord poisonBreaksShield;
    poisonBreaksShield.id = 3;
    poisonBreaksShield.alive = true;
    poisonBreaksShield.vitals = {1000, 1000, 0, 100};
    poisonBreaksShield.shield = 190;
    BattleStatusSystem::apply(poisonBreaksShield, poisonApplication(2, 10), source);
    CHECK(remainingPoisonDamage(poisonBreaksShield) == 190);
    const auto poisonDot = previewDamageOverTimeHpLoss(poisonBreaksShield, BattleTerms::battleTicksPerSecond);
    CHECK(poisonDot.poisonHpLoss == 10);
    CHECK(poisonDot.bleedHpLoss == 0);

    // Simultaneous bleed (50) + poison (40%) on the same tick frame evaluate against start-of-frame HP (1000):
    // total = 400 + 50 = 450 (not 50 + 40% of 950 = 430).
    BattleRuntimeUnitRecord simultaneousUnshielded;
    simultaneousUnshielded.id = 4;
    simultaneousUnshielded.alive = true;
    simultaneousUnshielded.vitals = {1000, 1000, 0, 100};
    BattleStatusSystem::apply(simultaneousUnshielded, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    BattleStatusSystem::apply(simultaneousUnshielded, poisonApplication(1, 40), source);
    simultaneousUnshielded.status.find(BattleStatusKind::Poison)->behaviorRuntime.front().intervalFramesRemaining = 10;
    const auto simUnshielded = previewDamageOverTimeHpLoss(simultaneousUnshielded, 10);
    CHECK(simUnshielded.poisonHpLoss == 400);
    CHECK(simUnshielded.bleedHpLoss == 50);

    // Shielded simultaneous tick respects runtime execution order:
    // Poison applied before Bleed (earlier appliedSequence) consumes the 100 shield first -> poison 300, bleed 50.
    BattleRuntimeUnitRecord poisonFirst;
    poisonFirst.id = 5;
    poisonFirst.alive = true;
    poisonFirst.vitals = {1000, 1000, 0, 100};
    poisonFirst.shield = 100;
    BattleStatusSystem::apply(poisonFirst, poisonApplication(1, 40), source);
    BattleStatusSystem::apply(poisonFirst, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    poisonFirst.status.find(BattleStatusKind::Poison)->behaviorRuntime.front().intervalFramesRemaining = 10;
    const auto simPoisonFirst = previewDamageOverTimeHpLoss(poisonFirst, 10);
    CHECK(simPoisonFirst.poisonHpLoss == 300);
    CHECK(simPoisonFirst.bleedHpLoss == 50);

    // Bleed applied before Poison consumes the 50 bleed into the 100 shield first, leaving 50 shield for poison -> bleed 0, poison 350.
    BattleRuntimeUnitRecord bleedFirst;
    bleedFirst.id = 6;
    bleedFirst.alive = true;
    bleedFirst.vitals = {1000, 1000, 0, 100};
    bleedFirst.shield = 100;
    BattleStatusSystem::apply(bleedFirst, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);
    BattleStatusSystem::apply(bleedFirst, poisonApplication(1, 40), source);
    bleedFirst.status.find(BattleStatusKind::Poison)->behaviorRuntime.front().intervalFramesRemaining = 10;
    const auto simBleedFirst = previewDamageOverTimeHpLoss(bleedFirst, 10);
    CHECK(simBleedFirst.bleedHpLoss == 0);
    CHECK(simBleedFirst.poisonHpLoss == 350);
}

TEST_CASE("BattleSceneHud draws pause above Mana, net DoTs, MP states, overlay shield, and overlap fade",
    "[battle][scene_unit_store]")
{
    using namespace KysChess;
    using namespace KysChess::Battle;
    using namespace BattleSceneRenderMath;

    BattleRuntimeState runtime;
    const auto makeUnit = [](int id, int team, int hp, int maxHp, int mp, int shield)
    {
        BattleRuntimeUnitRecord u;
        u.id = id;
        u.team = team;
        u.alive = true;
        u.vitals = {hp, maxHp, mp, 100};
        u.shield = shield;
        u.animation.cooldown = 15;
        u.animation.cooldownMax = 30;
        return u;
    };
    // Unit 0: back bar occluded by unit 1, healthy -> fades; full MP + flash transition.
    runtime.units.append(makeUnit(0, 0, 800, 1000, 100, 0));
    // Unit 1: controlled + MP blocked (at full MP!) + shield-breaking poison & bleed + overlay shield.
    runtime.units.append(makeUnit(1, 1, 500, 1000, 100, 500));
    // Unit 2: back bar occluded by unit 3, low HP (<25%) -> stays full alpha.
    runtime.units.append(makeUnit(2, 0, 200, 1000, 50, 0));
    // Unit 3: front bar with full shield absorbing 100% of its bleed -> no false HP-loss stripe.
    runtime.units.append(makeUnit(3, 1, 900, 1000, 50, 300));
    // Unit 4: inspected unit genuinely overlapping unit 7 (unit 4 paints last and stays full alpha while unit 7 fades).
    runtime.units.append(makeUnit(4, 0, 800, 1000, 50, 0));
    // Unit 5: feigned-death unit whose recovery bar is genuinely occluded by front unit 8 -> stays full alpha.
    auto feigned = makeUnit(5, 0, 0, 1000, 0, 0);
    feigned.alive = false;
    feigned.feignedDeathFrames = 20;
    feigned.damage.feignedDeath.emplace();
    feigned.damage.feignedDeath->config.delayFrames = 60;
    runtime.units.append(std::move(feigned));
    // Unit 6: overlapping fighter positioned 4 px below unit 1 so its MP row collides vertically with unit 1's pause strokes.
    runtime.units.append(makeUnit(6, 0, 900, 1000, 100, 0));
    // Unit 7: healthy unit at lower Y than inspected unit 4; inspected unit 4 paints in front so unit 7 fades.
    runtime.units.append(makeUnit(7, 1, 900, 1000, 50, 0));
    // Unit 8: front unit positioned directly over feigned-death unit 5's recovery bar.
    runtime.units.append(makeUnit(8, 1, 900, 1000, 50, 0));
    // Unit 9: poison-only shield-breaking case (1000 HP, 190 shield, two 10% ticks -> 10 net poison HP loss).
    runtime.units.append(makeUnit(9, 1, 1000, 1000, 50, 190));
    // Unit 10: bleed-only shield-breaking case (100/1000 HP, 100 shield, 5 bleed stacks -> 100 net bleed HP loss).
    runtime.units.append(makeUnit(10, 1, 100, 1000, 50, 100));

    BattleStatusSource source;
    source.binding = {.ownerUnitId = 0};
    source.ruleId = EffectRuleId{1};
    auto& unit1 = runtime.units.require(1);
    BattleStatusSystem::apply(unit1, {.status = BattleStatusKind::Stun, .durationFrames = 30}, source);
    BattleStatusSystem::apply(unit1, {.status = BattleStatusKind::MpBlocked, .durationFrames = 30}, source);
    // Large poison + bleed (> 500 shield) so net HP loss breaks through full overlay shield.
    BattleStatusSystem::apply(unit1, poisonApplication(4, 40), source);
    BattleStatusSystem::apply(unit1, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);

    auto& unit3 = runtime.units.require(3);
    // 1 stack bleed on 1000 maxHp = 60 dmg/sec, completely absorbed by unit 3's 300 shield.
    BattleStatusSystem::apply(unit3, {
        .status = BattleStatusKind::Bleed, .stacks = 1, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);

    auto& unit9 = runtime.units.require(9);
    BattleStatusSystem::apply(unit9, poisonApplication(2, 10), source);

    auto& unit10 = runtime.units.require(10);
    BattleStatusSystem::apply(unit10, {
        .status = BattleStatusKind::Bleed, .stacks = 5, .stack = EffectStackPolicy::AddStack,
        .stackLimit = 5, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, source);

    BattleRuntimeSession session(std::move(runtime));
    BattleSceneUnitStore store;
    store.initialize(session);

    // Trigger full-MP flash on unit 0 and an active damage trail on unit 1.
    store.requirePresentation(0).wasMpFull = false;
    store.requirePresentation(0).updateHudMetrics(800, 1000, 100, 100);
    store.requirePresentation(1).hpTrail = 700.0f;

    std::array anchors{
        RoleBarAnchor{0, {100, 190}},
        RoleBarAnchor{1, {116, 196}},
        RoleBarAnchor{6, {116, 200}},
        RoleBarAnchor{2, {300, 190}},
        RoleBarAnchor{3, {316, 196}},
        RoleBarAnchor{4, {500, 190}},
        RoleBarAnchor{7, {500, 196}},
        RoleBarAnchor{5, {700, 190}},
        RoleBarAnchor{8, {700, 200}},
        RoleBarAnchor{9, {900, 190}},
        RoleBarAnchor{10, {1050, 190}},
    };
    std::vector<BattleScenePieceHitTarget> hits;
    std::vector<Engine::SquareTextureDraw> draws;
    BattleSceneHud::collectRoleStatusBars(anchors, store, &session, 4,
        {0, 0, 1280, 720}, {1280, 720}, hits, draws);

    const UiRect unit0Hp = roleHealthBar({100, 190}, 0);
    const UiRect unit1Hp = roleHealthBar({116, 196}, 0);
    const UiRect unit6Hp = roleHealthBar({116, 200}, 0);
    const UiRect unit2Hp = roleHealthBar({300, 190}, 0);
    const UiRect unit3Hp = roleHealthBar({316, 196}, 0);
    const UiRect unit4Hp = roleHealthBar({500, 190}, 0);
    const UiRect unit7Hp = roleHealthBar({500, 196}, 0);
    const UiRect unit5Hp = roleHealthBar({700, 190}, 0);
    const UiRect unit8Hp = roleHealthBar({700, 200}, 0);
    const UiRect unit9Hp = roleHealthBar({900, 190}, 0);
    const UiRect unit10Hp = roleHealthBar({1050, 190}, 0);

    // Assert geometric overlaps explicitly so exemption checks cannot pass vacuously.
    REQUIRE(roleBarsOverlap(roleBarStackBounds(unit4Hp), roleBarStackBounds(unit7Hp)));
    REQUIRE(roleBarsOverlap(roleBarStackBounds(unit5Hp, true), roleBarStackBounds(unit8Hp)));

    // Unit 0 HP fill fades; its full-MP fill is bright blue with a white flash overlay (both faded).
    const auto expectedFaded = static_cast<std::uint8_t>(std::lround(255.0f * OverlapBackBarOpacity));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit0Hp.x && d.rectangle.y == unit0Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == ChessUiStyle::allyHealth.r && d.color.g == ChessUiStyle::allyHealth.g
            && d.color.a == expectedFaded;
    }));
    const int unit0MpY = unit0Hp.y + ManaOffset;
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit0Hp.x && d.rectangle.y == unit0MpY && d.rectangle.h == ManaBarHeight
            && d.color.r == 118 && d.color.g == 190 && d.color.b == 255 && d.color.a == expectedFaded;
    }));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit0Hp.x && d.rectangle.y == unit0MpY && d.rectangle.h == ManaBarHeight
            && d.color.r == 255 && d.color.g == 252 && d.color.b == 240 && d.color.a > 0;
    }));

    // Unit 2 (low HP), Unit 4 (inspected), and Unit 5 (feigned death) stay at full alpha 255,
    // while Unit 7 (overlapped by inspected Unit 4 painting in front of it) fades.
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit2Hp.x && d.rectangle.y == unit2Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == ChessUiStyle::allyHealth.r && d.color.a == 255;
    }));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit4Hp.x && d.rectangle.y == unit4Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == ChessUiStyle::allyHealth.r && d.color.a == 255;
    }));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit7Hp.x && d.rectangle.y == unit7Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == ChessUiStyle::enemyHealth.r && d.color.a == expectedFaded;
    }));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit5Hp.x && d.rectangle.y == unit5Hp.y + ActionOffset
            && d.rectangle.h == RecoveryBarHeight && d.color.r == ChessUiStyle::ink.r && d.color.a == 255;
    }));

    // Unit 1 controlled cooldown is flat grey (2 px) while unit 3 normal cooldown is muted amber (2 px).
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit1Hp.x && d.rectangle.y == unit1Hp.y + ActionOffset
            && d.rectangle.h == CooldownBarHeight && d.color.r == 145 && d.color.g == 156 && d.color.b == 168;
    }));
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit3Hp.x && d.rectangle.y == unit3Hp.y + ActionOffset
            && d.rectangle.h == CooldownBarHeight && d.color.r == 228 && d.color.g == 179 && d.color.b == 103
            && d.color.a == 205;
    }));

    // Unit 1 MP blocked (even at 100/100 MP) renders desaturated grey with hatch marks and no full-MP glow.
    const int unit1MpY = unit1Hp.y + ManaOffset;
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit1Hp.x && d.rectangle.y == unit1MpY && d.rectangle.h == ManaBarHeight
            && d.color.r == 112 && d.color.g == 118 && d.color.b == 128;
    }));
    const auto blockedHatches = std::ranges::count_if(draws, [&](const auto& d)
    {
        return d.rectangle.w == 1 && d.rectangle.h == ManaBarHeight && d.rectangle.y == unit1MpY
            && d.rectangle.x >= unit1Hp.x && d.rectangle.x < unit1Hp.x + StatusBarWidth
            && d.color.r == 18 && d.color.g == 16 && d.color.b == 15;
    });
    CHECK(blockedHatches == StatusBarWidth / 4);

    // Cross-unit pause ordering: Unit 1's centered pause strokes must appear AFTER overlapping Unit 6's Mana bar
    // and BEFORE Unit 6's Health bar.
    const int pauseY = unit1Hp.y + ActionOffset;
    std::size_t lastUnit6ManaIdx = 0;
    std::size_t firstUnit1PauseIdx = draws.size();
    std::size_t firstUnit6HealthIdx = draws.size();
    int pauseStrokeCount = 0;
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        const auto& d = draws[i];
        if (d.rectangle.x == unit6Hp.x && d.rectangle.y == unit6Hp.y + ManaOffset && d.rectangle.h == ManaBarHeight)
            lastUnit6ManaIdx = i;
        if (d.rectangle.w == 2 && d.rectangle.h == 4 && d.rectangle.y == pauseY
            && d.rectangle.x >= unit1Hp.x && d.rectangle.x + d.rectangle.w <= unit1Hp.x + StatusBarWidth
            && d.color.r == ChessUiStyle::ink.r && d.color.g == ChessUiStyle::ink.g)
        {
            firstUnit1PauseIdx = std::min(firstUnit1PauseIdx, i);
            ++pauseStrokeCount;
        }
        if (d.rectangle.x == unit6Hp.x && d.rectangle.y == unit6Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == ChessUiStyle::allyHealth.r)
            firstUnit6HealthIdx = std::min(firstUnit6HealthIdx, i);
    }
    CHECK(pauseStrokeCount == 2);
    CHECK(lastUnit6ManaIdx < firstUnit1PauseIdx);
    CHECK(firstUnit1PauseIdx < firstUnit6HealthIdx);

    // Unit 1: damage trail, overlay shield at unit1Hp.x, AND shield-breaking poison drawn AFTER shield overlay.
    const int unit1HpFillW = statusBarFillWidth(500, 1000);
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x == unit1Hp.x + unit1HpFillW && d.rectangle.y == unit1Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == 255 && d.color.g == 248 && d.color.b == 228;
    }));
    std::size_t shieldIdx = draws.size();
    std::size_t poisonDotIdx = 0;
    bool hasPoisonNet = false;
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        const auto& d = draws[i];
        if (d.rectangle.y != unit1Hp.y || d.rectangle.h != StatusBarHeight
            || d.rectangle.x < unit1Hp.x || d.rectangle.x >= unit1Hp.x + StatusBarWidth)
            continue;
        if (d.rectangle.x == unit1Hp.x && d.color.r == 250 && d.color.g == 200 && d.color.b == 0)
            shieldIdx = i;
        if (d.color.r == 34 && d.color.g == 152 && d.color.b == 68)
        {
            hasPoisonNet = true;
            poisonDotIdx = i;
        }
    }
    CHECK(shieldIdx < draws.size());
    CHECK(hasPoisonNet);
    CHECK(shieldIdx < poisonDotIdx);

    // Unit 3: bleed (60 dmg) is fully absorbed by 300 shield -> no bleed HP-loss stripe emitted.
    CHECK_FALSE(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x >= unit3Hp.x && d.rectangle.x < unit3Hp.x + StatusBarWidth
            && d.rectangle.y == unit3Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == 156 && d.color.g == 28 && d.color.b == 38;
    }));

    // Unit 9: two 10% poison ticks on 1000 HP with 190 shield break shield for 10 net HP loss -> poison segment drawn.
    CHECK(std::ranges::any_of(draws, [&](const auto& d)
    {
        return d.rectangle.x >= unit9Hp.x && d.rectangle.x < unit9Hp.x + StatusBarWidth
            && d.rectangle.y == unit9Hp.y && d.rectangle.h == StatusBarHeight
            && d.color.r == 34 && d.color.g == 152 && d.color.b == 68;
    }));

    // Unit 10: 5 bleed stacks (300 raw dmg) on 100/1000 HP + 100 shield break shield for 100 net HP loss,
    // drawn AFTER the full overlay shield.
    std::size_t unit10ShieldIdx = draws.size();
    std::size_t unit10BleedIdx = 0;
    bool unit10HasBleed = false;
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        const auto& d = draws[i];
        if (d.rectangle.y != unit10Hp.y || d.rectangle.h != StatusBarHeight
            || d.rectangle.x < unit10Hp.x || d.rectangle.x >= unit10Hp.x + StatusBarWidth)
            continue;
        if (d.rectangle.x == unit10Hp.x && d.color.r == 250 && d.color.g == 200 && d.color.b == 0)
            unit10ShieldIdx = i;
        if (d.color.r == 156 && d.color.g == 28 && d.color.b == 38)
        {
            unit10HasBleed = true;
            unit10BleedIdx = i;
        }
    }
    CHECK(unit10ShieldIdx < draws.size());
    CHECK(unit10HasBleed);
    CHECK(unit10ShieldIdx < unit10BleedIdx);
}

TEST_CASE("Corpse orientation latches knockback direction and clears on revival", "[battle][scene_unit_store]")
{
    using namespace KysChess::Battle;
    BattleRuntimeState runtime;
    runtime.gridTransform = {100.0, 64};
    runtime.movement.config = makeBattleMovementConfig(100.0, 480.0, 200.0, 200.0);
    runtime.movement.config.friction = 12.0f;
    runtime.movement.terrain.resize(64);
    runtime.attacks.hitRadius = 100.0;
    runtime.attacks.minimumVectorNorm = 0.0001;
    runtime.attacks.defaultProjectileSpeed = 30.0;
    for (int id = 0; id < 3; ++id)
    {
        BattleRuntimeUnitRecord record;
        record.id = id;
        record.team = id == 2 ? 1 : 0;
        record.alive = id == 2;
        record.vitals = {id == 2 ? 500 : 0, 500, 0, 100};
        record.motion.position = {3200.0f + id * 200, 3200.0f, 0.0f};
        record.motion.facing = {1.0f, 0.0f, 0.0f};
        if (id == 0)
        {
            record.motion.velocity = {12.0f, 0.0f, 0.0f};
        }
        else if (id == 1)
        {
            record.feignedDeathFrames = 1;
            record.damage.feignedDeath.emplace();
            record.damage.feignedDeath->used = true;
            record.damage.feignedDeath->config.hpPercent = 50;
            record.damage.feignedDeath->config.delayFrames = 1;
        }
        runtime.units.append(std::move(record));
    }
    BattleRuntimeSession session(std::move(runtime));
    BattleSceneUnitStore store;
    store.initialize(session);

    REQUIRE(store.requirePresentation(0).corpseDirection);
    CHECK(store.requirePresentation(0).corpseDirection->x == Catch::Approx(1.0f));
    CHECK(store.requirePresentation(0).corpseDirection->y == Catch::Approx(0.0f));
    CHECK_FALSE(store.requirePresentation(1).corpseDirection);

    // Friction stops the corpse, while its latched orientation remains unchanged.
    session.runFrame();
    store.synchronizeRuntimeUnits();
    CHECK(session.requireRuntimeUnit(0).motion.velocity.norm() == Catch::Approx(0.0f));
    REQUIRE(store.requirePresentation(0).corpseDirection);
    CHECK(store.requirePresentation(0).corpseDirection->x == Catch::Approx(1.0f));
    CHECK(session.requireRuntimeUnit(1).alive);
    CHECK_FALSE(store.requirePresentation(1).corpseDirection);

    // Fallback when a dead unit has no horizontal knockback velocity uses opposite facing.
    BattleRuntimeState staticRuntime;
    BattleRuntimeUnitRecord fallen;
    fallen.id = 0;
    fallen.alive = false;
    fallen.motion.facing = {1.0f, 0.0f, 0.0f};
    staticRuntime.units.append(std::move(fallen));
    BattleRuntimeSession staticSession(std::move(staticRuntime));
    BattleSceneUnitStore staticStore;
    staticStore.initialize(staticSession);
    REQUIRE(staticStore.requirePresentation(0).corpseDirection);
    CHECK(staticStore.requirePresentation(0).corpseDirection->x == Catch::Approx(-1.0f));
}
