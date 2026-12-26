#include "EffectCommandTestHelpers.h"
#include "battle/BattleEffectEventBridge.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleDamageSystem.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattleRuntimeState.h"
#include "BattleCoreTestHelpers.h"
#include "ChessGameplayEffect.h"

#include <yaml-cpp/yaml.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <ranges>
#include <set>
#include <utility>
#include <variant>
#include <vector>

using namespace KysChess;
using namespace KysChess::Battle;

namespace
{

BattleRuntimeUnitRecord runtimeUnit(
    int id,
    int team,
    int hp,
    int maxHp,
    int mp = 100,
    int maxMp = 100)
{
    BattleRuntimeUnitRecord record;
    record.id = id;
    record.team = team;
    record.alive = hp > 0;
    record.vitals = { hp, maxHp, mp, maxMp };
    record.stats = { 120 + id, 40 + id, 30 + id };
    record.motion.position = Pointf{ static_cast<float>(id * 10), 0.0f };
    record.star = id;
    return record;
}

BattleRuntimeState runtimeWithTwoUnits()
{
    BattleRuntimeState runtime;
    runtime.gridTransform.tileWidth = 32.0;
    // Runtime snapshots must not inherit append order as selector order.
    runtime.units.append(runtimeUnit(2, 1, 90, 100));
    runtime.units.append(runtimeUnit(1, 0, 100, 100));
    return runtime;
}

EffectSourceBinding binding(EffectSourceKind kind, int sourceId, int ownerUnitId, int sourceTeam)
{
    return {
        .kind = kind,
        .sourceId = sourceId,
        .ownerUnitId = ownerUnitId,
        .sourceTeam = sourceTeam,
    };
}

template<class Action>
EffectAction action(Action value)
{
    return { std::move(value) };
}

EffectRule resourceRule(
    std::uint64_t id,
    EffectEvent event,
    int amount,
    EffectNumberBase base = EffectNumberBase::Constant)
{
    ChangeResourceAction resource;
    resource.resource = BattleResource::Shield;
    resource.kind = ResourceChangeKind::Grant;
    resource.amount.base = base;
    resource.amount.flat = amount;
    if (base != EffectNumberBase::Constant)
    {
        resource.amount.percent = 100;
    }

    EffectRule rule;
    rule.id = EffectRuleId{ id };
    rule.event = event;
    rule.selector.kind = event == EffectEvent::DamageResolved
        ? EffectSelectorKind::HitTarget
        : EffectSelectorKind::Self;
    rule.actions.push_back(action(std::move(resource)));
    return rule;
}

BattleAttackProvenance attackProvenance(const BattleCastProvenance& cast)
{
    return {
        .cast = cast,
        .propagation = cast.propagation,
        .origin = BattleAttackOriginKind::Initial,
        .attackId = BattleAttackId(91),
        .attackOrdinal = 0,
        .rootAttack = true,
        .mainHit = true,
    };
}

BattleCastProvenance ultimateCast(std::uint64_t id, int magicId = 43)
{
    return {
        .rootCastId = BattleCastId(id),
        .castId = BattleCastId(id),
        .sourceUnitId = 1,
        .magicId = magicId,
        .ultimate = true,
        .origin = CastOriginKind::Ultimate,
        .propagation = CastPropagationPolicy::SourceRules,
    };
}

EffectRule trueQiApplicationRule(std::uint64_t id, int layers, int limit)
{
    ApplyStatusAction status;
    status.status = BattleStatusKind::TrueQi;
    status.stacks = layers;
    status.stack = EffectStackPolicy::AddStack;
    status.stackLimit = limit;
    status.behavior = Test::trueQiStatusBehavior(9);
    EffectRule rule;
    rule.id = EffectRuleId{ id };
    rule.event = EffectEvent::HitBeforeDamage;
    rule.selector.kind = EffectSelectorKind::HitTarget;
    rule.actions.push_back(action(std::move(status)));
    return rule;
}

std::vector<int> resourceAmounts(const EffectCommands& result)
{
    std::vector<int> amounts;
    for (const auto& command : result)
    {
        if (const auto* resource = std::get_if<ChangeResourceEffectCommand>(&command.value))
        {
            amounts.push_back(resource->resolvedAmount());
        }
    }
    std::ranges::sort(amounts);
    return amounts;
}

EffectRule afflictedShieldRule()
{
    return Test::namedRules("[{類型: 命中負面敵人護盾, 生命百分比: 5, 護盾上限百分比: 20}]").front();
}

EffectCommands dispatchHit(BattleRuntimeState& state, const BattleCastProvenance& cast, int target = 2)
{
    return dispatchEffects(state, {.frame = 1, .ownerUnitId = cast.sourceUnitId}, EffectEvent::HitBeforeDamage,
        AttackEventData{.provenance = attackProvenance(cast), .targetUnitId = target,
            .originalTargetUnitId = target, .damageKind = BattleDamageKind::Skill});
}

}  // namespace

TEST_CASE("Every fourth hit doubles damage and blocks healing without slowing the victim",
          "[battle][effect][bridge][equipment]")
{
    auto state = runtimeWithTwoUnits();
    const auto rule = Test::namedRules(
        "[{類型: 每數次命中倍傷, 命中次數: 4, 傷害百分比: 200, 禁療幀數: 100}]").front();
    state.effectRules.append(binding(EffectSourceKind::Equipment, 777, 1, 0), rule);
    auto& victim = state.units.require(2);
    for (int hit = 1; hit <= 8; ++hit)
    {
        CAPTURE(hit);
        const auto commands = dispatchHit(state, ultimateCast(hit));
        if (hit % 4)
        {
            CHECK(commands.empty());
            continue;
        }
        REQUIRE(commands.size() == 2);
        const auto& damage = std::get<ModifyDamageEffectCommand>(commands.front().value);
        CHECK(damage.operation == DamageModifierOperation::Multiply);
        CHECK(damage.amount == 200);
        Test::applyEffects(state, std::span(commands).subspan(1));
        CHECK(victim.status.remainingFrames(BattleStatusKind::HealingBlocked) == 100);
        CHECK(BattleStatusSystem::persistentModifiers(victim.status).speedPctDelta == 0);
        for (int i = 0; i < 99; ++i) BattleStatusSystem::tick(state.units);
        CHECK(restoreBattleHp(state, victim, 1) == 0);
        BattleStatusSystem::tick(state.units);
        CHECK(restoreBattleHp(state, victim, 1) == 1);
    }
}

TEST_CASE("Afflicted hit shields accept harmful statuses applied by other allies",
          "[battle][effect][bridge][afflicted-shield]")
{
    const auto status = GENERATE(BattleStatusKind::Poison, BattleStatusKind::Bleed,
        BattleStatusKind::Stun, BattleStatusKind::MpBlocked, BattleStatusKind::ColdPoison,
        BattleStatusKind::WitheredBone);
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {1000, 1000, 100, 100};
    runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, 1, 0), afflictedShieldRule());
    const auto owner = makeEffectUnitSnapshot(runtime, runtime.units.require(1));
    KysChess::Battle::Test::seedStatusClock(runtime.units.require(2).status, status, 60, 60, 9);
    auto enemy = makeEffectUnitSnapshot(runtime, runtime.units.require(2));
    const auto result = dispatchEffects(runtime,
        {.frame = 1, .eventOrdinal = 1, .ownerUnitId = 1}, EffectEvent::DamageResolved,
        DamageEventData{
            .origin = attackProvenance(ultimateCast(1)),
            .attackerBefore = owner,
            .defenderBefore = enemy,
            .finalHpDamage = enemy.hp,
            .damageKind = BattleDamageKind::Skill,
            .killed = true});
    REQUIRE(result.size() == 1);
    CHECK(result.front().metadata.targetUnitId == 1);
    KysChess::Battle::Test::applyEffects(runtime, result);
    CHECK(runtime.units.require(1).shield == 50);
    CHECK(runtime.units.require(1).vitals.hp == 1000);
    CHECK(runtime.units.require(2).shield == 0);
}

