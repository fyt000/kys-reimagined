#include "EffectCommandTestHelpers.h"
#include "ChessGameplayEffect.h"
#include "battle/BattleEffectEventBridge.h"
#include <yaml-cpp/yaml.h>
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleCoreEffects.h"
#include "battle/BattleFrameContext.h"
#include "battle/BattleRuntimeUnitRecord.h"
#include "battle/BattleRuntimeEffects.h"
#include "BattleCoreTestHelpers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <variant>
#include <vector>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

namespace
{

BattleRuntimeUnit makeUnit(
    int id,
    int team,
    int hp,
    int maxHp,
    int mp = 0,
    int maxMp = 100)
{
    BattleRuntimeUnit unit;
    unit.id = id;
    unit.team = team;
    unit.vitals = { hp, maxHp, mp, maxMp };
    unit.stats = { 100, 80, 60 };
    return unit;
}

BattleRuntimeState makeState()
{
    BattleRuntimeState state;
    state.gridTransform = { SceneTileWidth, 64 };
    state.units.append({makeUnit(1, 0, 900, 1000, 20)});
    state.units.append({makeUnit(2, 0, 200, 1000, 10)});
    state.units.append({makeUnit(3, 1, 1000, 1000, 80)});
    return state;
}

EffectCommandMetadata metadata(
    int magicId,
    int targetUnitId)
{
    return {
        .binding = {
            .kind = EffectSourceKind::Magic,
            .sourceId = magicId,
            .ownerUnitId = 1,
            .sourceTeam = 0,
        },
        .ruleId = EffectRuleId{ static_cast<std::uint64_t>(magicId) },
        .event = EffectEvent::UltimateCommitted,
        .targetUnitId = targetUnitId,
    };
}

EffectCommand resourceCommand(
    int magicId,
    int targetUnitId,
    BattleResource resource,
    ResourceChangeKind kind,
    int amount)
{
    ChangeResourceAction action;
    action.resource = resource;
    action.kind = kind;
    return {
        metadata(magicId, targetUnitId),
        prepareChangeResource(action, amount),
    };
}

void applyAt(BattleRuntimeState& state, int frame, EffectCommand command)
{
    command.execution.frame = frame;
    CoreDetail::reduceEffectCommand(state, command);
}

TEST_CASE("Clearing control preserves the active cast, motion and protection", "[battle][effect][command][control]")
{
    auto state = makeState();
    auto& target = state.units.require(2);
    target.status.statusShield = 31;
    target.status.controlShield = 37;
    target.status.statuses = {
        { .kind = BattleStatusKind::Stun, .remainingFrames = 19, .appliedSequence = 1 },
        { .kind = BattleStatusKind::Poison, .remainingFrames = 29, .appliedSequence = 2 },
        { .kind = BattleStatusKind::NextAttackMiss, .remainingFrames = 60, .appliedSequence = 3 },
        { .kind = BattleStatusKind::Ice, .remainingFrames = 40, .appliedSequence = 4 },
    };
    target.animation.operation = BattleOperationType::Melee;
    target.animation.actFrame = 11;
    target.motion.knockbackFrames = 23;
    target.pendingCast.emplace().castFrame = 31;
    RemoveStatusAction action;
    bool clearPoison = false;
    SECTION("Clear control only")
    {
        action.controlOnly = true;
    }
    SECTION("Clear stun only")
    {
        action.statuses = {BattleStatusKind::Stun};
    }
    SECTION("Cleanse all negatives")
    {
        action.negativeOnly = true;
        clearPoison = true;
    }
    applyAt(state, 20, {metadata(2, 2), action});
    CHECK_FALSE(target.status.has(BattleStatusKind::Stun));
    CHECK(target.status.has(BattleStatusKind::Ice) == !action.statuses.empty());
    CHECK(target.controlled() == target.status.has(BattleStatusKind::Ice));
    CHECK(target.status.has(BattleStatusKind::Poison) == !clearPoison);
    CHECK(target.status.has(BattleStatusKind::NextAttackMiss));
    CHECK(target.status.statusShield == 31);
    CHECK(target.status.controlShield == 37);
    CHECK(target.animation.acting());
    CHECK(target.animation.actFrame == 11);
    CHECK(target.motion.knockbackFrames == 23);
    REQUIRE(target.pendingCast);
    CHECK(target.pendingCast->castFrame == 31);
}

TEST_CASE("Status shields spend duration on each harmful application in order", "[battle][effect][command][status]")
{
    auto state = makeState();
    auto& target = state.units.require(2).status;
    auto apply = [&](const ApplyStatusAction& action)
    {
        applyAt(state, 20, {metadata(95, 2), action});
    };

    SECTION("Friendly evasions bypass shields. Stun spends the general shield first.")
    {
        target.statusShield = 10;
        target.controlShield = 20;
        ApplyStatusAction evade;
        evade.status = BattleStatusKind::NextAttackMiss;
        evade.durationFrames = 120;
        evade.stacks = 1;
        evade.behavior = catalogStatusBehavior(evade.status);
        apply(evade);
        CHECK(target.has(evade.status));
        CHECK(target.statusShield == 10);
        ApplyStatusAction control{ .status = BattleStatusKind::Stun, .durationFrames = 25,
            .stack = EffectStackPolicy::Refresh };
        auto& vitals = state.units.require(2).vitals;
        vitals.hp = 249;
        apply(control);
        CHECK_FALSE(target.has(control.status));
        CHECK(target.statusShield == 10);
        vitals.hp = 250;
        apply(control);
        CHECK(target.statusShield == 0);
        CHECK(target.controlShield == 5);
        CHECK_FALSE(target.has(BattleStatusKind::Stun));
    }
    SECTION("Repeated poison retains the unabsorbed duration and the stronger subsequent dose")
    {
        target.statusShield = 300;
        ApplyStatusAction poison;
        poison.status = BattleStatusKind::Poison;
        poison.durationFrames = 120;
        poison.stacks = 4;
        poison.stack = EffectStackPolicy::Replace;
        poison.behavior = poisonStatusBehavior(10);
        for (int remaining : {180, 60})
        {
            apply(poison);
            CHECK(target.statusShield == remaining);
            CHECK_FALSE(target.has(poison.status));
        }
        apply(poison);
        CHECK(target.statusShield == 0);
        REQUIRE(target.find(poison.status));
        CHECK(target.find(poison.status)->remainingFrames == 60);
        CHECK(target.find(poison.status)->stacks == 4);

        // A stronger dose can replace a larger aggregate. The aggregate is not a stack limit.
        poison.stack = EffectStackPolicy::KeepStrongest;
        poison.behavior = poisonStatusBehavior(12);
        poison.stacks = 3;
        apply(poison);
        REQUIRE(target.statuses.size() == 1);
        const auto& remaining = target.statuses.front();
        CHECK(poisonDamagePercent(remaining.behavior) == 12);
        CHECK(remaining.stacks == 3);
        CHECK_FALSE(remaining.stackLimit);
    }
}

TEST_CASE("BattleCore logs the retained contribution when another runtime refreshes its family",
          "[battle][core][status][family][regression]")
{
    auto state = makeState();
    std::array<std::byte, 4096> storage{};
    BattleFrameContext frame(state, {}, storage);
    ApplyStatusAction action;
    action.status = BattleStatusKind::Shadowless;
    action.durationFrames = 60;

    action.stack = EffectStackPolicy::Refresh;
    action.stackLimit = 1;
    action.behavior = trueQiStatusBehavior(9);
    auto source = metadata(106, 2);
    source.binding.runtimeInstanceId = 11;
    const auto apply = [&] {
        const EffectCommand command{source, action, {.frame = 1}};
        CoreDetail::reduceEffectCommand(state, command, &frame);
    };
    apply();
    const auto firstSequence = state.units.require(2).status.statuses.front().appliedSequence;
    frame.output.logEvents.clear();
    source.binding.runtimeInstanceId = 12;
    action.durationFrames = 90;
    action.behavior = trueQiStatusBehavior(12);
    apply();

    const auto& statuses = state.units.require(2).status.statuses;
    REQUIRE(statuses.size() == 1);
    CHECK(statuses.front().appliedSequence == firstSequence);
    CHECK(statuses.front().remainingFrames == 90);
    CHECK(statuses.front().source.binding.runtimeInstanceId == 11);
    CHECK(statusBehaviorsEquivalent(statuses.front().behavior, trueQiStatusBehavior(9)));
    REQUIRE_FALSE(frame.output.logEvents.empty());
    CHECK(frame.output.logEvents.front().amount == 90);
}

}  // namespace

