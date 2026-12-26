#include "battle/BattleStatusSystem.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattlePresentationVisuals.h"
#include "battle/BattleCoreEffects.h"
#include "ChessBattleEffectTypes.h"
#include "BattleCoreTestHelpers.h"
#include "EffectCommandTestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace BattlePresentationTest;

namespace
{

const BattleStatusSource caster{{EffectSourceKind::Magic, 101, 1}, EffectRuleId{10}};
const BattleStatusSource ally{{EffectSourceKind::Equipment, 901, 2}, EffectRuleId{20}};

}  // namespace

TEST_CASE("Stun and MP block give credit only to a longer clock", "[battle][status]")
{
    for (auto kind : {BattleStatusKind::Stun, BattleStatusKind::MpBlocked})
    {
        CAPTURE(kind);
        auto state = duel();
        auto& target = state.units.require(1);
        const auto apply = [&](const BattleStatusSource& source, int frames, EffectStackPolicy policy = EffectStackPolicy::Refresh)
        {
            return BattleStatusSystem::apply(target, {.status = kind, .durationFrames = frames, .stack = policy}, source);
        };
        apply(caster, 40);
        CHECK(apply(ally, 80).value == 40);
        CHECK_FALSE(apply(caster, 80).applied);
        CHECK_FALSE(apply(caster, 20).applied);
        REQUIRE(target.status.statuses.size() == 1);
        const auto& clock = target.status.statuses.front();
        CHECK(clock.remainingFrames == 80);
        CHECK(clock.source == ally);
        if (kind == BattleStatusKind::Stun)
        {
            CHECK(apply(caster, 4, EffectStackPolicy::Independent).value == 4);
            CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 84);
            apply(caster, std::numeric_limits<int>::max(), EffectStackPolicy::Independent);
            CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == std::numeric_limits<int>::max());
        }
    }
}

TEST_CASE("Borrowed layers share a cap while retaining their own damage and credit", "[battle][status][stack]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    auto borrowed = caster;
    borrowed.binding.runtimeInstanceId = 12;
    const auto grant = [&](const BattleStatusSource& source, int layers, int damage, int limit = 10)
    {
        return BattleStatusSystem::apply(target, {.status = BattleStatusKind::TrueQi, .stacks = layers,
            .stack = EffectStackPolicy::AddStack, .stackLimit = limit, .behavior = trueQiStatusBehavior(damage)}, source);
    };
    grant(caster, 6, 9);
    grant(borrowed, 8, 12);
    CHECK_FALSE(grant(caster, 1, 13).applied);
    grant(ally, 2, 15, 4);
    const auto& layers = target.status.statuses;
    REQUIRE(layers.size() == 3);
    CHECK(layers[0].stacks == 6);
    CHECK(layers[0].source == caster);
    CHECK(statusBehaviorsEquivalent(layers[0].behavior, trueQiStatusBehavior(9)));
    CHECK(layers[1].stacks == 4);
    CHECK(layers[1].source == borrowed);
    CHECK(statusBehaviorsEquivalent(layers[1].behavior, trueQiStatusBehavior(12)));
    CHECK(layers[2].stacks == 2);
    CHECK_THROWS_AS(grant(caster, 1, 9, 12), std::invalid_argument);
}