TEST_CASE("Afflicted hit shields trigger once per cast and replenish their own capped pool",
          "[battle][effect][bridge][afflicted-shield]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {1000, 1000, 100, 100};
    runtime.units.require(1).shield = 300;
    runtime.units.append(runtimeUnit(3, 1, 100, 100));
    runtime.units.append(runtimeUnit(4, 0, 1000, 1000));
    KysChess::Battle::Test::seedStatusClock(runtime.units.require(2).status, BattleStatusKind::MpBlocked, 60);
    KysChess::Battle::Test::seedStatusClock(runtime.units.require(3).status, BattleStatusKind::Stun, 60);
    const auto rule = afflictedShieldRule();
    for (const int id : {1, 4})
        runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, id, 0), rule);
    const auto hit = [&](std::uint64_t castId, int targetId = 2, int attackerId = 1)
    {
        auto cast = ultimateCast(castId);
        cast.sourceUnitId = attackerId;
        const auto enemy = makeEffectUnitSnapshot(runtime, runtime.units.require(targetId));
        const auto result = dispatchEffects(runtime,
            {.frame = 1, .eventOrdinal = castId, .ownerUnitId = attackerId}, EffectEvent::DamageResolved,
            DamageEventData{
                .origin = attackProvenance(cast),
                .attackerBefore = makeEffectUnitSnapshot(runtime, runtime.units.require(attackerId)),
                .defenderBefore = enemy,
                .damageKind = BattleDamageKind::Physical});
        KysChess::Battle::Test::applyEffects(runtime, result);
        return result;
    };
    CHECK(hit(1).size() == 1);
    CHECK(runtime.units.require(1).shield == 350);
    CHECK(hit(1).empty());
    CHECK(hit(1, 3).empty());
    CHECK(runtime.units.require(1).shield == 350);
    CHECK(hit(2, 2, 4).size() == 1);
    CHECK(runtime.units.require(4).shield == 50);
    for (const auto castId : {3, 4, 5, 6}) hit(castId);
    CHECK(runtime.units.require(1).shield == 500);

    const auto defense = BattleDamageSystem::apply(runtime, { -1, 1, 70 });
    CHECK(defense.shieldAbsorbed == 70);
    CHECK(runtime.units.require(1).shield == 430);
    hit(7);
    CHECK(runtime.units.require(1).shield == 480);
    hit(8);
    CHECK(runtime.units.require(1).shield == 500);

    auto removal = hit(9);
    REQUIRE(removal.size() == 1);
    auto& remove = std::get<ChangeResourceEffectCommand>(removal.front().value);
    remove.kind = ResourceChangeKind::Remove;
    remove.amount = 1000;
    remove.sourceShieldMaxHpPct.reset();
    KysChess::Battle::Test::applyEffects(runtime, removal);
    CHECK(runtime.units.require(1).shield == 0);
    hit(10);
    CHECK(runtime.units.require(1).shield == 50);
    CHECK(runtime.units.require(4).shield == 50);
    dispatchEffects(runtime, {.frame = 2, .eventOrdinal = 11, .ownerUnitId = 1},
        EffectEvent::CastSettled, CastAggregateEventData{.provenance = ultimateCast(10)});
    CHECK(hit(10).size() == 1);
}

TEST_CASE("Afflicted hit shields ignore clean targets, friendly hits, blocked hits and periodic damage",
          "[battle][effect][bridge][afflicted-shield]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {1000, 1000, 100, 100};
    KysChess::Battle::Test::seedStatusClock(runtime.units.require(2).status, BattleStatusKind::MpBlocked, 60);
    runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, 1, 0), afflictedShieldRule());
    const auto owner = makeEffectUnitSnapshot(runtime, runtime.units.require(1));
    const auto enemy = makeEffectUnitSnapshot(runtime, runtime.units.require(2));
    DamageEventData damage{
        .origin = attackProvenance(ultimateCast(1)),
        .attackerBefore = owner,
        .defenderBefore = enemy,
        .finalHpDamage = 10,
        .damageKind = BattleDamageKind::Skill};
    const auto dispatch = [&](const auto& payload)
    {
        return dispatchEffects(runtime, {.frame = 1, .eventOrdinal = 1, .ownerUnitId = 1},
            EffectEvent::DamageResolved, payload);
    };
    auto clean = damage;
    clean.defenderBefore.hasNegativeStatus = false;
    CHECK(dispatch(clean).empty());
    auto blocked = damage;
    blocked.blocked = true;
    CHECK(dispatch(blocked).empty());
    auto friendly = damage;
    friendly.defenderBefore.team = 0;
    CHECK(dispatch(friendly).empty());
    auto received = damage;
    received.attackerBefore = enemy;
    received.defenderBefore = owner;
    CHECK(dispatch(received).empty());
    for (const auto kind : {BattleDamageKind::Poison, BattleDamageKind::Bleed, BattleDamageKind::Effect})
    {
        auto periodic = damage;
        periodic.origin = std::monostate{};
        periodic.damageKind = kind;
        CHECK(dispatch(periodic).empty());
    }
    // 同次出招先碰到不合資格的目標，不會消耗稍後有效命中的觸發。
    const auto qualifying = dispatch(damage);
    REQUIRE(qualifying.size() == 1);
    KysChess::Battle::Test::applyEffects(runtime, qualifying);
    CHECK(runtime.units.require(1).shield == 50);
}

TEST_CASE("Status damage follows its producer before the next configured rule", "[battle][effect][bridge][ordering]")
{
    auto state = runtimeWithTwoUnits();
    const auto source = binding(EffectSourceKind::Magic, 43, 1, 0);
    state.effectRules.append(source, resourceRule(10, EffectEvent::HitBeforeDamage, 11));
    state.effectRules.append(source, resourceRule(20, EffectEvent::HitBeforeDamage, 33));
    state.units.require(1).status.statuses.push_back(Test::boundStatusBehaviorContribution(
        BattleStatusKind::TrueQi, Test::trueQiStatusBehavior(22), 1, 43));

    const auto commands = dispatchHit(state, ultimateCast(1));
    REQUIRE(commands.size() == 3);
    CHECK(std::get<ChangeResourceEffectCommand>(commands[0].value).resolvedAmount() == 11);
    CHECK(std::get<DealDamageEffectCommand>(commands[1].value).amount == 22);
    CHECK(std::get<ChangeResourceEffectCommand>(commands[2].value).resolvedAmount() == 33);
}