TEST_CASE("A status action needs the original contribution and quantity", "[battle][effect][command][liveness]")
{
    auto state = makeState();
    auto& effects = state.units.require(2).status;
    effects.statuses.push_back({ .kind = BattleStatusKind::TrueQi, .source = {.binding = {.ownerUnitId = 1}},
        .stacks = 2, .appliedSequence = 7 });
    auto source = metadata(106, 2);
    source.statusContribution = EffectStatusContributionContext{
        .holderUnitId = 2, .sourceUnitId = 1, .kind = BattleStatusKind::TrueQi,
        .quantity = 2, .appliedSequence = 7, .producerRuleId = EffectRuleId{ 106 },
    };
    SECTION("Removed")
    {
        RemoveStatusAction removal;
        removal.statuses = { BattleStatusKind::TrueQi };
        applyAt(state, 1, { metadata(106, 2), removal });
        REQUIRE_FALSE(effects.has(BattleStatusKind::TrueQi));
    }
    SECTION("Partially consumed")
    {
        applyAt(state, 1, { source, ConsumeThisStatusAction{} });
        REQUIRE(effects.statuses.front().stacks == 1);
    }
    source.targetUnitId = 3;
    std::array<std::byte, 4096> storage{};
    BattleFrameContext frame(state, {}, storage);
    CoreDetail::reduceEffectCommand(state, {source,
        DealDamageEffectCommand{.amount = 9, .kind = BattleDamageKind::Pure}, {.frame = 1}}, &frame);
    CHECK(state.pending.damage.empty());
}

TEST_CASE("Attack is floored after all modifiers and recovers as stacks expire", "[battle][effect][modifier]")
{
    auto state = makeState();
    state.movement.frame = 40;
    ModifyAttributeEffectCommand penalty{.attribute = BattleAttribute::Attack, .amount = -22,
        .durationFrames = 1, .stack = EffectStackPolicy::AddStack, .stackLimit = 10};
    for (int stack = 0; stack < 11; ++stack) applyAt(state, 40, {metadata(44, 1), penalty});
    const auto attack = [&] { return effectAdjustedAttribute(state, 1, BattleAttribute::Attack, 100); };
    CHECK(attack() == 0);
    CHECK(BattleEffectCommandSystem::queryAttribute(state, {1, BattleAttribute::Attack, 100, 40}) == -120);
    applyAt(state, 40, {metadata(45, 1), ModifyAttributeEffectCommand{
        .attribute = BattleAttribute::Attack, .amount = 150, .durationFrames = 2}});
    CHECK(attack() == 30);
    ++state.movement.frame;
    CHECK(attack() == 250);
    ++state.movement.frame;
    CHECK(attack() == 100);
}

TEST_CASE("Refresh shares the source across owners and renews negative ordering on sign changes",
          "[battle][effect][modifier][refresh]")
{
    auto state = makeState();
    auto source = metadata(80, 3);
    ModifyDamageEffectCommand damage{.amount = 20, .operation = DamageModifierOperation::PercentAdd,
        .durationFrames = 90, .stack = EffectStackPolicy::Refresh};
    const auto refresh = [&](int frame, int amount, int sequence)
    {
        damage.amount = amount;
        applyAt(state, frame, {source, damage});
        const auto& active = state.effectCommands.damageModifiers;
        REQUIRE(active.size() == 1);
        CHECK(active.front().sequence == 1);
        CHECK(active.front().negativeEffectSequence == sequence);
        CHECK(active.front().amount == amount);
        CHECK(active.front().expiresFrameExclusive == frame + 90);
    };
    refresh(10, 20, 0);
    source.binding.ownerUnitId = 2;
    source.binding.runtimeInstanceId = 17;
    refresh(20, -20, 1);
    refresh(30, 10, 0);
    refresh(40, -30, 2);
    state.effectCommands.expireModifiers(129);
    CHECK(state.effectCommands.damageModifiers.size() == 1);
    state.effectCommands.expireModifiers(130);
    CHECK(state.effectCommands.damageModifiers.empty());
}

