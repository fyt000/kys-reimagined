#include "BattleCoreTestHelpers.h"
#include "battle/BattleCastSystem.h"

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

namespace
{

BattleRuntimeState castingDuel(BattleOperationType operation, unsigned seed = 1)
{
    const float distance = operation == BattleOperationType::Dash ? 200.0f : 72.0f;
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100, { 3200, 3200 }),
        runtimeUnitSnapshot(1, 1, 10000, { 3200 + distance, 3200 }),
    });
    state.random = BattleRuntimeRandom(seed);
    state.gridTransform = { 50, 64 };
    for (auto& record : state.units.all())
    {
        record.stats.speed = 0;
        record.animation = {};
        record.grid = state.gridTransform.toGrid(record.motion.position);
        record.vitals.maxHp = record.vitals.hp;
    }
    auto& plan = configureActionPlan(state);
    plan.hasEquippedSkill = true;
    state.castConfig = frameCastConfig();
    state.units.require(1).canAttack = false;
    if (operation == BattleOperationType::RangedProjectile) plan.normalSkill.form = BattleAttackForm::Ranged;
    if (operation == BattleOperationType::Dash)
    {
        state.movement.config.tileWidth = 50;
        state.movement.config.bodyRadius = 20;
        state.movement.terrain.resize(64);
        state.units.require(0).motion.movementDashCooldown = 999;
        state.movement.config.meleeLocalTargetRadius = 150;
        addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    }
    return state;
}

BattleCastInput duelCast(BattleRuntimeState& state, BattleCastSkillState skill, bool ultimate)
{
    return {state, state.units.require(0), state.units.require(1), std::move(skill), ultimate};
}

void advanceToRelease(BattleRuntimeState& state, bool resetCooldown)
{
    auto& caster = state.units.require(0);
    REQUIRE(caster.pendingCast);
    const int castFrame = caster.pendingCast->castFrame;
    for (int i = 0; i < castFrame - 1; ++i) runBattleFrame(state);
    REQUIRE(caster.animation.actFrame == castFrame - 1);
    if (!resetCooldown) return;
    CoreDetail::reduceEffectCommand(state, {
        .metadata = {
            .binding = testOwnerRuleBinding(state, 0, 1),
            .ruleId = EffectRuleId{ 3 },
            .event = EffectEvent::FrameAdvanced,
            .targetUnitId = 0,
            .eventSourceUnitId = 0,
        },
        .value = ChangeResourceEffectCommand{
            .resource = BattleResource::ActiveCooldown,
            .amount = 1000,
            .kind = ResourceChangeKind::Remove,
        },
    });
    CHECK(caster.animation.cooldown == 3);
}

}  // namespace

TEST_CASE("A full MP bar selects the ultimate and its proficiency for the windup", "[battle][cast]")
{
    for (const int mp : { 49, 50 })
    {
        auto state = castingDuel(BattleOperationType::Melee);
        auto& caster = state.units.require(0);
        caster.vitals.mp = mp - 1; // Frame zero restores one MP before skill selection.
        caster.actionPlan->ultimateSkill.actProperty = 100;
        caster.actionPlan->hasEquippedSkill = false;
        addTypedAttributeModifier(state, 0, BattleAttribute::AttackSpeed, AttributeOperation::PercentagePointAdd, 20);
        const auto result = runBattleFrame(state);
        REQUIRE(caster.pendingCast);
        CHECK(caster.pendingCast->skillPlan.id == (mp == 50 ? 401 : 301));
        CHECK(caster.animation.cooldown == (mp == 50 ? 71 : 125));
        CHECK(caster.vitals.mp == mp);
        CHECK(hasVisualEvent(result, BattleVisualEventType::FloatingText) == (mp == 50));
        const auto effect = std::ranges::find(result.visualEvents, BattleVisualEventType::RoleEffect, &BattleVisualEvent::type);
        REQUIRE(effect != result.visualEvents.end());
        CHECK(effect->targetUnitId == caster.id);
        CHECK(effect->visualEffectId == caster.pendingCast->skillPlan.visualEffectId);
    }
}