TEST_CASE("BattleEffectEventBridge preserves hit positions during status liveness reduction",
          "[battle][effect][bridge][status][liveness][area]")
{
    auto runtime = runtimeWithTwoUnits();
    const auto source = binding(EffectSourceKind::Magic, 43, 1, 0);
    const auto application = trueQiApplicationRule(10, 1, 1);
    EffectCommand status;
    status.metadata.binding = source;
    status.metadata.ruleId = application.id;
    status.metadata.targetUnitId = 1;
    status.value = std::get<ApplyStatusAction>(application.actions.front());
    CoreDetail::reduceEffectCommand(runtime, KysChess::Battle::Test::commandFixture(status, { .frame = 0 }));

    CreateAreaAction area;
    runtime.units.require(1).star = 3;
    area.radiusUnits = {.base = EffectNumberBase::SourceStar, .flat = 2, .percent = 300};
    area.anchor = AreaAnchor::HitPosition;
    area.durationFrames = {.base = EffectNumberBase::SourceStar, .flat = 40, .percent = 2000};
    area.sourceDeath = AreaSourceDeathPolicy::PersistUntilExpiry;
    area.merge = AreaMergePolicy::RefreshSameSource;
    AreaModifier modifier;
    modifier.kind = AreaModifierKind::Attribute;
    modifier.relation = EffectTeamFilter::Enemy;
    modifier.attribute = BattleAttribute::Speed;
    modifier.amount.flat = -25;
    modifier.overlap = AreaOverlapPolicy::KeepStrongest;
    area.modifiers.push_back(modifier);
    EffectRule rule;
    rule.id = EffectRuleId{ 20 };
    rule.event = EffectEvent::HitBeforeDamage;
    rule.selector.kind = EffectSelectorKind::HitTarget;
    rule.actions.push_back(action(area));
    runtime.effectRules.append(source, rule);

    const Pointf contactPosition{ 120.0f, 240.0f };
    const auto provenance = attackProvenance(ultimateCast(1, 43));
    const auto result = dispatchEffects(
        runtime,
        { .frame = 7, .eventOrdinal = 1, .ownerUnitId = 1 },
        EffectEvent::HitBeforeDamage,
        AttackEventData{
            .provenance = provenance,
            .targetUnitId = 2,
            .originalTargetUnitId = 2,
            .position = contactPosition,
            .damageKind = BattleDamageKind::Skill,
        });

    REQUIRE(result.size() == 2);
    CHECK(runtime.areas.active.empty());
    CHECK(runtime.units.require(1).status.statuses.front().stacks == 1);
    const auto found = std::ranges::find_if(result, [](const auto& command)
    {
        return std::holds_alternative<BattleAreaEffect>(command.value);
    });
    REQUIRE(found != result.end());
    CHECK(found->execution.frame == 7);
    const auto& trigger = std::get<BattleAttackProvenance>(found->execution.trigger);
    CHECK(trigger.attackId == provenance.attackId);
    CHECK(trigger.cast.castId == provenance.cast.castId);
    CHECK(trigger.propagation == provenance.propagation);
    runtime.units.require(2).motion.position = { 800.0f, 900.0f };
    runtime.movement.frame = 50;
    CoreDetail::reduceEffectCommand(runtime, *found);
    REQUIRE(runtime.areas.active.size() == 1);
    CHECK(runtime.areas.active.front().fixedPosition->x == contactPosition.x);
    CHECK(runtime.areas.active.front().fixedPosition->y == contactPosition.y);
    CHECK(runtime.areas.active.front().expiresFrameExclusive == 107);
    CHECK(runtime.areas.active.front().radiusUnits == 11);
}

TEST_CASE("A shield granted earlier on the same hit protects an active mark from replacement",
    "[battle][effect][bridge][status][protection]")
{
    auto state = runtimeWithTwoUnits();
    const auto source = binding(EffectSourceKind::Combo, 1, 1, 0);
    const auto mark = BattleStatusKind::SevenStarMark;
    const auto behavior = catalogStatusBehavior(mark);
    state.effectRules.append(source, EffectRule{
        .id = {1}, .event = EffectEvent::HitBeforeDamage, .selector = {.kind = EffectSelectorKind::HitTarget},
        .actions = {ChangeResourceAction{.resource = BattleResource::StatusShield,
            .amount = {.flat = 60}, .kind = ResourceChangeKind::Grant}},
    });
    state.effectRules.append(source, EffectRule{
        .id = {2}, .event = EffectEvent::HitBeforeDamage, .selector = {.kind = EffectSelectorKind::HitTarget},
        .actions = {ApplyStatusAction{.status = mark, .durationFrames = 30, .behavior = behavior}},
    });
    auto& target = state.units.require(2).status;
    target.statuses.push_back(Test::boundStatusBehaviorContribution(mark, behavior, 1, 43, 3, target.nextStatusSequence++));

    const auto commands = dispatchHit(state, ultimateCast(1));
    REQUIRE(commands.size() == 4);
    CHECK(std::holds_alternative<ConsumeThisStatusAction>(commands.back().value));
    Test::applyEffects(state, commands);
    REQUIRE(target.has(mark));
    CHECK(target.find(mark)->stacks == 2);
    CHECK(target.statusShield == 30);
}

TEST_CASE("A shield absorbs a single combined poison from combo and equipment", "[battle][effect][bridge][poison]")
{
    auto runtime = runtimeWithTwoUnits();
    auto& target = runtime.units.require(2).status;
    target.statusShield = 50;
    for (auto kind : {EffectSourceKind::Equipment, EffectSourceKind::Combo})
        runtime.effectRules.append(binding(kind, 1, 1, 0), EffectRule{
            .id = EffectRuleId{ 1 },
            .event = EffectEvent::HitBeforeDamage,
            .selector = { .kind = EffectSelectorKind::HitTarget },
            .actions = { poisonApplication(1, 10) },
        });

    const auto commands = dispatchEffects(runtime, { .frame = 1, .ownerUnitId = 1 },
        EffectEvent::HitBeforeDamage,
        AttackEventData{ .provenance = attackProvenance(ultimateCast(1, 39)), .targetUnitId = 2 });
    REQUIRE(commands.size() == 1);
    CHECK(commands.front().metadata.binding.kind == EffectSourceKind::Combo);
    const auto& poison = std::get<ApplyStatusAction>(commands.front().value);
    CHECK(poisonDamagePercent(poison.behavior) == 20);
    Test::applyEffects(runtime, commands);
    CHECK(target.statusShield == 50 - CanonicalPoisonIntervalFrames);
    CHECK_FALSE(target.has(BattleStatusKind::Poison));
}

TEST_CASE("A new status waits until the next event to trigger", "[battle][effect][bridge][status]")
{
    auto state = runtimeWithTwoUnits();
    auto add = trueQiApplicationRule(10, 1, 10);
    add.selector.kind = EffectSelectorKind::Self;
    state.effectRules.append(binding(EffectSourceKind::Magic, 43, 1, 0), add);
    const auto first = dispatchHit(state, ultimateCast(1));
    REQUIRE(first.size() == 1);
    Test::applyEffects(state, first);
    const auto second = dispatchHit(state, ultimateCast(2));
    REQUIRE(second.size() == 2);
    CHECK(std::get<DealDamageEffectCommand>(second.back().value).amount == 18);
}

TEST_CASE("Each living owner runs once in the merged frame tick", "[battle][effect][bridge][owner]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.effectRules.append(binding(EffectSourceKind::Equipment, 302, 2, 1), resourceRule(20, EffectEvent::FrameAdvanced, 202));
    runtime.effectRules.append(binding(EffectSourceKind::Equipment, 301, 1, 0), resourceRule(21, EffectEvent::FrameAdvanced, 101));
    const auto result = dispatchEffects(runtime, { .frame = 8, .eventOrdinal = 3001, .ownerUnitId = 2 },
        EffectEvent::FrameAdvanced, FrameTickEventData{ .deltaFrames = 1 });
    REQUIRE(result.size() == 2);
    CHECK(result[0].metadata.targetUnitId == 2);
    CHECK(result[1].metadata.targetUnitId == 1);
    CHECK(std::get<ChangeResourceEffectCommand>(result[0].value).resolvedAmount() == 202);
    CHECK(std::get<ChangeResourceEffectCommand>(result[1].value).resolvedAmount() == 101);
}