TEST_CASE("Attacker-specific adaptation stacks independently per opponent", "[battle][effect][modifier]")
{
    auto state = makeState();
    auto source = metadata(59, 3);
    for (int enemy : {1, 2, 1})
    {
        source.eventSourceUnitId = enemy;
        applyAt(state, 10, {source, ModifyAttributeEffectCommand{.attribute = BattleAttribute::DodgeChance, .amount = 7,
            .stack = EffectStackPolicy::AddStack, .stackLimit = 5, .stackScope = EffectStackScope::EventSource}});
        applyAt(state, 10, {source, ModifyDamageEffectCommand{.perspective = DamageModifierPerspective::Incoming,
            .amount = -5, .operation = DamageModifierOperation::PercentAdd, .stack = EffectStackPolicy::AddStack,
            .stackLimit = 5, .stackScope = EffectStackScope::EventSource}});
    }
    const auto dodge = [&](int enemy)
    {
        return BattleEffectCommandSystem::queryAttribute(state, {3, BattleAttribute::DodgeChance, 0, 10, enemy});
    };
    CHECK(dodge(1) == 14);
    CHECK(dodge(2) == 7);
    CHECK(dodge(-1) == 0);
    const auto& modifiers = state.effectCommands.damageModifiers;
    REQUIRE(modifiers.size() == 2);
    CHECK(modifiers[0].stackCount == 2);
    CHECK(modifiers[0].appliesTo(1, 3, DamageChannel::Strike, 10));
    CHECK_FALSE(modifiers[0].appliesTo(2, 3, DamageChannel::Strike, 10));
    CHECK_FALSE(modifiers[0].appliesTo(1, 3, DamageChannel::Dot, 10));
}

TEST_CASE("BattleEffectCommandSystem checks full MP healing after adjusted recovery", "[battle][effect][command][resource]")
{
    for (const int initialMp : { 70, 79, 80, 95, 100 })
    {
        for (const int bonus : { 0, 50 })
        {
            CAPTURE(initialMp, bonus);
            auto state = makeState();
            state.movement.frame = 10;
            state.units.require(2).vitals.mp = initialMp;
            ModifyAttributeAction modifier;
            modifier.attribute = BattleAttribute::MpRecoveryBonus;
            modifier.operation = AttributeOperation::PercentagePointAdd;
            modifier.durationFrames = 100;
            applyAt(state, 10, EffectCommand{
                metadata(133, 2), modifier.resolved(bonus)
            });
            auto heal = resourceCommand(133, 2, BattleResource::Hp,
                ResourceChangeKind::Restore, 99);
            std::get<ChangeResourceEffectCommand>(heal.value).healRequiresFullMp = true;
            const std::array commands{
                resourceCommand(133, 2, BattleResource::Mp, ResourceChangeKind::Restore, 20),
                heal,
            };
            for (const auto& command : commands) applyAt(state, 10, command);
            const int expectedMp = std::min(100, initialMp + 20 * (100 + bonus) / 100);
            CHECK(state.units.require(2).vitals.mp == expectedMp);
            CHECK(state.units.require(2).vitals.hp == (expectedMp == 100 ? 299 : 200));
            CHECK(state.units.require(2).shield == 0);
        }
    }
}

TEST_CASE("Only MP drains use the recipient's recovery bonus, and only for MP actually removed",
    "[battle][effect][command][resource]")
{
    for (const bool drain : {false, true})
    {
        CAPTURE(drain);
        auto state = makeState();
        const int recipient = drain ? 1 : 2;
        addTypedAttributeModifier(state, recipient, BattleAttribute::MpRecoveryBonus,
            AttributeOperation::PercentagePointAdd, 50);
        auto command = resourceCommand(72, 3, BattleResource::Mp,
            drain ? ResourceChangeKind::Drain : ResourceChangeKind::Transfer, 24);
        std::get<ChangeResourceEffectCommand>(command.value).transferDestinationId = 2;
        auto& sourceMp = state.units.require(3).vitals.mp;
        sourceMp = 16;
        applyAt(state, 10, command);
        CHECK(sourceMp == 0);
        CHECK(state.units.require(1).vitals.mp == (drain ? 44 : 20));
        CHECK(state.units.require(2).vitals.mp == (drain ? 10 : 26));
    }
}

TEST_CASE("Cloning changes only statuses applied by the original unit", "[battle][status][clone]")
{
    BattleStatusEffectState effects;
    const BattleStatusSource self{{EffectSourceKind::Magic, 101, 1, 0, 19}, EffectRuleId{1001}, 11, 5, 3, 2};
    const BattleStatusSource ally{{EffectSourceKind::Equipment, 202, 3}, EffectRuleId{2002}, 12, 6};
    effects.statuses = {
        {.kind = BattleStatusKind::TrueQi, .source = self},
        {.kind = BattleStatusKind::Bleed, .source = ally},
    };
    rewriteBattleStatusSourceUnitId(effects, 1, 4);
    auto expected = self;
    expected.binding.ownerUnitId = 4;
    CHECK(effects.statuses[0].source == expected);
    CHECK(effects.statuses[1].source == ally);
}

TEST_CASE("Only the refreshed absorption loses its stored damage and gets a new deadline", "[battle][effect][absorption]")
{
    auto state = makeState();
    state.units.require(1).status.statuses = {
        {.kind = BattleStatusKind::TrueQi, .stacks = 1, .appliedSequence = 41},
        {.kind = BattleStatusKind::TrueQi, .stacks = 1, .appliedSequence = 43},
    };
    auto source = metadata(97, 1);
    const auto absorb = [&](int frame, std::uint64_t sequence)
    {
        source.statusContribution = EffectStatusContributionContext{
            .holderUnitId = 1, .sourceUnitId = 1, .kind = BattleStatusKind::TrueQi,
            .quantity = 1, .appliedSequence = sequence};
        applyAt(state, frame, {source, StartDamageAbsorptionAction{40, 80, 1}});
    };
    absorb(10, 41);
    absorb(10, 43);
    state.movement.frame = 10;
    BattleDamageSystem::apply(state, {3, 1, 100});
    const auto& layers = state.effectCommands.damageAbsorptions;
    REQUIRE(layers.size() == 2);
    CHECK(layers[0].accumulatedDamage == 40);
    CHECK(layers[1].accumulatedDamage == 24);
    absorb(20, 41);
    REQUIRE(layers.size() == 2);
    CHECK(layers[0].accumulatedDamage == 0);
    CHECK(layers[0].expiresFrameExclusive == 100);
    CHECK(layers[1].accumulatedDamage == 24);
    CHECK(layers[1].expiresFrameExclusive == 90);
}

