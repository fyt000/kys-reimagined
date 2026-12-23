#include "EffectCommandTestHelpers.h"
#include "battle/BattleRuntimeState.h"
#include "battle/BattlePresentation.h"
#include "ChessGameplayEffect.h"
#include <format>
#include <yaml-cpp/yaml.h>
#include "battle/BattleCore.h"
#include "battle/BattleCoreEffects.h"
#include "battle/BattleCoreDamage.h"
#include "BattleLogTestHelpers.h"
#include "BattlePresentationTestHelpers.h"
#include "battle/BattleHitResolver.h"
#include "battle/BattlePresentationVisuals.h"
#include "battle/BattleRuntimeSession.h"
#include "battle/BattleRuntimeUnitRecord.h"
#include "battle/BattleStatusSystem.h"
#include "battle/BattleEffectEventBridge.h"
#include "BattleCoreTestHelpers.h"
#include "Find.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <string_view>
#include <utility>
#include <vector>

using namespace KysChess::Battle;
using namespace KysChess;
using namespace BattlePresentationTest;

namespace
{

using Test::SceneTileWidth;
using Test::MaxEffectiveBattleReach;
using Test::TestMinimumVectorNorm;
using Test::ordinaryProjectilePayload;
using Test::seedRuntimeUnits;
using Test::runBattleFrame;

BattleStatusContribution& appendStatus(
    BattleStatusEffectState& effects,
    BattleStatusKind kind,
    int remainingFrames,
    int stacks = 1,
    int potency = 0,
    int sourceUnitId = -1,
    int tickFramesRemaining = 0,
    int maximumFrames = 0)
{
    const auto sequence = effects.nextStatusSequence++;
    BattleStatusContribution status{
        .kind = kind, .source = {.binding = {.ownerUnitId = sourceUnitId}}, .remainingFrames = remainingFrames,
        .stacks = stacks, .appliedSequence = sequence,
    };
    if (kind == BattleStatusKind::Poison || kind == BattleStatusKind::Bleed)
    {
        auto behavior = kind == BattleStatusKind::Poison ? poisonStatusBehavior(potency) : catalogStatusBehavior(kind);
        status = Test::boundStatusBehaviorContribution(kind, std::move(behavior), sourceUnitId,
            8000 + static_cast<int>(kind), stacks, sequence, remainingFrames);
        if (kind == BattleStatusKind::Bleed) status.stackLimit = stacks;
        if (tickFramesRemaining > 0) status.behaviorRuntime.front().intervalFramesRemaining = tickFramesRemaining;
    }
    status.maximumFrames = std::max(remainingFrames, maximumFrames);
    effects.statuses.push_back(std::move(status));
    return effects.statuses.back();
}

void appendOwnerEffectRule(
    BattleRuntimeState& state,
    int ownerUnitId,
    int sourceId,
    KysChess::EffectRule rule)
{
    state.effectRules.append({
        .kind = KysChess::EffectSourceKind::Combo,
        .sourceId = sourceId,
        .ownerUnitId = ownerUnitId,
        .sourceTeam = state.units.require(ownerUnitId).team,
    }, rule);
}

BattleRuntimeUnit teamRuntimeUnit(int id, int team, int hp = 100)
{
    return {.id = id, .team = team, .vitals = {hp, std::max(100, hp), 20, 100}};
}

BattleRuntimeState runtimeFrameState()
{
    auto state = Test::testBattle({teamRuntimeUnit(0, 0), teamRuntimeUnit(1, 1)});
    state.movement.frame = 6;
    state.gridTransform = {SceneTileWidth, 18};
    state.movement.terrain.resize(18);
    state.units.require(0).motion.position = {100, 100};
    state.units.require(1).motion.position = {500, 100};
    for (auto& record : state.units.all())
    {
        record.realRoleId = record.id;
        record.stats.speed = 5;
    }
    return state;
}

BattleRuntimeState knockbackDuel()
{
    auto state = runtimeFrameState();
    auto& source = state.units.require(0);
    auto& target = state.units.require(1);
    source.stats.speed = 0;
    target.stats.speed = 0;
    source.motion.position = {17 * SceneTileWidth, 3 * SceneTileWidth};
    target.motion.position = {18 * SceneTileWidth, 3 * SceneTileWidth};
    target.motion.facing = {-1, 0};
    return state;
}

void strikeTarget(BattleRuntimeState& state, int power = 120)
{
    BattleAttackInstance attack{ordinaryProjectilePayload()};
    attack.id = 10;
    attack.state.attackSourceUnitId = 0;
    attack.state.preferredTargetUnitId = 1;
    attack.state.skillId = 101;
    attack.state.skillMagicPower = power;
    attack.state.totalFrame = 30;
    attack.frame = 29;
    attack.state.operationType = BattleOperationType::Melee;
    attack.state.position = state.units.require(1).motion.position;
    attack.state.velocity = {1, 0};
    Test::appendTrackedAttack(state, std::move(attack));
}
std::vector<const BattleVisualEvent*> semanticCueEvents(
    const BattlePresentationFrame& frame)
{
    std::vector<const BattleVisualEvent*> events;
    for (const auto& event : frame.visualEvents)
    {
        if (event.type == BattleVisualEventType::RoleEffect
            && event.roleEffectType != BattleRoleEffectType::Standard)
        {
            events.push_back(&event);
        }
    }
    return events;
}

EffectCommandMetadata cueEffectMetadata(
    const BattleRuntimeState& state,
    EffectEvent event = EffectEvent::HitBeforeDamage,
    int targetUnitId = 1)
{
    EffectCommandMetadata metadata;
    metadata.binding = {
        .kind = EffectSourceKind::Magic,
        .sourceId = 500,
        .ownerUnitId = 0,
        .sourceTeam = state.units.require(0).team,
    };
    metadata.ruleId = EffectRuleId{ 1 };
    metadata.event = event;
    metadata.targetUnitId = targetUnitId;
    return metadata;
}

// Start at the command reduction phase. The normal frame runner drives any
// subsequent movement, hits and expiry in tests that need them.
BattlePresentationFrame presentEffects(BattleRuntimeState& state, EffectCommands commands)
{
    std::array<std::byte, 8192> storage;
    BattleFrameContext frame(state, {}, storage);
    ++state.movement.frame;
    for (auto& command : commands) command.execution.frame = state.movement.frame;
    CoreDetail::reduceEffectCommandBatches(state, frame, commands);
    CoreDetail::reduceFrameCommands(state, frame, frame.spawns);
    if (!state.pending.damage.empty()) CoreDetail::applyDamageAndLifecycle(state, frame);
    return CoreDetail::finishPresentation(state, frame);
}

std::vector<BattleLogEvent> effectLogs(
    const BattlePresentationFrame& frame,
    BattleStatusSemanticId status)
{
    std::vector<BattleLogEvent> result;
    for (const auto& log : frame.logEvents)
    {
        if (log.statusId == status) result.push_back(log);
    }
    return result;
}

}  // namespace