TEST_CASE("Bleed raises its shared cap without moving the next tick or crediting rejected layers", "[battle][status][bleed]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    const auto apply = [&](const BattleStatusSource& source, int stacks, int limit)
    {
        return BattleDamageSystem::applyBleed(target, source, stacks, limit);
    };
    apply(caster, 2, 3);
    auto& bleed = target.status.statuses.at(0);
    CHECK(bleed.behaviorRuntime.at(0).intervalFramesRemaining == 10);
    bleed.behaviorRuntime.front().intervalFramesRemaining = 7;
    const auto firstOrder = bleed.negativeEffectSequence;
    const auto sequence = bleed.appliedSequence;
    CHECK(apply(ally, 1, 1).applied);
    REQUIRE(target.status.statuses.size() == 1);
    CHECK(bleed.stacks == 3);
    CHECK(bleed.stackLimit == 3);
    CHECK(bleed.source == ally);
    CHECK(bleed.negativeEffectSequence > firstOrder);

    const auto full = bleed;
    CHECK_FALSE(apply(caster, 1, 2).applied);
    CHECK(bleed == full);
    CHECK(apply(caster, 1, 5).applied);
    CHECK(bleed.stacks == 4);
    CHECK(bleed.stackLimit == 5);
    CHECK(bleed.source == caster);
    CHECK(bleed.appliedSequence == sequence);
    CHECK(bleed.behaviorRuntime.front().intervalFramesRemaining == 7);

    target.status.clear(BattleStatusKind::Bleed);
    apply(ally, 1, 1);
    const auto& fresh = target.status.statuses.at(0);
    CHECK(fresh.stackLimit == 1);
    CHECK(fresh.behaviorRuntime.at(0).intervalFramesRemaining == 10);
}

TEST_CASE("Poison preserves the strongest dose until explicitly replaced or consumed", "[battle][status][poison]")
{
    auto state = duel();
    auto& target = state.units.require(1);
    using enum EffectStackPolicy;
    BattleStatusSystem::apply(target, poisonApplication(2, 10), caster);
    const auto original = target.status.statuses.at(0);
    for (int strength : {9, 10})
    {
        const auto result = BattleStatusSystem::apply(target, poisonApplication(6, strength), ally);
        CHECK(result.outcome == BattleStatusApplyOutcome::KeptStronger);
        CHECK(target.status.statuses.at(0) == original);
    }
    REQUIRE(BattleStatusSystem::apply(target, poisonApplication(6, 13), ally).applied);
    CHECK(target.status.statuses.at(0).source == ally);
    CHECK(target.status.statuses.at(0).stacks == 6);
    CHECK(poisonDamagePercent(target.status.statuses.at(0).behavior) == 13);
    REQUIRE(BattleStatusSystem::apply(target, poisonApplication(2, 10, Replace), caster).applied);
    CHECK(target.status.statuses.at(0).source == caster);
    const auto consumed = BattleStatusSystem::consume(target, BattleStatusKind::Poison, 0, 2);
    REQUIRE(consumed);
    CHECK(consumed->stacks == 2);
    CHECK_FALSE(target.status.has(BattleStatusKind::Poison));
}

TEST_CASE("Timed debuffs take their new duration after protection and keep their catalog effects", "[battle][status][debuff]")
{
    for (auto kind : {BattleStatusKind::ColdPoison, BattleStatusKind::WitheredBone})
    {
        CAPTURE(kind);
        auto state = duel();
        auto& target = state.units.require(1);
        const ApplyStatusAction debuff{.status = kind, .durationFrames = 80, .behavior = catalogStatusBehavior(kind)};
        BattleStatusSystem::apply(target, debuff, caster);
        target.status.statusShield = 10;
        CHECK(BattleStatusSystem::apply(target, debuff, ally).outcome == BattleStatusApplyOutcome::Refreshed);
        REQUIRE(target.status.statuses.size() == 1);
        const auto active = target.status.statuses.front();
        CHECK(active.remainingFrames == 70);
        CHECK(active.source == ally);
        target.status.statusShield = 80;
        CHECK_FALSE(BattleStatusSystem::apply(target, debuff, caster).applied);
        CHECK(target.status.statuses.front() == active);
        target.vitals.hp = 1;
        const auto modifiers = BattleStatusSystem::persistentModifiers(target.status);
        if (kind == BattleStatusKind::ColdPoison)
        {
            CHECK(modifiers.speedPctDelta == -25);
            CHECK(restoreBattleHp(state, target, 100) == 0);
        }
        else
        {
            CHECK(modifiers.damageTakenPct == 25);
            CHECK(restoreBattleHp(state, target, 100) == 25);
        }
    }
}

