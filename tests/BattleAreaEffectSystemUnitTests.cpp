#include "BattleRuntimeStateTestHelpers.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

TEST_CASE("A guardian only covers nearby living allies and the strongest reduction wins", "[battle][area][ultimate]")
{
    const Pointf center{100, 100};
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, center),
        runtimeUnitSnapshot(1, 0, 100, {110, 100}),
        runtimeUnitSnapshot(2, 1, 100, center),
        runtimeUnitSnapshot(3, 0, 100, {500, 100}),
        runtimeUnitSnapshot(4, 0, 100, center),
    });
    state.gridTransform = {10.0, 64};
    auto area = fixedCircleArea(0, 0, {1}, center, 10, 100);
    area.modifiers = {{.kind = AreaModifierKind::DamageRedirect, .relation = EffectTeamFilter::Ally, .percent = 40}};
    createArea(state, area);
    state.movement.frame = 20;
    REQUIRE(areaDamageRedirect(state, 1));
    CHECK(areaDamageRedirect(state, 1)->guardianUnitId == 0);
    CHECK_FALSE(areaDamageRedirect(state, 0));
    CHECK_FALSE(areaDamageRedirect(state, 2));
    CHECK_FALSE(areaDamageRedirect(state, 3));

    area.source.ownerUnitId = 4;
    area.modifiers.front().percent = 60;
    createArea(state, area);
    CHECK(areaDamageRedirect(state, 1)->guardianUnitId == 4);
    state.units.require(4).alive = false;
    CHECK(areaDamageRedirect(state, 1)->reductionPct == 40);
    state.units.require(0).alive = false;
    CHECK_FALSE(areaDamageRedirect(state, 1));
}

TEST_CASE("Recasting an area refreshes, replaces or stacks it according to the source rule", "[battle][area]")
{
    auto state = duel();
    auto area = fixedCircleArea(0, 0, {10}, {100, 100}, 10, 100);
    const int first = createArea(state, area);
    area.fixedPosition = Pointf{240, 180};
    area.createdFrame = 25;
    area.expiresFrameExclusive = 125;
    CHECK(createArea(state, area) == first);
    REQUIRE(state.areas.active.size() == 1);
    const auto& refreshed = state.areas.active.front();
    CHECK(refreshed.createdFrame == 10);
    CHECK(refreshed.expiresFrameExclusive == 125);
    CHECK(refreshed.center(state.units).x == 240);
    area.source.ownerUnitId = 1;
    CHECK(createArea(state, area) != first);

    area.merge = AreaMergePolicy::ReplaceSameSource;
    const int replaced = createArea(state, area);
    CHECK(createArea(state, area) != replaced);
    CHECK(state.areas.active.size() == 3);
    area.merge = AreaMergePolicy::Independent;
    createArea(state, area);
    createArea(state, area);
    CHECK(state.areas.active.size() == 5);
}

TEST_CASE("Area edges are included and the expiration frame is excluded", "[battle][area][geometry]")
{
    const BattleGridTransform grid{10.0, 64};
    const Pointf center = areaGridWorldPosition(grid, 10, 10);
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, center),
        runtimeUnitSnapshot(1, 1, 100, {center.x + 60, center.y}),
        runtimeUnitSnapshot(2, 1, 100, {center.x + 60.1f, center.y}),
        runtimeUnitSnapshot(3, 1, 100, areaGridWorldPosition(grid, 12, 12)),
        runtimeUnitSnapshot(4, 1, 100, areaGridWorldPosition(grid, 13, 12)),
    });
    state.gridTransform = grid;
    auto area = fixedCircleArea(0, 0, {1}, center, 10, 100);
    const auto inside = [&](int id) { return area.contains(state, state.units.require(id)); };
    CHECK_FALSE(inside(0));
    state.movement.frame = 10;
    CHECK(inside(0));
    state.movement.frame = 109;
    CHECK(inside(1));
    CHECK_FALSE(inside(2));
    area.geometry = {AreaShape::GridSquare, 0, 5};
    CHECK(inside(3));
    CHECK_FALSE(inside(4));
    state.movement.frame = 110;
    CHECK_FALSE(inside(3));
}

TEST_CASE("Overlapping wards and sand apply the strongest matching modifier to each side", "[battle][area]")
{
    auto state = duel();
    auto zone = fixedCircleArea(0, 0, {1}, {100, 100}, 0, 100, AreaMergePolicy::Independent);
    const auto apply = [&](int block, int outgoing, int speed)
    {
        zone.modifiers = {
            {.relation = EffectTeamFilter::Ally, .attribute = BattleAttribute::BlockChance, .amount = {.flat = block}},
            {.kind = AreaModifierKind::OutgoingDamage, .relation = EffectTeamFilter::Enemy, .percent = outgoing},
            {.kind = AreaModifierKind::AttackSpawn, .relation = EffectTeamFilter::Enemy,
                .tracking = false, .speedPct = speed, .speedOverlap = AreaOverlapPolicy::KeepStrongest},
            {.kind = AreaModifierKind::ForcedMoveImmunity, .relation = EffectTeamFilter::Ally,
                .blockedDirection = ForceMoveDirection::AwayFromSource},
        };
        createArea(state, zone);
    };
    apply(25, -20, 80);
    apply(15, -10, 65);
    CHECK(areaAttributeDelta(state, 0, BattleAttribute::BlockChance) == 25);
    CHECK(areaAttributeDelta(state, 1, BattleAttribute::BlockChance) == 0);
    CHECK(areaOutgoingDamagePctDelta(state, 1, BattleDamageKind::Skill) == -20);
    const auto projectile = areaAttackSpawnModifiers(state, 1);
    CHECK(projectile.tracking == false);
    CHECK(projectile.speedPct == 65);
    CHECK(areaBlocksForcedMovement(state, 0, ForceMoveDirection::AwayFromSource));
    CHECK_FALSE(areaBlocksForcedMovement(state, 0, ForceMoveDirection::TowardSource));
}

TEST_CASE("Additive modifiers combine with one strongest value per channel", "[battle][area]")
{
    auto state = duel();
    auto area = fixedCircleArea(0, 0, {1}, {100, 100}, 0, 100);
    area.modifiers = {
        {.attribute = BattleAttribute::Speed, .amount = {.flat = 10}, .overlap = AreaOverlapPolicy::Add},
        {.attribute = BattleAttribute::Speed, .amount = {.flat = -20}},
        {.attribute = BattleAttribute::Speed, .amount = {.flat = 20}},
        {.kind = AreaModifierKind::OutgoingDamage, .percent = -15},
        {.kind = AreaModifierKind::OutgoingDamage, .percent = -10, .damageChannel = DamageChannel::Strike},
        {.kind = AreaModifierKind::OutgoingDamage, .percent = 5, .overlap = AreaOverlapPolicy::Add},
    };
    createArea(state, area);
    CHECK(areaAttributeDelta(state, 0, BattleAttribute::Speed) == 30);
    CHECK(areaOutgoingDamagePctDelta(state, 0, BattleDamageKind::Physical) == -20);
    CHECK(areaOutgoingDamagePctDelta(state, 0, BattleDamageKind::Poison) == -10);
}