TEST_CASE("BattleEffectEventBridge dispatches production bleed behavior on the merged frame path",
          "[battle][effect][bridge][status][bleed][frame]")
{
    auto runtime = runtimeWithTwoUnits();
    auto& bleedTarget = runtime.units.require(2);
    auto applied = BattleDamageSystem::applyBleed(
        bleedTarget,
        BattleStatusSource{
            {
                .kind = EffectSourceKind::Combo,
                .sourceId = 301,
                .ownerUnitId = 1,
            },
            EffectRuleId{ 301 },
            2},
        2,
        3);
    REQUIRE(applied.applied);

    const auto event = BattleEffectOwnedEvent(
        runtime,
        { .frame = 10, .eventOrdinal = 1, .ownerUnitId = 1 },
        EffectEvent::FrameAdvanced,
        FrameTickEventData{ .deltaFrames = 10 });
    const auto dispatched = dispatchEffects(runtime, event);

    REQUIRE(dispatched.size() == 1);
    const auto& damage = std::get<DealDamageEffectCommand>(
        dispatched.front().value);
    CHECK(damage.amount == 2);
    CHECK(damage.kind == BattleDamageKind::Bleed);
    REQUIRE(dispatched.front().metadata.statusContribution);
    CHECK(dispatched.front().metadata.statusContribution->holderUnitId == 2);
    CHECK(dispatched.front().metadata.statusContribution->quantity == 2);
}

TEST_CASE("Bleed reapplication before a due frame tick preserves the clock and uses the dispatch snapshot",
          "[battle][effect][bridge][status][bleed][frame][reapply][snapshot]")
{
    auto runtime = runtimeWithTwoUnits();
    // Use a lower-precedence incoming source so the application command is
    // ordered before the existing higher-precedence status tick.
    const auto originalSource = binding(EffectSourceKind::Equipment, 301, 1, 0);
    auto& bleedTarget = runtime.units.require(2);
    auto applied = BattleDamageSystem::applyBleed(
        bleedTarget,
        BattleStatusSource{
            originalSource,
            EffectRuleId{ 301 },
            2},
        2,
        3);
    REQUIRE(applied.applied);
    auto* bleed = runtime.units.require(2).status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    REQUIRE(bleed->behaviorRuntime.size() == 1);
    bleed->behaviorRuntime.front().intervalFramesRemaining = 1;
    const auto groupSequence = bleed->appliedSequence;

    ApplyStatusAction addLayer;
    addLayer.status = BattleStatusKind::Bleed;
    addLayer.stacks = 1;
    addLayer.stack = EffectStackPolicy::AddStack;
    addLayer.stackLimit = 3;
    addLayer.behavior = catalogStatusBehavior(addLayer.status);
    EffectRule applyRule;
    applyRule.id = EffectRuleId{ 302 };
    applyRule.event = EffectEvent::FrameAdvanced;
    applyRule.selector.kind = EffectSelectorKind::Enemies;
    applyRule.selector.count = 1;
    applyRule.actions.push_back(action(addLayer));
    const auto incomingSource = binding(EffectSourceKind::Combo, 302, 1, 0);
    runtime.effectRules.append(incomingSource, applyRule);

    const auto event = BattleEffectOwnedEvent(
        runtime,
        { .frame = 10, .eventOrdinal = 1, .ownerUnitId = 1 },
        EffectEvent::FrameAdvanced,
        FrameTickEventData{ .deltaFrames = 1 });
    const auto dispatched = dispatchEffects(runtime, event);

    REQUIRE(dispatched.size() == 2);
    CHECK(std::holds_alternative<ApplyStatusAction>(
        dispatched.front().value));
    const auto& damage = std::get<DealDamageEffectCommand>(
        dispatched.back().value);
    CHECK(damage.amount == 2);
    CHECK(damage.kind == BattleDamageKind::Bleed);
    CHECK(dispatched.back().metadata.binding == originalSource);
    REQUIRE(dispatched.back().metadata.statusContribution);
    CHECK(dispatched.back().metadata.statusContribution->quantity == 2);
    CHECK(dispatched.back().metadata.statusContribution->appliedSequence
        == groupSequence);

    bleed = runtime.units.require(2).status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    CHECK(bleed->behaviorRuntime.front().intervalFramesRemaining == 10);

    KysChess::Battle::Test::applyEffects(runtime, dispatched);
    bleed = runtime.units.require(2).status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    CHECK(bleed->stacks == 3);
    CHECK(bleed->appliedSequence == groupSequence);
    CHECK(bleed->source.binding == incomingSource);
    CHECK(bleed->behaviorRuntime.front().intervalFramesRemaining == 10);
}