TEST_CASE("A blocked charge replacement leaves all charges and attribution intact", "[battle][status][protection]")
{
    for (auto kind : {BattleStatusKind::SevenStarMark, BattleStatusKind::Blinded, BattleStatusKind::NeutralizeForce})
    {
        CAPTURE(kind);
        auto state = duel();
        auto& target = state.units.require(1);
        const bool timed = kind == BattleStatusKind::SevenStarMark;
        ApplyStatusAction action{.status = kind, .durationFrames = timed ? 150 : 0, .stacks = 3,
            .behavior = catalogStatusBehavior(kind, {.flat = 10})};
        BattleStatusSystem::apply(target, action, caster);
        const auto original = target.status.statuses.at(0);
        action.stacks = 1;
        if (timed) action.durationFrames = 100;
        action.behavior = catalogStatusBehavior(kind, {.flat = 20});
        target.status.statusShield = timed ? 100 : 50;
        CHECK_FALSE(BattleStatusSystem::apply(target, action, ally).applied);
        CHECK(target.status.statuses.at(0) == original);
        CHECK(BattleStatusSystem::apply(target, action, ally).outcome == BattleStatusApplyOutcome::Replaced);
        REQUIRE(target.status.statuses.size() == 1);
        const auto& replacement = target.status.statuses.front();
        CHECK(replacement.stacks == 1);
        CHECK(replacement.remainingFrames == action.durationFrames);
        CHECK(replacement.source == ally);
        CHECK(replacement.behavior == action.behavior);
        CHECK(replacement.appliedSequence != original.appliedSequence);
        CHECK(replacement.negativeEffectSequence != original.negativeEffectSequence);
    }
}

TEST_CASE("Cold poison blocks reduced healing until cleansed", "[battle][status][healing]")
{
    auto state = duel(1);
    auto& target = state.units.require(1);
    for (auto kind : {BattleStatusKind::WitheredBone, BattleStatusKind::ColdPoison})
        BattleStatusSystem::apply(target, {.status = kind, .durationFrames = 30, .behavior = catalogStatusBehavior(kind)}, caster);

    CHECK(restoreBattleHp(state, target, 19) == 0);
    target.status.clear(BattleStatusKind::ColdPoison);
    CHECK(restoreBattleHp(state, target, 19) == 4);
    CHECK(restoreBattleHp(state, target, 19, 3) == 3);
    target.status.clear(BattleStatusKind::WitheredBone);
    CHECK(restoreBattleHp(state, target, 100) == 92);
    CHECK(restoreBattleHp(state, target, 1) == 0);
}

TEST_CASE("BattleFrameRunner_NextAttackMissIsConsumedFromTheDefender", "[battle][core][status][suppression]")
{
    auto state = attackSuppressionFrameState();
    addAttackSuppressionStatus(state, 0, BattleStatusKind::NextAttackMiss);
    addAttackSuppressionStatus(state, 1, BattleStatusKind::NextAttackMiss);
    const auto spawned = spawnTrackedAttack(state, attackSuppressionRequest());

    advanceUntilAttackContacts(state, spawned.attackId, 2);

    CHECK(state.units.require(1).vitals.hp == 100);
    CHECK(state.units.require(2).vitals.hp == 75);
    CHECK(hasAttackSuppressionStatus(state, 0, BattleStatusKind::NextAttackMiss));
    CHECK_FALSE(hasAttackSuppressionStatus(state, 1, BattleStatusKind::NextAttackMiss));
    CHECK_FALSE(state.castLifecycle.runtime(spawned.castId).contactsSuppressed);
    CHECK(requireById(state.attacks.active, spawned.attackId).hitUnitIds
          == std::vector<int>{ 1, 2 });
}