TEST_CASE("Movement dash and cooldown both prevent starting an attack", "[battle][cast]")
{
    auto state = castingDuel(BattleOperationType::Melee);
    auto& caster = state.units.require(0);
    SECTION("dash")
    {
        caster.motion.movementDashFrames = 3;
    }
    SECTION("cooldown") { caster.animation.cooldown = 3; }
    runBattleFrame(state);
    CHECK_FALSE(caster.pendingCast);
}

TEST_CASE("Dash bridges a melee gap while blink bypasses normal reach", "[battle][cast]")
{
    using enum BattleOperationType;
    auto state = castingDuel(Dash);
    auto input = duelCast(state, { .id = 1, .reach = 180 }, false);
    CHECK(input.selectOperation() == None);
    input.dashAttackEnabled = true;
    CHECK(input.selectOperation() == Dash);
    input.skill.form = BattleAttackForm::Ranged;
    CHECK(input.selectOperation() == None);
    input.skill.reach = 200;
    CHECK(input.selectOperation() == RangedProjectile);
    input.skill.form = BattleAttackForm::Melee;
    input.dashAttackEnabled = false;
    input.blinkAttackEnabled = true;
    CHECK(input.selectOperation() == Melee);
}

TEST_CASE("Melee strengthens on the third normal strike and resets after an ultimate", "[battle][cast]")
{
    auto state = castingDuel(BattleOperationType::Melee);
    auto& caster = state.units.require(0);
    auto input = duelCast(state, { .id = 7, .selectDistance = 4 }, false);
    for (int i = 0; i < 4; ++i)
    {
        const auto requests = input.release(BattleOperationType::Melee);
        REQUIRE(requests.size() == 1);
        const auto& hit = requests.front().initial;
        CHECK(hit.track == (i == 2));
        CHECK(hit.strengthPct == (i == 2 ? 200 : 100));
        CHECK(hit.totalFrame == (i == 2 ? 30 : 10));
        CHECK(hit.velocity.norm() == (i == 2 ? 2.0 : 0.0));
        caster.operationCount = advanceOperationCountAfterCommittedCast(caster.operationCount, false,
            BattleOperationType::Melee, state.castConfig.strengthenedMeleeOperationCountThreshold);
    }
    CHECK(advanceOperationCountAfterCommittedCast(1, true, BattleOperationType::Melee, 2) == 0);
    CHECK(advanceOperationCountAfterCommittedCast(1, false, BattleOperationType::Dash, 2) == 1);
}

TEST_CASE("Ring radius is independent of skill range and speed", "[battle][cast]")
{
    auto state = castingDuel(BattleOperationType::RangedProjectile);
    state.attacks.tagConfig.ring.normalRadiusPixels = 247;
    state.castGeometry.projectileBaseTravel = 500;
    const auto cast = [&](int range, int speedPct, int travelPct = 100) {
        auto input = duelCast(state, {.id = 1, .selectDistance = range, .projectileSpeedMultiplierPct = speedPct,
            .travelPct = travelPct, .form = BattleAttackForm::Ring}, false);
        return input.release(BattleOperationType::RangedProjectile).front().initial;
    };
    const auto slow = cast(1, 100);
    const auto fast = cast(7, 200);
    CHECK(slow.totalFrame == 21);
    CHECK(fast.totalFrame == 10);
    CHECK(slow.velocity.norm() * slow.totalFrame == Catch::Approx(247));
    CHECK(fast.velocity.norm() * fast.totalFrame == Catch::Approx(247));
    const auto expanded = cast(7, 200, 120);
    CHECK(expanded.velocity.norm() * expanded.totalFrame == Catch::Approx(296.4));
}

