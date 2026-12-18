#include "BattleCoreTestHelpers.h"

using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{
BattleRuntimeState reflectionBattle(int power, int defenderHp)
{
    auto state = projectileBattle(power, defenderHp);
    addTypedAttributeModifier(state, 1, BattleAttribute::ProjectileReflectChance, AttributeOperation::FlatAdd, 100);
    return state;
}

struct ReflectionDamage
{
    int incoming;
    int returned;
};

ReflectionDamage exchangeHits(BattleRuntimeState& state)
{
    const auto incoming = damageLogsFor(runBattleFrame(state), 1);
    const auto returned = damageLogsFor(runBattleFrame(state), 0);
    REQUIRE(incoming.size() == 1);
    REQUIRE(returned.size() == 1);
    CHECK(incoming.front().sourceUnitId == 0);
    CHECK(returned.front().sourceUnitId == 1);
    return {incoming.front().amount, returned.front().amount};
}
}

TEST_CASE("內勁高手 and equipment use the same final reflection odds and draw count",
    "[battle][core][projectile_reflection][gambler]")
{
    const auto run = [](int comboPct, int equipmentPct, bool saveUsed)
    {
        auto state = projectileBattle(40, 100);
        state.random = BattleRuntimeRandom(1);
        state.units.require(1).damage.lethalRecovery = BattleLethalRecovery{100, 1, 120, saveUsed};
        const auto addReflection = [&](EffectSourceKind source, int amount)
        {
            if (amount == 0) return;
            addTypedAttributeModifier(state, 1, BattleAttribute::ProjectileReflectChance,
                AttributeOperation::FlatAdd, amount);
            state.effectCommands.attributeModifiers.back().binding = {
                .kind = source, .sourceId = 35, .ownerUnitId = 1, .sourceTeam = 1,
            };
        };
        addReflection(EffectSourceKind::Combo, comboPct);
        addReflection(EffectSourceKind::Equipment, equipmentPct);
        runBattleFrame(state);
        return std::pair{state.pending.attacks.size(), state.random.rawDrawCount()};
    };
    const auto combo = run(30, 0, false);
    CHECK(combo.first == 1);
    CHECK(run(0, 30, false) == combo);
    CHECK(run(15, 15, false) == combo);
    CHECK(run(30, 0, true) == combo);
}