TEST_CASE("A refreshed ward follows its caster until expiry or death", "[battle][logging][area]")
{
    auto state = runtimeFrameState();
    auto source = cueEffectMetadata(state);
    source.binding.sourceId = DemonSubduingStaffMagicId;
    state.effectSourceNames[{EffectSourceKind::Magic, source.binding.sourceId}] = "測試區域";
    const auto apply = [&]
    {
        BattleAreaEffect area{
            .source = source.binding, .ruleId = source.ruleId,
            .geometry = {.shape = AreaShape::Circle, .radiusTiles = 5},
            .createdFrame = state.movement.frame + 1, .expiresFrameExclusive = state.movement.frame + 4,
            .sourceDeath = AreaSourceDeathPolicy::RemoveImmediately, .merge = AreaMergePolicy::RefreshSameSource,
            .modifiers = {{.kind = AreaModifierKind::ForcedMoveImmunity, .relation = EffectTeamFilter::Ally}},
        };
        return presentEffects(state, {{source, area}});
    };
    const auto created = effectLogs(apply(), BattleStatusSemanticId::AreaCreated);
    REQUIRE(created.size() == 1);
    CHECK(created.front().amount == 3);
    CHECK(created.front().sourceUnitId == 0);
    CHECK(created.front().semanticSourceName == "測試區域");
    CHECK(created.front().semanticSourceKind == "magic");
    auto& caster = state.units.require(0);
    caster.motion.position = {180, 210};
    const auto second = apply();
    const auto refreshed = effectLogs(second, BattleStatusSemanticId::AreaRefreshed);
    REQUIRE(refreshed.size() == 1);
    CHECK(refreshed.front().effectId == created.front().effectId);
    REQUIRE(second.areas.size() == 1);
    CHECK(second.areas.front().style == BattleAreaVisualStyle::ProtectiveWard);
    CHECK(second.areas.front().center.x == 180);
    CHECK(second.areas.front().center.y == 210);
    CHECK(second.areas.front().radiusTiles == 5);

    SECTION("expiry")
    {
        for (int i = 0; i < 2; ++i)
            CHECK(effectLogs(runBattleFrame(state), BattleStatusSemanticId::AreaRemoved).empty());
    }
    SECTION("source death")
    {
        state.pending.damage.push_back({.request = {.attackerUnitId = 1, .defenderUnitId = 0,
            .baseDamage = 10000, .modifierPass = DamageModifierPass::None}});
    }
    const auto frame = runBattleFrame(state);
    const auto removed = effectLogs(frame, BattleStatusSemanticId::AreaRemoved);
    REQUIRE(removed.size() == 1);
    CHECK(removed.front().effectId == created.front().effectId);
    CHECK(removed.front().semanticSourceName == "測試區域");
    CHECK(removed.front().frame == state.movement.frame);
    CHECK(frame.areas.empty());
    CHECK(state.areas.active.empty());
}

TEST_CASE("A fixed sand area stays at the impact point", "[battle][frame_runner][area_visual]")
{
    auto state = runtimeFrameState();
    state.areas.active.push_back({
        .id = {10},
        .source = {.kind = EffectSourceKind::Magic, .sourceId = YellowSandWhipMagicId, .ownerUnitId = 0, .sourceTeam = 0},
        .geometry = {.radiusTiles = 6},
        .fixedPosition = Pointf{240, 270},
        .createdFrame = state.movement.frame, .expiresFrameExclusive = state.movement.frame + 100,
    });
    for (int x : {100, 200})
    {
        state.units.require(0).motion.position.x = static_cast<float>(x);
        const auto frame = runBattleFrame(state);
        REQUIRE(frame.areas.size() == 1);
        const auto& sand = frame.areas.front();
        CHECK(sand.style == BattleAreaVisualStyle::Sand);
        CHECK(sand.center.x == 240);
        CHECK(sand.center.y == 270);
        CHECK(sand.radiusTiles == 6);
        CHECK(sand.tileWidth == SceneTileWidth);
    }
}

TEST_CASE("Cleansing logs each removed effect and flashes once only on success", "[battle][logging][effect_cue]")
{
    auto state = runtimeFrameState();
    auto source = cueEffectMetadata(state);
    state.effectSourceNames[{EffectSourceKind::Magic, 500}] = "測試狀態";
    const auto applied = presentEffects(state, {
        {source, ApplyStatusAction{.status = BattleStatusKind::Stun, .durationFrames = 30, .stack = EffectStackPolicy::Refresh}},
        {source, ModifyAttributeEffectCommand{.attribute = BattleAttribute::Speed, .amount = -20,
            .operation = AttributeOperation::PercentAdd, .durationFrames = 30}},
    });
    CHECK(semanticCueEvents(applied).empty());
    const EffectCommand cleanse{source, RemoveStatusAction{.negativeOnly = true}};
    const auto frame = presentEffects(state, {cleanse});
    const auto removed = effectLogs(frame, BattleStatusSemanticId::StatusRemoved);
    REQUIRE(removed.size() == 2);
    for (const auto& log : removed)
    {
        CHECK(log.sourceUnitId == 0);
        CHECK(log.targetUnitId == 1);
        CHECK(log.semanticSourceName == "測試狀態");
    }
    const auto cues = semanticCueEvents(frame);
    REQUIRE(cues.size() == 1);
    CHECK(cues.front()->commonVfx == BattleCommonVfx::CueCleanse);
    CHECK_FALSE(state.units.require(1).controlled());
    CHECK(state.effectCommands.attributeModifiers.empty());
    const auto empty = presentEffects(state, {cleanse});
    CHECK(semanticCueEvents(empty).empty());
    CHECK(effectLogs(empty, BattleStatusSemanticId::StatusRemoved).empty());
}

TEST_CASE("Refreshing an impact stun credits the skill only for time added", "[battle][logging][status]")
{
    auto state = runtimeFrameState();
    auto& target = state.units.require(1);
    KysChess::Battle::Test::seedStatusClock(target.status, BattleStatusKind::Stun, 5);
    const ApplyStatusAction stun{.status = BattleStatusKind::Stun, .durationFrames = 30, .stack = EffectStackPolicy::Refresh};
    const auto frame = presentEffects(state, {{cueEffectMetadata(state), stun}});
    const auto logs = effectLogs(frame, BattleStatusSemanticId::Stun);
    REQUIRE(logs.size() == 1);
    CHECK(logs.front().amount == 25);
    CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 30);
}

TEST_CASE("The last mark stuns once and reports the consumed stack", "[battle][logging][status]")
{
    auto state = runtimeFrameState();
    auto source = cueEffectMetadata(state);
    const auto& mark = appendStatus(state.units.require(1).status, BattleStatusKind::SevenStarMark, 150, 1, 0, 0);
    source.statusContribution = EffectStatusContributionContext{
        .holderUnitId = 1, .sourceUnitId = 0, .kind = mark.kind, .quantity = 1, .appliedSequence = mark.appliedSequence,
    };
    const ApplyStatusAction stun{.status = BattleStatusKind::Stun, .durationFrames = 30, .stack = EffectStackPolicy::Refresh};
    const EffectCommand command{source, ConsumeThisStatusAction{.whenDepleted = stun}};
    const auto frame = presentEffects(state, {command});
    const auto consumed = effectLogs(frame, BattleStatusSemanticId::StatusConsumed);
    REQUIRE(consumed.size() == 1);
    CHECK(consumed.front().previousAmount == 1);
    CHECK(consumed.front().newAmount == 0);
    CHECK(effectLogs(frame, BattleStatusSemanticId::Stun).size() == 1);
    CHECK(state.units.require(1).controlled());
    const auto noop = presentEffects(state, {command});
    CHECK(effectLogs(noop, BattleStatusSemanticId::StatusConsumed).empty());
    CHECK(effectLogs(noop, BattleStatusSemanticId::Stun).empty());
}

TEST_CASE("Capped modifiers report changed amounts and refreshes", "[battle][logging][modifier]")
{
    auto state = runtimeFrameState();
    const int duration = GENERATE(0, 30);
    const bool damage = GENERATE(false, true);
    const auto apply = [&](int amount)
    {
        EffectCommand command{cueEffectMetadata(state)};
        if (damage)
            command.value = ModifyDamageEffectCommand{.amount = amount, .operation = DamageModifierOperation::PercentAdd,
                .durationFrames = duration, .stack = EffectStackPolicy::AddStack, .stackLimit = 1};
        else
            command.value = ModifyAttributeEffectCommand{.attribute = BattleAttribute::Attack, .amount = amount,
                .durationFrames = duration, .stack = EffectStackPolicy::AddStack, .stackLimit = 1};
        const auto status = damage ? BattleStatusSemanticId::DamageModifier : BattleStatusSemanticId::AttributeModifier;
        return effectLogs(presentEffects(state, {command}), status);
    };
    CHECK(apply(20).size() == 1);
    CHECK(apply(20).empty() == (duration == 0));
    const auto changed = apply(40);
    REQUIRE(changed.size() == 1);
    CHECK(changed.front().amount == 40);
    CHECK(changed.front().stackCount == 1);
    std::string expected = damage ? "輸出傷害百分比+40%" : "攻擊數值+40";
    if (duration) expected += "（0.5秒）";
    CHECK(BattleLogTest::joinSegments(changed.front().segments) == expected);
}