TEST_CASE("Status shields shorten timed modifiers and block permanent penalties at 50", "[battle][effect][status-shield]")
{
    auto state = makeState();
    auto& shield = state.units.require(3).status.statusShield;
    shield = 100;
    ModifyDamageEffectCommand penalty{.channel = DamageChannel::All, .amount = -20,
        .operation = DamageModifierOperation::PercentAdd, .durationFrames = 70, .stack = EffectStackPolicy::Refresh};
    applyAt(state, 10, {metadata(80, 3), penalty});
    CHECK(state.effectCommands.damageModifiers.empty());
    CHECK(shield == 30);
    applyAt(state, 10, {metadata(59, 3), ModifyAttributeEffectCommand{
        .attribute = BattleAttribute::Defence, .amount = -30,
        .operation = AttributeOperation::PercentAdd, .durationFrames = 90}});
    REQUIRE(state.effectCommands.attributeModifiers.size() == 1);
    CHECK(state.effectCommands.attributeModifiers.front().expiresFrameExclusive == 70);
    CHECK(shield == 0);

    penalty.durationFrames = 0;
    shield = 50;
    applyAt(state, 11, {metadata(80, 3), penalty});
    CHECK(state.effectCommands.damageModifiers.empty());
    CHECK(shield == 0);
    shield = 49;
    applyAt(state, 11, {metadata(80, 3), penalty});
    REQUIRE(state.effectCommands.damageModifiers.size() == 1);
    CHECK_FALSE(state.effectCommands.damageModifiers.front().expiresFrameExclusive);
    CHECK(shield == 0);
}

TEST_CASE("Cleansing considers duration, application order and permanent penalties across effects",
          "[battle][status][cleanse]")
{
    auto state = makeState();
    auto& target = state.units.require(3);
    KysChess::Battle::Test::seedStatusClock(target.status, BattleStatusKind::MpBlocked, 30);
    ModifyAttributeAction defence{.attribute = BattleAttribute::Defence, .operation = AttributeOperation::PercentAdd,
        .durationFrames = 90, .stack = EffectStackPolicy::Independent};
    applyAt(state, 0, {metadata(59, 3), defence.resolved(-30)});
    applyAt(state, 0, {metadata(60, 3), defence.resolved(20)});
    applyAt(state, 0, {metadata(80, 3), ModifyDamageEffectCommand{
        .amount = -45, .operation = DamageModifierOperation::PercentAdd, .durationFrames = 90}});
    EffectCommand permanent{metadata(80, 3), ModifyDamageEffectCommand{
        .amount = -15, .operation = DamageModifierOperation::PercentAdd}};
    permanent.metadata.event = EffectEvent::BattleInitialized;
    applyAt(state, 0, permanent);
    const auto cleanse = [&](int count)
    {
        applyAt(state, 10, {metadata(100, 3), RemoveStatusAction{.negativeOnly = true, .count = count}});
    };
    cleanse(2);
    REQUIRE(state.effectCommands.damageModifiers.size() == 1);
    CHECK(state.effectCommands.damageModifiers.front().amount == -45);
    REQUIRE(state.effectCommands.attributeModifiers.size() == 1);
    CHECK(state.effectCommands.attributeModifiers.front().amount == 20);
    CHECK(target.status.has(BattleStatusKind::MpBlocked));

    cleanse(0);
    CHECK_FALSE(target.status.has(BattleStatusKind::MpBlocked));
    CHECK(state.effectCommands.damageModifiers.empty());
    REQUIRE(state.effectCommands.attributeModifiers.size() == 1);
    CHECK(state.effectCommands.attributeModifiers.front().amount == 20);
}

TEST_CASE("Damage to a selected group preserves target order until settlement", "[battle][effect][command][settlement]")
{
    auto state = makeState();
    std::array<std::byte, 4096> storage{};
    BattleFrameContext frame(state, {}, storage);
    DealDamageEffectCommand damage;
    damage.amount = 37;
    damage.kind = BattleDamageKind::Pure;
    damage.delivery.targetUnitIds = { 3, 2 };
    CoreDetail::reduceEffectCommand(state, {metadata(88, 1), damage, {.frame = 20}}, &frame);
    const auto& queued = state.pending.damage;
    REQUIRE(queued.size() == 2);
    CHECK(queued[0].request.defenderUnitId == 3);
    CHECK(queued[1].request.defenderUnitId == 2);
    CHECK(queued[1].request.baseDamage == 37);
    CHECK(state.units.require(3).vitals.hp == 1000);
}

TEST_CASE("Area projectile execution preserves captured damage and formula-derived reporting",
          "[battle][effect][command][area][presentation]")
{
    int flat{};
    SECTION("純最大生命百分比") {}
    SECTION("百分比加固定傷害") { flat = 7; }
    auto state = makeState();
    std::array<std::byte, 4096> storage{};
    BattleFrameContext frame(state, {}, storage);
    DealDamageAction action;
    action.amount.base = EffectNumberBase::SourceMaxHp;
    action.amount.flat = flat;
    action.amount.percent = 30;
    action.kind = BattleDamageKind::Effect;
    action.appliesDamageModifiers = false;
    action.triggersHurtInvincibility = false;
    action.areaProjectiles = AreaProjectileDamageDelivery{
        .radiusUnits = 100,
        .maximumTargets = 1,
        .visual = AreaProjectileVisual::DeathBlast,
    };
    EffectCommand command{ metadata(33, 3), prepareDealDamage(action, 300 + flat), { .frame = 20 } };
    state.units.require(1).vitals.maxHp = 2000;
    CoreDetail::reduceEffectCommand(state, command, &frame);
    REQUIRE(frame.areaProjectiles.size() == 1);
    const auto& followUp = frame.areaProjectiles.front();
    CHECK(followUp.projectile.scriptedDamage == 300 + flat);
    CHECK_FALSE(followUp.projectile.scriptedDamageAppliesModifiers);
    CHECK_FALSE(followUp.projectile.scriptedDamageTriggersDefenseEffects);
    if (flat == 0) CHECK(followUp.logText == "殉爆30%");
    else CHECK(followUp.logText == "殉爆（307傷害）");
}

