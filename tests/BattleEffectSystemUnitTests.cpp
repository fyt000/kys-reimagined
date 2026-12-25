#include "battle/BattleEffectEventBridge.h"
#include "battle/BattleEffectSystem.h"
#include "battle/BattleRuntimeRandom.h"
#include "BattleCoreTestHelpers.h"
#include "ChessGameplayEffect.h"

#include <yaml-cpp/yaml.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <limits>
#include <memory>
#include <memory_resource>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

namespace
{

EffectUnitSnapshot makeUnit(int id,
                            int team,
                            int hp,
                            int maxHp,
                            int mp = 0,
                            int maxMp = 100,
                            Pointf position = {})
{
    EffectUnitSnapshot unit;
    unit.id = id;
    unit.team = team;
    unit.hp = hp;
    unit.maxHp = maxHp;
    unit.mp = mp;
    unit.maxMp = maxMp;
    unit.position = position;
    return unit;
}

EffectSourceBinding magicBinding(int magicId = 59)
{
    return {
        .kind = EffectSourceKind::Magic,
        .sourceId = magicId,
        .ownerUnitId = 1,
        .sourceTeam = 0,
    };
}

BattleCastProvenance castProvenance(int magicId,
                                    CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules)
{
    return {
        .rootCastId = BattleCastId(1),
        .castId = BattleCastId(1),
        .sourceUnitId = 1,
        .magicId = magicId,
        .ultimate = true,
        .origin = CastOriginKind::Ultimate,
        .propagation = propagation,
    };
}

BattleAttackProvenance attackProvenance(int magicId,
                                        CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules,
                                        int ordinal = 0)
{
    return {
        .cast = castProvenance(magicId, propagation),
        .propagation = propagation,
        .origin = BattleAttackOriginKind::Initial,
        .attackId = BattleAttackId(1),
        .attackOrdinal = ordinal,
        .rootAttack = true,
        .mainHit = true,
    };
}

template<class Payload>
EffectEventData makeContext(EffectEvent event,
                               EffectSourceBinding binding,
                               const EffectUnitSnapshot& owner,
                               const std::vector<EffectUnitSnapshot>& units,
                               Payload payload)
{
    return {
        .event = event,
        .header = {
            .frame = 10,
            .eventOrdinal = 20,
            .binding = binding,
            .owner = &owner,
            .battle = BattleEffectReadView(units),
        },
        .payload = std::move(payload),
    };
}

template<class Action>
EffectAction effectAction(Action action)
{
    return { std::move(action) };
}

EffectRule makeRule(std::uint64_t id,
                    EffectEvent event,
                    EffectSelector selector,
                    std::vector<EffectAction> actions,
                    std::vector<EffectCondition> conditions = {})
{
    EffectRule rule;
    rule.id = EffectRuleId{ id };
    rule.event = event;
    rule.selector = selector;
    rule.conditions = std::move(conditions);
    rule.actions = std::move(actions);
    return rule;
}

EffectSelector selfSelector()
{
    return { .kind = EffectSelectorKind::Self };
}

EffectSelector hitTargetSelector()
{
    return { .kind = EffectSelectorKind::HitTarget };
}

BattleRuntimeState effectDuel()
{
    return testBattle({ runtimeUnitSnapshot(1, 0, 100), runtimeUnitSnapshot(2, 1, 100) });
}

EffectCommands dispatchHit(BattleRuntimeState& state)
{
    return dispatchEffects(state, {.frame = 10, .eventOrdinal = 1, .ownerUnitId = 1},
        EffectEvent::HitBeforeDamage, AttackEventData{.provenance = attackProvenance(106), .targetUnitId = 2});
}

std::shared_ptr<StatusBehaviorDefinition> statusRules(std::vector<EffectRule> rules,
    EffectObservationScope observation = EffectObservationScope::StatusHolderEventTarget)
{
    auto behavior = std::make_shared<StatusBehaviorDefinition>();
    for (auto& rule : rules) rule.observation = observation;
    behavior->rules = std::move(rules);
    return behavior;
}

}  // namespace

TEST_CASE("Periodic triggers keep their timer, cooldown and limit when a borrowed rule expires",
    "[battle][effect][borrow][interval]")
{
    auto state = effectDuel();
    const auto borrowed = BattleCastId{1};
    auto source = magicBinding(70);
    source.ownerUnitId = 2;
    source.sourceTeam = 1;
    state.effectRules.append(source, namedRules("[{類型: 武功遠程化}]"));
    state.effectRules.bindBorrowedUltimateRules(borrowed, 1, 0, std::array{2});

    ChangeResourceAction restore{.resource = BattleResource::Mp, .kind = ResourceChangeKind::Grant};
    restore.amount.flat = 1;
    auto rule = makeRule(1, EffectEvent::FrameAdvanced, selfSelector(), {restore});
    rule.intervalFrames = 3;
    rule.sharedCooldownFrames = 5;
    rule.maxActivations = 2;
    state.effectRules.append(magicBinding(), rule);
    const auto tick = [&](int frame)
    {
        return dispatchEffects(state, {.frame = frame, .ownerUnitId = 1},
            EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1}).size();
    };
    CHECK(tick(1) == 0);
    state.effectRules.removeCastScopedRules(borrowed);
    CHECK(tick(3) == 0);
    CHECK(tick(4) == 1);
    for (int frame = 5; frame <= 20; ++frame)
    {
        CAPTURE(frame);
        CHECK(tick(frame) == (frame == 11));
    }
}

TEST_CASE("Later rules observe partial consumption of the same status", "[battle][effect][status]")
{
    auto state = effectDuel();
    const EffectSelector holder{ .kind = EffectSelectorKind::StatusHolder };
    ApplyStatusAction depleted;
    depleted.status = BattleStatusKind::Stun;
    depleted.durationFrames = 10;
    depleted.stack = EffectStackPolicy::Refresh;
    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount = { .flat = 1, .statusScale = StatusNumberScale::PerContributionLayer };
    const auto behavior = statusRules({
        makeRule(1, EffectEvent::HitBeforeDamage, holder, { effectAction(ConsumeThisStatusAction{ 1, depleted }) }),
        makeRule(2, EffectEvent::HitBeforeDamage, holder, { effectAction(shield) }),
    }, EffectObservationScope::StatusHolderEventSource);
    state.units.require(1).status.statuses = {
        boundStatusBehaviorContribution(BattleStatusKind::TrueQi, behavior, 1, 106, 2, 9),
    };
    const auto result = dispatchHit(state);
    REQUIRE(result.size() == 2);
    const auto& consumption = std::get<ConsumeThisStatusAction>(result.front().value);
    REQUIRE(result.front().metadata.statusContribution);
    CHECK(result.front().metadata.statusContribution->appliedSequence == 9);
    REQUIRE(consumption.whenDepleted);
    CHECK(consumption.whenDepleted->durationFrames == 10);
    CHECK(std::get<ChangeResourceEffectCommand>(result.back().value).resolvedAmount() == 1);
}

TEST_CASE("A compatible layer counts toward damage on the adding hit", "[battle][effect][status]")
{
    auto state = effectDuel();
    DealDamageAction damage;
    damage.amount.flat = 10;
    damage.amount.statusScale = StatusNumberScale::PerContributionLayer;
    damage.kind = BattleDamageKind::Pure;
    auto behavior = statusRules({
        makeRule(2, EffectEvent::HitBeforeDamage, hitTargetSelector(), { effectAction(damage) }),
    }, EffectObservationScope::StatusHolderEventSource);
    ApplyStatusAction add;
    add.status = BattleStatusKind::TrueQi;
    add.stacks = 1;
    add.stack = EffectStackPolicy::AddStack;
    add.stackLimit = 10;
    add.behavior = behavior;
    state.effectRules.append(magicBinding(106), makeRule(106, EffectEvent::HitBeforeDamage, selfSelector(), { effectAction(add) }));
    auto existing = boundStatusBehaviorContribution(BattleStatusKind::TrueQi, behavior, 1, 106, 2);
    existing.stackLimit = 10;
    state.units.require(1).status.statuses = { existing };
    const auto result = dispatchHit(state);
    REQUIRE(result.size() == 2);
    CHECK(std::get<DealDamageEffectCommand>(result.back().value).amount == 30);
}

TEST_CASE("An invalidated status cannot take a later roll on the same hit", "[battle][effect][status]")
{
    auto state = effectDuel();
    auto& holder = state.units.require(2).status;
    const EffectSelector self{ .kind = EffectSelectorKind::StatusHolder };
    auto remove = makeRule(1, EffectEvent::HitBeforeDamage, self,
        {RemoveStatusAction{.statuses = {BattleStatusKind::TrueQi}}});
    auto removed = makeRule(2, EffectEvent::HitBeforeDamage, self, {ChangeResourceAction{}});
    removed.chancePct = 50;
    holder.statuses = {
        boundStatusBehaviorContribution(BattleStatusKind::Shadowless, statusRules({remove}), 1, 106),
        boundStatusBehaviorContribution(BattleStatusKind::TrueQi, statusRules({removed}), 1, 107, 2, 2, 120, 1),
    };
    const auto result = dispatchHit(state);
    REQUIRE(result.size() == 1);
    CHECK(result.front().metadata.binding.sourceId == 106);
    CHECK(state.random.rawDrawCount() == 0);
}