TEST_CASE("Refreshed absorption settles once even when empty", "[battle][logging][absorption]")
{
    auto state = runtimeFrameState();
    const EffectCommand command{cueEffectMetadata(state, EffectEvent::AttackCommitted, 0),
        StartDamageAbsorptionAction{.absorbedPct = 40, .durationFrames = 2, .enemyCount = 1}};
    state.effectSourceNames[{EffectSourceKind::Magic, 500}] = "吸收測試";
    for (int repeat = 0; repeat < 2; ++repeat)
    {
        const auto logs = effectLogs(presentEffects(state, {command}), BattleStatusSemanticId::DamageAbsorption);
        REQUIRE(logs.size() == 1);
        CHECK(logs.front().amount == 40);
        CHECK(logs.front().semanticSourceName == "吸收測試");
    }
    CHECK(effectLogs(runBattleFrame(state), BattleStatusSemanticId::DamageAbsorptionEnded).empty());
    const auto ended = effectLogs(runBattleFrame(state), BattleStatusSemanticId::DamageAbsorptionEnded);
    REQUIRE(ended.size() == 1);
    CHECK(ended.front().amount == 0);
    CHECK(ended.front().semanticSourceName == "吸收測試");
    CHECK(effectLogs(runBattleFrame(state), BattleStatusSemanticId::DamageAbsorptionEnded).empty());
}

TEST_CASE("Blocks and single hit caps consume and report one charge", "[battle][logging][status][charge]")
{
    const auto kind = GENERATE(BattleStatusKind::DamageBlockLayer, BattleStatusKind::SingleHitCapLayer);
    const int damage = GENERATE(20, 50);
    auto state = runtimeFrameState();
    state.effectSourceNames[{EffectSourceKind::Magic, 500}] = "護身測試";
    const bool block = kind == BattleStatusKind::DamageBlockLayer;
    const auto behavior = block ? Test::damageBlockStatusBehavior() : Test::singleHitCapStatusBehavior(30);
    presentEffects(state, {{cueEffectMetadata(state), ApplyStatusAction{.status = kind, .behavior = behavior}}});
    state.pending.damage.push_back({.request = {.attackerUnitId = 0, .defenderUnitId = 1,
        .baseDamage = damage, .modifierPass = DamageModifierPass::None}});
    const auto logs = effectLogs(runBattleFrame(state), BattleStatusSemanticId::StatusConsumed);
    REQUIRE(logs.size() == 1);
    CHECK(logs.front().semanticSourceName == "護身測試");
    CHECK(logs.front().amount == 1);
    CHECK(logs.front().newAmount == 0);
    CHECK_FALSE(state.units.require(1).status.has(kind));
    CHECK(state.units.require(1).vitals.hp == 100 - (block ? 0 : std::min(damage, 30)));
}

TEST_CASE("Forced movement logs only applied impulses", "[battle][logging][force_move]")
{
    const auto direction = GENERATE(ForceMoveDirection::AwayFromSource, ForceMoveDirection::TowardSource);
    const bool immune = GENERATE(false, true);
    auto state = runtimeFrameState();
    const auto metadata = cueEffectMetadata(state);
    if (immune)
    {
        createArea(state, {
            .source = metadata.binding, .geometry = {.shape = AreaShape::Circle, .radiusTiles = 100},
            .createdFrame = state.movement.frame, .expiresFrameExclusive = state.movement.frame + 100,
            .modifiers = {{.kind = AreaModifierKind::ForcedMoveImmunity,
                .relation = EffectTeamFilter::Any, .blockedDirection = direction}},
        });
    }
    const ForceMoveAction move{.direction = direction, .distanceTiles = 3, .lockFrames = 10};
    const auto logs = effectLogs(presentEffects(state, {{metadata, move}}), BattleStatusSemanticId::Knockback);
    REQUIRE(logs.size() == (immune ? 0 : 1));
    if (!immune) CHECK(logs.front().amount == 3 * SceneTileWidth);
}

TEST_CASE("Status cues appear on the first positive stack and respect protection priority", "[battle][effect_cue]")
{
    auto state = runtimeFrameState();
    const auto source = cueEffectMetadata(state);
    const EffectCommand spirit{source, ApplyStatusAction{.status = BattleStatusKind::BattleSpirit,
        .stack = EffectStackPolicy::AddStack, .stackLimit = 5, .behavior = Test::battleSpiritStatusBehavior(10, 1)}};
    const EffectCommand guard{source, ModifyAttributeEffectCommand{.attribute = BattleAttribute::BlockChance, .amount = 20,
        .durationFrames = 60, .stack = EffectStackPolicy::Refresh}};

    SECTION("harmful statuses and initialization stay silent")
    {
        auto opening = guard;
        opening.metadata.event = EffectEvent::BattleInitialized;
        auto frame = presentEffects(state, {opening, {source, poisonApplication(3, 10)}});
        CHECK(state.units.require(1).status.has(BattleStatusKind::Poison));
        CHECK(semanticCueEvents(frame).empty());
    }
    SECTION("first stack")
    {
        const auto first = presentEffects(state, {spirit});
        const auto cues = semanticCueEvents(first);
        REQUIRE(cues.size() == 1);
        CHECK(cues.front()->commonVfx == BattleCommonVfx::CuePositive);
        CHECK(cues.front()->color.r == 255);
        CHECK(cues.front()->color.g == 204);
        CHECK(cues.front()->color.b == 96);
        CHECK_FALSE(Test::hasVisualEvent(first, BattleVisualEventType::FloatingText));
        CHECK(semanticCueEvents(presentEffects(state, {spirit})).empty());
    }
    SECTION("protection wins over a simultaneous buff, then refreshes silently")
    {
        const auto first = presentEffects(state, {spirit, guard});
        const auto cues = semanticCueEvents(first);
        REQUIRE(cues.size() == 1);
        CHECK(cues.front()->targetUnitId == 1);
        CHECK(cues.front()->color.r == 112);
        CHECK(cues.front()->color.g == 224);
        CHECK(cues.front()->color.b == 255);
        CHECK(semanticCueEvents(presentEffects(state, {guard})).empty());
    }
}

TEST_CASE("Guaranteed hit flashes once per recipient", "[battle][ultimate][effect_cue]")
{
    auto state = runtimeFrameState();
    const ModifyAttributeEffectCommand buff{.attribute = BattleAttribute::GuaranteedHit, .amount = 1,
        .operation = AttributeOperation::Override, .durationFrames = 100, .stack = EffectStackPolicy::Refresh};
    const EffectCommands commands{
        {cueEffectMetadata(state, EffectEvent::AttackCommitted, 0), buff},
        {cueEffectMetadata(state, EffectEvent::AttackCommitted, 1), buff},
    };
    const auto frame = presentEffects(state, commands);
    const auto cues = semanticCueEvents(frame);
    REQUIRE(cues.size() == 2);
    CHECK(cues[0]->targetUnitId != cues[1]->targetUnitId);
    for (const auto* cue : cues)
    {
        CHECK(cue->durationFrames == 12);
        CHECK(cue->commonVfx == BattleCommonVfx::CueSword);
    }
    CHECK(semanticCueEvents(presentEffects(state, commands)).empty());
}

TEST_CASE("A continuously maintained one-frame buff stays silent", "[battle][effect_cue][logging]")
{
    auto state = runtimeFrameState();
    const EffectCommand buff{cueEffectMetadata(state, EffectEvent::FrameAdvanced),
        ModifyAttributeEffectCommand{.attribute = BattleAttribute::Attack, .amount = 150,
            .durationFrames = 1, .stack = EffectStackPolicy::Refresh}};
    for (int i = 0; i < 3; ++i)
    {
        const auto frame = presentEffects(state, {buff});
        CHECK(semanticCueEvents(frame).empty());
        CHECK(effectLogs(frame, BattleStatusSemanticId::AttributeModifier).empty());
        CHECK(BattleEffectCommandSystem::queryAttribute(state, {.unitId = 1, .attribute = BattleAttribute::Attack,
            .baseValue = 100, .frame = state.movement.frame}) == 250);
    }
}