TEST_CASE("Blade parry protects each allied combo member once and restores MP only on interception",
    "[battle][core][status][suppression][parry]")
{
    auto state = attackSuppressionFrameState();
    auto& front = state.units.require(1);
    auto& rear = state.units.require(2);
    const auto parry = BattleStatusKind::BladeParry;
    const auto rules = namedRules("[{類型: 截刃護陣, 真武羈絆ID: 27, 持續幀數: 40, 回復內力: 17}]");
    state.units.require(0).comboFacts.addMember(27);
    rear.comboFacts.addMember(27);
    for (int id : {1, 2})
    {
        state.units.require(id).vitals = {100, 100, 10, 100};
        state.effectRules.append({.kind = EffectSourceKind::Magic, .sourceId = 777,
            .ownerUnitId = id, .sourceTeam = 1}, rules);
    }
    const auto cast = [&](int id, bool ultimate = true)
    {
        applyEffects(state, dispatchEffects(state, {.ownerUnitId = id}, EffectEvent::AttackCommitted,
            CastEventData{.provenance = CoreDetail::plannedEffectCastProvenance(id, 777, ultimate),
                .targetUnitId = 0}));
    };
    cast(2, false);
    CHECK_FALSE(rear.status.has(parry));
    // A nonmember borrowing the skill can protect a member but cannot protect itself.
    front.comboFacts.addMember(28);
    cast(1);
    CHECK_FALSE(front.status.has(parry));
    CHECK(rear.status.has(parry));
    rear.status.clear(parry);
    // A clone retains the applied combo while losing its original roster membership.
    front.comboFacts.addApplied(27);
    cast(2);
    CHECK_FALSE(state.units.require(0).status.has(parry));
    REQUIRE(front.status.remainingFrames(parry) == 40);
    REQUIRE(rear.status.remainingFrames(parry) == 40);
    CHECK(front.vitals.mp == 10);
    CHECK(rear.vitals.mp == 10);

    const auto hitFront = [&](int scriptedDamage = 25)
    {
        auto request = attackSuppressionRequest(scriptedDamage);
        request.initial.through = false;
        spawnTrackedAttack(state, std::move(request));
        return runBattleFrame(state);
    };

    SECTION("A piercing attack spends each defender's parry separately")
    {
        addAttackContactShieldRule(state, 9);
        const auto attack = spawnTrackedAttack(state, attackSuppressionRequest());
        const auto frame = runBattleFrame(state);
        CHECK_FALSE(front.status.has(parry));
        CHECK(rear.status.has(parry));
        CHECK(front.vitals.mp == rear.vitals.mp + 17);
        CHECK(std::ranges::any_of(frame.visualEvents, [](const auto& event)
        {
            return event.type == BattleVisualEventType::BladeParry && event.sourceUnitId == 2
                && event.targetUnitId == 1 && event.durationFrames > 0;
        }));
        CHECK(std::ranges::any_of(frame.logEvents, [](const auto& event)
        {
            return event.resourceId == BattleResourceSemanticId::MagicPoints && event.amount == 17
                && event.sourceUnitId == 2 && event.targetUnitId == 1;
        }));
        advanceUntilAttackContacts(state, attack.attackId, 2);
        CHECK_FALSE(rear.status.has(parry));
        CHECK(front.vitals.mp == rear.vitals.mp);
        CHECK(front.vitals.hp == 100);
        CHECK(rear.vitals.hp == 100);
        CHECK(front.shield == 0);
        CHECK(rear.shield == 0);
        const auto next = spawnTrackedAttack(state, attackSuppressionRequest());
        advanceUntilAttackContacts(state, next.attackId, 1);
        // This contact now grants its 9-point shield before the 25 damage lands.
        CHECK(front.vitals.hp == 100 - (25 - 9));
        cast(2);
        CHECK(front.status.has(parry));
        CHECK(rear.status.has(parry));
    }
    SECTION("Parry precedes dual wield, damage block charges and the HP shield")
    {
        const auto block = BattleStatusKind::DamageBlockLayer;
        front.damage.dualWieldBlocksRemaining = 1;
        BattleStatusSystem::apply(front, {.status = block, .stacks = 2, .behavior = damageBlockStatusBehavior()}, ally);
        front.shield = 40;
        hitFront();
        CHECK_FALSE(front.status.has(parry));
        CHECK(front.vitals.mp == rear.vitals.mp + 17);
        CHECK(front.damage.dualWieldBlocksRemaining == 1);
        REQUIRE(front.status.find(block));
        CHECK(front.status.find(block)->stacks == 2);
        hitFront();
        CHECK(front.damage.dualWieldBlocksRemaining == 0);
        REQUIRE(front.status.find(block));
        CHECK(front.status.find(block)->stacks == 2);
        hitFront();
        REQUIRE(front.status.find(block));
        CHECK(front.status.find(block)->stacks == 1);
        hitFront();
        CHECK_FALSE(front.status.has(block));
        CHECK(front.shield == 40);
        hitFront();
        CHECK(front.shield == 15);
        CHECK(front.vitals.hp == 100);
    }
    SECTION("Parry ends the contact before dodge, block and counter rolls")
    {
        for (auto attribute : {BattleAttribute::DodgeChance, BattleAttribute::BlockChance, BattleAttribute::CounterUltimateBlockChance})
            addTypedAttributeModifier(state, 1, attribute, AttributeOperation::PercentagePointAdd, 100);
        const auto frame = hitFront(0);
        CHECK_FALSE(front.status.has(parry));
        CHECK(front.vitals.mp == rear.vitals.mp + 17);
        CHECK_FALSE(hasLogText(frame, "閃避了來襲攻擊"));
        CHECK_FALSE(hasLogText(frame, "格擋了本次攻擊"));
        CHECK_FALSE(hasLogText(frame, "格擋後釋放絕招"));
    }
    SECTION("Only one incoming guard is spent per contact")
    {
        const auto miss = BattleStatusKind::NextAttackMiss;
        addAttackSuppressionStatus(state, 1, miss);
        hitFront();
        CHECK(front.status.has(miss) != front.status.has(parry));
        CHECK(front.vitals.mp == rear.vitals.mp + (front.status.has(parry) ? 0 : 17));
        hitFront();
        CHECK_FALSE(front.status.has(miss));
        CHECK_FALSE(front.status.has(parry));
        CHECK(front.vitals.hp == 100);
        CHECK(front.vitals.mp == rear.vitals.mp + 17);
    }
    SECTION("The last protected frame precedes the expiration frame")
    {
        for (int i = 0; i < 38; ++i) BattleStatusSystem::tick(state.units);
        SECTION("The final active frame can still intercept a guaranteed hit")
        {
            addTypedAttributeModifier(state, 0, BattleAttribute::GuaranteedHit, AttributeOperation::Override, 1);
            hitFront(0);
            CHECK(front.vitals.mp == rear.vitals.mp + 17);
            CHECK(rear.status.remainingFrames(parry) == 1);
        }
        SECTION("The next frame expires the guard before contact")
        {
            BattleStatusSystem::tick(state.units);
            hitFront();
            CHECK_FALSE(rear.status.has(parry));
            CHECK(front.vitals.hp == 75);
        }
        CHECK_FALSE(front.status.has(parry));
    }
    SECTION("Recasts from either caster refresh one shared charge and expiry grants nothing")
    {
        for (int id : {2, 1})
        {
            BattleStatusSystem::tick(state.units);
            CHECK(front.status.remainingFrames(parry) == 39);
            cast(id);
            REQUIRE(front.status.statuses.size() == 1);
            CHECK(front.status.statuses.front().stacks == 1);
            CHECK(front.status.remainingFrames(parry) == 40);
        }
        for (int i = 0; i < 40; ++i) BattleStatusSystem::tick(state.units);
        CHECK_FALSE(front.status.has(parry));
        CHECK_FALSE(rear.status.has(parry));
        CHECK(front.vitals.mp == 10);
        CHECK(rear.vitals.mp == 10);
    }
    SECTION("A blinded cast preserves the parries")
    {
        addAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded);
        const auto attack = spawnTrackedAttack(state, attackSuppressionRequest());
        advanceUntilAttackContacts(state, attack.attackId, 2);
        CHECK(front.status.has(parry));
        CHECK(rear.status.has(parry));
    }
    SECTION("An effect-free attack still respects another ally's protection")
    {
        auto attack = reserveTrackedAttackCast(state, {attackSuppressionRequest()});
        auto& request = attack.requests.front();
        request.provenance.propagation = CastPropagationPolicy::NoEffectRules;
        state.attacks.spawn(std::move(request), state.castLifecycle);
        runBattleFrame(state);
        CHECK_FALSE(front.status.has(parry));
        CHECK(front.vitals.hp == 100);
        CHECK(front.vitals.mp == rear.vitals.mp + 17);
    }
    SECTION("MP block and the MP cap still apply")
    {
        seedStatusClock(front.status, BattleStatusKind::MpBlocked, 30);
        rear.vitals.mp = 94;
        const auto attack = spawnTrackedAttack(state, attackSuppressionRequest());
        advanceUntilAttackContacts(state, attack.attackId, 2);
        CHECK_FALSE(front.status.has(parry));
        CHECK_FALSE(rear.status.has(parry));
        CHECK(front.vitals.hp == 100);
        CHECK(front.vitals.mp == 10);
        CHECK(rear.vitals.mp == 100);
    }
}