TEST_CASE("Status rules with equal local sequences resolve in holder order", "[battle][effect][ordering]")
{
    auto state = effectDuel();
    auto rule = makeRule(1, EffectEvent::HitBeforeDamage, { .kind = EffectSelectorKind::StatusHolder },
        { effectAction(ChangeResourceAction{}) });
    auto behavior = statusRules({ rule }, EffectObservationScope::StatusSourceEventSource);
    for (int id : { 2, 1 })
        state.units.require(id).status.statuses = {
            boundStatusBehaviorContribution(BattleStatusKind::Shadowless, behavior, 1, 106),
        };
    const auto result = dispatchHit(state);
    REQUIRE(result.size() == 2);
    CHECK(result[0].metadata.targetUnitId == 1);
    CHECK(result[1].metadata.targetUnitId == 2);
}

TEST_CASE("Dead owners and holders cannot tick and a cleansed status cannot roll", "[battle][effect][status]")
{
    auto state = effectDuel();
    state.units.require(2).alive = false;
    RemoveStatusAction remove;
    remove.statuses = { BattleStatusKind::TrueQi };
    auto trigger = makeRule(1, EffectEvent::FrameAdvanced, { .kind = EffectSelectorKind::StatusHolder },
        { effectAction(ChangeResourceAction{}) });
    trigger.chancePct = 50;
    auto behavior = statusRules({ trigger }, EffectObservationScope::StatusHolderEventSource);
    for (int id : { 1, 2 })
    {
        addTestOwnerRule(state, id, 1, 1, EffectEvent::FrameAdvanced, remove);
        state.units.require(id).status.statuses = {
            boundStatusBehaviorContribution(BattleStatusKind::TrueQi, behavior, 1, 106),
        };
    }
    const auto result = dispatchEffects(state, { .frame = 1, .eventOrdinal = 1, .ownerUnitId = 1 },
        EffectEvent::FrameAdvanced, FrameTickEventData{ .deltaFrames = 1 });
    REQUIRE(result.size() == 1);
    CHECK(result.front().metadata.binding.ownerUnitId == 1);
    CHECK(std::holds_alternative<RemoveStatusAction>(result.front().value));
    CHECK(state.random.rawDrawCount() == 0);
}

TEST_CASE("On-hit poison combines damage at the first producer and keeps the longest clock", "[battle][effect][poison]")
{
    auto state = effectDuel();
    const auto add = [&](std::uint64_t id, int ticks, int damage)
    {
        state.effectRules.append(magicBinding(106),
            makeRule(id, EffectEvent::HitBeforeDamage, hitTargetSelector(), { poisonApplication(ticks, damage) }));
    };
    add(1, 2, 7);
    int expected = 18;
    SECTION("ordinary damage") { add(2, 4, 11); }
    SECTION("damage saturates")
    {
        expected = std::numeric_limits<int>::max();
        add(2, 4, expected);
    }
    const auto commands = dispatchHit(state);
    REQUIRE(commands.size() == 1);
    const auto& poison = std::get<ApplyStatusAction>(commands.front().value);
    CHECK(commands.front().metadata.ruleId == EffectRuleId{ 1 });
    CHECK(poison.stacks == 4);
    CHECK(poison.durationFrames == 4 * CanonicalPoisonIntervalFrames);
    CHECK(poisonDamagePercent(poison.behavior) == expected);
}

TEST_CASE("BattleEffectSystem evaluates formulas and deterministic selectors", "[battle][effect]")
{
    auto owner = makeUnit(1, 0, 700, 1000, 40, 100, Pointf{ 0.0f, 0.0f });
    owner.star = 3;
    owner.attack = 240;
    auto ally2 = makeUnit(2, 0, 200, 1000, 50, 100, Pointf{ 2.0f, 0.0f });
    ally2.shield = 500;
    const auto ally3 = makeUnit(3, 0, 100, 500, 10, 100, Pointf{ 1.0f, 0.0f });
    const auto enemy4 = makeUnit(4, 1, 900, 1000, 80, 100, Pointf{ 5.0f, 0.0f });
    const auto enemy5 = makeUnit(5, 1, 900, 1000, 80, 100, Pointf{ 3.0f, 0.0f });
    const auto enemy6 = makeUnit(6, 1, 900, 1000, 80, 100, Pointf{ -5.0f, 0.0f });
    const std::vector units{ owner, ally2, ally3, enemy4, enemy5, enemy6 };
    auto context = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(),
        owner,
        units,
        CastEventData{ .provenance = castProvenance(59), .targetUnitId = 4 });

    BattleRuntimeRandom random(1);
    const auto targets = [&](EffectSelectorKind kind)
    {
        return BattleEffectSystem::selectTargets({.kind = kind, .count = 2}, context, random);
    };
    CHECK(targets(EffectSelectorKind::LowestHpAllies) == std::vector{2, 3});
    CHECK(targets(EffectSelectorKind::NearestEnemies) == std::vector{5, 4});
    CHECK(targets(EffectSelectorKind::HighestMpEnemy) == std::vector{4});
    CHECK(targets(EffectSelectorKind::FarthestEnemy) == std::vector{4});

    const auto evaluate = [&](EffectNumber amount)
    {
        return BattleEffectSystem::evaluateNumber(amount, context, ally2);
    };
    CHECK(evaluate({.base = EffectNumberBase::TargetMaxHp, .flat = 60, .percent = 7}) == 130);
    CHECK(evaluate({.base = EffectNumberBase::AttackByMissingHp, .percent = 45}) == 32);
    owner.attack = 3;
    owner.hp = 1;
    owner.maxHp = 100;
    CHECK(evaluate({.base = EffectNumberBase::AttackByMissingHp, .percent = 45}) == 1);
    owner.fightsWon = 0;
    CHECK(evaluate({.base = EffectNumberBase::SourceFightsWon, .percent = 800}) == 0);
    owner.fightsWon = 12;
    CHECK(evaluate({.base = EffectNumberBase::SourceFightsWon, .percent = 800}) == 96);
}

TEST_CASE("BattleEffectSystem orders MP selectors by current MP with deterministic unit ID ties",
          "[battle][effect][selector]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000, 90, 100);
    const auto ally2 = makeUnit(2, 0, 1000, 1000, 30, 30);
    const auto ally3 = makeUnit(3, 0, 1000, 1000, 40, 200);
    const auto ally4 = makeUnit(4, 0, 1000, 1000, 30, 60);
    const auto enemy5 = makeUnit(5, 1, 1000, 1000, 70, 70);
    const auto enemy6 = makeUnit(6, 1, 1000, 1000, 80, 200);
    const auto enemy7 = makeUnit(7, 1, 1000, 1000, 80, 100);
    const std::vector units{ owner, ally2, ally3, ally4, enemy5, enemy6, enemy7 };
    const auto context = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(133),
        owner,
        units,
        CastEventData{ .provenance = castProvenance(133), .targetUnitId = enemy5.id });

    BattleRuntimeRandom random(1);
    EffectSelector lowest;
    lowest.kind = EffectSelectorKind::LowestMpAllies;
    lowest.count = 3;
    CHECK(BattleEffectSystem::selectTargets(lowest, context, random) == std::vector{ 2, 4, 3 });

    EffectSelector highest;
    highest.kind = EffectSelectorKind::HighestMpEnemy;
    CHECK(BattleEffectSystem::selectTargets(highest, context, random) == std::vector{ 6 });
}

TEST_CASE("BattleEffectSystem selects all living units across teams and can exclude the effect owner", "[battle][effect][selector]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000);
    const auto ally = makeUnit(2, 0, 1000, 1000);
    const auto enemy = makeUnit(3, 1, 1000, 1000);
    auto deadAlly = makeUnit(4, 0, 0, 1000);
    deadAlly.alive = false;
    auto deadEnemy = makeUnit(5, 1, 0, 1000);
    deadEnemy.alive = false;
    const std::vector units{ owner, ally, enemy, deadAlly, deadEnemy };
    const auto context = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(98),
        owner,
        units,
        CastEventData{ .provenance = castProvenance(98), .targetUnitId = enemy.id });

    EffectSelector selector;
    selector.kind = EffectSelectorKind::AllLivingUnits;
    selector.excludeOwner = true;
    BattleRuntimeRandom random(1);

    CHECK(BattleEffectSystem::selectTargets(selector, context, random) == std::vector{ ally.id, enemy.id });
}