TEST_CASE("Last combo member gains a single timed berserk window with attack lifesteal",
          "[battle][effect][bridge][berserk]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextRuleId{};
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- 類型: 最後羈絆成員狂暴
  暴擊百分比: 100
  攻速加成百分比: 30
  吸血百分比: 50
  持續幀數: 90
)"), effects, rules, nextRuleId, "狂暴測試"));
    REQUIRE(rules.size() == 1);

    auto runtime = runtimeWithTwoUnits();
    runtime.units.append(runtimeUnit(3, 0, 100, 100));
    runtime.units.append(runtimeUnit(4, 0, 100, 100));
    runtime.units.append(runtimeUnit(5, 0, 100, 100));
    runtime.units.append(runtimeUnit(6, 0, 100, 100));
    for (const auto id : {1, 2, 3, 5}) runtime.units.require(id).comboFacts.addMember(7);
    runtime.units.require(4).comboFacts.addMember(8);
    for (const auto id : {1, 3})
        runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, id, 0), rules.front());

    const auto kill = [&](int id)
    {
        const auto before = makeEffectUnitSnapshot(runtime, runtime.units.require(id));
        auto& dead = runtime.units.require(id);
        dead.alive = false;
        dead.vitals.hp = 0;
        return DamageEventData{
            .origin = std::monostate{},
            .defenderBefore = before,
            .killed = true,
        };
    };
    const auto dispatchDeath = [&](const DamageEventData& death, int frame)
    {
        return dispatchEffects(runtime,
            {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
            EffectEvent::AllyDied, death);
    };
    const auto dispatchFrame = [&](int frame)
    {
        const auto event = BattleEffectOwnedEvent(
            runtime, {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
            EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1});
        return dispatchEffects(runtime, event);
    };
    CHECK(dispatchDeath(kill(5), 1).empty());
    const auto lastMemberDeath = kill(3);
    CHECK(dispatchDeath(kill(6), 2).empty());
    auto& survivor = runtime.units.require(1);
    survivor.animation.cooldown = 77;
    Test::seedStatusClock(survivor.status, BattleStatusKind::Stun, 45);
    survivor.vitals = { 100, 1000, 100, 100 };
    REQUIRE(survivor.status.has(BattleStatusKind::Stun));
    const auto activated = dispatchDeath(lastMemberDeath, 2);
    REQUIRE(activated.size() == 5);
    for (const auto& command : activated) CHECK(command.metadata.targetUnitId == 1);
    KysChess::Battle::Test::applyEffects(runtime, activated);
    CHECK(survivor.animation.cooldown == 0);
    CHECK_FALSE(survivor.status.has(BattleStatusKind::Stun));
    CHECK(runtime.units.require(1).status.remainingFrames(BattleStatusKind::Berserk) == 90);
    CHECK(battleStatusLabel(BattleStatusKind::Berserk) == "狂暴");
    CHECK_FALSE(runtime.units.require(2).status.has(BattleStatusKind::Berserk));
    CHECK_FALSE(runtime.units.require(4).status.has(BattleStatusKind::Berserk));

    const auto attribute = [&](BattleAttribute kind, int baseValue, int frame)
    {
        return BattleEffectCommandSystem::queryAttribute(runtime,
            {.unitId = 1, .attribute = kind, .baseValue = baseValue, .frame = frame});
    };
    CHECK(attribute(BattleAttribute::CriticalChance, 11, 2) == 111);
    CHECK(attribute(BattleAttribute::AttackSpeed, 7, 2) == 37);

    const auto owner = makeEffectUnitSnapshot(runtime, runtime.units.require(1));
    const auto enemy = makeEffectUnitSnapshot(runtime, runtime.units.require(2));
    DamageEventData damage{
        .origin = attackProvenance(ultimateCast(1)),
        .attackerBefore = owner,
        .defenderBefore = enemy,
        .finalHpDamage = 100,
        .damageKind = BattleDamageKind::Skill,
    };
    const auto dispatchDamage = [&](const DamageEventData& payload, int frame = 2)
    {
        return dispatchEffects(runtime,
            {.frame = frame, .eventOrdinal = 100, .ownerUnitId = 1},
            EffectEvent::DamageResolved, payload);
    };
    const auto healed = dispatchDamage(damage);
    REQUIRE(healed.size() == 1);
    CHECK(std::get<ChangeResourceEffectCommand>(healed.front().value).resolvedAmount() == 50);
    KysChess::Battle::Test::applyEffects(runtime, healed);
    CHECK(runtime.units.require(1).vitals.hp == 150);

    auto received = damage;
    received.attackerBefore = enemy;
    received.defenderBefore = owner;
    CHECK(dispatchDamage(received).empty());
    auto otherAlly = damage;
    otherAlly.attackerBefore = makeEffectUnitSnapshot(runtime, runtime.units.require(4));
    CHECK(dispatchDamage(otherAlly).empty());
    auto nonAttack = damage;
    nonAttack.origin = std::monostate{};
    CHECK(dispatchDamage(nonAttack).empty());

    for (int elapsed = 1; elapsed < 90; ++elapsed)
    {
        BattleStatusSystem::tick(runtime.units);
        CHECK(dispatchFrame(2 + elapsed).empty());
    }
    CHECK(runtime.units.require(1).status.remainingFrames(BattleStatusKind::Berserk) == 1);
    CHECK(attribute(BattleAttribute::CriticalChance, 11, 91) == 111);
    CHECK(attribute(BattleAttribute::AttackSpeed, 7, 91) == 37);
    CHECK(dispatchDamage(damage, 91).size() == 1);
    BattleStatusSystem::tick(runtime.units);
    CHECK_FALSE(runtime.units.require(1).status.has(BattleStatusKind::Berserk));
    CHECK(attribute(BattleAttribute::CriticalChance, 11, 92) == 11);
    CHECK(attribute(BattleAttribute::AttackSpeed, 7, 92) == 7);
    CHECK(dispatchDamage(damage, 92).empty());
    CHECK(dispatchFrame(92).empty());
    CHECK(dispatchDeath(lastMemberDeath, 92).empty());
    CHECK(runtime.effectRules.activationCount(
        binding(EffectSourceKind::Combo, 7, 1, 0), rules.front().id) == 1);
}

TEST_CASE("Idle merged frame dispatch advances configured and status clocks before their due frames",
          "[battle][effect][bridge][status][frame][prediction]")
{
    auto runtime = runtimeWithTwoUnits();
    const auto producer = binding(EffectSourceKind::Combo, 301, 1, 0);
    auto& bleedTarget = runtime.units.require(2);
    const auto applied = BattleDamageSystem::applyBleed(
        bleedTarget,
        BattleStatusSource{producer, EffectRuleId{ 301 }}, 2, 3);
    REQUIRE(applied.applied);
    auto* bleed = runtime.units.require(2).status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    bleed->behaviorRuntime.front().intervalFramesRemaining = 3;
    auto configured = resourceRule(302, EffectEvent::FrameAdvanced, 11);
    configured.intervalFrames = 2;
    runtime.effectRules.append(producer, configured);
    const auto dispatch = [&](int frame)
    {
        const auto event = BattleEffectOwnedEvent(
            runtime, { .frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1 },
            EffectEvent::FrameAdvanced, FrameTickEventData{ .deltaFrames = 1 });
        return dispatchEffects(runtime, event);
    };
    CHECK(dispatch(1).empty());
    const auto second = dispatch(2);
    REQUIRE(second.size() == 1);
    CHECK(std::holds_alternative<ChangeResourceEffectCommand>(second.front().value));
    CHECK(bleed->behaviorRuntime.front().intervalFramesRemaining == 1);
    const auto third = dispatch(3);
    REQUIRE(third.size() == 1);
    CHECK(std::get<DealDamageEffectCommand>(third.front().value).kind == BattleDamageKind::Bleed);
    CHECK(bleed->behaviorRuntime.front().intervalFramesRemaining == 10);
    CHECK(bleed->stacks == 2);
}

TEST_CASE("Cloned status rules retain source definition identity and use the clone as logical owner",
          "[battle][effect][bridge][clone][status][provenance]")
{
    BattleRuntimeState runtime;
    runtime.gridTransform.tileWidth = 32.0;
    runtime.units.append(runtimeUnit(1, 0, 100, 100));
    runtime.units.append(runtimeUnit(2, 1, 100, 100));
    runtime.units.append(runtimeUnit(4, 0, 100, 100));

    const auto source = binding(EffectSourceKind::Magic, 106, 1, 0);
    runtime.effectRules.append(source, trueQiApplicationRule(10, 1, 10));
    runtime.effectRules.inheritRules(1, 4, 0);
    REQUIRE(runtime.effectRules.rules().size() == 2);
    const auto& cloned = runtime.effectRules.rules()[1];
    CHECK(cloned.binding.kind == EffectSourceKind::Magic);
    CHECK(cloned.binding.sourceId == 106);
    CHECK(cloned.binding.ownerUnitId == 4);
    CHECK(cloned.binding.runtimeInstanceId == 0);
    CHECK(cloned.rule().id == EffectRuleId{ 10 });

    auto cast = ultimateCast(20, 106);
    cast.sourceUnitId = 4;
    const auto provenance = attackProvenance(cast);
    const auto dispatched = dispatchEffects(
        runtime,
        { .frame = 1, .eventOrdinal = 1, .ownerUnitId = 4 },
        EffectEvent::HitBeforeDamage,
        AttackEventData{
            .provenance = provenance,
            .targetUnitId = 2,
            .originalTargetUnitId = 2,
            .damageKind = BattleDamageKind::Skill,
        });
    REQUIRE(dispatched.size() == 1);
    const auto& command = dispatched.front();
    REQUIRE(std::holds_alternative<ApplyStatusAction>(command.value));
    CHECK(command.metadata.binding == cloned.binding);
    CHECK(command.metadata.ruleId == EffectRuleId{ 10 });

    CoreDetail::reduceEffectCommand(runtime, command);
    const auto& statuses = runtime.units.require(2).status.statuses;
    REQUIRE(statuses.size() == 1);
    CHECK(statuses.front().source.binding == cloned.binding);
    CHECK(statuses.front().source.ruleId == EffectRuleId{10});
}