TEST_CASE("BattleFrameRunner_ProjectileReflectionCreatesOwnedReturnAfterNormalDamage",
          "[battle][core][runtime][projectile_reflection]")
{
    auto state = reflectionBattle(40, 100);
    addTypedAttributeModifier(
        state,
        0,
        BattleAttribute::ProjectileReflectChance,
        AttributeOperation::FlatAdd,
        100);
    const auto incomingAttackId = state.attacks.active.front().provenance.attackId;
    const auto incomingCast = state.attacks.active.front().provenance.cast;
    const int reflectorHpBefore = state.units.require(1).vitals.hp;
    const int originalAttackerHpBefore = state.units.require(0).vitals.hp;

    const auto incomingFrame = runBattleFrame(state);

    CHECK(state.units.require(1).vitals.hp < reflectorHpBefore);
    CHECK(damageLogAmountsFor(incomingFrame, 1).size() == 1);
    CHECK_FALSE(state.result.ended);
    const auto& incoming = requireById(state.attacks.active, 10);
    REQUIRE(incoming.finishReason);
    CHECK(*incoming.finishReason == AttackFinishReason::ReflectedAtHit);
    REQUIRE(state.pending.attacks.size() == 1);
    const auto& queuedReturn = state.pending.attacks.front();
    CHECK(queuedReturn.initial.attackSourceUnitId == 1);
    CHECK(queuedReturn.initial.preferredTargetUnitId == 0);
    CHECK(queuedReturn.initial.position.x == Catch::Approx(105.0f));
    CHECK(queuedReturn.initial.position.y == Catch::Approx(100.0f));
    CHECK(queuedReturn.initial.velocity.x < 0.0f);
    CHECK(queuedReturn.initial.totalFrame == 30);
    CHECK(queuedReturn.initial.reflectionLineage
        == BattleAttackReflectionLineageKind::ReflectedReturn);
    REQUIRE(queuedReturn.initial.potencySnapshot);
    CHECK(*queuedReturn.initial.potencySnapshot == BattleAttackPotencySnapshot{ 30, 480 });
    CHECK(queuedReturn.initialFrame == 0);
    CHECK(queuedReturn.provenance.cast.rootCastId == incomingCast.rootCastId);
    REQUIRE(queuedReturn.provenance.cast.parentCastId);
    CHECK(*queuedReturn.provenance.cast.parentCastId == incomingCast.castId);
    CHECK(queuedReturn.provenance.cast.sourceUnitId == 1);
    CHECK(queuedReturn.provenance.cast.magicId == -1);
    CHECK(queuedReturn.provenance.cast.origin == CastOriginKind::Reflection);
    CHECK(queuedReturn.provenance.cast.propagation
        == CastPropagationPolicy::SourceHitRulesOnly);
    CHECK(queuedReturn.provenance.origin == BattleAttackOriginKind::Reflection);
    REQUIRE(queuedReturn.provenance.parentAttackId);
    CHECK(*queuedReturn.provenance.parentAttackId == incomingAttackId);
    CHECK_FALSE(queuedReturn.provenance.rootAttack);
    CHECK_FALSE(queuedReturn.provenance.mainProjectile);
    const auto reflectionCastId = queuedReturn.provenance.cast.castId;

    const auto returnFrame = runBattleFrame(state);

    CHECK(state.units.require(0).vitals.hp < originalAttackerHpBefore);
    const auto reflectedDamageLogs = damageLogsFor(returnFrame, 0);
    REQUIRE(reflectedDamageLogs.size() == 1);
    CHECK(BattleLogTest::textOf(reflectedDamageLogs.front()) == "彈道回擊");
    CHECK(state.pending.attacks.empty());
    const auto reflected = std::ranges::find_if(
        state.attacks.active,
        [](const BattleAttackInstance& attack)
        {
            return attack.state.reflectionLineage
                == BattleAttackReflectionLineageKind::ReflectedReturn;
        });
    REQUIRE(reflected != state.attacks.active.end());
    CHECK(reflected->id != 10);
    CHECK(reflected->frame == 15);
    CHECK(reflected->state.attackSourceUnitId == 1);
    CHECK(reflected->state.preferredTargetUnitId == 0);
    CHECK(reflected->hitUnitIds == std::vector<int>{ 0 });
    REQUIRE(reflected->provenance.parentAttackId);
    CHECK(*reflected->provenance.parentAttackId == incomingAttackId);
    CHECK(reflected->provenance.origin == BattleAttackOriginKind::Reflection);
    CHECK_FALSE(reflected->provenance.mainProjectile);

    for (int frameIndex = 0; frameIndex < 15; ++frameIndex)
    {
        runBattleFrame(state);
    }
    CHECK_FALSE(state.castLifecycle.containsCast(reflectionCastId));
    CHECK_FALSE(state.castLifecycle.containsCast(incomingCast.castId));
    CHECK_FALSE(state.effectIntegration.casts.contains(incomingCast.castId));
}

TEST_CASE("Both legs of a reflected shot check their target's defenses independently",
          "[battle][core][runtime][projectile_reflection]")
{
    auto state = reflectionBattle(70, 100);
    for (int target : {1, 0})
    {
        auto& unit = state.units.require(target);
        unit.damage.dualWieldBlocksRemaining = 1;
        const int hp = unit.vitals.hp;
        const auto frame = runBattleFrame(state);
        CHECK(unit.vitals.hp == hp);
        CHECK(unit.damage.dualWieldBlocksRemaining == 0);
        CHECK(damageLogsFor(frame, target).empty());
        if (target == 1) REQUIRE(state.pending.attacks.size() == 1);
    }
}

TEST_CASE("Critical hits and defense penetration belong to the fighter firing each leg",
          "[battle][core][runtime][projectile_reflection][ownership]")
{
    const auto damage = [](int owner, bool critical)
    {
        auto state = reflectionBattle(20, 100);
        if (critical)
        {
            addTypedAttributeModifier(state, owner, BattleAttribute::CriticalChance, AttributeOperation::FlatAdd, 100);
            addTypedAttributeModifier(state, owner, BattleAttribute::CriticalDamage, AttributeOperation::FlatAdd, 150);
        }
        else
        {
            for (auto& unit : state.units.all()) unit.stats.defence = 1000;
            addTestIgnoreDefenseRule(state, owner, 100);
        }
        return exchangeHits(state);
    };
    for (bool critical : {true, false})
    {
        CAPTURE(critical);
        const auto attacker = damage(0, critical);
        const auto reflector = damage(1, critical);
        CHECK(attacker.incoming > reflector.incoming);
        CHECK(reflector.returned > attacker.returned);
    }
}