TEST_CASE("BattleRuntimeState_RunFrame_DelaysDualWieldSpawnAndAddsAttackBlock", "[battle][frame_runner][runtime][ownership]")
{
    auto runtime = runtimeFrameState();
    runtime.random = BattleRuntimeRandom(5489u);
    auto request = Test::attackSpawnRequest();
    request.initial.preferredTargetUnitId = 1;
    request.initial.requirePreferredTarget = true;
    request.initial.skillName = "左右互搏";
    request.initial.skillMagicType = 2;
    request.initial.castSubrequestKind = BattleAttackCastSubrequestKind::DualWieldFollowUp;
    request.initial.roleAttackEchoActType = 7;
    request.spawnDelayFrames = 2;
    request.attackerDualWieldBlockGainChancePct = 50;
    runtime.units.require(0).shield = 30;
    Test::queueTrackedAttack(runtime, request);

    for (int delay : {1, 0})
    {
        const auto waiting = runBattleFrame(runtime);
        REQUIRE(runtime.pending.attacks.size() == 1);
        CHECK(runtime.pending.attacks[0].spawnDelayFrames == delay);
        CHECK(runtime.attacks.active.empty());
        CHECK(runtime.units.require(0).shield == 30);
        CHECK(runtime.units.require(0).damage.dualWieldBlocksRemaining == 0);
        CHECK(waiting.visualEvents.empty());
    }
    const auto third = runBattleFrame(runtime);
    CHECK(runtime.pending.attacks.empty());
    REQUIRE(runtime.attacks.active.size() == 1);
    CHECK(runtime.units.require(0).shield == 30);
    CHECK(runtime.units.require(0).damage.dualWieldBlocksRemaining == 1);
    CHECK(runtime.random.rawDrawCount() == 1);
    CHECK(std::ranges::any_of(third.logEvents, [](const BattleLogEvent& event)
        {
            return BattleLogTest::textOf(event) == "左右互搏·互搏抵擋+1";
        }));
    CHECK(std::ranges::any_of(third.visualEvents, [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::RoleAttackEcho
                && event.sourceUnitId == 0
                && event.targetUnitId == 1
                && event.animationActType == 7;
        }));

    auto cappedRequest = request;
    cappedRequest.spawnDelayFrames = 0;
    Test::queueTrackedAttack(runtime, std::move(cappedRequest));
    const auto capped = runBattleFrame(runtime);
    CHECK(runtime.units.require(0).damage.dualWieldBlocksRemaining == 1);
    CHECK(runtime.random.rawDrawCount() == 1);
    CHECK(std::ranges::none_of(capped.logEvents, [](const BattleLogEvent& event)
        {
            return BattleLogTest::textOf(event) == "左右互搏·互搏抵擋+1";
        }));
}

TEST_CASE("Skill knockback interrupts a dash and travels through units over the specified frames",
    "[battle][frame_runner][runtime][force_move]")
{
    auto state = knockbackDuel();
    auto blocker = teamRuntimeUnit(2, 1);
    const auto origin = state.units.require(1).motion.position;
    blocker.motion.position = origin + Pointf{18, 0};
    state.units.append({std::move(blocker)});
    auto& motion = state.units.require(1).motion;
    motion.movementDashFrames = 5;
    motion.movementDashCooldown = 18;
    motion.velocity = {0, 10};
    presentEffects(state, {{cueEffectMetadata(state), ForceMoveAction{.distanceTiles = 1, .lockFrames = 3}}});

    runBattleFrame(state);
    CHECK(motion.movementDashFrames == 0);
    CHECK(motion.knockbackFrames == 2);
    CHECK(motion.knockbackControlFrames == 3);
    runBattleFrame(state);
    runBattleFrame(state);
    CHECK(motion.position.x == Catch::Approx(origin.x + SceneTileWidth));
    CHECK(motion.position.y == Catch::Approx(origin.y));
    CHECK(motion.movementDashCooldown > 0);
}

TEST_CASE("Hit impulses combine with skill knockback once and preserve facing through stun",
    "[battle][runtime_session][ownership][force_move]")
{
    auto state = knockbackDuel();
    auto& defender = state.units.require(1);
    defender.stats.speed = 10;
    int duration = 1;
    float speed = 1;
    float distance = 1;
    SECTION("Ordinary hit") {}
    SECTION("A second impulse extends control and adds its remaining travel")
    {
        appendOwnerEffectRule(state, 0, 9001, Test::namedRules(
            "[{類型: 機率命中擊退, 機率百分比: 100, 距離像素: 7, 鎖定幀數: 4}]").front());
        duration = 4;
        speed = 2.15f;
        distance = 8;
    }
    SECTION("Dash attack resists the hit while stunned")
    {
        appendOwnerEffectRule(state, 1, 9002, Test::namedRules("[{類型: 滑步攻擊}]").front());
        BattleActionPlanSeed plan;
        plan.normalSkill.id = 101;
        defender.stats.speed = 0;
        defender.actionPlan = std::move(plan);
        Test::seedStatusClock(defender.status, BattleStatusKind::Stun, 100);
        strikeTarget(state);
        runBattleFrame(state);
        const auto& motion = defender.motion;
        CHECK(motion.position.x == Catch::Approx(18 * SceneTileWidth));
        CHECK(motion.velocity.x == 0);
        CHECK(motion.knockbackFrames == 0);
        CHECK(motion.knockbackControlFrames == 0);
        return;
    }

    strikeTarget(state);
    BattleRuntimeSession session(std::move(state));
    session.runFrame();
    const auto& target = session.runtime().units.require(1);
    const auto& motion = target.motion;
    const float start = motion.position.x;
    CHECK(motion.velocity.x == Catch::Approx(speed));
    CHECK(motion.knockbackFrames == duration);
    CHECK(motion.knockbackControlFrames == duration + 1);
    CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 5);

    for (int step = 1; step <= duration; ++step)
    {
        session.runFrame();
        CHECK(session.runtime().attacks.active.empty());
        CHECK(motion.knockbackFrames == duration - step);
        CHECK(motion.knockbackControlFrames == duration + 1 - step);
        CHECK(motion.facing.x == Catch::Approx(-1));
        CHECK(motion.facing.y == 0);
        CHECK(target.status.remainingFrames(BattleStatusKind::Stun) == 5 - step);
        if (step == 1)
        {
            CHECK(motion.position.x == Catch::Approx(start + speed));
            CHECK(motion.velocity.x == Catch::Approx(speed - 0.1f).margin(0.0001));
        }
    }
    CHECK(motion.position.x == Catch::Approx(start + distance));
    session.runFrame();
    CHECK(motion.knockbackControlFrames == 0);
}
TEST_CASE("A consumed status cannot bypass defence or amplify the hit that consumed it",
    "[battle][frame_runner][runtime][status][liveness]")
{
    auto damage = [](bool withStatus)
    {
        auto state = knockbackDuel();
        auto& attacker = state.units.require(0);
        auto& defender = state.units.require(1);
        attacker.stats.attack = 100;
        attacker.motion.facing = {1, 0};
        defender.stats.defence = 100;
        defender.vitals.hp = defender.vitals.maxHp = 1000;
        if (withStatus)
        {
            auto behavior = std::make_shared<StatusBehaviorDefinition>();
            auto add = [&](EffectSelectorKind selector, EffectAction action)
            {
                behavior->rules.push_back({.id = EffectRuleId{behavior->rules.size() + 1},
                    .event = EffectEvent::HitBeforeDamage,
                    .observation = EffectObservationScope::StatusHolderEventSource,
                    .selector = {.kind = selector}, .actions = {std::move(action)}});
            };
            add(EffectSelectorKind::StatusHolder, ConsumeThisStatusAction{});
            add(EffectSelectorKind::HitTarget, ModifyDamageAction{.stage = DamageModifierStage::BeforeDefense,
                .channel = DamageChannel::All, .amount = {.flat = 100}, .operation = DamageModifierOperation::IgnoreDefensePercent});
            add(EffectSelectorKind::HitTarget, ModifyDamageAction{.stage = DamageModifierStage::Final,
                .channel = DamageChannel::All, .amount = {.flat = 100}, .operation = DamageModifierOperation::PercentAdd});
            attacker.status.statuses.push_back(Test::boundStatusBehaviorContribution(
                BattleStatusKind::TrueQi, behavior, 0, 9100));
        }
        strikeTarget(state, 200);
        const auto amounts = damageLogAmountsFor(runBattleFrame(state), 1);
        REQUIRE(amounts.size() == 1);
        CHECK_FALSE(attacker.status.has(BattleStatusKind::TrueQi));
        return amounts.front();
    };
    const int baseline = damage(false);
    REQUIRE(baseline > 0);
    CHECK(damage(true) == baseline);
}
TEST_CASE("Movement previews do not roll or activate delivery traits", "[battle][runtime_session][movement]")
{
    auto runtime = runtimeFrameState();
    for (auto& record : runtime.units.all())
    {
        record.stats.speed = 0;
        record.animation.cooldown = 60;
    }
    BattleActionPlanSeed plan;
    plan.normalSkill.id = 101;
    runtime.units.require(0).actionPlan = std::move(plan);
    appendOwnerEffectRule(runtime, 0, 9002, Test::namedRules("[{類型: 滑步攻擊}]").front());

    const auto before = runtime.random.rawDrawCount();
    runBattleFrame(runtime);
    CHECK(runtime.random.rawDrawCount() == before);
}