TEST_CASE("A blinded piercing cast spends once and records every contact", "[battle][core][status][suppression]")
{
    auto state = attackSuppressionFrameState();
    addAttackContactShieldRule(state, 9);
    addAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded, 0, 2);
    addAttackSuppressionStatus(state, 0, BattleStatusKind::NeutralizeForce, 37);
    addAttackSuppressionStatus(state, 1, BattleStatusKind::NextAttackMiss);
    const auto attack = spawnTrackedAttack(state, attackSuppressionRequest());
    const auto first = runBattleFrame(state);
    const auto consumed = std::ranges::find(first.logEvents, BattleStatusSemanticId::StatusConsumed,
        &BattleLogEvent::statusId);
    REQUIRE(consumed != first.logEvents.end());
    CHECK(consumed->sourceUnitId == 0);
    CHECK(consumed->targetUnitId == 1);
    REQUIRE(consumed->segments.size() == 1);
    CHECK(consumed->segments.front().text == "消耗「出招落空」1次（剩餘1）");
    CHECK(std::ranges::none_of(first.visualEvents, [](const BattleVisualEvent& visual)
    {
        return visual.type == BattleVisualEventType::RoleEffect
            && visual.roleEffectType != BattleRoleEffectType::Standard;
    }));

    advanceUntilAttackContacts(state, attack.attackId, 2);
    const auto& source = state.units.require(0).status;
    const auto* blind = source.find(BattleStatusKind::Blinded);
    REQUIRE(blind);
    CHECK(blind->stacks == 1);
    CHECK(blind->behaviorRuntime.front().activationCount == 2);
    CHECK(source.has(BattleStatusKind::NeutralizeForce));
    CHECK(state.units.require(1).status.has(BattleStatusKind::NextAttackMiss));
    CHECK(state.castLifecycle.runtime(attack.castId).contactsSuppressed);
    for (int target : {1, 2})
    {
        CHECK(state.units.require(target).vitals.hp == 100);
        CHECK(state.units.require(target).shield == 0);
    }
}