TEST_CASE("BattleEffectSystem reserves one target slot for a required hit target", "[battle][effect][selector_required]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000, 0, 100, Pointf{ 0.0f, 0.0f });
    const auto enemy2 = makeUnit(2, 1, 1000, 1000, 0, 100, Pointf{ 1.0f, 0.0f });
    const auto enemy3 = makeUnit(3, 1, 1000, 1000, 0, 100, Pointf{ 2.0f, 0.0f });
    const auto enemy4 = makeUnit(4, 1, 1000, 1000, 0, 100, Pointf{ 2.5f, 0.0f });
    const auto hitTarget = makeUnit(9, 1, 1000, 1000, 0, 100, Pointf{ 0.0f, 0.0f });
    const std::vector units{ owner, enemy2, enemy3, enemy4, hitTarget };
    const auto context = makeContext(
        EffectEvent::MainHitBeforeDamage,
        magicBinding(79),
        owner,
        units,
        AttackEventData{
            .provenance = attackProvenance(79),
            .targetUnitId = hitTarget.id,
            .originalTargetUnitId = hitTarget.id,
            .position = hitTarget.position,
        });

    EffectSelector selector;
    selector.kind = EffectSelectorKind::UnitsInRadius;
    selector.count = 3;
    selector.radiusUnits = 3;
    selector.team = EffectTeamFilter::Enemy;
    selector.requiredTarget = EffectRequiredTarget::HitTarget;
    BattleRuntimeRandom random(1);

    CHECK(BattleEffectSystem::selectTargets(selector, context, random)
          == std::vector{ hitTarget.id, enemy2.id, enemy3.id });
    CHECK(BattleEffectSystem::selectTargets(
        selector,
        context,
        random,
        [&](const EffectUnitSnapshot& candidate)
        {
            return candidate.id != hitTarget.id;
        }).empty());
}

TEST_CASE("BattleEffectSystem copy state machine applies its own source count after random living-unit selection", "[battle][effect][selector]")
{
    auto owner = makeUnit(1, 0, 1000, 1000);
    owner.ultimateMagicId = 98;
    auto ally = makeUnit(2, 0, 1000, 1000);
    ally.ultimateMagicId = 71;
    auto enemy = makeUnit(3, 1, 1000, 1000);
    enemy.ultimateMagicId = 72;
    auto deadEnemy = makeUnit(4, 1, 0, 1000);
    deadEnemy.alive = false;
    deadEnemy.ultimateMagicId = 73;
    const std::vector units{ owner, ally, enemy, deadEnemy };
    const auto context = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(98),
        owner,
        units,
        CastEventData{ .provenance = castProvenance(98), .targetUnitId = enemy.id });

    CopyAttackDefinitionAction copy;
    copy.sourceUnits.kind = EffectSelectorKind::AllLivingUnits;
    copy.sourceUnits.tieBreak = EffectTieBreak::BattleRandom;
    copy.sourceUnits.excludeOwner = true;
    copy.copyCount = 1;
    const auto rule = makeRule(
        1,
        EffectEvent::UltimateCommitted,
        selfSelector(),
        { effectAction(copy) });

    BattleRuntimeState runtime;
    runtime.effectRules.append(magicBinding(98), rule);
    BattleRuntimeRandom random(1);
    const auto result = BattleEffectSystem{}.dispatch(runtime, context, random);
    REQUIRE(result.size() == 1);
    const auto& command = result.front();
    REQUIRE(std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.size() == 1);
    CHECK(std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.front() != owner.id);
    CHECK(std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.front() != deadEnemy.id);
    CHECK((std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.front() == ally.id
        || std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.front() == enemy.id));

    const std::vector noCandidates{ owner, deadEnemy };
    const auto emptyContext = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(98),
        owner,
        noCandidates,
        CastEventData{ .provenance = castProvenance(98), .targetUnitId = deadEnemy.id });
    BattleRuntimeState emptyRuntime;
    emptyRuntime.effectRules.append(magicBinding(98), rule);
    BattleRuntimeRandom emptyRandom(1);
    const auto emptyResult = BattleEffectSystem{}.dispatch(emptyRuntime, emptyContext, emptyRandom);
    REQUIRE(emptyResult.size() == 1);
    const auto& emptyCommand = emptyResult.front();
    CHECK(std::get<CopyAttackDefinitionCommand>(emptyCommand.value).sourceUnitIds.empty());
}

TEST_CASE("BattleEffectSystem copy filter excludes recursive magic before random selection",
          "[battle][effect][selector][copy][filter]")
{
    auto owner = makeUnit(1, 0, 1000, 1000);
    owner.ultimateMagicId = 98;
    auto recursiveCandidate = makeUnit(2, 0, 1000, 1000);
    recursiveCandidate.ultimateMagicId = 43;
    const std::vector units{ owner, recursiveCandidate };
    const auto context = makeContext(
        EffectEvent::UltimateCommitted,
        magicBinding(98),
        owner,
        units,
        CastEventData{
            .provenance = castProvenance(98),
            .targetUnitId = recursiveCandidate.id,
        });

    CopyAttackDefinitionAction copy;
    copy.sourceUnits.kind = EffectSelectorKind::AllLivingUnits;
    copy.sourceUnits.tieBreak = EffectTieBreak::BattleRandom;
    copy.sourceUnits.excludeOwner = true;
    const auto copyRule = makeRule(
        1,
        EffectEvent::UltimateCommitted,
        selfSelector(),
        { effectAction(copy) });

    BorrowEffectRulesAction borrow;
    borrow.sourceUnits.kind = EffectSelectorKind::Enemies;
    const auto recursiveRule = makeRule(
        2,
        EffectEvent::CastPlanned,
        selfSelector(),
        { effectAction(borrow) });

    BattleRuntimeState runtime;
    runtime.effectRules.append(magicBinding(98), copyRule);
    auto recursiveBinding = magicBinding(43);
    recursiveBinding.ownerUnitId = recursiveCandidate.id;
    runtime.effectRules.append(recursiveBinding, recursiveRule);
    BattleRuntimeRandom random(1);
    const auto result = BattleEffectSystem{}.dispatch(runtime, context, random);

    REQUIRE(result.size() == 1);
    const auto& command = result.front();
    CHECK(std::get<CopyAttackDefinitionCommand>(command.value).sourceUnitIds.empty());
}

TEST_CASE("BattleEffectSystem gates rules by conditions chance propagation and maximum count", "[battle][effect]")
{
    auto owner = makeUnit(1, 0, 400, 1000);
    auto target = makeUnit(2, 1, 200, 1000);
    const std::vector units{ owner, target };
    auto context = makeContext(
        EffectEvent::MainHitBeforeDamage,
        magicBinding(77),
        owner,
        units,
        AttackEventData{
            .provenance = attackProvenance(77, CastPropagationPolicy::SourceRules, 2),
            .targetUnitId = target.id,
            .originalTargetUnitId = 2,
            .damageKind = BattleDamageKind::Skill,
        });

    ModifyDamageAction modifier;
    modifier.amount.flat = 25;
    auto rule = makeRule(
        1,
        EffectEvent::MainHitBeforeDamage,
        hitTargetSelector(),
        { effectAction(modifier) },
        {
            IsUltimateCondition{},
            EffectCheck::MainHit,
            EffectCheck::RootAttack,
            SourceHpRatioBelowCondition{ 50 },
            TargetHpRatioAtMostCondition{ 25 },
            AttackOrdinalEqualsCondition{ 2 },
        });
    rule.chancePct = 17;
    rule.maxActivations = 1;

    BattleRuntimeState runtime;
    runtime.effectRules.append(magicBinding(77), rule);
    BattleRuntimeRandom random(5489);
    BattleEffectSystem system;
    const auto first = system.dispatch(runtime, context, random);
    CHECK(first.size() == 1);
    CHECK(runtime.effectRules.activationCount(magicBinding(77), EffectRuleId{ 1 }) == 1);
    CHECK(random.rawDrawCount() == 1);

    const auto second = system.dispatch(runtime, context, random);
    CHECK(second.empty());
    CHECK(random.rawDrawCount() == 1);

    BattleRuntimeState suppressedRuntime;
    auto alwaysRule = rule;
    alwaysRule.id = EffectRuleId{ 2 };
    alwaysRule.chancePct = 100;
    alwaysRule.maxActivations = 0;
    alwaysRule.conditions.clear();
    suppressedRuntime.effectRules.append(magicBinding(77), alwaysRule);
    auto suppressedContext = context;
    std::get<AttackEventData>(suppressedContext.payload).provenance.propagation =
        CastPropagationPolicy::SuppressUltimateRules;
    BattleRuntimeRandom suppressedRandom(1);
    CHECK(system.dispatch(suppressedRuntime, suppressedContext, suppressedRandom).empty());

    auto wrongMagicContext = context;
    std::get<AttackEventData>(wrongMagicContext.payload).provenance = attackProvenance(78);
    BattleRuntimeRandom wrongMagicRandom(1);
    CHECK(system.dispatch(suppressedRuntime, wrongMagicContext, wrongMagicRandom).empty());

    auto normalCastContext = context;
    auto& normalProvenance = std::get<AttackEventData>(normalCastContext.payload).provenance;
    normalProvenance.cast.ultimate = false;
    normalProvenance.cast.origin = CastOriginKind::Normal;
    BattleRuntimeRandom normalCastRandom(1);
    CHECK(system.dispatch(suppressedRuntime, normalCastContext, normalCastRandom).empty());
}