TEST_CASE("BattleRuntimeSession_RunFrame_RetreatThenApproachDoesNotFlipFacing", "[battle][runtime_session][ownership]")
{
    auto runtime = runtimeFrameState();
    auto& attacker = runtime.units.require(0);
    attacker.motion.position = { 17.0f * static_cast<float>(SceneTileWidth), 3.0f * static_cast<float>(SceneTileWidth), 0 };
    attacker.motion.facing = { 1, 0, 0 };
    attacker.motion.velocity = {};
    attacker.stats.speed = 220;
    runtime.units.require(1).motion.position = { 22.0f * static_cast<float>(SceneTileWidth), 8.0f * static_cast<float>(SceneTileWidth), 0 };

    auto& physics = attacker.motion;
    physics.movementDashCooldown = 18;
    bool movementDash = false;
    SECTION("Post-attack retreat")
    {
        physics.postDashRetreatVelocity = { -4, 0, 0 };
        physics.postDashRetreatFrames = 2;
    }
    SECTION("Movement retreat dash")
    {
        movementDash = true;
        attacker.motion.velocity = { -4, 0, 0 };
        physics.movementDashFrames = 2;
    }

    BattleRuntimeSession session(std::move(runtime));

    session.runFrame();

    const auto& retreated = session.runtime().units.require(0);
    CHECK(retreated.motion.velocity.x < 0.0f);
    CHECK(retreated.motion.facing.x == Catch::Approx(1.0f));
    CHECK(retreated.motion.facing.y == Catch::Approx(0.0f));
    float retreatX = retreated.motion.position.x;
    if (movementDash)
    {
        session.runFrame();
        const auto& landed = session.runtime().units.require(0);
        CHECK(landed.motion.position.x < retreatX);
        CHECK(landed.motion.velocity.x == 0.0f);
        retreatX = landed.motion.position.x;
    }

    session.runFrame();

    CHECK(retreated.motion.position.x > retreatX);
    CHECK(retreated.motion.velocity.x == Catch::Approx(0.0f));
    CHECK(retreated.motion.facing.x == Catch::Approx(1.0f));
    CHECK(retreated.motion.facing.y == Catch::Approx(0.0f));
}

TEST_CASE("The frame advances independent cooldowns, protection and resource recovery", "[battle][frame_runner][unit]")
{
    auto state = runtimeFrameState();
    auto& owner = state.units.require(0);
    owner.damage.dualWieldBlocksRemaining = 1;
    owner.shield = 12;
    owner.invincible = 4;
    Test::seedStatusClock(owner.status, BattleStatusKind::Stun, 3, 9);
    Test::seedStatusClock(owner.status, BattleStatusKind::MpBlocked, 2);
    Test::addTypedAttributeModifier(state, 0, BattleAttribute::MpRecoveryBonus, AttributeOperation::PercentagePointAdd, 100);
    auto& other = state.units.require(1);
    other.animation.cooldown = 1;
    other.animation.operation = BattleOperationType::RangedProjectile;
    other.animation.actType = 2;
    other.physicalPower = 4;

    runBattleFrame(state);
    CHECK(owner.invincible == 3);
    CHECK(owner.status.remainingFrames(BattleStatusKind::Stun) == 2);
    CHECK(owner.status.find(BattleStatusKind::Stun)->maximumFrames == 9);
    CHECK(owner.shield == 12);
    CHECK(owner.damage.dualWieldBlocksRemaining == 1);
    CHECK(owner.vitals.mp == 20);
    CHECK(other.animation.cooldown == 0);
    CHECK(other.animation.actType == -1);
    CHECK_FALSE(other.animation.acting());
    CHECK(other.vitals.mp == 21);
    CHECK(other.physicalPower == 5);
}
TEST_CASE("BattleFrameRunner_AdvanceFrame_ConvertsPoisonTickToDamageTransaction", "[battle][frame_runner][runtime][unit]")
{
    auto state = runtimeFrameState();
    state.movement.frame = 30;

    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        teamRuntimeUnit(1, 1, 80),
    });
    appendStatus(state.units.require(1).status, BattleStatusKind::Poison, 3, 2, 10, 0, 1);

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{ 8 });
    CHECK(damageLogSourceIdsFor(result, 1) == std::vector<int>{ 0 });
    CHECK(state.units.require(1).vitals.hp == 72);
    REQUIRE(state.units.require(1).status.find(BattleStatusKind::Poison));
    CHECK(state.units.require(1).status.find(BattleStatusKind::Poison)->stacks == 1);
    CHECK(state.units.require(1).status.find(BattleStatusKind::Poison)->remainingFrames == 2);
}

TEST_CASE("BattleFrameRunner_XuanmingSettlesTheCanonicalPoisonSchedule", "[battle][frame_runner][runtime][effect][poison]")
{
    auto state = runtimeFrameState();
    state.movement.frame = 40;
    auto target = teamRuntimeUnit(1, 1, 101);
    target.vitals.maxHp = 200;
    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        target,
        teamRuntimeUnit(7, 0),
    });
    auto& poison = state.units.require(1).status;
    // Two of the three charges can fire in the 65 remaining frames.
    appendStatus(poison, BattleStatusKind::Poison, 65, 3, 10, 7);
    state.effectRules.append({ .kind = EffectSourceKind::Magic, .sourceId = 21, .ownerUnitId = 0, .sourceTeam = 0 },
        Test::namedRules("[{類型: 全體引毒再施毒, 中毒次數: 5, 生命傷害百分比: 10}]"));
    const CastEventData cast{ .provenance = { .sourceUnitId = 0, .magicId = 21, .ultimate = true },
        .targetUnitId = 1 };
    const auto result = presentEffects(state, dispatchEffects(state,
        { .frame = 41, .ownerUnitId = 0 }, EffectEvent::AttackCommitted, cast));

    CHECK(state.movement.frame == 41);
    CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{ 19 });
    CHECK(damageLogSourceIdsFor(result, 1) == std::vector<int>{ 0 });
    const auto damage = std::ranges::find(result.logEvents, BattleLogEventType::Damage, &BattleLogEvent::type);
    REQUIRE(damage != result.logEvents.end());
    CHECK(damage->damageKind == BattleDamageKind::Poison);
    CHECK(damage->statusId == BattleStatusSemanticId::None);
    CHECK(state.units.require(1).vitals.hp == 82);
    const auto* poisonAfterPayload = state.units.require(1).status.find(BattleStatusKind::Poison);
    REQUIRE(poisonAfterPayload);
    CHECK(poisonAfterPayload->remainingFrames == 150);
    CHECK(poisonAfterPayload->stacks == 5);
    CHECK(poisonDamagePercent(poisonAfterPayload->behavior) == 10);
    CHECK(poisonAfterPayload->source.binding.ownerUnitId == 0);

    const auto payload = std::ranges::find(
        result.logEvents,
        BattleStatusSemanticId::PoisonPayload,
        &BattleLogEvent::statusId);
    REQUIRE(payload != result.logEvents.end());
    CHECK(payload->sourceUnitId == 0);
    CHECK(payload->targetUnitId == 1);
    CHECK(payload->amount == 10);
    CHECK(payload->secondaryAmount == 5);

    const auto applied = std::ranges::find(
        result.logEvents,
        BattleStatusSemanticId::Poison,
        &BattleLogEvent::statusId);
    REQUIRE(applied != result.logEvents.end());
    CHECK(applied->sourceUnitId == 0);
    CHECK(applied->targetUnitId == 1);
    CHECK(applied->amount == 10);
    CHECK(BattleLogTest::joinSegments(applied->segments) == "中毒10%（2.5秒）");
}