TEST_CASE("BattleFrameRunner_ReflectedReturnUsesTheLiveActPropertyMatchup",
          "[battle][core][runtime][projectile_reflection][ownership]")
{
    const auto reflectedDamage = [](
        int copiedIncomingProperty,
        int reflectorLiveProperty,
        int originalAttackerLiveProperty)
    {
        auto state = reflectionBattle(40, 100);
        auto& incoming = state.attacks.active.front();
        incoming.state.skillMagicType = 2;
        incoming.state.skillAttackerActProperty = copiedIncomingProperty;
        state.units.require(1).actPropertiesByMagicType[2] = reflectorLiveProperty;
        state.units.require(0).actPropertiesByMagicType[2] =
            originalAttackerLiveProperty;

        return exchangeHits(state).returned;
    };

    const int copiedStrongButReflectorWeak = reflectedDamage(60, -60, 0);
    const int copiedWeakButReflectorStrong = reflectedDamage(-60, 60, 0);
    CHECK(copiedWeakButReflectorStrong > copiedStrongButReflectorWeak);

    const int copiedIncomingWeak = reflectedDamage(-60, 15, -10);
    const int copiedIncomingStrong = reflectedDamage(60, 15, -10);
    CHECK(copiedIncomingWeak == copiedIncomingStrong);

    const int defenderLiveStrong = reflectedDamage(0, 0, 60);
    const int defenderLiveWeak = reflectedDamage(0, 0, -60);
    CHECK(defenderLiveWeak > defenderLiveStrong);
}

TEST_CASE("A reflected hit applies the reflector's attack speed debuff to the original attacker",
          "[battle][core][runtime][projectile_reflection][ownership]")
{
    for (int owner : {0, 1})
    {
        auto state = reflectionBattle(20, 100);
        const ModifyAttributeAction slow{
            .attribute = BattleAttribute::AttackSpeed, .amount = {.flat = -35},
            .operation = AttributeOperation::PercentagePointAdd, .durationFrames = 120,
            .stack = EffectStackPolicy::KeepStrongest, .stackScope = EffectStackScope::SharedSourceAttribute,
        };
        state.effectRules.append({EffectSourceKind::Combo, 9, owner, owner}, EffectRule{
            .id = {91}, .event = EffectEvent::DamageResolved, .selector = {.kind = EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AcceptedHit,
                EffectCheck::AttackDamage},
            .actions = {slow},
        });
        exchangeHits(state);
        const auto speedDelta = [&](int unit) {
            return BattleEffectCommandSystem::queryAttribute(state, {.unitId = unit,
                .attribute = BattleAttribute::AttackSpeed, .frame = state.movement.frame});
        };
        CHECK(speedDelta(owner) == 0);
        CHECK(speedDelta(1 - owner) == -35);
    }
}

TEST_CASE("BattleFrameRunner_ReflectedReturnUsesReflectorExecuteRule",
          "[battle][core][runtime][projectile_reflection][ownership]")
{
    const auto originalAttackerSurvives = [](int executeOwnerUnitId)
    {
        auto state = reflectionBattle(10, 100);
        state.units.require(0).vitals.hp = 40;
        addTestExecuteRule(state, executeOwnerUnitId, 50);

        exchangeHits(state);
        return state.units.require(0).alive;
    };

    CHECK(originalAttackerSurvives(0));
    CHECK_FALSE(originalAttackerSurvives(1));
}

