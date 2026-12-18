#include "battle/BattleCoreEffects.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattleRuntimeState.h"
#include "battle/BattleUnitStore.h"
#include "BattleRuntimeRecordTestHelpers.h"
#include "BattleRuntimeStateTestHelpers.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

TEST_CASE("BattleRuntimeUnits_UpdatesPositionAndGridWithCoreTransform", "[battle][core][runtime]")
{
    BattleRuntimeUnits store;
    BattleGridTransform gridTransform{ SceneTileWidth, 64 };
    BattleRuntimeUnit unit;
    unit.id = 0;
    unit.motion.position = { 64.0f * 36.0f, 0.0f, 0.0f };
    appendRuntimeRecord(store, unit);

    store.setPosition(0, { 64.0f * 36.0f + 36.0f, 36.0f, 0.0f }, gridTransform);

    const auto& updated = store.require(0);
    CHECK(updated.motion.position.x == 64.0f * 36.0f + 36.0f);
    CHECK(updated.motion.position.y == 36.0f);
    CHECK(updated.grid.x == 1);
    CHECK(updated.grid.y == 0);
}

TEST_CASE("Cast targeting favors a live preferred enemy then nearest distance and id", "[battle][core][determinism]")
{
    auto units = runtimeRecords({
        runtimeUnitSnapshot(0, 0, 100, {100, 100}),
        runtimeUnitSnapshot(2, 1, 100, {130, 100}),
        runtimeUnitSnapshot(1, 1, 100, {70, 100}),
        runtimeUnitSnapshot(3, 0, 100, {110, 100}),
        runtimeUnitSnapshot(4, 1, 0, {105, 100}),
        runtimeUnitSnapshot(5, 1, 100, {110, 100, 50}),
    });
    const auto& caster = units.require(0);
    const auto* nearest = &units.require(1);
    CHECK(units.castTarget(caster) == nearest);
    CHECK(units.castTarget(caster, 2) == &units.require(2));
    CHECK(units.castTarget(caster, 3) == nearest);
    CHECK(units.castTarget(caster, 4) == nearest);
    for (int id : {1, 2, 5}) units.require(id).alive = false;
    CHECK_FALSE(units.castTarget(caster));
}

TEST_CASE("Finishing a cooldown clears the action and allows idle resource recovery", "[battle][core]")
{
    BattleRuntimeState state;
    state.movement.frame = 6;
    appendRuntimeRecord(state.units, runtimeUnitSnapshot(0, 0, 100, {}));
    auto& record = state.units.require(0);
    record.animation.cooldown = 1;
    record.animation.cooldownMax = 12;
    record.animation.actType = 2;
    record.animation.operation = BattleOperationType::Dash;
    record.physicalPower = 4;
    record.vitals.mp = 10;
    record.vitals.maxMp = 20;
    record.motion.velocity = { 3, 4, 0 };

    CoreDetail::advanceRuntimeUnits(state);

    CHECK(record.animation.cooldown == 0);
    CHECK(record.animation.cooldownMax == 0);
    CHECK(record.animation.actFrame == 0);
    CHECK(record.animation.actType == -1);
    CHECK(record.animation.operation == BattleOperationType::None);
    CHECK(record.physicalPower == 5);
    CHECK(record.vitals.mp == 11);
    CHECK(record.motion.velocity.x == 3.0f);
    CHECK(record.motion.velocity.y == 4.0f);
}

TEST_CASE("MP block prevents recovery but permits spending and preserves the bonus", "[battle][core][ownership]")
{
    auto state = duel();
    auto& caster = state.units.require(0);
    seedStatusClock(caster.status, BattleStatusKind::MpBlocked, 1);
    addTypedAttributeModifier(state, 0, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 40);

    CHECK(changeBattleMp(state, caster, 10) == 0);
    CHECK(changeBattleMp(state, caster, -5) == -5);
    CHECK(caster.vitals.mp == 15);
    BattleStatusSystem::tick(state.units);
    CHECK(changeBattleMp(state, caster, 10) == 14);
    CHECK(caster.vitals.mp == 29);
}