TEST_CASE("BattleFrameRunner_PoisonPayloadIsReportedWhenStrongerPoisonPreventsApplication", "[battle][frame_runner][runtime][effect][poison][report]")
{
    auto state = runtimeFrameState();
    state.movement.frame = 40;
    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        teamRuntimeUnit(1, 1),
        teamRuntimeUnit(7, 0),
    });
    auto& poison = state.units.require(1).status;
    appendStatus(poison, BattleStatusKind::Poison, 90, 3, 12, 7);
    const auto result = presentEffects(state, {{cueEffectMetadata(state), poisonApplication(3, 7)}});

    const auto* poisonAfterWeakerPayload = state.units.require(1).status.find(BattleStatusKind::Poison);
    REQUIRE(poisonAfterWeakerPayload);
    CHECK(poisonAfterWeakerPayload->stacks == 3);
    CHECK(poisonDamagePercent(poisonAfterWeakerPayload->behavior) == 12);
    CHECK(poisonAfterWeakerPayload->source.binding.ownerUnitId == 7);
    const auto payloads = effectLogs(result, BattleStatusSemanticId::PoisonPayload);
    REQUIRE(payloads.size() == 1);
    CHECK(payloads.front().amount == 7);
    CHECK(payloads.front().secondaryAmount == 3);
    CHECK(effectLogs(result, BattleStatusSemanticId::Poison).empty());
}

TEST_CASE("BattleFrameRunner_MpDrainReportsActualRemovedAndRestoredDeltas", "[battle][frame_runner][runtime][effect][resource][report]")
{
    auto state = runtimeFrameState();
    state.movement.frame = 7;
    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        teamRuntimeUnit(1, 1),
    });
    state.units.require(0).vitals.mp = 95;
    state.units.require(1).vitals.mp = 12;

    const auto result = presentEffects(state, {{cueEffectMetadata(state, EffectEvent::DamageResolved),
        ChangeResourceEffectCommand{.resource = BattleResource::Mp, .amount = 20, .kind = ResourceChangeKind::Drain}}});

    CHECK(state.units.require(0).vitals.mp == 100);
    CHECK(state.units.require(1).vitals.mp == 0);
    const auto drained = std::ranges::find(
        result.logEvents,
        BattleStatusSemanticId::MagicPointsDrained,
        &BattleLogEvent::statusId);
    REQUIRE(drained != result.logEvents.end());
    CHECK(drained->type == BattleLogEventType::Status);
    CHECK(drained->sourceUnitId == 0);
    CHECK(drained->targetUnitId == 1);
    CHECK(drained->amount == 12);
    CHECK(drained->resourceId == BattleResourceSemanticId::MagicPoints);

    const auto restored = std::ranges::find_if(
        result.logEvents,
        [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Heal
                && event.resourceId == BattleResourceSemanticId::MagicPoints;
        });
    REQUIRE(restored != result.logEvents.end());
    CHECK(restored->sourceUnitId == 0);
    CHECK(restored->targetUnitId == 0);
    CHECK(restored->amount == 5);
}

TEST_CASE("The strongest enemy debuff reports changes per attribute as owners leave",
    "[battle][frame_runner][enemy-top-debuff][report]")
{
    auto state = runtimeFrameState();
    auto target = teamRuntimeUnit(1, 1);
    target.stats = {40, 30};
    seedRuntimeUnits(state, {teamRuntimeUnit(0, 0), target, teamRuntimeUnit(2, 0),
        teamRuntimeUnit(3, 1), teamRuntimeUnit(4, 0)});
    state.effectSourceNames.emplace(std::pair{EffectSourceKind::Combo, 82}, "陰險");
    auto kill = [&](int id)
    {
        auto& unit = state.units.require(id);
        unit.alive = false;
        unit.vitals.hp = 0;
    };
    auto step = [&](int expectedAttack, int expectedDefence)
    {
        const auto frame = runBattleFrame(state);
        CHECK(effectAdjustedAttribute(state, 1, BattleAttribute::Attack, 40) == expectedAttack);
        CHECK(effectAdjustedAttribute(state, 1, BattleAttribute::Defence, 30) == expectedDefence);
        std::map<BattleStatusSemanticId, BattleLogEvent> changes;
        for (const auto& event : frame.logEvents)
        {
            if (event.statusId != BattleStatusSemanticId::EnemyTopAttackDebuff
                && event.statusId != BattleStatusSemanticId::EnemyTopDefenceDebuff) continue;
            CHECK(event.targetUnitId == 1);
            CHECK(event.amount == event.newAmount - event.previousAmount);
            CHECK(event.semanticSourceTeam == 0);
            CHECK(event.semanticSourceKind == "combo");
            CHECK(event.semanticSourceName == "陰險");
            REQUIRE(changes.emplace(event.statusId, event).second);
        }
        return changes;
    };

    constexpr auto Attack = BattleStatusSemanticId::EnemyTopAttackDebuff;
    constexpr auto Defence = BattleStatusSemanticId::EnemyTopDefenceDebuff;
    SECTION("Two owners refresh without accumulating stacks or repeating logs")
    {
        auto rule = Test::namedRules("[{類型: 壓制最強敵人, 敵人數: 1, 攻擊點數: -22, 防禦點數: -22}]").front();
        for (int owner : {0, 2}) appendOwnerEffectRule(state, owner, 82, rule);
        const auto opening = step(0, 0);
        REQUIRE(opening.size() == 2);
        CHECK(opening.at(Attack).amount == -44);
        CHECK(opening.at(Defence).amount == -44);
        for (int frame = 0; frame < 12; ++frame) CHECK(step(0, 0).empty());
        kill(2);
        const auto single = step(18, 8);
        CHECK(single.at(Attack).previousAmount == -44);
        CHECK(single.at(Attack).newAmount == -22);
        kill(0);
        CHECK(step(40, 30).at(Attack).newAmount == 0);
    }
    SECTION("A shield can absorb just the attack penalty")
    {
        state.units.require(1).status.statusShield = 1;
        appendOwnerEffectRule(state, 0, 82,
            Test::namedRules("[{類型: 壓制最強敵人, 敵人數: 1, 攻擊點數: -22, 防禦點數: -11}]").front());
        const auto opening = step(40, 19);
        REQUIRE(opening.size() == 1);
        CHECK(opening.at(Defence).amount == -11);
        const auto refreshed = step(18, 19);
        REQUIRE(refreshed.size() == 1);
        CHECK(refreshed.at(Attack).amount == -22);
        CHECK(step(18, 19).empty());
        kill(0);
        const auto expired = step(40, 30);
        CHECK(expired.at(Attack).amount == 22);
        CHECK(expired.at(Defence).amount == 11);
    }
}
TEST_CASE("Only actions in the same contribution wait for queued damage", "[battle][frame_runner][continuation][status]")
{
    auto state = runtimeFrameState();
    auto metadata = cueEffectMetadata(state, EffectEvent::UltimateCommitted);
    const auto damage = DealDamageEffectCommand{.amount = 20, .kind = BattleDamageKind::Effect};

    SECTION("The heal from the same action sequence lands after damage")
    {
        const EffectCommand hit{metadata, damage};
        metadata.actionOrder = 1;
        const ChangeResourceEffectCommand heal{.resource = BattleResource::Hp, .amount = 10, .kind = ResourceChangeKind::Restore};
        const auto result = presentEffects(state, {hit, {metadata, heal}});
        CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{20});
        CHECK(state.units.require(1).vitals.hp == 90);
    }
    SECTION("A shield from a different contribution can still block the damage")
    {
        auto& status = state.units.require(1).status;
        for (auto sequence : {7u, 8u})
            status.statuses.push_back({.kind = BattleStatusKind::TrueQi, .stacks = 1, .appliedSequence = sequence});
        metadata.event = EffectEvent::HitBeforeDamage;
        metadata.statusContribution = EffectStatusContributionContext{.holderUnitId = 1, .sourceUnitId = 0,
            .kind = BattleStatusKind::TrueQi, .quantity = 1, .appliedSequence = 7, .producerRuleId = metadata.ruleId};
        const EffectCommand hit{metadata, damage};
        metadata.actionOrder = 1;
        metadata.statusContribution->appliedSequence = 8;
        const ChangeResourceEffectCommand shield{.resource = BattleResource::Shield, .amount = 20, .kind = ResourceChangeKind::Grant};
        const auto result = presentEffects(state, {hit, {metadata, shield}});
        CHECK(damageLogAmountsFor(result, 1).empty());
        CHECK(state.units.require(1).vitals.hp == 100);
        CHECK(state.units.require(1).shield == 0);
    }
}
TEST_CASE("BattleFrameRunner_AdvanceFrame_ConvertsBleedTickToDamageTransaction", "[battle][frame_runner][runtime][unit]")
{
    auto state = runtimeFrameState();
    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        teamRuntimeUnit(1, 1, 80),
    });

    auto metadata = cueEffectMetadata(state, EffectEvent::UltimateCommitted);
    const BattleCastProvenance cast{.rootCastId = BattleCastId{70}, .castId = BattleCastId{70},
        .sourceUnitId = 0, .magicId = metadata.binding.sourceId, .ultimate = true};
    CoreDetail::reduceEffectCommand(state, {metadata, ApplyStatusAction{.status = BattleStatusKind::Bleed,
        .stacks = 6, .stack = EffectStackPolicy::AddStack, .stackLimit = 6,
        .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, {.trigger = cast}});
    auto* bleed = state.units.require(1).status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    REQUIRE(bleed->behaviorRuntime.size() == 1);
    bleed->behaviorRuntime.front().intervalFramesRemaining = 1;

    // The tick belongs to the caster, but it must not act like an ultimate or an attack.
    for (EffectCondition condition : {EffectCondition{IsUltimateCondition{}}, EffectCondition{EffectCheck::AttackDamage}})
    {
        appendOwnerEffectRule(state, 0, 8002, {.id = EffectRuleId{8002 + condition.index()},
            .event = EffectEvent::DamageResolved,
            .conditions = {condition},
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield, .amount = {.flat = 13},
                .kind = ResourceChangeKind::Grant}}});
    }

    auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{ 6 });
    CHECK(damageLogSourceIdsFor(result, 1) == std::vector<int>{ 0 });
    CHECK(state.units.require(1).vitals.hp == 74);
    CHECK(state.units.require(0).shield == 0);
    auto bleedLog = std::find_if(result.logEvents.begin(), result.logEvents.end(), [](const BattleLogEvent& event)
        {
            return event.type == BattleLogEventType::Damage
                && event.targetUnitId == 1
                && event.amount == 6
                && BattleLogTest::textOf(event) == "流血";
        });
    CHECK(bleedLog != result.logEvents.end());
    auto bleedNumber = std::find_if(result.visualEvents.begin(), result.visualEvents.end(), [](const BattleVisualEvent& event)
        {
            return event.type == BattleVisualEventType::DamageNumber
                && event.targetUnitId == 1
                && event.amount == 6
                && event.color.r == 190
                && event.color.g == 120
                && event.color.b == 60;
        });
    CHECK(bleedNumber != result.visualEvents.end());
}