TEST_CASE("BattleFrameRunner_NeutralizeForceRestoresMpToTheActualHitTargetOnce", "[battle][core][status]")
{
    auto state = attackSuppressionFrameState();
    state.units.require(1).vitals.mp = 0;
    state.units.require(1).vitals.maxMp = 100;
    state.units.require(2).vitals.mp = 0;
    state.units.require(2).vitals.maxMp = 100;
    auto baseline = state;
    const auto baselineAttack = spawnTrackedAttack(baseline, attackSuppressionRequest(), 2);
    addAttackSuppressionStatus(state, 0, BattleStatusKind::NeutralizeForce, 50);
    const auto tracked = spawnTrackedAttack(state, attackSuppressionRequest(), 2);

    advanceUntilAttackContacts(state, tracked.attackId, 1);
    advanceUntilAttackContacts(baseline, baselineAttack.attackId, 1);

    CHECK(state.units.require(1).vitals.mp == baseline.units.require(1).vitals.mp + 50);
    CHECK(state.units.require(2).vitals.mp == baseline.units.require(2).vitals.mp);
    CHECK(state.units.require(1).vitals.hp == 75);
    CHECK(state.units.require(1).shield == 0);
    CHECK(state.units.require(2).shield == 0);
    CHECK_FALSE(hasAttackSuppressionStatus(state, 0, BattleStatusKind::NeutralizeForce));
    CHECK_FALSE(state.castLifecycle.runtime(tracked.castId).contactsSuppressed);

    advanceUntilAttackContacts(state, tracked.attackId, 2);
    advanceUntilAttackContacts(baseline, baselineAttack.attackId, 2);

    CHECK(state.units.require(2).vitals.hp == 75);
    CHECK(state.units.require(2).vitals.mp == baseline.units.require(2).vitals.mp);
    CHECK(state.castLifecycle.runtime(tracked.castId).aggregate.distinctHitUnitIds.size() == 2);
}