TEST_CASE("BattleEffectSystem bound magic attack commit still requires its matching ultimate",
          "[battle][effect][magic][commit]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000, 50, 100);
    const auto target = makeUnit(2, 1, 1000, 1000);
    const std::vector units{ owner, target };

    ChangeResourceAction restore;
    restore.resource = BattleResource::Mp;
    restore.kind = ResourceChangeKind::Restore;
    restore.amount.flat = 10;
    const auto rule = makeRule(
        1,
        EffectEvent::AttackCommitted,
        selfSelector(),
        { effectAction(restore) });
    BattleRuntimeState runtime;
    runtime.effectRules.append(magicBinding(133), rule);

    const auto dispatch = [&](int magicId, bool ultimate)
    {
        auto provenance = castProvenance(magicId);
        provenance.ultimate = ultimate;
        const auto context = makeContext(
            EffectEvent::AttackCommitted,
            magicBinding(133),
            owner,
            units,
            CastEventData{
                .provenance = provenance,
                .targetUnitId = target.id,
            });
        BattleRuntimeRandom random(1);
        return BattleEffectSystem{}.dispatch(runtime, context, random);
    };

    CHECK(dispatch(133, true).size() == 1);
    CHECK(dispatch(132, true).empty());
    CHECK(dispatch(133, false).empty());
}

TEST_CASE("A skill's delivery traits apply only to its own unsuppressed ultimate", "[battle][effect][cast]")
{
    BattleEffectRuleStore store;
    store.append(magicBinding(59), namedRules("[{類型: 武功遠程化}]"));
    const auto ranged = [&](BattleCastProvenance cast)
    {
        bool applies = false;
        store.visitCastTraits(EffectEvent::CastPlanned, cast, [&](const EffectRule& rule)
        {
            applies = std::get<CastDeliveryAction>(rule.actions.front()).rangeMode == CastRangeMode::Ranged;
        });
        return applies;
    };
    CHECK(ranged(castProvenance(59)));
    CHECK_FALSE(ranged(castProvenance(60)));
    CHECK_FALSE(ranged(castProvenance(59, CastPropagationPolicy::SuppressUltimateRules)));
    auto cast = castProvenance(59);
    cast.origin = CastOriginKind::Reflection;
    CHECK_FALSE(ranged(cast));
    cast.origin = CastOriginKind::Normal;
    cast.ultimate = false;
    CHECK_FALSE(ranged(cast));
}

TEST_CASE("Configured and status chances use source order", "[battle][effect][ordering][random]")
{
    auto state = effectDuel();
    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount.flat = 1;
    addTestOwnerRule(state, 1, 10, 1, EffectEvent::UltimateCommitted, shield, 60);
    shield.amount.flat = 2;
    auto rule = makeRule(2, EffectEvent::UltimateCommitted,
        { .kind = EffectSelectorKind::StatusHolder }, { effectAction(shield) });
    rule.chancePct = 60;
    auto behavior = statusRules({ rule }, EffectObservationScope::StatusHolderEventSource);
    state.units.require(1).status.statuses = {
        boundStatusBehaviorContribution(BattleStatusKind::Shadowless, behavior, 1, 59),
    };
    const auto result = dispatchEffects(state,
        { .frame = 1, .eventOrdinal = 1, .ownerUnitId = 1 }, EffectEvent::UltimateCommitted,
        CastEventData{ .provenance = castProvenance(59), .targetUnitId = 2 });
    REQUIRE(result.size() == 1);
    CHECK(std::get<ChangeResourceEffectCommand>(result.front().value).resolvedAmount() == 1);
    CHECK(state.random.rawDrawCount() == 2);
}

TEST_CASE("BattleEffectSystem limits chance evaluation once per cast and target before drawing", "[battle][effect][activation]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000);
    const auto firstTarget = makeUnit(2, 1, 400, 1000);
    const auto secondTarget = makeUnit(3, 1, 400, 1000);
    const std::vector units{ owner, firstTarget, secondTarget };
    const auto binding = magicBinding(67);

    DealDamageAction execute;
    execute.amount.base = EffectNumberBase::TargetMaxHp;
    execute.amount.percent = 100;
    execute.kind = BattleDamageKind::Execute;
    auto rule = makeRule(
        1,
        EffectEvent::MainHitBeforeDamage,
        hitTargetSelector(),
        { effectAction(execute) },
        { TargetHpRatioAtMostCondition{ 50 } });
    rule.chancePct = 5;
    rule.activationLimit = EffectActivationLimit{
        .scope = EffectActivationScope::PerCastPerTarget,
        .maxEvaluations = 1,
    };

    BattleRuntimeState runtime;
    runtime.effectRules.append(binding, rule);
    BattleEffectSystem system;
    BattleRuntimeRandom random(1);
    random.restore(2);  // seed 1 的下一次判定為 1.24%。

    const auto hitContext = [&](const EffectUnitSnapshot& target,
                                BattleCastId castId,
                                BattleAttackId attackId)
    {
        auto provenance = attackProvenance(67);
        provenance.cast.rootCastId = castId;
        provenance.cast.castId = castId;
        provenance.attackId = attackId;
        return makeContext(
            EffectEvent::MainHitBeforeDamage,
            binding,
            owner,
            units,
            AttackEventData{
                .provenance = provenance,
                .targetUnitId = target.id,
                .originalTargetUnitId = target.id,
                .damageKind = BattleDamageKind::Skill,
            });
    };

    const BattleCastId firstCast{ 10 };
    const auto drawsBefore = random.rawDrawCount();
    const auto first = system.dispatch(runtime,
        hitContext(firstTarget, firstCast, BattleAttackId{ 100 }),
        random);
    REQUIRE(first.size() == 1);
    CHECK(random.rawDrawCount() == drawsBefore + 1);

    const auto repeated = system.dispatch(runtime,
        hitContext(firstTarget, firstCast, BattleAttackId{ 101 }),
        random);
    CHECK(repeated.empty());
    CHECK(random.rawDrawCount() == drawsBefore + 1);

    const auto otherTarget = system.dispatch(runtime,
        hitContext(secondTarget, firstCast, BattleAttackId{ 102 }),
        random);
    CHECK(otherTarget.size() <= 1);
    CHECK(random.rawDrawCount() == drawsBefore + 2);

    const BattleCastId secondCast{ 11 };
    const auto laterCast = system.dispatch(runtime,
        hitContext(firstTarget, secondCast, BattleAttackId{ 103 }),
        random);
    CHECK(laterCast.size() <= 1);
    CHECK(random.rawDrawCount() == drawsBefore + 3);

    auto settledProvenance = castProvenance(67);
    settledProvenance.rootCastId = firstCast;
    settledProvenance.castId = firstCast;
    const auto settled = makeContext(
        EffectEvent::CastSettled,
        binding,
        owner,
        units,
        CastAggregateEventData{ .provenance = settledProvenance });
    CHECK(system.dispatch(runtime, settled, random).empty());
    system.dispatch(runtime, hitContext(firstTarget, secondCast, BattleAttackId{104}), random);
    CHECK(random.rawDrawCount() == drawsBefore + 3);
    system.dispatch(runtime, hitContext(firstTarget, firstCast, BattleAttackId{105}), random);
    CHECK(random.rawDrawCount() == drawsBefore + 4);

    BattleRuntimeState failedRuntime;
    failedRuntime.effectRules.append(binding, rule);
    BattleRuntimeRandom failedRandom(1);  // 第一次判定為 58.45%。
    const BattleCastId failedCast{ 12 };
    CHECK(system.dispatch(failedRuntime,
        hitContext(firstTarget, failedCast, BattleAttackId{ 104 }),
        failedRandom).empty());
    CHECK(failedRandom.rawDrawCount() == 1);
    CHECK(system.dispatch(failedRuntime,
        hitContext(firstTarget, failedCast, BattleAttackId{ 105 }),
        failedRandom).empty());
    CHECK(failedRandom.rawDrawCount() == 1);
}