TEST_CASE("Borrowed stacks share a cap on each holder and retain separate credit", "[battle][effect][bridge][borrow]")
{
    auto state = runtimeWithTwoUnits();
    state.units.append(runtimeUnit(3, 1, 100, 100));
    state.units.append(runtimeUnit(4, 1, 100, 100));
    state.effectRules.append(binding(EffectSourceKind::Magic, 71, 2, 1), trueQiApplicationRule(10, 6, 10));

    int id{};
    for (const auto holder : {3, 3, 3, 4})
    {
        const auto cast = ultimateCast(++id);
        state.effectRules.bindBorrowedUltimateRules(cast.castId, 1, 0, std::array{2});
        Test::applyEffects(state, dispatchHit(state, cast, holder));
        state.effectRules.removeCastScopedRules(cast.castId);
    }
    const auto& first = state.units.require(3).status.statuses;
    const auto& second = state.units.require(4).status.statuses;
    REQUIRE(first.size() == 2);
    CHECK(first[0].stacks == 6);
    CHECK(first[1].stacks == 4);
    CHECK(first[0].source.binding.runtimeInstanceId != first[1].source.binding.runtimeInstanceId);
    CHECK(first[0].source.family() == first[1].source.family());
    REQUIRE(second.size() == 1);
    CHECK(second[0].stacks == 6);
    CHECK(second[0].source.family() == first[0].source.family());
}

TEST_CASE("Borrowed ultimates run through settlement without recursion or leakage to another cast",
    "[battle][effect][bridge][borrow]")
{
    auto state = runtimeWithTwoUnits();
    state.units.require(1).star = 3;
    state.units.append(runtimeUnit(3, 1, 100, 100));
    state.effectRules.append(binding(EffectSourceKind::Magic, 43, 1, 0),
        Test::namedRules("[{類型: 借用敵方絕招效果}]"));
    for (int enemy : {2, 3})
    {
        const auto source = binding(EffectSourceKind::Magic, 69 + enemy, enemy, 1);
        state.effectRules.append(source, Test::namedRules(R"(
- {類型: 借用敵方絕招效果}
- {類型: 複製存活角色攻擊, 來源數: 1}
)"));
        state.effectRules.append(source, resourceRule(10, EffectEvent::AttackCommitted, 10 + enemy));
        state.effectRules.append(source, resourceRule(11, EffectEvent::HitBeforeDamage, 20 + enemy));
        state.effectRules.append(source, resourceRule(12, EffectEvent::CastContinuation, 30 + enemy));
        state.effectRules.append(source, resourceRule(13, EffectEvent::CastSettled, 40 + enemy));
        auto received = resourceRule(14, EffectEvent::DamageResolved, 50 + enemy);
        received.conditions = { EffectCheck::OwnerReceivedDamage };
        state.effectRules.append(source, received);
    }

    const auto cast = ultimateCast(700);
    const BattleEffectEventHeaderInput owner{.ownerUnitId = 1};
    const CastEventData release{.provenance = cast, .targetUnitId = 2};
    const auto planned = dispatchEffects(state, owner, EffectEvent::CastPlanned, release);
    REQUIRE(planned.size() == 1);
    CHECK(std::get<BorrowEffectRulesCommand>(planned.front().value).sourceUnitIds.size() == 2);
    CHECK(dispatchEffects(state, owner, EffectEvent::UltimateCommitted, release).empty());

    const auto committed = dispatchEffects(state, owner, EffectEvent::AttackCommitted, release);
    REQUIRE(resourceAmounts(committed) == std::vector{12, 13});
    CHECK(committed.front().metadata.binding.runtimeInstanceId != committed.back().metadata.binding.runtimeInstanceId);
    for (const auto& command : committed)
    {
        CHECK(command.metadata.binding.ownerUnitId == 1);
        CHECK(command.metadata.binding.sourceTeam == 0);
    }
    CHECK(resourceAmounts(dispatchHit(state, cast)) == std::vector{22, 23});
    const auto other = ultimateCast(701);
    CHECK(dispatchHit(state, other).empty());
    const auto caster = makeEffectUnitSnapshot(state, state.units.require(1));
    const auto damage = dispatchEffects(state, owner, EffectEvent::DamageResolved, DamageEventData{
        .origin = attackProvenance(other),
        .attackerBefore = makeEffectUnitSnapshot(state, state.units.require(2)),
        .defenderBefore = caster, .finalHpDamage = 10, .damageKind = BattleDamageKind::Skill,
    });
    CHECK(resourceAmounts(damage) == std::vector{52, 53});
    const CastAggregateEventData aggregate{ .provenance = cast, .originalTargetUnitId = 2 };
    CHECK(resourceAmounts(dispatchEffects(state, owner, EffectEvent::CastContinuation, aggregate)) == std::vector{32, 33});
    CHECK(resourceAmounts(dispatchEffects(state, owner, EffectEvent::CastSettled, aggregate)) == std::vector{42, 43});
    CHECK(dispatchHit(state, cast).empty());
}

TEST_CASE("Star count limits live borrowed sources and cancellation drops their planning rules",
    "[battle][effect][bridge][borrow]")
{
    const auto [star, count] = GENERATE(table<int, int>({{1, 1}, {2, 1}, {3, 2}}));
    auto state = runtimeWithTwoUnits();
    state.units.require(1).star = star;
    state.units.append(runtimeUnit(3, 1, 100, 100));
    state.units.append(runtimeUnit(4, 1, 0, 100));
    state.effectRules.append(binding(EffectSourceKind::Magic, 43, 1, 0),
        Test::namedRules("[{類型: 借用敵方絕招效果}]"));
    for (int unit : {2, 3, 4})
        state.effectRules.append(binding(EffectSourceKind::Magic, 69 + unit, unit, 1),
            Test::namedRules("[{類型: 設定出招耗內, 消耗內力: 37}, {類型: 武功遠程化}]"));

    const auto cast = ultimateCast(1);
    const BattleEffectOwnedEvent event(state, {.ownerUnitId = 1}, EffectEvent::CastPlanned,
        CastEventData{.provenance = cast, .targetUnitId = 2});
    const auto commands = dispatchEffects(state, event);
    REQUIRE(commands.size() == count + 1);
    const auto& sources = std::get<BorrowEffectRulesCommand>(commands.front().value).sourceUnitIds;
    CHECK_FALSE(std::ranges::contains(sources, 4));
    CHECK(std::get<SetCastMpCostAction>(commands.back().value).mpCost == 37);
    const auto rangedTraits = [&]
    {
        int ranged = 0;
        state.effectRules.visitCastTraits(event.context(), [&](const EffectRule& rule)
        {
            if (std::get<CastDeliveryAction>(rule.actions.front()).rangeMode == CastRangeMode::Ranged) ++ranged;
        });
        return ranged;
    };
    CHECK(rangedTraits() == count);
    state.effectRules.removeCastScopedRules(cast.castId);
    CHECK(rangedTraits() == 0);
    CHECK(state.effectRules.castScopedRuleCount(cast.castId) == 0);
}

TEST_CASE("Clear melody shields persist, replenish their own pool and count only natural casts",
          "[battle][effect][lore-equipment]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {900, 1000, 100, 100};
    runtime.units.append(runtimeUnit(3, 0, 300, 1000));
    runtime.units.require(3).shield = 50;
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 清音護心, 出招次數: 3, 生命護盾百分比: 12}]"),
        effects, rules, nextId, "測試"));
    runtime.effectRules.append(binding(EffectSourceKind::Equipment, 241, 1, 0), rules.front());
    int ordinal{};
    const auto cast = [&](CastOriginKind origin = CastOriginKind::Normal)
    {
        auto provenance = ultimateCast(++ordinal);
        provenance.origin = origin;
        auto result = dispatchEffects(runtime,
            {.frame = ordinal * 100, .eventOrdinal = static_cast<std::uint64_t>(ordinal), .ownerUnitId = 1},
            EffectEvent::AttackCommitted, CastEventData{.provenance = provenance, .targetUnitId = 2});
        KysChess::Battle::Test::applyEffects(runtime, result);
        return result;
    };
    CHECK(cast().empty());
    CHECK(cast(CastOriginKind::FreeRepeat).empty());
    CHECK(cast(CastOriginKind::CopiedAttack).empty());
    CHECK(cast().empty());
    REQUIRE(cast().size() == 1);
    CHECK(runtime.units.require(3).shield == 170);
    CHECK(runtime.units.require(1).shield == 0);
    cast(); cast(); cast();
    CHECK(runtime.units.require(3).shield == 170);
    runtime.units.require(3).setShield(100);
    cast(); cast(); cast();
    CHECK(runtime.units.require(3).shield == 170);
    runtime.units.require(1).vitals.hp = 100;
    cast(); cast(); cast();
    CHECK(runtime.units.require(1).shield == 120);
    CHECK(runtime.units.require(3).shield == 170);
}