TEST_CASE("BattleFrameRunner_ReflectionChildRejectsAttackSpawnedObserversButKeepsHitObservers",
          "[battle][core][runtime][projectile_reflection][propagation]")
{
    auto state = reflectionBattle(20, 100);
    const EffectSourceBinding binding{EffectSourceKind::Combo, 9170, 1, 1};
    const auto observe = [&](EffectEvent event, int amount, EffectRuleId id) {
        return EffectRule{.id = id, .event = event, .observation = EffectObservationScope::OwnerTeamEventSource,
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = {.flat = amount}, .kind = ResourceChangeKind::Grant}}};
    };
    auto spawn = observe(EffectEvent::AttackSpawned, 11, {1});
    ModifyAttackAction expansion;
    expansion.pattern.kind = AttackPatternKind::Fan;
    expansion.pattern.projectileCount = 3;
    expansion.pattern.spreadDegrees = 30;
    spawn.actions.push_back(expansion);
    state.effectRules.append(binding, spawn);
    state.effectRules.append(binding, observe(EffectEvent::HitBeforeDamage, 7, {2}));
    exchangeHits(state);
    CHECK(state.effectRules.activationCount(binding, {1}) == 0);
    CHECK(state.effectRules.activationCount(binding, {2}) == 1);
    CHECK(state.units.require(1).shield == 7);
    CHECK(std::ranges::count_if(
        state.attacks.active,
        [](const BattleAttackInstance& attack)
        {
            return attack.state.reflectionLineage
                == BattleAttackReflectionLineageKind::ReflectedReturn;
        }) == 1);
}

TEST_CASE("BattleFrameRunner_ReflectedReturnUsesItsOwnFlightFramesForDecay",
          "[battle][core][runtime][projectile_reflection][flight]")
{
    const auto returnedHit = [](Pointf originalAttackerPosition)
    {
        auto state = reflectionBattle(40, 100);
        state.attacks.hitRadius = 72.0;
        state.units.setPosition(0, originalAttackerPosition, state.gridTransform);
        auto& originalAttacker = state.units.require(0);
        KysChess::Battle::Test::seedStatusClock(originalAttacker.status, BattleStatusKind::Stun, 60);

        runBattleFrame(state);
        REQUIRE(state.pending.attacks.size() == 1);
        CHECK(state.pending.attacks.front().initialFrame == 0);
        CHECK(state.pending.attacks.front().initial.totalFrame == 30);

        for (int elapsedFrames = 1; elapsedFrames <= 30; ++elapsedFrames)
        {
            const auto returnFrame = runBattleFrame(state);
            const auto damage = damageLogsFor(returnFrame, 0);
            if (!damage.empty())
            {
                REQUIRE(damage.size() == 1);
                CHECK(damage.front().sourceUnitId == 1);
                return std::array{ damage.front().amount, elapsedFrames };
            }
        }
        FAIL("回程彈道未在生命週期內命中原始攻擊者");
        return std::array<int, 2>{};
    };

    const auto nearReturn = returnedHit({ 180, 100, 0 });
    const auto farReturn = returnedHit({ 300, 100, 0 });

    CHECK(farReturn[1] > nearReturn[1]);
    CHECK(farReturn[0] < nearReturn[0]);
}

TEST_CASE("BattleFrameRunner_ReflectedReturnRequiresPositiveHpDamageForGusuMurongDebuff",
          "[battle][core][runtime][projectile_reflection][effect]")
{
    auto state = reflectionBattle(40, 100);
    const auto murong = addHitOutgoingDamageDebuffRule(state, 1);
    runBattleFrame(state);
    REQUIRE(state.pending.attacks.size() == 1);

    SECTION("閃避")
    {
        addTypedAttributeModifier(
            state,
            0,
            BattleAttribute::DodgeChance,
            AttributeOperation::FlatAdd,
            100);
    }

    SECTION("格擋")
    {
        addTypedAttributeModifier(
            state,
            0,
            BattleAttribute::BlockChance,
            AttributeOperation::FlatAdd,
            100);
    }

    SECTION("護盾完全吸收")
    {
        state.units.require(0).shield = 1000;
    }

    const int hpBeforeReturn = state.units.require(0).vitals.hp;
    const auto returnFrame = runBattleFrame(state);

    CHECK(state.units.require(0).vitals.hp == hpBeforeReturn);
    CHECK(damageLogAmountsFor(returnFrame, 0).empty());
    CHECK(state.effectRules.activationCount(murong.binding, murong.ruleId) == 0);
    CHECK_FALSE(hasHitOutgoingDamageDebuff(state, 1, 0));
}