TEST_CASE("琴棋書畫 shares a team roll and retains independent per-target checks",
    "[battle][effect][gambler]")
{
    auto owner = makeUnit(1, 0, 60, 100);
    owner.luckChancePct = 100;
    const std::vector units{owner, makeUnit(2, 0, 60, 100), makeUnit(3, 1, 100, 100)};
    EffectSourceBinding binding{
        .kind = EffectSourceKind::Combo, .sourceId = 23, .ownerUnitId = 1, .sourceTeam = 0,
    };
    ChangeResourceAction heal;
    heal.resource = BattleResource::Hp;
    heal.kind = ResourceChangeKind::Restore;
    heal.amount.flat = 10;
    auto rule = makeRule(1, EffectEvent::AttackCommitted,
        EffectSelector{.kind = EffectSelectorKind::Allies}, {effectAction(heal)});
    rule.chancePct = 30;
    int expectedDraws = 3;
    int expectedRecipients = 2;
    SECTION("shared team activation") {}
    SECTION("one check for each target")
    {
        rule.activationLimit = EffectActivationLimit{
            .scope = EffectActivationScope::PerCastPerTarget, .maxEvaluations = 1,
        };
        expectedDraws = 5;
    }
    SECTION("ownerless rule uses the original roll")
    {
        binding.ownerUnitId = -1;
        expectedDraws = 2;
        expectedRecipients = 0;
    }

    BattleRuntimeState runtime;
    runtime.effectRules.append(binding, rule);
    BattleRuntimeRandom rng(1);
    rng.restore(1);
    const auto context = makeContext(EffectEvent::AttackCommitted, binding, owner, units,
        CastEventData{.provenance = castProvenance(59), .targetUnitId = 3});
    const auto result = BattleEffectSystem().dispatch(runtime, context, rng);
    CHECK(result.size() == expectedRecipients);
    CHECK(rng.rawDrawCount() == expectedDraws);
}

TEST_CASE("Committed pure damage hits each enemy in the target circle once", "[battle][effect][area]")
{
    auto owner = makeUnit(1, 0, 100, 100);
    owner.star = 2;
    const std::vector units{
        owner,
        makeUnit(2, 1, 100, 100, 0, 100, {500, 500}),
        makeUnit(3, 1, 100, 100, 0, 100, {554, 572}),
        makeUnit(4, 1, 100, 100, 0, 100, {572, 572}),
        makeUnit(5, 0, 100, 100, 0, 100, {500, 501}),
        makeUnit(6, 1, 100, 100, 0, 100, {1, 0}),
    };
    const auto binding = magicBinding();
    BattleRuntimeState runtime;
    runtime.effectRules.append(binding, namedRules("[{類型: 目標周圍純粹傷害, 每星傷害: 12, 半徑單位: 90}]"));
    const auto context = makeContext(EffectEvent::AttackCommitted, binding, owner, units,
        CastEventData{.provenance = castProvenance(59), .targetUnitId = 2});
    BattleRuntimeRandom random(1);
    const auto commands = BattleEffectSystem{}.dispatch(runtime, context, random);
    REQUIRE(commands.size() == 2);
    CHECK(commands[0].metadata.targetUnitId == 2);
    CHECK(commands[1].metadata.targetUnitId == 3);
    for (const auto& command : commands)
    {
        const auto& damage = std::get<DealDamageEffectCommand>(command.value);
        CHECK(damage.amount == 24);
        CHECK(damage.kind == BattleDamageKind::Pure);
    }
}

TEST_CASE("Direct outgoing hit rolls scale with potency and preserve unconditional effects", "[battle][effect][potency]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000);
    const auto enemy = makeUnit(2, 1, 1000, 1000);
    const std::vector units{owner, enemy};
    const auto binding = magicBinding();
    auto hit = attackProvenance(59);
    hit.hitPotencyBasisPoints = 2500;
    auto postHit = DamageEventData{
        .origin = hit, .attackerBefore = owner, .defenderBefore = enemy};
    const auto checkRolls = [&](EffectEventData event, std::optional<int> chance, double expectedPct) {
        auto rule = makeRule(1, event.event, selfSelector(), {effectAction(ChangeResourceAction{})});
        rule.chancePct = chance;
        BattleRuntimeState runtime;
        runtime.effectRules.append(binding, rule);
        BattleRuntimeRandom actual(1234), expected(1234);
        for (int i = 0; i < 128; ++i)
        {
            const auto result = BattleEffectSystem{}.dispatch(runtime, event, actual);
            REQUIRE(!result.empty() == expected.chance(expectedPct));
        }
        CHECK(actual.rawDrawCount() == expected.rawDrawCount());
    };
    checkRolls(makeContext(EffectEvent::DamageResolved, binding, owner, units, postHit), 15, 3.75);
    checkRolls(makeContext(EffectEvent::DamageResolved, binding, owner, units, postHit), std::nullopt, 100);
    const auto preHit = makeContext(EffectEvent::HitBeforeDamage, binding, owner, units,
        AttackEventData{.provenance = hit, .targetUnitId = enemy.id, .originalTargetUnitId = enemy.id});
    checkRolls(preHit, 100, 25);
    postHit.attackerBefore = enemy;
    postHit.defenderBefore = owner;
    checkRolls(makeContext(EffectEvent::DamageResolved, binding, owner, units, postHit), 15, 15);
}

TEST_CASE("The chance-based forced miss rolls at each main hit's potency", "[battle][effect][potency]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000);
    const std::vector units{owner, makeUnit(2, 1, 1000, 1000), makeUnit(3, 1, 1000, 1000),
        makeUnit(4, 1, 1000, 1000)};
    const auto binding = magicBinding();
    const bool chanceBased = GENERATE(true, false);
    BattleRuntimeState state;
    state.effectRules.append(binding, namedRules(chanceBased
        ? "[{類型: 機率命中使下次出招落空, 機率百分比: 100, 次數: 1}]"
        : "[{類型: 命中使下次出招落空, 次數: 2}]"));
    BattleRuntimeRandom actual(1234), expected(1234);
    auto hit = attackProvenance(binding.sourceId);
    for (int cast = 1; cast <= 32; ++cast)
    {
        hit.cast.rootCastId = hit.cast.castId = BattleCastId(cast);
        for (int target : {2, 3, 4})
        {
            hit.hitPotencyBasisPoints = target == 2 ? 13500 : 5400;
            const auto result = BattleEffectSystem{}.dispatch(state, makeContext(
                EffectEvent::MainHitBeforeDamage, binding, owner, units,
                AttackEventData{.provenance = hit, .targetUnitId = target}), actual);
            const bool applied = !chanceBased || target == 2 || expected.chance(54);
            REQUIRE(result.size() == (applied ? 1 : 0));
            if (!applied) continue;
            CHECK(result.front().metadata.targetUnitId == target);
            const auto& status = std::get<ApplyStatusAction>(result.front().value);
            CHECK(status.status == BattleStatusKind::Blinded);
            CHECK(status.stacks == (chanceBased ? 1 : 2));
        }
    }
    CHECK(actual.rawDrawCount() == expected.rawDrawCount());
}

TEST_CASE("BattleEffectSystem distinguishes damage dealt from damage received", "[battle][effect]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000);
    const auto enemy = makeUnit(2, 1, 1000, 1000);
    const std::vector units{ owner, enemy };
    const EffectSourceBinding binding{
        .kind = EffectSourceKind::Combo,
        .sourceId = 10,
        .ownerUnitId = owner.id,
        .sourceTeam = owner.team,
    };

    ChangeResourceAction restore;
    restore.resource = BattleResource::Mp;
    restore.kind = ResourceChangeKind::Restore;
    restore.amount.flat = 1;
    const auto dealtRule = makeRule(
        1,
        EffectEvent::DamageResolved,
        selfSelector(),
        { effectAction(restore) },
        { EffectCheck::OwnerDealtDamage });
    const auto receivedRule = makeRule(
        2,
        EffectEvent::DamageResolved,
        selfSelector(),
        { effectAction(restore) },
        { EffectCheck::OwnerReceivedDamage });

    BattleRuntimeState runtime;
    runtime.effectRules.append(binding, dealtRule);
    runtime.effectRules.append(binding, receivedRule);
    BattleRuntimeRandom random(1);
    BattleEffectSystem system;

    const auto dealt = system.dispatch(runtime, makeContext(
        EffectEvent::DamageResolved,
        binding,
        owner,
        units,
        DamageEventData{
            .origin = attackProvenance(59),
            .attackerBefore = owner,
            .defenderBefore = enemy,
            .finalHpDamage = 100,
        }), random);
    REQUIRE(dealt.size() == 1);
    CHECK(dealt.front().metadata.ruleId == EffectRuleId{ 1 });

    auto incomingProvenance = attackProvenance(59);
    incomingProvenance.cast.sourceUnitId = enemy.id;
    const auto received = system.dispatch(runtime, makeContext(
        EffectEvent::DamageResolved,
        binding,
        owner,
        units,
        DamageEventData{
            .origin = incomingProvenance,
            .attackerBefore = enemy,
            .defenderBefore = owner,
            .finalHpDamage = 100,
        }), random);
    REQUIRE(received.size() == 1);
    CHECK(received.front().metadata.ruleId == EffectRuleId{ 2 });
}