namespace
{
EffectCommands dispatchPoisonTestEvent(
    BattleRuntimeState& state, int owner, EffectEvent event, EffectEventPayload payload)
{
    const auto owned = BattleEffectOwnedEvent(state,
        {.frame = state.movement.frame, .ownerUnitId = owner}, event, std::move(payload));
    auto dispatched = dispatchEffects(state, owned);
    KysChess::Battle::Test::applyEffects(state, dispatched);
    return dispatched;
}

BattleAttackProvenance poisonTestAttack(int owner, int magicId, int castId = 1)
{
    return {
        .cast = {.rootCastId = BattleCastId{static_cast<std::uint64_t>(castId)},
                 .castId = BattleCastId{static_cast<std::uint64_t>(castId)},
                 .sourceUnitId = owner, .magicId = magicId, .ultimate = true,
                 .origin = CastOriginKind::Ultimate},
        .attackId = BattleAttackId{static_cast<std::uint64_t>(castId)},
        .rootAttack = true, .mainHit = true};
}

void seedPoison(BattleRuntimeState& state, int unitId, int percent, int frames, int nextTick)
{
    auto poison = boundStatusBehaviorContribution(BattleStatusKind::Poison,
        poisonStatusBehavior(percent), 1, 900, 3, 1, frames);
    poison.behaviorRuntime[0].intervalFramesRemaining = nextTick;
    state.units.require(unitId).status.statuses.push_back(std::move(poison));
    state.units.require(unitId).status.nextStatusSequence = 2;
}
}

TEST_CASE("Reversal reaches across the battlefield with the same ally limit at every star and preserves poison timing",
    "[battle][effect][command][reversal]")
{
    for (const int star : {1, 2, 3})
    {
        CAPTURE(star);
        auto state = makeState();
        state.units.append({makeUnit(4, 1, 1000, 1000)});
        for (int id = 5; id <= 10; ++id) state.units.append({makeUnit(id, 0, 900, 1000)});
        auto& owner = state.units.require(1);
        owner.star = star;
        owner.motion.position = {100, 100};
        state.units.require(2).vitals.hp = 900;
        state.units.require(2).motion.position = {2200, 100};
        state.units.require(3).motion.position = {80, 100};
        state.units.require(4).motion.position = {1000, 100};
        for (int id = 5; id <= 10; ++id)
        {
            state.units.require(id).motion.position = {static_cast<float>(id * 100 + 100), 100};
            applyAt(state, 0, {metadata(11, id), ApplyStatusAction{.status = BattleStatusKind::Stun, .durationFrames = 30}});
        }
        state.units.require(5).alive = false;
        applyAt(state, 0, {metadata(11, 2), ApplyStatusAction{.status = BattleStatusKind::Ice, .durationFrames = 60}});
        seedPoison(state, 1, 7, 42, 12);
        owner.status.find(BattleStatusKind::Poison)->stacks = 2;
        applyAt(state, 0, {metadata(11, 1), ApplyStatusAction{.status = BattleStatusKind::MpBlocked, .durationFrames = 41}});
        applyAt(state, 0, {metadata(77, 4), TransferDebuffsAction{3}});
        CHECK_FALSE(owner.status.has(BattleStatusKind::Poison));
        CHECK(owner.status.has(BattleStatusKind::MpBlocked));
        const auto* poison = state.units.require(3).status.find(BattleStatusKind::Poison);
        REQUIRE(poison);
        CHECK(poison->remainingFrames == 42);
        CHECK(poison->stacks == 2);
        CHECK(poisonDamagePercent(poison->behavior) == 7);
        CHECK(poison->behaviorRuntime.front().intervalFramesRemaining == 12);
        CHECK(poison->source.binding.ownerUnitId == 1);
        CHECK(state.units.require(2).status.has(BattleStatusKind::Ice));
        CHECK(state.units.require(5).status.has(BattleStatusKind::Stun));
        CHECK(state.units.require(4).status.has(BattleStatusKind::Stun));
        for (int id = 6; id <= 10; ++id)
            CHECK(state.units.require(id).status.has(BattleStatusKind::Stun) == (id >= 8));
        CHECK_FALSE(state.units.require(4).status.has(BattleStatusKind::LifeDeathSeal));
    }
}

TEST_CASE("Reversal never replaces a selected debuff with a shorter or weaker instance",
    "[battle][effect][command][reversal]")
{
    auto state = makeState();
    state.units.append({makeUnit(4, 0, 900, 1000)});
    const auto transfer = [&] { applyAt(state, 0, {metadata(77, 1), TransferDebuffsAction{3}}); };
    const auto& enemy = state.units.require(3).status;
    SECTION("three allies transfer the same debuff to one enemy")
    {
        for (auto [id, frames] : {std::pair{1, 150}, {2, 90}, {4, 10}})
            applyAt(state, 0, {metadata(11, id), ApplyStatusAction{
                .status = BattleStatusKind::ColdPoison, .durationFrames = frames}});
        transfer();
        CHECK(enemy.remainingFrames(BattleStatusKind::ColdPoison) == 150);
        for (int id : {1, 2, 4}) CHECK_FALSE(state.units.require(id).status.has(BattleStatusKind::ColdPoison));
    }
    SECTION("a longer duration cannot trade away existing charges")
    {
        const auto expose = [&](int id, int frames, int charges)
        {
            applyAt(state, 0, {metadata(11, id), ApplyStatusAction{
                .status = BattleStatusKind::Exposed, .durationFrames = frames, .stacks = charges}});
        };
        expose(3, 80, 3);
        expose(1, 140, 1);
        transfer();
        REQUIRE(enemy.find(BattleStatusKind::Exposed));
        CHECK(enemy.find(BattleStatusKind::Exposed)->stacks == 3);
        CHECK(enemy.remainingFrames(BattleStatusKind::Exposed) == 80);
        expose(1, 140, 3);
        transfer();
        CHECK(enemy.remainingFrames(BattleStatusKind::Exposed) == 140);
    }
    SECTION("the amount of MP restored per hit is part of the debuff's strength")
    {
        const auto mark = BattleStatusKind::NeutralizeForce;
        const auto applyMark = [&](int id, int star)
        {
            applyAt(state, 0, {metadata(11, id), ApplyStatusAction{.status = mark,
                .behavior = catalogStatusBehavior(mark, {.base = EffectNumberBase::Captured,
                    .percent = 500, .capturedValue = star})}});
        };
        applyMark(3, 2);
        applyMark(1, 1);
        const auto original = enemy.find(mark)->appliedSequence;
        transfer();
        REQUIRE(enemy.has(mark));
        CHECK(enemy.find(mark)->appliedSequence == original);
        applyMark(1, 3);
        transfer();
        REQUIRE(enemy.has(mark));
        CHECK(enemy.find(mark)->appliedSequence != original);
    }
    SECTION("a longer but weaker seal cannot shorten the eventual stun")
    {
        const auto seal = [&](int id, int frames, int stun)
        {
            applyAt(state, 0, {metadata(11, id), ApplyStatusAction{
                .status = BattleStatusKind::LifeDeathSeal, .durationFrames = frames,
                .behavior = statusBehavior({{.event = EffectEvent::UltimateCommitted,
                    .observation = EffectObservationScope::StatusHolderEventSource,
                    .selector = {EffectSelectorKind::StatusHolder},
                    .actions = {ConsumeThisStatusAction{.whenDepleted = ApplyStatusAction{
                        .status = BattleStatusKind::Stun, .durationFrames = stun}}}}})}});
        };
        seal(3, 80, 65);
        seal(1, 140, 35);
        transfer();
        applyEffects(state, dispatchEffects(state, {.ownerUnitId = 3}, EffectEvent::UltimateCommitted,
            CastEventData{.provenance = CoreDetail::plannedEffectCastProvenance(3, 901, true), .targetUnitId = 1}));
        CHECK(enemy.remainingFrames(BattleStatusKind::Stun) == 65);
    }
}