TEST_CASE("The delivered attack determines the ultimate bonus after range conversion", "[battle][cast]")
{
    using enum BattleAttackForm;
    auto state = castingDuel(BattleOperationType::RangedProjectile);
    const auto cast = [&](BattleOperationType operation, BattleAttackForm style, bool ultimate) {
        auto input = duelCast(state, { .id = 1, .selectDistance = 4, .form = style }, ultimate);
        auto requests = input.release(operation);
        REQUIRE(requests.size() == 1);
        return requests.front().initial;
    };
    {
        const auto operation = BattleOperationType::RangedProjectile;
        const auto fan = cast(operation, Fan, true);
        CHECK(fan.damageKind == KysChess::BattleDamageKind::Skill);
        CHECK(fan.totalFrame == 36);
        CHECK(cast(operation, Fan, false).totalFrame == 24);
        CHECK_FALSE(fan.track);
        CHECK(fan.additionalHitStrengthPcts.empty());
        const auto ring = cast(operation, Ring, true);
        CHECK(ring.totalFrame == 24);
        CHECK(ring.velocity.norm() * ring.totalFrame == Catch::Approx(290));
        CHECK(ring.strengthPct == 130);
        CHECK(ring.additionalHitStrengthPcts.empty());
        const auto normalRing = cast(operation, Ring, false);
        CHECK(normalRing.strengthPct == 100);
        CHECK(normalRing.totalFrame == 20);
        CHECK(normalRing.velocity.norm() * normalRing.totalFrame == Catch::Approx(240));
        const auto chain = cast(operation, Chain, true);
        const auto ordinaryChain = cast(operation, Chain, false);
        CHECK(chain.bounces.native == ordinaryChain.bounces.native + 1);
        CHECK(ordinaryChain.bounceDamageReductionPerBouncePct == 25);
        CHECK(chain.bounceDamageReductionPerBouncePct == 15);
        CHECK(chain.additionalHitStrengthPcts.empty());
    }
    const auto rangedUlt = cast(BattleOperationType::RangedProjectile, Ranged, true);
    CHECK(rangedUlt.through);
    CHECK(rangedUlt.additionalHitStrengthPcts == std::vector<int>{35, 35, 35});
    CHECK(cast(BattleOperationType::RangedProjectile, Ring, true).additionalHitStrengthPcts.empty());
    const auto melee = cast(BattleOperationType::Melee, Chain, true);
    CHECK(melee.sharedMeleeSplashCount == 1);
    CHECK(melee.bounces == BattleAttackBounceCounts{});
}

TEST_CASE("Ranged contact bonuses stay on one projectile at either speed", "[battle][cast]")
{
    auto state = castingDuel(BattleOperationType::RangedProjectile);
    auto input = duelCast(state, { .id = 1, .selectDistance = 5, .extraProjectileCount = 2,
        .form = BattleAttackForm::Ranged }, true);
    for (int speed : { 100, 200 })
    {
        input.skill.projectileSpeedMultiplierPct = speed;
        const auto requests = input.release(BattleOperationType::RangedProjectile);
        REQUIRE(requests.size() == 1);
        const auto& projectile = requests.front().initial;
        CHECK(projectile.position.x == input.position.x + 72);
        CHECK(projectile.velocity.norm() == Catch::Approx(12 * speed / 100));
        CHECK(projectile.totalFrame == (speed == 100 ? 27 : 13));
        CHECK(projectile.additionalHitStrengthPcts == std::vector<int>{ 100, 100, 35, 35, 35 });
    }
    const auto melee = input.release(BattleOperationType::Melee);
    CHECK(melee.front().initial.sharedMeleeSplashCount == 3);
}

TEST_CASE("Blink recalculates chain flight for the primary and the alternate target", "[battle][cast][blink]")
{
    auto state = testBattle({
        runtimeUnitSnapshot(0, 0, 100),
        runtimeUnitSnapshot(1, 1, 100, { 120, 0 }),
        runtimeUnitSnapshot(2, 1, 100, { 0, 90 }),
        runtimeUnitSnapshot(3, 1, 20, { 500, 0 }),
    });
    configureCasting(state);
    auto input = duelCast(state, { .id = 116, .selectDistance = 6, .form = BattleAttackForm::Chain }, false);
    auto attacks = input.release(BattleOperationType::RangedProjectile);
    appendDualWieldFollowUp(input, { 6, 45, 50 }, 7, attacks);
    REQUIRE(attacks.size() == 2);
    CHECK(attacks.back().initial.requirePreferredTarget);
    CHECK(attacks.back().initial.roleAttackEchoActType == 7);
    CHECK(attacks.back().initial.strengthPct == 45);
    CHECK(attacks.back().spawnDelayFrames == 6);
    CHECK(attacks.back().attackerDualWieldBlockGainChancePct == 50);
    retargetBlinkAttacks(input, state.units.require(3), { 220, 30 }, attacks);
    CHECK(attacks.front().initial.preferredTargetUnitId == 3);
    CHECK(attacks.back().initial.preferredTargetUnitId == 2);
    for (const auto& request : attacks)
    {
        const auto& hit = request.initial;
        const auto expected = state.units.require(hit.preferredTargetUnitId).motion.position;
        CHECK(hit.totalFrame == BattleChainTravelFrames);
        const auto end = hit.position + hit.velocity * float(hit.totalFrame);
        CHECK(end.x == Catch::Approx(expected.x).margin(0.0001));
        CHECK(end.y == Catch::Approx(expected.y).margin(0.0001));
    }
}