TEST_CASE("BattleEffectSystem does not suppress defender and death-owner rules with attacker propagation",
          "[battle][effect][propagation][observation]")
{
    const auto defender = makeUnit(1, 0, 1000, 1000);
    const auto attacker = makeUnit(2, 1, 1000, 1000);
    const std::vector units{ defender, attacker };
    const auto defenderBinding = magicBinding(79);
    const EffectSourceBinding attackerBinding{
        .kind = EffectSourceKind::Magic,
        .sourceId = 88,
        .ownerUnitId = attacker.id,
        .sourceTeam = attacker.team,
    };

    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount.flat = 9;

    auto hitRule = makeRule(
        1,
        EffectEvent::HitBeforeDamage,
        selfSelector(),
        { effectAction(shield) });
    hitRule.observation = EffectObservationScope::EventTarget;

    auto deathRule = makeRule(
        2,
        EffectEvent::UnitDied,
        selfSelector(),
        { effectAction(shield) });
    const auto sourceHitRule = makeRule(
        3,
        EffectEvent::HitBeforeDamage,
        selfSelector(),
        { effectAction(shield) });

    BattleRuntimeState runtime;
    runtime.effectRules.append(defenderBinding, hitRule);
    runtime.effectRules.append(defenderBinding, deathRule);
    for (const auto kind : {
             EffectSourceKind::Combo,
             EffectSourceKind::Equipment,
             EffectSourceKind::Neigong })
    {
        runtime.effectRules.append({
            .kind = kind,
            .sourceId = static_cast<int>(kind) + 100,
            .ownerUnitId = attacker.id,
            .sourceTeam = attacker.team,
        }, sourceHitRule);
    }
    BattleRuntimeRandom random(1);
    BattleEffectSystem system;

    auto rootProvenance = attackProvenance(88, CastPropagationPolicy::SourceRules);
    rootProvenance.cast.sourceUnitId = attacker.id;
    const auto rootHit = system.dispatch(runtime, makeContext(
        EffectEvent::HitBeforeDamage,
        attackerBinding,
        attacker,
        units,
        AttackEventData{
            .provenance = rootProvenance,
            .targetUnitId = defender.id,
            .originalTargetUnitId = defender.id,
            .damageKind = BattleDamageKind::Skill,
        }), random);
    REQUIRE(rootHit.size() == 4);

    auto provenance = attackProvenance(88, CastPropagationPolicy::NoEffectRules);
    provenance.cast.sourceUnitId = attacker.id;
    const auto hit = system.dispatch(runtime, makeContext(
        EffectEvent::HitBeforeDamage,
        attackerBinding,
        attacker,
        units,
        AttackEventData{
            .provenance = provenance,
            .targetUnitId = defender.id,
            .originalTargetUnitId = defender.id,
            .damageKind = BattleDamageKind::Skill,
        }), random);
    REQUIRE(hit.size() == 1);
    CHECK(hit.front().metadata.binding.ownerUnitId == defender.id);

    const auto death = system.dispatch(runtime, makeContext(
        EffectEvent::UnitDied,
        defenderBinding,
        defender,
        units,
        DamageEventData{
            .origin = provenance,
            .defenderBefore = defender,
            .killed = true,
        }), random);
    REQUIRE(death.size() == 1);
    CHECK(death.front().metadata.binding.ownerUnitId == defender.id);
}

TEST_CASE("承傷蓄力 applies each ultimate's charge once per enemy across overlapping casts", "[battle][effect]")
{
    auto state = testBattle({runtimeUnitSnapshot(1, 0, 100), runtimeUnitSnapshot(2, 1, 100),
        runtimeUnitSnapshot(3, 1, 100), runtimeUnitSnapshot(4, 0, 100)});
    state.effectRules.append(magicBinding(88), namedRules("[{類型: 承傷蓄力加傷, 傷害轉換百分比: 50}]"));
    const BattleEffectEventHeaderInput owner{.ownerUnitId = 1};
    auto attack = attackProvenance(88);
    for (int id : {1, 2, 3})
    {
        attack.cast.castId = BattleCastId(id);
        dispatchEffects(state, owner, EffectEvent::AttackCommitted,
            CastEventData{.provenance = attack.cast, .highestReceivedHit = id == 3 ? 0 : id * 100});
    }
    const auto hit = [&](int cast, int target) {
        attack.cast.castId = BattleCastId(cast);
        return dispatchEffects(state, owner, EffectEvent::MainHitBeforeDamage,
            AttackEventData{.provenance = attack, .targetUnitId = target});
    };
    CHECK(hit(1, 4).empty());
    for (int target : {2, 3})
    {
        CHECK(hit(3, target).empty());
        for (int cast : {2, 1})
        {
            const auto first = hit(cast, target);
            REQUIRE(first.size() == 1);
            CHECK(first.front().metadata.targetUnitId == target);
            const auto& damage = std::get<DealDamageEffectCommand>(first.front().value);
            CHECK(damage.kind == BattleDamageKind::Pure);
            CHECK(damage.amount == cast * 50);
            CHECK(hit(cast, target).empty());
        }
    }
}

TEST_CASE("出招傷害轉盾 scales each overlapping cast's highest hit by the caster's star", "[battle][effect]")
{
    const int star = GENERATE(1, 2, 3, 4);
    auto state = effectDuel();
    state.units.require(1).star = star;
    state.effectRules.append(magicBinding(36), namedRules(
        "[{類型: 出招傷害轉盾, 一星護盾轉換百分比: 50, 每升星增加百分點: 15}]"));
    const BattleEffectEventHeaderInput owner{.ownerUnitId = 1};
    auto attack = attackProvenance(36);
    const auto hit = [&](int cast, int amount)
    {
        attack.cast.castId = BattleCastId(cast);
        dispatchEffects(state, owner, EffectEvent::DamageResolved, DamageEventData{
            .origin = attack, .attackerBefore = makeUnit(1, 0, 100, 100),
            .defenderBefore = makeUnit(2, 1, 500, 500),
            .finalHpDamage = amount, .damageKind = BattleDamageKind::Skill,
        });
    };
    hit(1, 240);
    hit(2, 300);
    hit(1, 100);
    for (int cast : {1, 2})
    {
        attack.cast.castId = BattleCastId(cast);
        const auto result = dispatchEffects(state, owner, EffectEvent::CastSettled,
            CastAggregateEventData{.provenance = attack.cast});
        REQUIRE(result.size() == 1);
        const auto& shield = std::get<ChangeResourceEffectCommand>(result.front().value);
        CHECK(shield.resource == BattleResource::Shield);
        constexpr std::array percentages{50, 65, 80, 95};
        CHECK(shield.resolvedAmount() == (cast == 1 ? 240 : 300) * percentages[star - 1] / 100);
    }
}

TEST_CASE("Growing stun counts casts and caps the resulting duration", "[battle][effect][status]")
{
    auto state = effectDuel();
    state.effectRules.append(magicBinding(36), namedRules(
        "[{類型: 出招累積眩暈時間, 每次層數: 2, 層數上限: 5, 基礎幀數: 3, 每層延長幀數: 4, 最長幀數: 22}]"));
    const BattleEffectEventHeaderInput owner{.ownerUnitId = 1};
    for (const int expected : {11, 19, 22, 22})
    {
        dispatchEffects(state, owner, EffectEvent::AttackCommitted, CastEventData{.provenance = castProvenance(36)});
        const auto result = dispatchEffects(state, owner, EffectEvent::MainHitBeforeDamage,
            AttackEventData{.provenance = attackProvenance(36), .targetUnitId = 2});
        REQUIRE(result.size() == 1);
        CHECK(std::get<ApplyStatusAction>(result.front().value).durationFrames == expected);
    }
}