TEST_CASE("Reversal moves stacked penalties with their original expiry and respects shields",
    "[battle][effect][command][reversal]")
{
    auto state = makeState();
    const ModifyAttributeEffectCommand slow{.attribute = BattleAttribute::Speed, .amount = -10,
        .durationFrames = 40, .stack = EffectStackPolicy::AddStack, .stackLimit = 3};
    applyAt(state, 0, {metadata(11, 1), slow});
    applyAt(state, 0, {metadata(11, 1), slow});
    applyAt(state, 0, {metadata(11, 2), ModifyDamageEffectCommand{.amount = -15,
        .operation = DamageModifierOperation::PercentAdd, .durationFrames = 60}});
    applyAt(state, 0, {metadata(11, 1), ApplyStatusAction{.status = BattleStatusKind::Ice, .durationFrames = 20}});
    auto& enemy = state.units.require(3);
    enemy.status.statusShield = 4;
    const EffectCommand reversal{metadata(77, 3), TransferDebuffsAction{2}};
    applyAt(state, 10, reversal);
    const auto& attributes = state.effectCommands.attributeModifiers;
    REQUIRE(attributes.size() == 1);
    CHECK(attributes.front().targetUnitId == 3);
    CHECK(attributes.front().amount == -10);
    CHECK(attributes.front().stackCount == 2);
    CHECK(attributes.front().expiresFrameExclusive == 36);
    const auto& damage = state.effectCommands.damageModifiers;
    REQUIRE(damage.size() == 1);
    CHECK(damage.front().targetUnitId == 3);
    CHECK(damage.front().amount == -15);
    CHECK(damage.front().expiresFrameExclusive == 60);
    REQUIRE(state.units.require(1).status.has(BattleStatusKind::Ice));
    enemy.status.controlShield = 50;
    applyAt(state, 11, reversal);
    CHECK_FALSE(state.units.require(1).status.has(BattleStatusKind::Ice));
    CHECK_FALSE(enemy.status.has(BattleStatusKind::Ice));
    CHECK_FALSE(enemy.status.has(BattleStatusKind::LifeDeathSeal));
    CHECK(enemy.status.controlShield == 30);
}

TEST_CASE("Star siphon converts live MP once per enemy and separates cast and battle caps",
    "[battle][effect][command][siphon]")
{
    const auto rules = namedRules(R"([{
        類型: 命中吸星, 一星奪內: 6, 二星奪內: 8, 三星奪內: 10,
        一星回內上限: 10, 二星回內上限: 12, 三星回內上限: 14,
        一星每點回血: 2, 二星每點回血: 3, 三星每點回血: 4,
        一星每點加攻: 1, 二星每點加攻: 2, 三星每點加攻: 3,
        一星攻擊上限: 11, 二星攻擊上限: 27, 三星攻擊上限: 46
    }])");
    for (int star = 1; star <= 4; ++star)
    {
        CAPTURE(star);
        const int rank = std::min(star, 3);
        auto state = makeState();
        state.units.append({makeUnit(4, 1, 900, 1000, 80)});
        auto& owner = state.units.require(1);
        owner.star = star;
        owner.vitals.hp = 100;
        state.effectRules.append(metadata(88, 3).binding, rules);
        const auto hit = [&](int cast, int target, bool ultimate = true)
        {
            auto attack = poisonTestAttack(1, 88, cast);
            attack.cast.ultimate = ultimate;
            if (!ultimate) attack.cast.origin = CastOriginKind::Normal;
            const auto event = BattleEffectOwnedEvent(state,
                {.frame = 0, .ownerUnitId = 1}, EffectEvent::HitBeforeDamage,
                AttackEventData{.provenance = attack, .targetUnitId = target});
            return dispatchEffects(state, event);
        };
        CHECK(hit(1, 3, false).empty());
        auto first = hit(2, 3);
        REQUIRE(first.size() == 1);
        state.units.require(3).vitals.mp = 5;
        applyEffects(state, first);
        CHECK(state.units.require(3).vitals.mp == 0);
        CHECK(owner.vitals.mp == 25);
        CHECK(owner.vitals.hp == 100 + 5 * (rank + 1));
        CHECK(hit(2, 3).empty());
        const int drain = 4 + 2 * rank;
        const int cap = drain + 4;
        applyEffects(state, hit(2, 4));
        CHECK(state.units.require(4).vitals.mp == 80 - drain);
        CHECK(owner.vitals.mp == 20 + cap);
        CHECK(owner.vitals.hp == 100 + (5 + drain) * (rank + 1));
        CHECK(effectAdjustedAttribute(state, 1, BattleAttribute::Attack, 100) == 100 + (5 + drain) * rank);

        addTypedAttributeModifier(state, 1, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 100);
        applyEffects(state, hit(3, 3));
        CHECK(owner.vitals.mp == 20 + cap);
        applyEffects(state, hit(3, 4));
        CHECK(owner.vitals.mp == 20 + 2 * cap);
        CHECK(owner.vitals.hp == 100 + (5 + 2 * drain) * (rank + 1));
        constexpr std::array limits{11, 27, 46};
        CHECK(effectAdjustedAttribute(state, 1, BattleAttribute::Attack, 100) == 100 + limits[rank - 1]);

        // Blocking MP recovery leaves theft and healing intact, even at the battle attack cap.
        seedStatusClock(owner.status, BattleStatusKind::MpBlocked, 30);
        applyEffects(state, hit(4, 4));
        CHECK(state.units.require(4).vitals.mp == 80 - 3 * drain);
        CHECK(owner.vitals.mp == 20 + 2 * cap);
        CHECK(owner.vitals.hp == 100 + (5 + 3 * drain) * (rank + 1));
        CHECK(effectAdjustedAttribute(state, 1, BattleAttribute::Attack, 100) == 100 + limits[rank - 1]);
    }
}