TEST_CASE("One luck retry is shared across projectiles with different bounce thresholds", "[battle][cast][gambler]")
{
    for (int higherIndex : { 0, 1 })
    for (int roll : { 80, 55 })
    {
        auto state = castingDuel(BattleOperationType::RangedProjectile);
        state.units.require(0).damage.lethalRecovery = BattleLethalRecovery{ 100, 1, 120 };
        BattleAttackSpawnRequest projectile{ ordinaryProjectilePayload() };
        projectile.initial.attackSourceUnitId = 0;
        projectile.initial.operationType = BattleOperationType::RangedProjectile;
        std::array attacks{ projectile, projectile };
        attacks[higherIndex].initial.bounceChancePct = 60;
        duelCast(state, { .id = 1 }, false).primeProjectileBounces(attacks, { .count = 2, .chancePct = 30, .rollPct = roll, .range = 100 });
        CHECK(attacks[1 - higherIndex].initial.bounceRollPct == roll);
        CHECK(attacks[higherIndex].initial.bounceRollPct == (roll == 55 ? 55 : 45));
        CHECK(attacks[higherIndex].initial.bounces == BattleAttackBounceCounts{ 0, 2 });
        CHECK(state.random.rawDrawCount() == 1);
    }
}

TEST_CASE("BattleCastLifecycle_QueueToLiveTransferCannotPrematurelySettle", "[battle][cast][lifecycle]")
{
    BattleCastLifecycle lifecycle;
    const auto cast = lifecycle.beginCast({ 2, 105, false });
    const auto attack = lifecycle.reserveAttack(cast.provenance.castId, {
        .rootAttack = true,
    });

    lifecycle.completeWork(cast.commitBarrier);
    CHECK(lifecycle.runtime(cast.provenance.castId).outstandingWork == 1);
    CHECK(lifecycle.drainReadyEvents(10).empty());

    const BattleAttackId attackId{ 81 };
    const auto provenance = lifecycle.activateAttack(attack, attackId);
    CHECK(lifecycle.work().at(attack.work.id).kind == CastWorkKind::LiveAttack);
    CHECK(lifecycle.runtime(cast.provenance.castId).outstandingWork == 1);
    CHECK(lifecycle.drainReadyEvents(11).empty());

    lifecycle.recordHit(provenance, 9);
    lifecycle.recordHit(provenance, 3);
    lifecycle.recordActualHpDamage(provenance, 9, 27);
    lifecycle.recordActualHpDamage(provenance, 3, 41);
    lifecycle.completeWork(
        attack.work,
        AttackFinishReason::Expired);

    const auto continuation = lifecycle.drainReadyEvents(12);
    REQUIRE(continuation.size() == 1);
    CHECK(continuation[0].type == BattleCastLifecycleEventType::CastContinuation);
    CHECK(continuation[0].distinctTargetCount == 2);
    const auto& aggregate = lifecycle.runtime(cast.provenance.castId).aggregate;
    CHECK(aggregate.distinctHitUnitIds == std::set<int>{ 3, 9 });
    CHECK(aggregate.highestActualHpDamage == 41);
    CHECK(aggregate.totalActualHpDamage == 68);
    REQUIRE(aggregate.attacksByOrdinal.size() == 1);
    CHECK(aggregate.attacksByOrdinal.at(0).finishReason
        == AttackFinishReason::Expired);

    const auto settled = lifecycle.drainReadyEvents(13);
    REQUIRE(settled.size() == 1);
    CHECK(settled[0].type == BattleCastLifecycleEventType::CastSettled);
    CHECK_FALSE(lifecycle.containsCast(cast.provenance.castId));
    CHECK(lifecycle.activeCastIds().empty());
    CHECK(lifecycle.work().empty());
    const auto& retired = lifecycle.runtime(cast.provenance.castId);
    CHECK(retired.continuationFrame == 12);
    CHECK(retired.settledFrame == 13);
    CHECK(retired.terminalReason == BattleCastTerminalReason::Settled);
    CHECK(lifecycle.drainReadyEvents(14).empty());
}