TEST_CASE("BattleEffectSystem couple-blade branch replaces its solo fallback",
          "[battle][effect][attack_source][couple_blade]")
{
    const auto owner = makeUnit(1, 0, 1000, 1000, 100, 100, Pointf{ 0.0f, 0.0f });
    auto ally = makeUnit(2, 0, 1000, 1000, 30, 100, Pointf{ 20.0f, 40.0f });
    ally.normalMagicId = 62;
    const auto enemy = makeUnit(3, 1, 1000, 1000, 50, 100, Pointf{ 100.0f, 0.0f });

    const auto rules = namedRules(
        "[{類型: 同武功友軍合擊, 友軍傷害百分比: 100, 自身傷害百分比: 50}]");
    const auto dispatch = [&](const std::vector<EffectUnitSnapshot>& units)
    {
        BattleRuntimeState runtime;
        runtime.effectRules.append(magicBinding(62), rules.front());
        const auto context = makeContext(EffectEvent::AttackCommitted, magicBinding(62), owner, units,
            CastEventData{ .provenance = castProvenance(62), .targetUnitId = enemy.id });
        BattleRuntimeRandom random(1);
        return BattleEffectSystem().dispatch(runtime, context, random);
    };

    const auto withPartner = dispatch({ owner, ally, enemy });
    REQUIRE(withPartner.size() == 1);
    const auto& combinedCommand = std::get<ModifyAttackEffectCommand>(
        withPartner.front().value);
    REQUIRE(combinedCommand.source);
    CHECK(combinedCommand.source->unitId == ally.id);
    CHECK(combinedCommand.source->position.x == ally.position.x);
    CHECK(combinedCommand.strengthPct == 100);
    CHECK(combinedCommand.mainHit);

    ally.alive = false;
    const auto solo = dispatch({ owner, ally, enemy });
    REQUIRE(solo.size() == 1);
    const auto& fallbackCommand = std::get<ModifyAttackEffectCommand>(
        solo.front().value);
    CHECK_FALSE(fallbackCommand.source);
    CHECK(fallbackCommand.strengthPct == 50);
    CHECK_FALSE(fallbackCommand.mainHit);
}


TEST_CASE("BattleEffectSystem binds neutralize-force MP recovery to its producer star",
          "[battle][effect][status][numbers]")
{
    for (int star : { 1, 2, 3 })
    {
        CAPTURE(star);
        auto owner = makeUnit(1, 0, 100, 100);
        owner.star = star;
        auto target = makeUnit(2, 1, 100, 100);
        target.star = 5;
        const std::vector units{ owner, target };
        const auto source = magicBinding(7);
        BattleRuntimeState runtime;
        runtime.effectRules.append(source, namedRules(
            "[{類型: 命中使敵攻擊回內, 觸發次數: 1, 固定回內: 40, 每星回內: 10}]"));
        BattleRuntimeRandom random(1);
        const auto result = BattleEffectSystem{}.dispatch(runtime,
            makeContext(EffectEvent::MainHitBeforeDamage, source, owner, units,
                        AttackEventData{
                            .provenance = attackProvenance(7),
                            .targetUnitId = target.id,
                            .originalTargetUnitId = target.id,
                            .damageKind = BattleDamageKind::Skill,
                        }),
            random);
        REQUIRE(result.size() == 1);
        const auto& application = std::get<ApplyStatusAction>(result.front().value);
        REQUIRE(application.behavior);
        const auto& recovery = std::get<ChangeResourceAction>(
            application.behavior->rules.front().actions.front());
        const auto context = makeContext(
            EffectEvent::HitBeforeDamage, source, target, units,
            AttackEventData{
                .provenance = attackProvenance(7),
                .targetUnitId = owner.id,
                .originalTargetUnitId = owner.id,
                .damageKind = BattleDamageKind::Skill,
            });
        CHECK(BattleEffectSystem::evaluateNumber(recovery.amount, context, owner) == 40 + 10 * star);
    }
}

TEST_CASE("Xuanming settles and reapplies poison only to already poisoned enemies",
          "[battle][effect][ultimate][poison][xuanming]")
{
    const auto rules = namedRules(
        "[{類型: 全體引毒再施毒, 中毒次數: 3, 生命傷害百分比: 4}]");
    for (const bool poisonedEnemies : {false, true})
    {
        CAPTURE(poisonedEnemies);
        auto owner = makeUnit(1, 0, 100, 100);
        owner.poisoned = true;
        auto ally = makeUnit(2, 0, 100, 100);
        ally.poisoned = true;
        auto first = makeUnit(3, 1, 100, 100);
        auto second = makeUnit(4, 1, 100, 100);
        if (poisonedEnemies)
        {
            first.poisoned = true;
            second.poisoned = true;
        }
        const auto clean = makeUnit(5, 1, 100, 100);
        auto bleeding = makeUnit(6, 1, 100, 100);
        bleeding.hasNegativeStatus = true;
        const std::vector units{owner, ally, first, second, clean, bleeding};
        const auto source = magicBinding(21);
        BattleRuntimeState runtime;
        for (const auto& rule : rules) runtime.effectRules.append(source, rule);
        BattleRuntimeRandom random(1);
        const auto result = BattleEffectSystem{}.dispatch(runtime, makeContext(EffectEvent::AttackCommitted, source, owner, units,
                CastEventData{.provenance = castProvenance(21), .targetUnitId = clean.id}), random);
        if (!poisonedEnemies)
        {
            CHECK(result.empty());
            continue;
        }
        REQUIRE(result.size() == 6);
        for (const int targetId : {first.id, second.id})
        {
            std::vector<const EffectCommand*> commands;
            for (const auto& command : result)
                if (command.metadata.targetUnitId == targetId) commands.push_back(&command);
            REQUIRE(commands.size() == 3);
            CHECK(std::holds_alternative<SettleRemainingStatusDamageAction>(
                commands[0]->value));
            CHECK(std::holds_alternative<RemoveStatusAction>(commands[1]->value));
            const auto& poison = std::get<ApplyStatusAction>(commands[2]->value);
            CHECK(poison.status == BattleStatusKind::Poison);
            CHECK(poison.durationFrames == 90);
            CHECK(poisonDamagePercent(poison.behavior) == 4);
        }
    }
}

TEST_CASE("Targeted healing cleanses and heals only two lowest HP allies using the caster star",
          "[battle][effect][ultimate][healing]")
{
    const auto rules = namedRules(
        "[{類型: 治療淨化低血友軍, 友軍數: 2, 每星治療: 30, 生命治療百分比: 6, 淨化數: 1}]");
    REQUIRE(rules.size() == 1);
    for (int star : { 1, 2, 3 })
    {
        CAPTURE(star);
        auto owner = makeUnit(1, 0, 900, 1000);
        owner.star = star;
        auto first = makeUnit(2, 0, 100, 2000);
        first.star = 5;
        const auto second = makeUnit(3, 0, 100, 1000);
        const auto third = makeUnit(4, 0, 200, 1000);
        const auto enemy = makeUnit(5, 1, 1, 1000);
        const std::vector units{ owner, first, second, third, enemy };
        const auto source = magicBinding(134);
        BattleRuntimeState runtime;
        runtime.effectRules.append(source, rules.front());
        BattleRuntimeRandom random(1);
        const auto result = BattleEffectSystem{}.dispatch(runtime, makeContext(EffectEvent::AttackCommitted, source, owner, units,
                               CastEventData{ .provenance = castProvenance(134), .targetUnitId = 5 }),
            random);
        REQUIRE(result.size() == 4);
        int firstHealing{};
        int secondHealing{};
        int cleanses{};
        for (const auto& command : result)
        {
            const int target = command.metadata.targetUnitId;
            REQUIRE((target == 2 || target == 3));
            if (const auto* heal = std::get_if<ChangeResourceEffectCommand>(&command.value))
            {
                (target == 2 ? firstHealing : secondHealing) += heal->resolvedAmount();
            }
            else
            {
                ++cleanses;
            }
        }
        CHECK(firstHealing == 30 * star + 120);
        CHECK(secondHealing == 30 * star + 60);
        CHECK(cleanses == 2);
    }
}

TEST_CASE("Cast shield scales with the caster star", "[battle][effect][ultimate][shield]")
{
    const auto rules = namedRules("[{類型: 出招護盾, 每星護盾: 70}]");
    REQUIRE(rules.size() == 1);
    for (int star : { 1, 2, 3 })
    {
        CAPTURE(star);
        auto owner = makeUnit(1, 0, 100, 100);
        owner.star = star;
        const std::vector units{ owner };
        const auto source = magicBinding(108);
        BattleRuntimeState runtime;
        for (const auto& rule : rules) runtime.effectRules.append(source, rule);
        BattleRuntimeRandom random(1);
        const auto result = BattleEffectSystem{}.dispatch(runtime, makeContext(EffectEvent::AttackCommitted, source, owner, units,
                               CastEventData{ .provenance = castProvenance(108), .targetUnitId = 1 }),
            random);
        REQUIRE(result.size() == 1);
        const auto& shield = std::get<ChangeResourceEffectCommand>(result.back().value);
        CHECK(result.back().metadata.targetUnitId == owner.id);
        CHECK(shield.resource == BattleResource::Shield);
        CHECK(shield.resolvedAmount() == 70 * star);
    }
}