TEST_CASE("Five wheel volley counts natural casts and selects distinct enemies",
          "[battle][effect][lore-equipment]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.append(runtimeUnit(3, 1, 100, 100));
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 五輪齊發, 出招次數: 3, 目標數: 5, 傷害百分比: 40}]"),
        effects, rules, nextId, "測試"));
    runtime.effectRules.append(binding(EffectSourceKind::Equipment, 242, 1, 0), rules.front());
    for (int i = 1; i <= 3; ++i)
    {
        auto cast = ultimateCast(i);
        cast.origin = CastOriginKind::Normal;
        const auto result = dispatchEffects(runtime, {.frame = i, .eventOrdinal = 1, .ownerUnitId = 1},
            EffectEvent::AttackCommitted, CastEventData{.provenance = cast, .targetUnitId = 2});
        if (i < 3) CHECK(result.empty());
        else
        {
            REQUIRE(result.size() == 2);
            CHECK(result[0].metadata.targetUnitId != result[1].metadata.targetUnitId);
            for (const auto& command : result)
            {
                const auto& wheel = std::get<ModifyAttackEffectCommand>(command.value);
                CHECK(wheel.propagation == CastPropagationPolicy::NoEffectRules);
                CHECK(wheel.strengthPct == 40);
                REQUIRE(wheel.independentProjectile);
            }
        }
    }
}

TEST_CASE("Brahma shield triggers only on natural ultimates and replenishes its own pool",
          "[battle][effect][lore-equipment][tianlong]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {500, 1000, 100, 100};
    runtime.units.require(1).shield = 30;
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load("[{類型: 梵音護體, 生命護盾百分比: 8}]"),
        effects, rules, nextId, "測試"));
    runtime.effectRules.append(binding(EffectSourceKind::Equipment, 900, 1, 0), rules.front());
    const auto cast = [&](int ordinal, EffectEvent event, CastOriginKind origin)
    {
        auto provenance = ultimateCast(ordinal);
        provenance.origin = origin;
        auto result = dispatchEffects(runtime,
            {.frame = ordinal, .eventOrdinal = static_cast<std::uint64_t>(ordinal), .ownerUnitId = 1},
            event, CastEventData{.provenance = provenance, .targetUnitId = 2});
        KysChess::Battle::Test::applyEffects(runtime, result);
        return result;
    };
    CHECK(cast(1, EffectEvent::AttackCommitted, CastOriginKind::Normal).empty());
    CHECK(cast(2, EffectEvent::UltimateCommitted, CastOriginKind::FreeRepeat).empty());
    CHECK(runtime.units.require(1).shield == 30);
    REQUIRE(cast(3, EffectEvent::UltimateCommitted, CastOriginKind::Ultimate).size() == 1);
    CHECK(runtime.units.require(1).shield == 110);
    cast(4, EffectEvent::UltimateCommitted, CastOriginKind::Ultimate);
    CHECK(runtime.units.require(1).shield == 110);
    runtime.units.require(1).setShield(50);
    cast(5, EffectEvent::UltimateCommitted, CastOriginKind::Ultimate);
    CHECK(runtime.units.require(1).shield == 110);
}

TEST_CASE("Withering bloom alternates natural ultimates and heals self plus the lowest other ally",
          "[battle][effect][lore-equipment][tianlong]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {100, 1000, 100, 100};
    runtime.units.append(runtimeUnit(3, 0, 300, 2000));
    runtime.units.append(runtimeUnit(4, 0, 200, 1000));
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 枯榮禪境, 減傷百分比: 30, 持續幀數: 60, 生命治療百分比: 8}]"),
        effects, rules, nextId, "測試"));
    for (const auto& rule : rules)
        runtime.effectRules.append(binding(EffectSourceKind::EquipmentSynergy, 900, 1, 0), rule);
    int ordinal{};
    const auto cast = [&](CastOriginKind origin = CastOriginKind::Ultimate)
    {
        auto provenance = ultimateCast(++ordinal);
        provenance.origin = origin;
        auto result = dispatchEffects(runtime,
            {.frame = ordinal, .eventOrdinal = static_cast<std::uint64_t>(ordinal), .ownerUnitId = 1},
            EffectEvent::UltimateCommitted, CastEventData{.provenance = provenance, .targetUnitId = 2});
        KysChess::Battle::Test::applyEffects(runtime, result);
        return result;
    };
    REQUIRE(cast().size() == 1);
    REQUIRE(runtime.effectCommands.attributeModifiers.size() == 1);
    CHECK(runtime.effectCommands.attributeModifiers.front().amount == 30);
    CHECK(runtime.effectCommands.attributeModifiers.front().expiresFrameExclusive == 61);
    CHECK(runtime.units.require(1).vitals.hp == 100);
    CHECK(cast(CastOriginKind::FreeRepeat).empty());
    REQUIRE(cast().size() == 2);
    CHECK(runtime.units.require(1).vitals.hp == 180);
    CHECK(runtime.units.require(3).vitals.hp == 460);
    CHECK(runtime.units.require(4).vitals.hp == 200);
    REQUIRE(cast().size() == 1);
    CHECK(runtime.effectCommands.attributeModifiers.size() == 1);
    CHECK(runtime.effectCommands.attributeModifiers.front().expiresFrameExclusive == 64);
    runtime.units.require(3).alive = false;
    runtime.units.require(4).alive = false;
    REQUIRE(cast().size() == 1);
    CHECK(runtime.units.require(1).vitals.hp == 260);
    runtime.units.require(3).alive = true;
    REQUIRE(cast().size() == 1);
    REQUIRE(cast().size() == 2);
    CHECK(runtime.units.require(1).vitals.hp == 340);
    CHECK(runtime.units.require(3).vitals.hp == 620);
}