TEST_CASE("Chilian spreads to the nearest three enemies with canonical poison merging",
          "[battle][effect][poison][chilian]")
{
    auto state = makeState();
    state.gridTransform.tileWidth = 10;
    for (int id = 4; id <= 9; ++id)
        state.units.append({makeUnit(id, 1, 1000, 1000)});
    for (int id = 3; id <= 9; ++id)
        state.units.require(id).motion.position = {float((id - 3) * 10), 0, 0};
    state.units.require(7).motion.position = {30, 0, 0};
    state.units.require(8).motion.position = {31, 0, 0};
    state.units.require(9).motion.position = {1, 0, 0};
    state.units.require(9).alive = false;
    seedPoison(state, 3, 14, 75, 15);
    seedPoison(state, 4, 14, 40, 10);
    seedPoison(state, 5, 20, 60, 20);
    seedPoison(state, 6, 7, 90, 30);
    const auto rules = namedRules(
        "[{類型: 命中傳毒, 中毒次數: 3, 生命傷害百分比: 7, 半徑單位: 30, 敵人數: 3}]");
    state.effectRules.append(metadata(137, 3).binding, rules);
    const auto hit = [&](int target, int castId)
    {
        return dispatchPoisonTestEvent(state, 1, EffectEvent::HitBeforeDamage,
            AttackEventData{.provenance = poisonTestAttack(1, 137, castId), .targetUnitId = target});
    };
    const auto dispatched = hit(3, 1);
    REQUIRE(dispatched.size() == 2);
    const auto* equal = state.units.require(4).status.find(BattleStatusKind::Poison);
    REQUIRE(equal);
    CHECK(equal->remainingFrames == 40);
    CHECK(equal->behaviorRuntime[0].intervalFramesRemaining == 10);
    const auto* stronger = state.units.require(5).status.find(BattleStatusKind::Poison);
    REQUIRE(stronger);
    CHECK(poisonDamagePercent(stronger->behavior) == 20);
    CHECK(stronger->remainingFrames == 60);
    const auto* upgraded = state.units.require(6).status.find(BattleStatusKind::Poison);
    REQUIRE(upgraded);
    CHECK(poisonDamagePercent(upgraded->behavior) == 14);
    CHECK(upgraded->remainingFrames == 75);
    CHECK(upgraded->stacks == 3);
    CHECK(upgraded->behaviorRuntime[0].intervalFramesRemaining == 15);
    CHECK_FALSE(state.units.require(2).status.has(BattleStatusKind::Poison));
    CHECK_FALSE(state.units.require(7).status.has(BattleStatusKind::Poison));
    CHECK_FALSE(state.units.require(8).status.has(BattleStatusKind::Poison));
    CHECK_FALSE(state.units.require(9).status.has(BattleStatusKind::Poison));

    CHECK(hit(3, 1).size() == 1);
    CHECK(hit(5, 1).size() == 1); // 同次出招更換命中目標仍不得再次傳毒。
    CHECK(hit(3, 2).size() == 2);
}

TEST_CASE("Chilian seeds clean enemies and respects status protection", "[battle][effect][poison][chilian]")
{
    auto state = makeState();
    state.units.append({makeUnit(4, 1, 1000, 1000)});
    const auto rules = namedRules(
        "[{類型: 命中傳毒, 中毒次數: 3, 生命傷害百分比: 7, 半徑單位: 30, 敵人數: 3}]");
    state.effectRules.append(metadata(137, 3).binding, rules);
    bool primaryBlocked{};
    bool secondaryBlocked{};
    SECTION("正常傳毒") {}
    SECTION("主目標狀態護盾") { primaryBlocked = true; state.units.require(3).status.statusShield = 500; }
    SECTION("次目標狀態護盾") { secondaryBlocked = true; state.units.require(4).status.statusShield = 500; }
    dispatchPoisonTestEvent(state, 1, EffectEvent::HitBeforeDamage,
        AttackEventData{.provenance = poisonTestAttack(1, 137), .targetUnitId = 3});
    CHECK(state.units.require(3).status.has(BattleStatusKind::Poison) == !primaryBlocked);
    CHECK(state.units.require(4).status.has(BattleStatusKind::Poison) == (!primaryBlocked && !secondaryBlocked));
}

TEST_CASE("Huagong merges its poison with other hit poison only on the main projectile",
          "[battle][effect][poison][huagong]")
{
    auto state = makeState();
    const auto rules = namedRules(
        "[{類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 5},"
        " {類型: 命中化功, 中毒次數: 3, 生命傷害百分比: 7, 持續幀數: 100, 每次扣內: 12, 治療內力基準: 100}]");
    state.effectRules.append(metadata(87, 3).binding, rules);
    bool mainHit{};
    SECTION("主擊合併施毒") { mainHit = true; }
    SECTION("副彈僅保留其他施毒") {}
    auto provenance = poisonTestAttack(1, 87);
    provenance.mainHit = mainHit;
    dispatchPoisonTestEvent(state, 1, EffectEvent::HitBeforeDamage,
        AttackEventData{.provenance = provenance, .targetUnitId = 3});
    const auto* poison = state.units.require(3).status.find(BattleStatusKind::Poison);
    REQUIRE(poison);
    CHECK(poisonDamagePercent(poison->behavior) == (mainHit ? 12 : 5));
    CHECK(state.units.require(3).status.has(BattleStatusKind::Huagong) == mainHit);
}