TEST_CASE("Delayed siblings stay blinded until their cast settles", "[battle][core][status][suppression][cast]")
{
    auto state = attackSuppressionFrameState();
    addAttackContactShieldRule(state, 9);
    addAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded);
    const auto aimedAt = [&](int target)
    {
        auto request = attackSuppressionRequest();
        request.initial.preferredTargetUnitId = target;
        request.initial.requirePreferredTarget = true;
        request.initial.through = false;
        request.initial.totalFrame = 2;
        request.initial.position = state.units.require(target).motion.position;
        return request;
    };
    std::vector<BattleAttackSpawnRequest> requests;
    for (int target : {1, 2}) requests.push_back(aimedAt(target));
    auto cast = reserveTrackedAttackCast(state, std::move(requests), 2);
    for (int target : {1, 2})
    {
        state.attacks.spawn(std::move(cast.requests[target - 1]), state.castLifecycle);
        runBattleFrame(state);
        CHECK(state.units.require(target).vitals.hp == 100);
        CHECK(state.units.require(target).shield == 0);
        CHECK_FALSE(state.units.require(0).status.has(BattleStatusKind::Blinded));
    }
    runBattleFrame(state);
    const auto& result = state.castLifecycle.runtime(cast.castId);
    CHECK(result.settledFrame);
    CHECK(result.aggregate.distinctHitUnitIds.empty());

    const auto next = spawnTrackedAttack(state, aimedAt(1));
    runBattleFrame(state);
    CHECK_FALSE(state.castLifecycle.runtime(next.castId).contactsSuppressed);
    CHECK(state.units.require(1).vitals.hp == 84);
}

TEST_CASE("BattleFrameRunner_NoContactCancelledCastLeavesSourceSuppressionForNextHit", "[battle][core][status][suppression][cast]")
{
    auto state = attackSuppressionFrameState();
    addAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded);
    const auto cancelled = state.castLifecycle.beginCast({
        .sourceUnitId = 0,
        .magicId = 101,
    });

    state.castLifecycle.cancelPlannedCast(cancelled, state.movement.frame);

    CHECK(hasAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded));
    CHECK_FALSE(state.castLifecycle.runtime(cancelled.provenance.castId).contactsSuppressed);

    auto request = attackSuppressionRequest();
    request.initial.preferredTargetUnitId = 1;
    request.initial.requirePreferredTarget = true;
    request.initial.through = false;
    const auto tracked = spawnTrackedAttack(state, std::move(request));
    runBattleFrame(state);

    CHECK(state.units.require(1).vitals.hp == 100);
    CHECK_FALSE(hasAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded));
    CHECK(state.castLifecycle.runtime(tracked.castId).contactsSuppressed);
}

TEST_CASE("BattleFrameRunner_NeutralizeForceMpRecoveryCapsAtMaxMp", "[battle][core][status]")
{
    auto state = attackSuppressionFrameState();
    state.units.require(1).vitals.mp = 90;
    state.units.require(1).vitals.maxMp = 100;
    addAttackSuppressionStatus(state, 0, BattleStatusKind::NeutralizeForce, 70);
    const auto tracked = spawnTrackedAttack(state, attackSuppressionRequest(), 2);
    advanceUntilAttackContacts(state, tracked.attackId, 1);
    CHECK(state.units.require(1).vitals.mp == 100);
    CHECK_FALSE(hasAttackSuppressionStatus(state, 0, BattleStatusKind::NeutralizeForce));
    CHECK_FALSE(state.castLifecycle.runtime(tracked.castId).contactsSuppressed);
}