TEST_CASE("BattleFrameRunner_ReflectedReturnPreservesBounceBudgetWithoutRereflection",
          "[battle][core][runtime][projectile_reflection][bounce]")
{
    auto state = reflectionBattle(25, 100);
    auto teammate = runtimeUnitSnapshot(2, 0, 100, { 150, 100, 0 });
    state.units.append({std::move(teammate)});
    auto& incoming = state.attacks.active.front();
    incoming.state.bounces.bonus = 1;
    incoming.state.bounceRange = 120;
    incoming.state.bounceChancePct = 100;
    incoming.state.bounceRollPct = 0;
    addTypedAttributeModifier(
        state,
        0,
        BattleAttribute::ProjectileReflectChance,
        AttributeOperation::FlatAdd,
        100);
    addTypedAttributeModifier(
        state,
        2,
        BattleAttribute::ProjectileReflectChance,
        AttributeOperation::FlatAdd,
        100);
    const auto murong = addHitOutgoingDamageDebuffRule(state, 1);

    runBattleFrame(state);

    CHECK(state.attacks.active.size() == 1);
    CHECK(state.attacks.active.front().state.bounces == BattleAttackBounceCounts{ 0, 1 });
    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks.front().initial.bounces == BattleAttackBounceCounts{ 0, 1 });
    CHECK(state.pending.attacks.front().initial.reflectionLineage
        == BattleAttackReflectionLineageKind::ReflectedReturn);

    runBattleFrame(state);

    const auto reflectedBounce = std::ranges::find_if(
        state.attacks.active,
        [](const BattleAttackInstance& attack)
        {
            return attack.provenance.origin == BattleAttackOriginKind::Bounce
                && attack.state.reflectionLineage
                    == BattleAttackReflectionLineageKind::ReflectedReturn;
        });
    REQUIRE(reflectedBounce != state.attacks.active.end());
    CHECK(reflectedBounce->state.attackSourceUnitId == 1);
    CHECK(reflectedBounce->state.preferredTargetUnitId == 2);
    CHECK(reflectedBounce->state.bounces == BattleAttackBounceCounts{});
    CHECK(reflectedBounce->hitUnitIds == std::vector<int>{ 0 });
    CHECK(state.pending.attacks.empty());

    for (int age = 1; age < BattleChainTravelFrames; ++age)
        CHECK(damageLogsFor(runBattleFrame(state), 2).empty());
    const auto bounceFrame = runBattleFrame(state);

    const auto bounceDamageLogs = damageLogsFor(bounceFrame, 2);
    REQUIRE(bounceDamageLogs.size() == 1);
    CHECK(BattleLogTest::textOf(bounceDamageLogs.front())
        == "彈道回擊、連鎖彈");
    CHECK(state.pending.attacks.empty());
    CHECK(state.effectRules.activationCount(murong.binding, murong.ruleId) == 2);
    CHECK(hasHitOutgoingDamageDebuff(state, 1, 0));
    CHECK(hasHitOutgoingDamageDebuff(state, 1, 2));
}

TEST_CASE("BattleFrameRunner_LethalContactPreservesDeadReflectorReturnAndHitRules",
          "[battle][core][runtime][projectile_reflection][ownership]")
{
    auto state = reflectionBattle(40, 20);
    state.units.require(0).stats.defence = 1000;

    const auto debuff = addHitOutgoingDamageDebuffRule(state, 1);
    const EffectSourceBinding incomingMagicBinding{EffectSourceKind::Magic, 101, 0, 0};
    state.effectRules.append(incomingMagicBinding, EffectRule{
        .id = {903}, .event = EffectEvent::HitBeforeDamage, .observation = EffectObservationScope::EventTarget,
        .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
            .amount = {.flat = 9}, .kind = ResourceChangeKind::Grant}},
    });

    const auto incomingFrame = runBattleFrame(state);

    CHECK_FALSE(state.units.require(1).alive);
    CHECK(damageLogAmountsFor(incomingFrame, 1).size() == 1);
    CHECK_FALSE(state.result.ended);
    REQUIRE(state.pending.attacks.size() == 1);
    CHECK(state.pending.attacks.front().initial.attackSourceUnitId == 1);

    const int attackerHpBeforeReturn = state.units.require(0).vitals.hp;
    const auto returnFrame = runBattleFrame(state);

    CHECK(state.units.require(0).vitals.hp < attackerHpBeforeReturn);
    CHECK(damageLogAmountsFor(returnFrame, 0).size() == 1);
    CHECK(state.units.require(0).shield == 0);
    CHECK(state.effectRules.activationCount(incomingMagicBinding, {903}) == 0);
    CHECK(state.effectRules.activationCount(debuff.binding, debuff.ruleId) == 1);
    CHECK(hasHitOutgoingDamageDebuff(state, 1, 0));
}