TEST_CASE("BattleFrameRunner combines simultaneous bleed producers into one holder-local transaction",
          "[battle][frame_runner][runtime][status][bleed][contribution]")
{
    auto state = runtimeFrameState();

    seedRuntimeUnits(state, {
        teamRuntimeUnit(0, 0),
        teamRuntimeUnit(1, 1, 80),
        teamRuntimeUnit(2, 0),
        teamRuntimeUnit(3, 1),
    });

    auto& bleeding = state.units.require(1);
    BattleDamageSystem::applyBleed(
        bleeding,
        BattleStatusSource{{
            .kind = EffectSourceKind::Magic,
            .sourceId = 8001,
            .ownerUnitId = 0,
        }, EffectRuleId{ 8001 }},
        3,
        3);
    BattleDamageSystem::applyBleed(
        bleeding,
        BattleStatusSource{{
            .kind = EffectSourceKind::Magic,
            .sourceId = 8002,
            .ownerUnitId = 2,
        }, EffectRuleId{ 8002 }},
        4,
        7);
    auto* bleed = bleeding.status.find(BattleStatusKind::Bleed);
    REQUIRE(bleed);
    REQUIRE(bleed->behaviorRuntime.size() == 1);
    bleed->behaviorRuntime.front().intervalFramesRemaining = 1;

    const auto result = runBattleFrame(state);

    CHECK(damageLogAmountsFor(result, 1) == std::vector<int>{ 7 });
    CHECK(damageLogSourceIdsFor(result, 1) == std::vector<int>{ 2 });
    CHECK(state.units.require(1).vitals.hp == 73);
    CHECK(std::ranges::count_if(result.logEvents, [](const BattleLogEvent& event)
    {
        return event.type == BattleLogEventType::Damage
            && event.targetUnitId == 1
            && BattleLogTest::textOf(event) == "流血";
    }) == 1);
    CHECK(std::ranges::count_if(result.visualEvents, [](const BattleVisualEvent& event)
    {
        return event.type == BattleVisualEventType::DamageNumber
            && event.targetUnitId == 1
            && event.color.r == 190
            && event.color.g == 120
            && event.color.b == 60;
    }) == 1);

    auto& deadHolder = state.units.require(1);
    deadHolder.alive = false;
    auto* deadBleed = deadHolder.status.find(BattleStatusKind::Bleed);
    REQUIRE(deadBleed);
    deadBleed->behaviorRuntime.front().intervalFramesRemaining = 1;
    const auto deadFrame = runBattleFrame(state);
    CHECK(damageLogAmountsFor(deadFrame, 1).empty());
    CHECK(deadBleed->behaviorRuntime.front().intervalFramesRemaining == 1);
}

TEST_CASE("BattleFrameRunner_StatusDotsApplyOnlyLiveTypedDefenderModifiers", "[battle][frame_runner][runtime][status][damage]")
{
    const auto damageAfterTick = [](bool poison,
                                    std::vector<BattleStatusContribution> statuses)
    {
        auto state = runtimeFrameState();
        if (poison)
        {
            state.movement.frame = 30;
        }

        seedRuntimeUnits(state, {
            teamRuntimeUnit(0, 0),
            teamRuntimeUnit(1, 1, 80),
        });
        auto& status = state.units.require(1).status;
        status.statuses = std::move(statuses);
        for (const auto& contribution : status.statuses)
        {
            status.nextStatusSequence = std::max(
                status.nextStatusSequence,
                contribution.appliedSequence + 1);
        }
        if (poison)
        {
            appendStatus(status, BattleStatusKind::Poison, 3, 1, 10, 0, 1);
        }
        else
        {
            appendStatus(status, BattleStatusKind::Bleed, 0, 8, 1, 0, 1);
        }

        runBattleFrame(state);
        return 80 - state.units.require(1).vitals.hp;
    };

    const auto witheredBone = Test::boundStatusBehaviorContribution(
        KysChess::BattleStatusKind::WitheredBone,
        catalogStatusBehavior(BattleStatusKind::WitheredBone),
        0,
        9201);
    const auto battleSpirit = Test::boundStatusBehaviorContribution(
        KysChess::BattleStatusKind::BattleSpirit,
        Test::battleSpiritStatusBehavior(0, 50),
        1,
        9202);

    CHECK(damageAfterTick(true, {}) == 8);
    CHECK(damageAfterTick(false, {}) == 8);
    CHECK(damageAfterTick(true, { witheredBone }) == 10);
    CHECK(damageAfterTick(false, { witheredBone }) == 10);
    CHECK(damageAfterTick(true, { battleSpirit }) == 4);
    CHECK(damageAfterTick(false, { battleSpirit }) == 4);
}

TEST_CASE("Huagong follows actual poison ticks and expires after one hundred frames",
          "[battle][frame_runner][poison][huagong]")
{
    auto state = runtimeFrameState();
    auto source = teamRuntimeUnit(0, 0, 1000);
    auto target = teamRuntimeUnit(1, 1, 1000);
    source.vitals.maxHp = 1000;
    target.vitals.maxHp = 1000;
    seedRuntimeUnits(state, {source, target});
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId{};
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 命中化功, 中毒次數: 5, 生命傷害百分比: 1, 持續幀數: 100, 每次扣內: 12, 治療內力基準: 100}]"),
        effects, rules, nextId, "化功逐幀測試"));
    const EffectSourceBinding binding{EffectSourceKind::Magic, 87, 0, 0};
    const auto& application = std::get<ApplyStatusAction>(rules.back().actions.front());
    CoreDetail::reduceEffectCommand(state, Test::commandFixture(
        EffectCommand{{.binding = binding, .ruleId = EffectRuleId{87}, .targetUnitId = 1},
            application}, {.frame = state.movement.frame}));
    appendStatus(state.units.require(1).status, BattleStatusKind::Poison, 150, 5, 1, 0, 1);
    state.units.require(1).vitals.mp = 80;
    const auto first = runBattleFrame(state);
    CHECK(damageLogAmountsFor(first, 1) == std::vector<int>{10});
    CHECK(state.units.require(1).vitals.mp == 69); // 正常回內 +1，毒跳扣12。
    CHECK_FALSE(state.units.require(1).mpBlocked());
    CHECK(state.units.require(1).status.remainingFrames(BattleStatusKind::Huagong) == 99);
    runBattleFrame(state);
    CHECK(state.units.require(1).vitals.mp == 69);
    for (int frame = 2; frame < 99; ++frame) runBattleFrame(state);
    REQUIRE(state.units.require(1).status.has(BattleStatusKind::Huagong));
    CHECK(state.units.require(1).status.remainingFrames(BattleStatusKind::Huagong) == 1);
    runBattleFrame(state);
    CHECK_FALSE(state.units.require(1).status.has(BattleStatusKind::Huagong));
    REQUIRE(state.units.require(1).status.has(BattleStatusKind::Poison));
    state.units.require(1).status.find(BattleStatusKind::Poison)
        ->behaviorRuntime[0].intervalFramesRemaining = 1;
    state.units.require(1).vitals.mp = 40;
    runBattleFrame(state);
    CHECK(state.units.require(1).vitals.mp == 40);
}