TEST_CASE("Composed resource formulas issue one transaction before healing modifiers", "[battle][effect][composition]")
{
    for (const auto resource : { BattleResource::Hp, BattleResource::Shield })
    {
        const auto configured = resource == BattleResource::Hp
            ? "[{類型: 出招治療自身, 固定治療: 11, 每星治療: 30, 生命治療百分比: 6}]"
            : "[{類型: 出招護盾, 固定護盾: 11, 每星護盾: 30, 生命護盾百分比: 6}]";
        const auto rules = namedRules(configured);
        for (int star : { 1, 2, 3 })
        {
            auto owner = makeUnit(1, 0, 100, 1500);
            owner.star = star;
            const std::vector units{owner};
            const auto source = magicBinding(108);
            BattleRuntimeState runtime;
            for (const auto& rule : rules) runtime.effectRules.append(source, rule);
            BattleRuntimeRandom random(1);
            const auto result = BattleEffectSystem{}.dispatch(runtime, makeContext(EffectEvent::AttackCommitted, source, owner, units,
                    CastEventData{.provenance = castProvenance(108), .targetUnitId = 1}), random);
            REQUIRE(result.size() == 1);
            const auto& command = std::get<ChangeResourceEffectCommand>(result.front().value);
            CHECK(command.resource == resource);
            CHECK(command.resolvedAmount() == 11 + 30 * star + 90);
        }
    }
}

TEST_CASE("Independent cast attributes preserve refresh duration and stacking caps", "[battle][effect][composition]")
{
    const auto rules = namedRules(R"(
- {類型: 出招臨時屬性加成, 屬性: 格擋率, 百分比: 25, 持續幀數: 60}
- {類型: 出招臨時屬性加成, 屬性: 速度, 百分比: 40, 持續幀數: 100}
- {類型: 出招疊加屬性, 屬性: 暴擊率, 每層百分比: 7, 層數上限: 5}
- {類型: 出招疊加屬性, 屬性: 暴擊傷害, 每層百分比: 9, 層數上限: 3}
)");
    REQUIRE(rules.size() == 4);
    const auto& block = std::get<ModifyAttributeAction>(rules[0].actions.front());
    const auto& speed = std::get<ModifyAttributeAction>(rules[1].actions.front());
    const auto& critical = std::get<ModifyAttributeAction>(rules[2].actions.front());
    const auto& criticalDamage = std::get<ModifyAttributeAction>(rules[3].actions.front());
    CHECK(block.attribute == BattleAttribute::BlockChance);
    CHECK(block.operation == AttributeOperation::PercentagePointAdd);
    CHECK(block.durationFrames == 60);
    CHECK(block.stack == EffectStackPolicy::Refresh);
    CHECK(speed.operation == AttributeOperation::PercentAdd);
    CHECK(speed.durationFrames == 100);
    CHECK(critical.stack == EffectStackPolicy::AddStack);
    CHECK(critical.stackLimit == 5);
    CHECK(criticalDamage.attribute == BattleAttribute::CriticalDamage);
    CHECK(criticalDamage.stackLimit == 3);
}

TEST_CASE("Decoupled hit weakening retains its original event and modifier stage", "[battle][effect][composition]")
{
    const auto rules = namedRules(R"(
- {類型: 主擊命中弱化傷害, 傷害百分比: -20, 持續幀數: 90}
- {類型: 命中削弱敵方傷害, 傷害百分比: -45, 持續幀數: 70}
)");
    REQUIRE(rules.size() == 2);
    const auto& before = std::get<ModifyDamageAction>(rules[0].actions.front());
    const auto& after = std::get<ModifyDamageAction>(rules[1].actions.front());
    CHECK(rules[0].event == EffectEvent::MainHitBeforeDamage);
    CHECK(rules[0].conditions.empty());
    CHECK(before.stage == DamageModifierStage::Final);
    CHECK(before.stack == EffectStackPolicy::Refresh);
    CHECK(rules[1].event == EffectEvent::DamageResolved);
    CHECK(rules[1].conditions.size() == 2);
    CHECK(after.stage == DamageModifierStage::BeforeDefense);
    CHECK(after.stack == EffectStackPolicy::Independent);
}

TEST_CASE("Seven star volley counts allied combo casts and fires once per living member", "[battle][effect][seven-star]")
{
    const auto rules = namedRules(R"(
- {類型: 七星歸一, 出招次數: 7, 武功威力: 300, 特效編號: 48}
)");
    std::vector units{makeUnit(1, 0, 100, 100), makeUnit(2, 0, 100, 100),
        makeUnit(3, 0, 100, 100), makeUnit(4, 1, 100, 100)};
    constexpr std::array membership{12};
    for (int index : {0, 1, 3}) units[index].memberComboIds = membership;
    units[0].attack = 100;
    units[1].attack = 240;
    const EffectSourceBinding binding{.kind = EffectSourceKind::Combo, .sourceId = 12,
        .ownerUnitId = 1, .sourceTeam = 0};
    BattleRuntimeState runtime;
    for (int owner : {1, 2})
    {
        auto memberBinding = binding;
        memberBinding.ownerUnitId = owner;
        for (const auto& rule : rules) runtime.effectRules.append(memberBinding, rule);
    }
    BattleRuntimeRandom random(1);
    const auto dispatch = [&](int caster, CastPropagationPolicy policy = CastPropagationPolicy::SourceRules)
    {
        auto provenance = castProvenance(39, policy);
        provenance.sourceUnitId = caster;
        return BattleEffectSystem{}.dispatch(runtime,
            makeContext(EffectEvent::AttackCommitted, binding, units[caster - 1], units,
                CastEventData{.provenance = provenance, .targetUnitId = 4}), random);
    };
    for (int i = 0; i < 6; ++i) CHECK(dispatch(i % 2 + 1).empty());
    CHECK(dispatch(3).empty()); // 無關友軍不計數。
    CHECK(dispatch(4).empty()); // 敵方同門不計數。
    CHECK(dispatch(1, CastPropagationPolicy::NoEffectRules).empty());
    const auto volley = dispatch(2);
    REQUIRE(volley.size() == 2);
    for (const auto& command : volley)
    {
        const auto& attack = std::get<ModifyAttackEffectCommand>(command.value);
        REQUIRE(attack.source);
        CHECK(attack.source->unitId == command.metadata.binding.ownerUnitId);
        CHECK(attack.source->attack == units[attack.source->unitId - 1].attack);
        CHECK_FALSE(attack.damageOverride);
        CHECK(command.metadata.targetUnitId == 4);
        CHECK(attack.propagation == CastPropagationPolicy::NoEffectRules);
        CHECK(attack.independentProjectile.has_value());
    }
    for (int i = 0; i < 3; ++i) CHECK(dispatch(1).empty());
    units[1].alive = false;
    units[1].hp = 0;
    for (int i = 0; i < 3; ++i) CHECK(dispatch(1).empty());
    const auto survivorVolley = dispatch(1);
    REQUIRE(survivorVolley.size() == 1);
    CHECK(survivorVolley[0].metadata.binding.ownerUnitId == 1);
}

TEST_CASE("Separate aura components keep their configured periods and exclude their owner", "[battle][effect][composition]")
{
    const auto rules = namedRules(R"(
- {類型: 友軍治療光環, 半徑單位: 6, 間隔幀數: 3, 治療點數: 25}
- {類型: 友軍攻速光環, 半徑單位: 6, 間隔幀數: 3, 持續幀數: 5, 攻速百分比: 20}
)");
    const auto owner = makeUnit(1, 0, 100, 100);
    auto ally = makeUnit(2, 0, 50, 100);
    const auto enemy = makeUnit(3, 1, 100, 100);
    const std::vector units{owner, ally, enemy};
    const auto source = magicBinding(108);
    BattleRuntimeState runtime;
    for (const auto& rule : rules) runtime.effectRules.append(source, rule);
    BattleRuntimeRandom random(1);
    for (int tick = 1; tick <= 6; ++tick)
    {
        const auto result = BattleEffectSystem{}.dispatch(runtime, makeContext(EffectEvent::FrameAdvanced, source, owner, units,
                FrameTickEventData{.deltaFrames = 1}), random);
        if (tick == 1 || tick == 4)
        {
            REQUIRE(result.size() == 1);
            CHECK(result[0].metadata.targetUnitId == ally.id);
            const auto& speed = std::get<ModifyAttributeEffectCommand>(result[0].value);
            CHECK(speed.attribute == BattleAttribute::AttackSpeed);
            CHECK(speed.amount == 20);
            CHECK(speed.durationFrames == 5);
        }
        else if (tick == 3 || tick == 6)
        {
            REQUIRE(result.size() == 1);
            CHECK(result[0].metadata.targetUnitId == ally.id);
            const auto& heal = std::get<ChangeResourceEffectCommand>(result[0].value);
            CHECK(heal.resource == BattleResource::Hp);
            CHECK(heal.resolvedAmount() == 25);
        }
        else
        {
            CHECK(result.empty());
        }
    }
}