TEST_CASE("BattleCastLifecycle_CancelledPlanNeverDispatchesCastLifecycleEvents", "[battle][cast][lifecycle]")
{
    BattleCastLifecycle lifecycle;
    const auto planned = lifecycle.beginCast({ 2, 105, false });

    lifecycle.cancelPlannedCast(planned, 17);

    CHECK(lifecycle.drainReadyEvents(18).empty());
    CHECK_FALSE(lifecycle.containsCast(planned.provenance.castId));
    CHECK(lifecycle.activeCastIds().empty());
    CHECK(lifecycle.work().empty());
    CHECK(lifecycle.runtime(planned.provenance.castId).cancelledFrame == 17);
    CHECK(lifecycle.drainReadyEvents(19).empty());
}

TEST_CASE("BattleCastLifecycle_DelayedContinuationWorkDefersSettlementUntilNextFrame", "[battle][cast][lifecycle]")
{
    BattleCastLifecycle lifecycle;
    const auto cast = lifecycle.beginCast({ 1, 200, false });
    lifecycle.completeWork(cast.commitBarrier);

    const auto continuation = lifecycle.drainReadyEvents(40);
    REQUIRE(continuation.size() == 1);
    CHECK(continuation.front().type == BattleCastLifecycleEventType::CastContinuation);

    const auto delayed = lifecycle.reserveDelayedEffectCommand(cast.provenance.castId);
    CHECK(lifecycle.work().at(delayed.id).kind == CastWorkKind::DelayedEffectCommand);
    CHECK(lifecycle.runtime(cast.provenance.castId).outstandingWork == 1);
    CHECK(lifecycle.drainReadyEvents(41).empty());

    lifecycle.completeWork(delayed);
    const auto settled = lifecycle.drainReadyEvents(41);
    REQUIRE(settled.size() == 1);
    CHECK(settled.front().type == BattleCastLifecycleEventType::CastSettled);
}

TEST_CASE("BattleCastLifecycle_ReflectionChildOwnsCrossUnitAttackWithoutMergingAggregate",
          "[battle][cast][lifecycle][projectile_reflection]")
{
    BattleCastLifecycle lifecycle;
    const auto parent = lifecycle.beginCast({
        .sourceUnitId = 1,
        .magicId = 101,
    });
    const auto incoming = lifecycle.reserveAttack(parent.provenance.castId, {
        .rootAttack = true,
        .mainProjectile = true,
    });
    const BattleAttackId incomingAttackId{ 81 };
    const auto incomingProvenance = lifecycle.activateAttack(incoming, incomingAttackId);
    lifecycle.completeWork(parent.commitBarrier);

    const auto child = lifecycle.beginCast({
        .sourceUnitId = 2,
        .magicId = -1,
        .ultimate = false,
        .origin = CastOriginKind::Reflection,
        .propagation = CastPropagationPolicy::SourceHitRulesOnly,
        .parentCastId = parent.provenance.castId,
    });
    const auto reflected = lifecycle.reserveAttack(child.provenance.castId, {
        .parentAttackId = incomingAttackId,
        .origin = BattleAttackOriginKind::Reflection,
        .rootAttack = false,
        .mainProjectile = false,
        .propagation = CastPropagationPolicy::SourceHitRulesOnly,
    });
    const BattleAttackId reflectedAttackId{ 82 };
    const auto reflectedProvenance = lifecycle.activateAttack(reflected, reflectedAttackId);
    lifecycle.completeWork(child.commitBarrier);

    lifecycle.recordHit(incomingProvenance, 2);
    lifecycle.recordActualHpDamage(incomingProvenance, 2, 11);
    lifecycle.recordHit(reflectedProvenance, 1);
    lifecycle.recordActualHpDamage(reflectedProvenance, 1, 37);
    lifecycle.completeWork(
        incoming.work,
        AttackFinishReason::ReflectedAtHit);
    CHECK(lifecycle.runtime(parent.provenance.castId).outstandingWork == 1);
    CHECK(lifecycle.drainReadyEvents(20).empty());

    lifecycle.completeWork(
        reflected.work,
        AttackFinishReason::SpentOnHit);
    const auto childContinuation = lifecycle.drainReadyEvents(21);
    REQUIRE(childContinuation.size() == 1);
    CHECK(childContinuation.front().provenance.castId == child.provenance.castId);
    CHECK(childContinuation.front().distinctTargetCount == 1);
    CHECK(lifecycle.containsCast(parent.provenance.castId));

    const auto childSettled = lifecycle.drainReadyEvents(22);
    REQUIRE(childSettled.size() == 1);
    CHECK(childSettled.front().provenance.castId == child.provenance.castId);
    CHECK(lifecycle.runtime(child.provenance.castId).aggregate.totalActualHpDamage == 37);
    CHECK(lifecycle.runtime(parent.provenance.castId).outstandingWork == 0);

    const auto parentContinuation = lifecycle.drainReadyEvents(23);
    REQUIRE(parentContinuation.size() == 1);
    CHECK(parentContinuation.front().provenance.castId == parent.provenance.castId);
    CHECK(lifecycle.runtime(parent.provenance.castId).aggregate.totalActualHpDamage == 11);
    CHECK(lifecycle.runtime(parent.provenance.castId).aggregate.distinctHitUnitIds == std::set<int>{ 2 });
}