TEST_CASE("Yang finger heals once per natural cast by capped distinct enemy count",
          "[battle][effect][lore-equipment][tianlong]")
{
    auto runtime = runtimeWithTwoUnits();
    runtime.units.require(1).vitals = {600, 1000, 100, 100};
    runtime.units.append(runtimeUnit(3, 0, 300, 2025));
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 一陽濟世, 每名敵人治療百分比: 3, 敵人數上限: 3}]"),
        effects, rules, nextId, "測試"));
    for (const auto& rule : rules)
        runtime.effectRules.append(binding(EffectSourceKind::EquipmentSynergy, 900, 1, 0), rule);
    int ordinal{};
    const auto settle = [&](std::set<int> hits, CastOriginKind origin = CastOriginKind::Normal)
    {
        auto provenance = ultimateCast(++ordinal);
        provenance.origin = origin;
        CastAggregateEventData payload;
        payload.provenance = provenance;
        payload.distinctTargetCount = static_cast<int>(hits.size());
        auto result = dispatchEffects(runtime,
            {.frame = ordinal, .eventOrdinal = static_cast<std::uint64_t>(ordinal), .ownerUnitId = 1},
            EffectEvent::CastSettled, std::move(payload));
        KysChess::Battle::Test::applyEffects(runtime, result);
        return result;
    };
    CHECK(settle({}).empty());
    REQUIRE(settle({2, 2, 2}).size() == 1);
    CHECK(runtime.units.require(3).vitals.hp == 360);
    REQUIRE(settle({2, 4}).size() == 1);
    CHECK(runtime.units.require(3).vitals.hp == 481);
    REQUIRE(settle({2, 4, 5, 6}, CastOriginKind::Ultimate).size() == 1);
    CHECK(runtime.units.require(3).vitals.hp == 663);
    CHECK(settle({2, 4, 5}, CastOriginKind::FreeRepeat).empty());
    CHECK(settle({2, 4, 5}, CastOriginKind::AssistedAttack).empty());
    runtime.units.require(1).vitals.hp = 100;
    REQUIRE(settle({2}).size() == 1);
    CHECK(runtime.units.require(1).vitals.hp == 130);
    CHECK(runtime.units.require(3).vitals.hp == 663);
}

TEST_CASE("Emergency berserk heals once below its threshold and shares the timed Mingjiao effects",
          "[battle][effect][bridge][berserk][regression]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- 類型: 低血緊急回血狂暴
  生命門檻百分比: 20
  治療生命百分比: 20
  暴擊百分比: 100
  攻速加成百分比: 30
  吸血百分比: 100
  持續幀數: 50
)"), effects, rules, id, "低血狂暴測試"));
    auto runtime = runtimeWithTwoUnits();
    auto& owner = runtime.units.require(1);
    Test::seedStatusClock(owner.status, BattleStatusKind::Stun, 80);
    owner.vitals = { 200, 1000, 100, 100 };
    owner.animation.cooldown = 83;
    runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, 1, 0), rules);
    const auto advance = [&](int frame)
    {
        const auto event = BattleEffectOwnedEvent(runtime,
            {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
            EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1});
        auto dispatched = dispatchEffects(runtime, event);
        KysChess::Battle::Test::applyEffects(runtime, dispatched);
        return dispatched.size();
    };
    CHECK(advance(1) == 0);
    CHECK(owner.status.has(BattleStatusKind::Stun));
    owner.vitals.hp = 199;
    CHECK(advance(2) == 6);
    CHECK(owner.vitals.hp == 399);
    CHECK(owner.animation.cooldown == 0);
    CHECK_FALSE(owner.status.has(BattleStatusKind::Stun));
    // 與完整幀流程相同：每幀開始效果先結算，再遞減狀態計時。
    BattleStatusSystem::tick(runtime.units);
    CHECK(owner.status.remainingFrames(BattleStatusKind::Berserk) == 50);
    CHECK_FALSE(runtime.units.require(2).status.has(BattleStatusKind::Berserk));
    const auto attribute = [&](BattleAttribute kind, int frame) {
        return BattleEffectCommandSystem::queryAttribute(runtime,
            {.unitId = 1, .attribute = kind, .baseValue = 0, .frame = frame});
    };
    CHECK(attribute(BattleAttribute::CriticalChance, 2) == 100);
    CHECK(attribute(BattleAttribute::AttackSpeed, 2) == 30);
    const auto attackDamage = [&] (int frame) {
        const auto self = makeEffectUnitSnapshot(runtime, owner);
        const auto enemy = makeEffectUnitSnapshot(runtime, runtime.units.require(2));
        return dispatchEffects(runtime,
            {.frame = frame, .eventOrdinal = 100, .ownerUnitId = 1}, EffectEvent::DamageResolved,
            DamageEventData{
                .origin = attackProvenance(ultimateCast(1)),
                .attackerBefore = self, .defenderBefore = enemy,
                .finalHpDamage = 60, .damageKind = BattleDamageKind::Skill});
    };
    auto healed = attackDamage(2);
    REQUIRE(healed.size() == 1);
    CHECK(std::get<ChangeResourceEffectCommand>(healed.front().value).resolvedAmount() == 60);
    KysChess::Battle::Test::applyEffects(runtime, healed);
    CHECK(owner.vitals.hp == 459);
    owner.vitals.hp = 100;
    CHECK(advance(3) == 0);
    CHECK(owner.vitals.hp == 100);
    for (int elapsed = 0; elapsed < 49; ++elapsed) BattleStatusSystem::tick(runtime.units);
    CHECK(owner.status.remainingFrames(BattleStatusKind::Berserk) == 1);
    CHECK(attribute(BattleAttribute::CriticalChance, 51) == 100);
    BattleStatusSystem::tick(runtime.units);
    CHECK_FALSE(owner.status.has(BattleStatusKind::Berserk));
    CHECK(attribute(BattleAttribute::CriticalChance, 52) == 0);
    CHECK(attribute(BattleAttribute::AttackSpeed, 52) == 0);
    CHECK(attackDamage(52).empty());
    CHECK(advance(52) == 0);
}

TEST_CASE("Low health combat bonuses use strict thresholds and expire after recovery",
          "[battle][effect][bridge][low-health][regression]")
{
    const bool percent = GENERATE(false, true);
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(percent
        ? "[{類型: 低血攻防百分比加成, 生命門檻百分比: 50, 攻防百分比: 50}]"
        : "[{類型: 低血攻防加成, 生命門檻百分比: 50, 攻防點數: 50}]"),
        effects, rules, id, "低血攻防測試"));
    auto runtime = runtimeWithTwoUnits();
    auto& owner = runtime.units.require(1);
    owner.vitals = {50, 100, 0, 0};
    runtime.effectRules.append(binding(EffectSourceKind::Combo, 7, 1, 0), rules);
    const auto advance = [&](int frame) {
        const auto event = BattleEffectOwnedEvent(runtime,
            {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
            EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1});
        auto dispatched = dispatchEffects(runtime, event);
        KysChess::Battle::Test::applyEffects(runtime, dispatched);
    };
    const auto value = [&](BattleAttribute kind, int frame) {
        return BattleEffectCommandSystem::queryAttribute(runtime,
            {.unitId = 1, .attribute = kind, .baseValue = 120, .frame = frame});
    };
    advance(1);
    CHECK(value(BattleAttribute::Attack, 1) == 120);
    owner.vitals.hp = 49;
    advance(2);
    CHECK(value(BattleAttribute::Attack, 2) == (percent ? 180 : 170));
    CHECK(value(BattleAttribute::Defence, 2) == (percent ? 180 : 170));
    advance(3);
    CHECK(value(BattleAttribute::Attack, 3) == (percent ? 180 : 170));
    owner.vitals.hp = 50;
    advance(4);
    CHECK(value(BattleAttribute::Attack, 4) == 120);
    CHECK(value(BattleAttribute::Defence, 4) == 120);
}