TEST_CASE("Huagong drains poison ticks and heals the actual attacker without blocking MP",
          "[battle][effect][poison][huagong]")
{
    auto state = makeState();
    state.units.require(1).star = 1;
    state.units.require(2).star = 3;
    state.units.require(3).vitals.mp = 40;
    const auto rules = namedRules(
        "[{類型: 命中化功, 中毒次數: 3, 生命傷害百分比: 7, 持續幀數: 100, 每次扣內: 12, 治療內力基準: 100}]");
    state.effectRules.append(metadata(87, 3).binding, rules);
    const auto apply = [&](bool mainHit = true)
    {
        auto provenance = poisonTestAttack(1, 87);
        provenance.mainHit = mainHit;
        return dispatchPoisonTestEvent(state, 1, EffectEvent::HitBeforeDamage,
            AttackEventData{.provenance = provenance, .targetUnitId = 3});
    };
    CHECK(apply(false).empty());
    CHECK_FALSE(state.units.require(3).status.has(BattleStatusKind::Poison));
    CHECK_FALSE(state.units.require(3).status.has(BattleStatusKind::Huagong));
    apply();
    REQUIRE(state.units.require(3).status.has(BattleStatusKind::Poison));
    REQUIRE(state.units.require(3).status.has(BattleStatusKind::Huagong));
    CHECK(state.units.require(3).status.remainingFrames(BattleStatusKind::Huagong) == 100);
    CHECK_FALSE(state.units.require(3).mpBlocked());
    state.units.require(3).status.find(BattleStatusKind::Huagong)->remainingFrames = 50;
    CHECK(apply(false).empty());
    CHECK(state.units.require(3).status.remainingFrames(BattleStatusKind::Huagong) == 50);
    apply();
    CHECK(state.units.require(3).status.remainingFrames(BattleStatusKind::Huagong) == 100);
    CHECK(std::ranges::count(state.units.require(3).status.statuses,
        BattleStatusKind::Huagong, &BattleStatusContribution::kind) == 1);

    const auto damage = [&](EffectDamageOrigin origin, BattleDamageKind kind, bool blocked = false)
    {
        auto attacker = makeEffectUnitSnapshot(state, state.units.require(2));
        const auto victim = makeEffectUnitSnapshot(state, state.units.require(3));
        const auto payload = DamageEventData{.origin = std::move(origin), .attackerBefore = attacker,
            .defenderBefore = victim,
            .finalHpDamage = 10, .damageKind = kind, .blocked = blocked};
        CHECK(dispatchPoisonTestEvent(state, 2, EffectEvent::DamageResolved, payload).empty());
        return dispatchPoisonTestEvent(state, 3, EffectEvent::DamageResolved, payload);
    };
    const auto attack = poisonTestAttack(2, 999);
    const auto poisonOrigin = EffectRuleDamageOrigin{
        .binding = metadata(900, 3).binding,
        .statusContribution = EffectStatusContributionContext{.holderUnitId = 3, .sourceUnitId = 1, .kind = BattleStatusKind::Poison,
            .quantity = 3, .appliedSequence = 1, .producerRuleId = EffectRuleId{900}}};

    SECTION("不同攻擊者星級及目前目標內力")
    {
        damage(attack, BattleDamageKind::Physical);
        CHECK(state.units.require(2).vitals.hp == 290); // (100 - 40) * 3 / 2
        CHECK(state.units.require(1).vitals.hp == 900);
        state.units.require(3).vitals.mp = 1;
        damage(attack, BattleDamageKind::Skill);
        CHECK(state.units.require(2).vitals.hp == 438); // 290 + 297 / 2, rounded down
        state.units.require(3).vitals.mp = 100;
        damage(attack, BattleDamageKind::Physical);
        CHECK(state.units.require(2).vitals.hp == 438);
    }
    SECTION("施術者死亡後仍由攻擊者觸發，且沿用禁療規則")
    {
        state.units.require(1).alive = false;
        damage(attack, BattleDamageKind::Physical);
        CHECK(state.units.require(2).vitals.hp == 290);
        ApplyStatusAction cold;
        cold.status = BattleStatusKind::ColdPoison;
        cold.durationFrames = 100;
        cold.stack = EffectStackPolicy::Replace;
        cold.behavior = catalogStatusBehavior(cold.status);
        applyAt(state, 0, EffectCommand{metadata(5, 2), cold});
        damage(attack, BattleDamageKind::Physical);
        CHECK(state.units.require(2).vitals.hp == 290);
    }
    SECTION("普通中毒跳傷扣內，結算毒傷不扣內也不治療")
    {
        damage(poisonOrigin, BattleDamageKind::Poison);
        CHECK(state.units.require(3).vitals.mp == 28);
        CHECK(state.units.require(2).vitals.hp == 200);
        state.units.require(3).vitals.mp = 5;
        damage(poisonOrigin, BattleDamageKind::Poison);
        CHECK(state.units.require(3).vitals.mp == 0);
        state.units.require(3).vitals.mp = 40;
        damage(EffectRuleDamageOrigin{}, BattleDamageKind::Poison);
        CHECK(state.units.require(3).vitals.mp == 40);
    }
    SECTION("無效命中不治療")
    {
        damage(attack, BattleDamageKind::Physical, true);
        CHECK(state.units.require(2).vitals.hp == 200);
    }
    SECTION("淨化後不再扣內或治療")
    {
        RemoveStatusAction cleanse;
        cleanse.negativeOnly = true;
        applyAt(state, 0, EffectCommand{metadata(87, 3), cleanse});
        CHECK_FALSE(state.units.require(3).status.has(BattleStatusKind::Huagong));
        damage(attack, BattleDamageKind::Physical);
        damage(poisonOrigin, BattleDamageKind::Poison);
        CHECK(state.units.require(2).vitals.hp == 200);
        CHECK(state.units.require(3).vitals.mp == 40);
    }
}

TEST_CASE("Cleansing a permanent modifier cannot hide the next timed expiry", "[battle][effect][expiry]")
{
    auto state = makeState();
    auto& modifiers = state.effectCommands.attributeModifiers;
    ModifyAttributeEffectCommand attack{.attribute = BattleAttribute::Attack, .amount = -10};
    applyAt(state, 1, {metadata(101, 2), attack});
    applyAt(state, 2, {metadata(102, 2), RemoveStatusAction{.negativeOnly = true}});
    REQUIRE(modifiers.empty());

    attack.amount = 15;
    attack.durationFrames = 5;
    applyAt(state, 2, {metadata(103, 2), attack});
    state.effectCommands.expireModifiers(6);
    CHECK(modifiers.size() == 1);
    state.effectCommands.expireModifiers(7);
    CHECK(modifiers.empty());
}