TEST_CASE("Emergency berserk keeps lifesteal and attributes aligned through every intended combat frame",
          "[battle][frame-runner][berserk][regression]")
{
    const int duration = GENERATE(1, 50);
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(std::format(
        "[{{類型: 低血緊急回血狂暴, 生命門檻百分比: 20, 治療生命百分比: 20, "
        "暴擊百分比: 100, 攻速加成百分比: 30, 吸血百分比: 100, 持續幀數: {}}}]", duration)),
        effects, rules, id, "狂暴幀流程測試"));
    auto state = runtimeFrameState();
    auto& owner = state.units.require(0);
    owner.vitals = {199, 1000, 20, 100};
    owner.animation.cooldown = 80;
    appendStatus(owner.status, BattleStatusKind::Stun, 80);
    state.effectRules.append({.kind = EffectSourceKind::Combo, .sourceId = 7, .ownerUnitId = 0}, rules);
    const int firstFrame = state.movement.frame + 1;
    const auto attribute = [&](BattleAttribute kind) {
        return BattleEffectCommandSystem::queryAttribute(state,
            {.unitId = 0, .attribute = kind, .baseValue = 0, .frame = state.movement.frame});
    };
    const auto lifesteal = [&] {
        const auto self = makeEffectUnitSnapshot(state, owner);
        const auto enemy = makeEffectUnitSnapshot(state, state.units.require(1));
        return dispatchEffects(state,
            {.frame = state.movement.frame, .eventOrdinal = 100, .ownerUnitId = 0},
            EffectEvent::DamageResolved,
            DamageEventData{
                .origin = BattleAttackProvenance{
                    .cast = {.rootCastId = BattleCastId{1}, .castId = BattleCastId{1},
                        .sourceUnitId = 0, .magicId = 43, .ultimate = true, .origin = CastOriginKind::Ultimate},
                    .attackId = BattleAttackId{1}},
                .attackerBefore = self, .defenderBefore = enemy,
                .finalHpDamage = 10, .damageKind = BattleDamageKind::Skill});
    };
    for (int elapsed = 0; elapsed < duration; ++elapsed)
    {
        runBattleFrame(state);
        INFO("持續 " << duration << " 幀，已過 " << elapsed << " 幀");
        REQUIRE(state.movement.frame == firstFrame + elapsed);
        CHECK(owner.status.remainingFrames(BattleStatusKind::Berserk) == duration - elapsed);
        CHECK(attribute(BattleAttribute::CriticalChance) == 100);
        CHECK(attribute(BattleAttribute::AttackSpeed) == 30);
        auto healed = lifesteal();
        REQUIRE(healed.size() == 1);
        CHECK(std::get<ChangeResourceEffectCommand>(healed.front().value).resolvedAmount() == 10);
        Test::applyEffects(state, healed);
    }
    CHECK(owner.animation.cooldown == 0);
    CHECK_FALSE(owner.status.has(BattleStatusKind::Stun));
    CHECK(owner.vitals.hp == 399 + duration * 10);
    runBattleFrame(state);
    CHECK_FALSE(owner.status.has(BattleStatusKind::Berserk));
    CHECK(attribute(BattleAttribute::CriticalChance) == 0);
    CHECK(attribute(BattleAttribute::AttackSpeed) == 0);
    CHECK(lifesteal().empty());
}

TEST_CASE("Hongyan keeps the stronger slow and the longer expiry across owners and directions",
    "[battle][frame-runner][hongyan][attack-speed][regression]")
{
    const auto rules = Test::namedRules(R"(
- {類型: 受擊降低敵方攻速, 機率百分比: 100, 攻速降低百分比: 25, 持續幀數: 80}
- {類型: 命中降低敵方攻速, 機率百分比: 100, 攻速降低百分比: 45, 持續幀數: 120}
)");
    auto state = runtimeFrameState();
    state.movement.frame = 10;
    state.units.append({teamRuntimeUnit(2, 0)});
    auto apply = [&](int owner, const EffectRule& rule)
    {
        auto metadata = cueEffectMetadata(state, rule.event);
        metadata.binding = {.kind = EffectSourceKind::Combo, .sourceId = 8, .ownerUnitId = owner};
        metadata.ruleId = rule.id;
        metadata.eventSourceUnitId = owner;
        const auto& slow = std::get<ModifyAttributeAction>(rule.actions.front());
        CoreDetail::reduceEffectCommand(state, {metadata, slow.resolved(slow.amount.flat), {.frame = 10}});
    };

    const auto& modifiers = state.effectCommands.attributeModifiers;
    apply(0, rules.at(0));
    REQUIRE(modifiers.size() == 1);
    CHECK(modifiers.front().amount == -25);
    CHECK(modifiers.front().expiresFrameExclusive == 90);
    state.units.require(1).status.statusShield = 110;
    apply(2, rules.at(1));
    REQUIRE(modifiers.size() == 1);
    CHECK(modifiers.front().amount == -45);
    CHECK(modifiers.front().expiresFrameExclusive == 90);
    CHECK(state.units.require(1).status.statusShield == 0);
    CoreDetail::reduceEffectCommand(state, {cueEffectMetadata(state), RemoveStatusAction{.negativeOnly = true}, {.frame = 10}});
    CHECK(modifiers.empty());
}

TEST_CASE("Hongyan ally attack speed pulses immediately, never stacks and expires after both owners die",
    "[battle][frame-runner][hongyan][aura][regression]")
{
    const auto aura = Test::namedRules(
        "[{類型: 友軍攻速光環, 半徑格數: 6, 間隔幀數: 60, 持續幀數: 90, 攻速百分比: 20}]").front();
    auto state = runtimeFrameState();
    for (int ally : {2, 3})
    {
        auto unit = teamRuntimeUnit(ally, 0);
        unit.motion.position = {100.0f + 10.0f * ally, 100};
        state.units.append({std::move(unit)});
    }
    for (int owner : {0, 3}) appendOwnerEffectRule(state, owner, 8, aura);
    const auto atkSpeed = [&](int unitId) {
        return BattleEffectCommandSystem::queryAttribute(state,
            { .unitId = unitId, .attribute = BattleAttribute::AttackSpeed, .baseValue = 0, .frame = state.movement.frame });
    };

    // Immediate first pulse on the very first advanced frame. Ally receives +20% (not +40% from two emitters!).
    // Each emitter also receives +20% from the OTHER emitter (excludeOwner=true prevents self-application).
    const int initialFrame = state.movement.frame;
    runBattleFrame(state);
    CHECK(state.movement.frame == initialFrame + 1);
    CHECK(atkSpeed(2) == 20);
    CHECK(atkSpeed(0) == 20);
    CHECK(atkSpeed(3) == 20);
    CHECK(atkSpeed(1) == 0);

    // Kill both emitters after the first pulse; aura expires after 90 ticks.
    state.units.require(0).alive = false;
    state.units.require(3).alive = false;
    for (int f = 2; f <= 90; ++f) runBattleFrame(state);
    CHECK(atkSpeed(2) == 20);
    runBattleFrame(state);
    CHECK(state.movement.frame == initialFrame + 91);
    CHECK(atkSpeed(2) == 0);
}