TEST_CASE("BattleCastLifecycle_CancelledChildPlanReleasesParentWork", "[battle][cast][lifecycle]")
{
    BattleCastLifecycle lifecycle;
    const auto parent = lifecycle.beginCast({ 1, 200, true });
    lifecycle.completeWork(parent.commitBarrier);
    REQUIRE(lifecycle.drainReadyEvents(30).size() == 1);

    const auto child = lifecycle.beginCast({
        1,
        201,
        false,
        CastOriginKind::FreeRepeat,
        CastPropagationPolicy::SuppressUltimateRules,
        parent.provenance.castId,
    });
    CHECK(lifecycle.runtime(parent.provenance.castId).outstandingWork == 1);

    lifecycle.cancelPlannedCast(child, 31);

    CHECK(lifecycle.runtime(parent.provenance.castId).outstandingWork == 0);
    const auto parentSettled = lifecycle.drainReadyEvents(32);
    REQUIRE(parentSettled.size() == 1);
    CHECK(parentSettled[0].type == BattleCastLifecycleEventType::CastSettled);
    CHECK(parentSettled[0].provenance.castId == parent.provenance.castId);
    CHECK(lifecycle.activeCastIds().empty());
    CHECK(lifecycle.work().empty());

    const auto& cancelled = lifecycle.runtime(child.provenance.castId);
    CHECK(cancelled.cancelledFrame == 31);
    CHECK(cancelled.terminalReason == BattleCastTerminalReason::PlannedCastCancelled);
}

TEST_CASE("BattleCastLifecycle_BattleEndArchivesAndSuppressesOutstandingWork", "[battle][cast][lifecycle]")
{
    BattleCastLifecycle lifecycle;
    const auto cast = lifecycle.beginCast({ 2, 105, true });
    const auto queued = lifecycle.reserveAttack(cast.provenance.castId, {
        .rootAttack = true,
    });
    const auto live = lifecycle.reserveAttack(cast.provenance.castId);
    lifecycle.activateAttack(live, BattleAttackId{ 81 });
    lifecycle.reserveDelayedEffectCommand(cast.provenance.castId);
    lifecycle.completeWork(cast.commitBarrier);
    lifecycle.completeWork(
        queued.work,
        AttackFinishReason::BattleEnded);

    lifecycle.cancelOutstandingForBattleEnd(40);

    CHECK(lifecycle.activeCastIds().empty());
    CHECK(lifecycle.work().empty());
    CHECK(lifecycle.drainReadyEvents(40).empty());
    CHECK(lifecycle.battleEndedFrame() == 40);
    const auto& retired = lifecycle.runtime(cast.provenance.castId);
    CHECK(retired.cancelledFrame == 40);
    CHECK(retired.terminalReason == BattleCastTerminalReason::BattleEnded);
    CHECK(retired.aggregate.attacksByOrdinal.at(queued.provenance.attackOrdinal).finishReason
        == AttackFinishReason::BattleEnded);
    CHECK(retired.aggregate.attacksByOrdinal.at(live.provenance.attackOrdinal).finishReason
        == AttackFinishReason::BattleEnded);
}