TEST_CASE("BattleFrameRunner consumes neutralize-force only when an attack hits after blindness and incoming miss",
          "[battle][core][status][suppression][charge]")
{
    auto state = attackSuppressionFrameState();
    state.units.require(1).vitals.mp = 0;
    state.units.require(1).vitals.maxMp = 1000;
    addAttackSuppressionStatus(
        state, 0, BattleStatusKind::NeutralizeForce, 37, 2);
    addAttackSuppressionStatus(
        state, 0, BattleStatusKind::Blinded, 0, 3);
    addAttackSuppressionStatus(
        state, 1, BattleStatusKind::NextAttackMiss, 0, 1);

    const auto performCast = [&](bool expectCastSuppressed)
    {
        auto request = attackSuppressionRequest();
        request.initial.preferredTargetUnitId = 1;
        request.initial.requirePreferredTarget = true;
        request.initial.through = false;
        request.initial.position = state.units.require(1).motion.position;
        request.initial.velocity = {};
        const auto tracked = spawnTrackedAttack(state, std::move(request), 1);
        advanceUntilAttackContacts(state, tracked.attackId, 1);
        CHECK(state.castLifecycle.runtime(tracked.castId).contactsSuppressed
            == expectCastSuppressed);
    };
    const auto stacks = [&](int unitId, BattleStatusKind kind)
    {
        const auto* status = state.units.require(unitId).status.find(kind);
        return status ? status->stacks : 0;
    };

    for (int remaining : {2, 1, 0})
    {
        performCast(true);
        CHECK(stacks(0, BattleStatusKind::NeutralizeForce) == 2);
        CHECK(stacks(0, BattleStatusKind::Blinded) == remaining);
        CHECK(stacks(1, BattleStatusKind::NextAttackMiss) == 1);
        CHECK(state.units.require(1).shield == 0);
    }

    performCast(false);
    CHECK(stacks(1, BattleStatusKind::NextAttackMiss) == 0);
    CHECK(state.units.require(1).shield == 0);
    CHECK(stacks(0, BattleStatusKind::NeutralizeForce) == 2);
    CHECK(state.units.require(1).vitals.mp == 2);

    performCast(false);
    CHECK(stacks(0, BattleStatusKind::NeutralizeForce) == 1);
    // 每次有效命中回復37點化勁內力，並因失去25%生命上限回復23點內力。
    CHECK(state.units.require(1).vitals.mp == 62);
    CHECK(state.units.require(1).vitals.hp == 75);

    performCast(false);
    CHECK(stacks(0, BattleStatusKind::NeutralizeForce) == 0);
    CHECK(state.units.require(1).vitals.mp == 122);
    CHECK(state.units.require(1).vitals.hp == 50);
}

TEST_CASE("BattleFrameRunner_SourceSuppressionPropagatesThroughBounceDescendants", "[battle][core][status][suppression][bounce]")
{
    auto state = attackSuppressionFrameState();
    addAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded);
    auto request = attackSuppressionRequest();
    request.initial.preferredTargetUnitId = 1;
    request.initial.requirePreferredTarget = true;
    request.initial.through = false;
    request.initial.remainingBounces = 1;
    request.initial.bounceRange = 120;
    const auto source = spawnTrackedAttack(state, std::move(request));

    advanceUntilAttackContacts(state, source.attackId, 1);
    const auto bounce = std::ranges::find_if(
        state.attacks.active,
        [&source](const BattleAttackInstance& attack)
        {
            return attack.provenance.parentAttackId
                == battleAttackIdFromRuntimeId(source.attackId);
        });
    REQUIRE(bounce != state.attacks.active.end());
    const int bounceAttackId = bounce->id;
    CHECK(state.castLifecycle.runtime(source.castId).contactsSuppressed);

    advanceUntilAttackContacts(state, bounceAttackId, 1);

    CHECK(state.units.require(1).vitals.hp == 100);
    CHECK(state.units.require(2).vitals.hp == 100);
    CHECK_FALSE(hasAttackSuppressionStatus(state, 0, BattleStatusKind::Blinded));
}
