#include "battle/BattleRescueRepositionSystem.h"
#include "BattleCoreTestHelpers.h"
#include "ChessVfxIds.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{

BattleRescueCellSnapshot rescueCellLocal(int x, int y, bool occupied = false)
{
    return { x, y, true, occupied, occupied ? 99 : -1, { static_cast<float>(x * 10), static_cast<float>(y * 10), 0.0f } };
}

}  // namespace

TEST_CASE("Protection searches connected terrain around the casting fighter", "[battle][rescue_reposition]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(10, 1, 20),
        runtimeUnitSnapshot(11, 1, 100),
        runtimeUnitSnapshot(12, 1, 0),
        runtimeUnitSnapshot(13, 1, 100),
    });
    state.units.require(10).grid = { 5, 5 };
    state.units.require(11).grid = { 2, 2 };
    state.units.require(12).grid = { 7, 7 };
    state.units.require(13).grid = { 7, 7 };
    state.units.require(13).cloneSourceUnitId = 11;
    BattleRescueRepositionSystem reposition({
        rescueCellLocal(2, 2, true), rescueCellLocal(2, 3), rescueCellLocal(3, 2, true),
        rescueCellLocal(5, 5), rescueCellLocal(7, 7), rescueCellLocal(7, 8),
    });
    const auto move = reposition.destination(state.units, 10, BattleRescuePullMode::Protect, 11);
    REQUIRE(move);
    CHECK(move->pullerUnitId == 11);
    CHECK(move->destinationCell.x == 2);
    CHECK(move->destinationCell.y == 3);
}

TEST_CASE("BattleRescueReposition_UpdatesOccupancyAndReachabilityBetweenAttempts", "[battle][rescue_reposition][unit]")
{
    BattleRescueRepositionSystem reposition({
        rescueCellLocal(0, 0),
        { 1, 0, false, false, -1, { 10, 0 } },
        rescueCellLocal(0, 1),
        rescueCellLocal(2, 0),
        rescueCellLocal(2, 1),
    });
    auto state = testBattle({
        runtimeUnitSnapshot(10, 1, 20),
        runtimeUnitSnapshot(11, 0, 20),
        runtimeUnitSnapshot(20, 1, 20),
    });
    state.units.require(10).grid = { 6, 6 };
    state.units.require(11).grid = { 1, 0 };
    auto& other = state.units.require(20);
    other.grid = { 2, 0 };

    const auto adjacent = [&] {
        return reposition.destination(state.units, 10, BattleRescuePullMode::Pull, 11);
    };
    const auto first = adjacent();
    REQUIRE(first);
    CHECK(first->destinationCell.x == 2);
    CHECK(first->destinationCell.y == 1);

    other.grid = { 2, 1 };
    const auto second = adjacent();
    REQUIRE(second);
    CHECK(second->destinationCell.x == 2);
    CHECK(second->destinationCell.y == 0);

    other.cloneSourceUnitId = 10;
    CHECK_FALSE(adjacent());
}

TEST_CASE("An HP crossing never triggers a rescue or a counterattack", "[battle][rescue_reposition]")
{
    auto state = rescueDamageFrameState(50, 30);
    const auto frame = runBattleFrame(state);
    CHECK_FALSE(hasHealLogEvent(frame, 1));
    CHECK(state.units.require(1).vitals.hp == 20);
    CHECK(state.pending.attacks.empty());
}

TEST_CASE("A transfer release shares two independent allowances across casters", "[battle][rescue_reposition]")
{
    auto state = rescueDamageFrameState(100, 0);
    state.pending.damage.clear();
    auto& ally = state.units.require(1);
    ally.vitals.maxHp = 900;
    ally.vitals.hp = 226;
    for (int id : {2, 1})
    {
        auto& skill = configureActionPlan(state, id).ultimateSkill;
        skill.form = BattleAttackForm::Ring;
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = skill.id, .ownerUnitId = id, .sourceTeam = 1},
            EffectRule{.id = {61}, .event = EffectEvent::UltimateCommitted, .actions = {TransferRescueAction{}}});
    }
    const auto release = [&](int id)
    {
        auto pending = framePendingCastAction();
        pending.targetUnitId = 0;
        pending.skillPlan = state.units.require(id).actionPlan->ultimateSkill;
        setTrackedPendingCast(state, id, pending, true);
        runBattleFrame(state);
    };
    release(2);
    CHECK(ally.vitals.hp == 226);
    CHECK_FALSE(state.teamSynergies[1].rescued);
    CHECK(state.units.require(0).status.remainingFrames(BattleStatusKind::Stun) == 50);
    state.units.require(0).status.clear(BattleStatusKind::Stun);
    ally.vitals.hp = 225;
    release(1);
    CHECK(ally.vitals.hp == 315);
    CHECK(ally.invincible == 10);
    CHECK(state.teamSynergies[1].rescued);
    ally.vitals.hp = 180;
    release(2);
    CHECK(ally.vitals.hp == 180);
    CHECK(ally.invincible == 9);
    CHECK(state.units.require(0).status.remainingFrames(BattleStatusKind::Stun) < 50);
}