TEST_CASE("BattleCastSystem_B7FormulaExactIntegerArithmeticFloorsAndOverflowGuard", "[battle][cast][b7]")
{
    const auto cfg = frameCastConfig();
    CHECK(battleActionCooldownFloor(cfg, BattleOperationType::Melee) == 28);
    CHECK(battleActionCooldownFloor(cfg, BattleOperationType::RangedProjectile) == 23);
    CHECK(battleActionCooldownFloor(cfg, BattleOperationType::Dash) == 28);

    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 0, 0, 0) == 150);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::RangedProjectile, 0, 0, 0) == 200);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, -50, -30, 0) == 150);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 100, 100, 0) == 50);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 100, 100, 25) == 40);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 100, 100, -50) == 100);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 0, 0, -75) == 300);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 100, 100, -200) == 100);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::RangedProjectile, 0, 0, 300) == 67);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::RangedProjectile, 0, 0, 200) == 67);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Dash, 0, 0, 0) == 45);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Dash, 0, 0, 100) == 28);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Dash, 0, 0, -75) == 90);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Melee, 1'000'000'000, 1'000'000'000, 1'000'000) == 28);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::RangedProjectile, 1'000'000'000, 1'000'000'000, 1'000'000) == 23);
    CHECK(battleActionCooldownFrames(cfg, BattleOperationType::Dash, 0, 0, 1'000'000'000) == 28);
    CHECK(battleEffectiveAttackSpeed(cfg, BattleOperationType::Melee, 100, 100, 0) == Catch::Approx(1.2));
}

TEST_CASE("BattleFrameRunner_MinimumFloorReleasesAcrossAllJitterValuesForMeleeRangedAndDash",
          "[battle][cast][b7][jitter][regression]")
{
    for (const auto op : { BattleOperationType::Melee, BattleOperationType::RangedProjectile, BattleOperationType::Dash })
    {
        const int expectedFloor = battleActionCooldownFloor(frameCastConfig(), op);
        std::set<int> observedCastFrames;
        for (unsigned int seed = 1; seed <= 40 && observedCastFrames.size() < 3; ++seed)
        {
            auto state = castingDuel(op, seed);
            auto& caster = state.units.require(0);
            caster.stats.speed = 500;
            caster.actPropertiesByMagicType[1] = 500;
            addTypedAttributeModifier(state, 0, BattleAttribute::AttackSpeed, AttributeOperation::PercentagePointAdd, 300);

            BattleFrameRunner runner;
            runner.runFrame(state);
            const auto& pending = state.units.require(0).pendingCast;
            REQUIRE(pending.has_value());
            CHECK(caster.animation.operation == op);
            CHECK(state.units.require(0).animation.cooldownMax == expectedFloor);
            observedCastFrames.insert(pending->castFrame);

            int releasedCount = 0;
            for (int tick = 0; tick < expectedFloor + 2; ++tick)
            {
                const auto frame = runner.runFrame(state);
                for (const auto& ev : frame.gameplayEvents)
                {
                    if (ev.type == BattleGameplayEventType::AttackSpawned && ev.sourceUnitId == 0)
                        ++releasedCount;
                }
                if (releasedCount > 0) break;
            }
            CHECK(releasedCount >= 1);
        }
        CHECK(observedCastFrames.size() == 3);
    }
}

TEST_CASE("BattleFrameRunner_ActiveCooldownResetOneTickBeforeReleasePreservesPendingCast",
          "[battle][cast][b7][berserk][regression]")
{
    auto state = castingDuel(BattleOperationType::Melee);
    BattleFrameRunner runner;
    runner.runFrame(state);
    advanceToRelease(state, true);

    int spawned = 0;
    for (int i = 0; i < 2; ++i)
    {
        const auto frame = runner.runFrame(state);
        for (const auto& ev : frame.gameplayEvents)
            if (ev.type == BattleGameplayEventType::AttackSpawned && ev.sourceUnitId == 0) ++spawned;
    }
    CHECK(spawned == 1);
    CHECK_FALSE(state.units.require(0).pendingCast);
}

TEST_CASE("BattleFrameRunner_CappedDashAndNearReleaseResetPreserveFiveStepForwardDisplacement",
          "[battle][cast][dash][b7][regression]")
{
    for (const bool resetNearRelease : { false, true })
    {
        auto state = castingDuel(BattleOperationType::Dash);
        addTypedAttributeModifier(state, 0, BattleAttribute::AttackSpeed, AttributeOperation::PercentagePointAdd, 300);
        BattleFrameRunner runner;
        runner.runFrame(state);
        REQUIRE(state.units.require(0).animation.operation == BattleOperationType::Dash);
        advanceToRelease(state, resetNearRelease);

        const float startX = state.units.require(0).motion.position.x;
        const Point startGrid = state.units.require(0).grid;
        int dashCommitFrames = 0;
        int forwardStepsObserved = 0;
        bool crossedGridTile = false;
        float prevX = startX;
        float maxX = startX;
        for (int step = 0; step < 10; ++step)
        {
            const auto frame = runner.runFrame(state);
            bool spawnedThisFrame = false;
            for (const auto& ev : frame.gameplayEvents)
            {
                if (ev.type == BattleGameplayEventType::AttackSpawned
                    && ev.sourceUnitId == 0)
                    spawnedThisFrame = true;
            }
            if (spawnedThisFrame) ++dashCommitFrames;
            const auto& nowUnit = state.units.require(0);
            const float nowX = nowUnit.motion.position.x;
            const Point expectedGrid = state.gridTransform.toGrid(nowUnit.motion.position);
            CHECK(nowUnit.grid.x == expectedGrid.x);
            CHECK(nowUnit.grid.y == expectedGrid.y);
            if (nowUnit.grid.x != startGrid.x || nowUnit.grid.y != startGrid.y) crossedGridTile = true;
            if (nowX > prevX + 0.5f) ++forwardStepsObserved;
            maxX = std::max(maxX, nowX);
            prevX = nowX;
        }
        CHECK(dashCommitFrames == 1);
        CHECK(forwardStepsObserved >= 5);
        CHECK(crossedGridTile);
        CHECK(maxX > startX + 10.0f);
    }
}

TEST_CASE("BattleFrameRunner_UnitKilledMidDashClearsDashMomentumAndFollowsDeathKick",
          "[battle][cast][dash][death][regression]")
{
    auto state = castingDuel(BattleOperationType::Dash);
    state.units.require(0).vitals.hp = 10;
    BattleFrameRunner runner;
    runner.runFrame(state);
    REQUIRE(state.units.require(0).pendingCast.has_value());
    REQUIRE(state.units.require(0).animation.operation == BattleOperationType::Dash);

    for (int f = 0; f < 40 && state.units.require(0).motion.actionDashFrames == 0; ++f)
        runner.runFrame(state);
    REQUIRE(state.units.require(0).motion.actionDashFrames > 1);
    REQUIRE(state.units.require(0).motion.actionDashVelocity.x > 1.0f);

    BattlePendingDamageIntent lethalIntent;
    lethalIntent.request.attackerUnitId = 1;
    lethalIntent.request.defenderUnitId = 0;
    lethalIntent.request.baseDamage = 500;
    lethalIntent.request.damageKind = KysChess::BattleDamageKind::Pure;
    lethalIntent.request.modifierPass = KysChess::DamageModifierPass::None;
    state.pending.damage.push_back(std::move(lethalIntent));
    runner.runFrame(state);
    REQUIRE_FALSE(state.units.require(0).alive);
    CHECK(state.units.require(0).motion.actionDashFrames == 0);
    CHECK(state.units.require(0).motion.postDashRetreatFrames == 0);
    const float deathX = state.units.require(0).motion.position.x;

    runner.runFrame(state);
    CHECK(state.units.require(0).motion.position.x < deathX);
}
