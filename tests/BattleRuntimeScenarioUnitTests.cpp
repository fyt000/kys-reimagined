#include "BattleRuntimeScenarioTestHelpers.h"
#include "battle/BattlePresentation.h"
#include "HeadlessBattleRunner.h"
#include "BattleCoreTestHelpers.h"
#include "ChessBattleEffectParser.h"
#include "ChessBattleEffectTestHelpers.h"
#include "Find.h"
#include "battle/BattleEffectCommandSystem.h"
#include "battle/BattleResourceRules.h"
#include "battle/BattleStatusSystem.h"
#include "BattleRuntimeRecordTestHelpers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Battle::Test;

namespace
{

BattleSetup basicSessionInput()
{
    auto input = scenarioSetup();
    input.randomSeed = 1;
    input.units = {
        scenarioSetupUnit(0, 0, 100, { 100, 100, 0 }),
        scenarioSetupUnit(1, 1, 100, { 500, 100, 0 }),
    };
    return input;
}

BattleCastSkillState scenarioRangedSkill()
{
    BattleCastSkillState skill;
    skill.id = 501;
    skill.name = "定序彈道";
    skill.soundId = 9;
    skill.form = BattleAttackForm::Ranged;
    skill.magicType = 1;
    skill.visualEffectId = 77;
    skill.travelUnits = 288;
    skill.actProperty = 40;
    skill.magicPower = 80;
    return skill;
}

BattleSetup actionProjectileSessionInput()
{
    auto input = scenarioSetup();
    input.randomSeed = 1;

    auto attacker = scenarioSetupUnit(0, 0, 100, { 100, 100, 0 });
    attacker.actionPlan = BattleActionPlanSeed{
        .hasEquippedSkill = true,
        .normalSkill = scenarioRangedSkill(),
    };
    input.units.push_back(attacker);

    input.units.push_back(scenarioSetupUnit(1, 1, 100, { 180, 100, 0 }));
    return input;
}

ChessMagicEffectDefinition rangedStunDefinition()
{
    return parsedMagicDefinition(18, R"(
- {類型: 武功遠程化}
- {類型: 命中眩暈, 持續幀數: 150}
)");
}

ChessMagicEffectDefinition reducedCostShieldDefinition()
{
    return parsedMagicDefinition(94, R"(
- {類型: 設定出招耗內, 消耗內力: 75}
- {類型: 出招護盾, 每星護盾: 100}
)");
}

ChessMagicEffectDefinition mpRecoveryHealingDefinition()
{
    return parsedMagicDefinition(133,
        "[{類型: 出招回內療癒, 回復內力: 20, 每星治療: 33, 友軍數: 2}]");
}

BattleCastSkillState verticalSliceSkill(int magicId, int magicType = 1)
{
    BattleCastSkillState skill;
    skill.id = magicId;
    skill.name = "行為測試大招";
    skill.form = BattleAttackForm::Ranged;
    skill.magicType = magicType;
    skill.visualEffectId = magicId;
    skill.travelUnits = 576;
    skill.actProperty = 40;
    skill.magicPower = 80;
    return skill;
}

void equipVerticalSliceUltimate(
    BattleSetupUnit& unit,
    int magicId,
    int magicType = 1)
{
    unit.actionPlan = BattleActionPlanSeed{
        .hasEquippedSkill = true,
        .normalSkill = verticalSliceSkill(501, magicType),
        .ultimateSkill = verticalSliceSkill(magicId, magicType),
    };
}

BattleSetupUnit verticalSliceUnit(
    int id,
    int team,
    int hp,
    int maxHp,
    int mp,
    Pointf position,
    int star = 1)
{
    auto unit = scenarioSetupUnit(id, team, hp, position);
    unit.vitals = {hp, maxHp, mp, 100};
    unit.stats = {100, 30, 10};
    unit.star = star;
    return unit;
}

BattleRuntimeState startScenario(BattleSetup input)
{
    auto state = BattleRuntimeSession::createInitialized(input).session.runtime();
    // Scenarios can start mid-fight. Real battles start at full health.
    for (const auto& seed : input.units)
    {
        if (seed.vitals.hp < seed.vitals.maxHp)
            state.units.require(seed.id).vitals.hp = seed.vitals.hp;
    }
    return state;
}

void stunOthers(BattleRuntimeState& state, int activeUnitId = 0)
{
    for (auto& unit : state.units.all())
        if (unit.id != activeUnitId)
            KysChess::Battle::Test::seedStatusClock(unit.status, BattleStatusKind::Stun, 1000, 1000);
}

int damageBlockChargeCount(const BattleRuntimeState& state, std::optional<EffectRuleId> family = {})
{
    int total{};
    for (const auto& status : state.units.require(0).status.statuses)
    {
        if (status.kind == BattleStatusKind::DamageBlockLayer
            && (!family || status.source.familyRuleId == *family))
            total += status.stacks;
    }
    return total;
}

std::optional<BattlePresentationFrame> runUntil(
    BattleRuntimeState& state,
    int maximumFrames,
    const auto& predicate)
{
    BattleFrameRunner runner;
    for (int frame = 0; frame < maximumFrames; ++frame)
    {
        auto result = runner.runFrame(state);
        if (predicate(state, result))
        {
            return result;
        }
    }
    return std::nullopt;
}

std::vector<BattleLogEvent> runUntilCollectingLogs(
    BattleRuntimeState& state,
    int maximumFrames,
    const auto& predicate)
{
    std::vector<BattleLogEvent> logs;
    runUntil(state, maximumFrames, [&](const auto& runtime, const auto& frame)
    {
        logs.append_range(frame.logEvents);
        return predicate(runtime, frame);
    });
    return logs;
}

BattleSetup singleUltimateInput(
    ChessMagicEffectDefinition definition,
    int casterStar = 1,
    int magicType = 1,
    Pointf targetPosition = { 300, 100, 0 })
{
    auto input = scenarioSetup();
    input.randomSeed = 12345;

    input.units = {
        verticalSliceUnit(0, 0, 1000, 1000, 100, {100, 100}, casterStar),
        verticalSliceUnit(1, 1, 10000, 10000, 0, targetPosition),
    };
    equipVerticalSliceUltimate(input.units[0], definition.magicId, magicType);
    input.units[1].stats.defence = 100;
    input.magicEffectDefinitions.push_back(std::move(definition));
    return input;
}

BattleSetup damageBlockRecoveryInput(std::string_view effects)
{
    auto input = basicSessionInput();
    input.units[0].vitals.hp = input.units[0].vitals.maxHp = 1000;
    input.units[1].vitals.hp = input.units[1].vitals.maxHp = 10000;
    input.units[0].stats = {100, 30, 10};
    input.units[1].motion.position = {220, 100, 0};
    input.units[0].vitals.mp = input.units[0].vitals.maxMp;
    equipVerticalSliceUltimate(input.units[0], 42);
    input.units[0].armorId = 9000;
    input.equipmentDefinitions.push_back({
        .itemId = 9000, .equipType = 1,
        .rules = namedRules(effects)});
    return input;
}

BattleRuntimeState divineFlickBattle(
    int mp,
    int normalMagicId = 501)
{
    constexpr int DivineFlickMagicId = 18;

    auto input = scenarioSetup();
    input.randomSeed = 12345;

    auto caster = verticalSliceUnit(
        0, 0, 1000, 1000, mp, { 100, 100, 0 });
    caster.actionPlan = BattleActionPlanSeed{
        .hasEquippedSkill = true,
        .normalSkill = verticalSliceSkill(normalMagicId),
        .ultimateSkill = verticalSliceSkill(DivineFlickMagicId),
    };
    caster.actionPlan->normalSkill.form = BattleAttackForm::Melee;
    caster.actionPlan->normalSkill.travelUnits = 180;
    caster.actionPlan->ultimateSkill.form = BattleAttackForm::Melee;
    caster.actionPlan->ultimateSkill.travelUnits = 180;
    input.units.push_back(caster);

    auto target = verticalSliceUnit(
        1, 1, 10000, 10000, 0, { 300, 100, 0 });
    input.units.push_back(target);
    input.magicEffectDefinitions.push_back(rangedStunDefinition());
    auto state = startScenario(std::move(input));
    stunOthers(state);
    return state;
}

constexpr int CopyRuntimeMagicId = 9101;
constexpr int CopyRuntimeCandidateMagicId = 9102;
constexpr int CopyRuntimeCandidateUnitId = 1;
constexpr int CopyRuntimeOriginalTargetUnitId = 2;
constexpr int CopyRuntimeFallbackTargetUnitId = 3;

void equipCopySkill(BattleSetupUnit& unit, int magicId, std::string name, int power)
{
    equipVerticalSliceUltimate(unit, magicId);
    auto& skill = unit.actionPlan->ultimateSkill;
    skill.name = std::move(name);
    skill.soundId = magicId;
    skill.hurtType = 1;
    skill.magicPower = power;
}

struct CopyScenario
{
    bool includeCandidate = true;
    bool candidateHasUltimate = true;
    bool includeFallback = false;
    bool freezeCopier = false;
    bool enableCopy = true;
};

BattleRuntimeState copyBattle(CopyScenario scenario = {})
{
    auto input = scenarioSetup();
    input.randomSeed = 24680;
    auto copier = verticalSliceUnit(0, 0, 1000, 1000, 100, {100, 100});
    equipCopySkill(copier, CopyRuntimeMagicId, "複製者原招", 60);
    input.units.push_back(copier);
    if (scenario.includeCandidate)
    {
        auto candidate = verticalSliceUnit(CopyRuntimeCandidateUnitId, 0, 1000, 1000, 0, {120, 100});
        if (scenario.candidateHasUltimate)
            equipCopySkill(candidate, CopyRuntimeCandidateMagicId, "候選者絕招", 140);
        input.units.push_back(candidate);
    }
    input.units.push_back(verticalSliceUnit(CopyRuntimeOriginalTargetUnitId, 1, 10000, 10000, 0, {250, 100}));
    if (scenario.includeFallback)
        input.units.push_back(verticalSliceUnit(CopyRuntimeFallbackTargetUnitId, 1, 10000, 10000, 0, {350, 100}));
    ChessMagicEffectDefinition definition{.magicId = CopyRuntimeMagicId, .name = "測試複製武功"};
    if (scenario.enableCopy)
    {
        CopyAttackDefinitionAction copy{
            .sourceUnits = {.kind = EffectSelectorKind::Allies, .count = 1, .excludeOwner = true},
            .copyCount = 1,
        };
        definition.rules.push_back({.id = {1}, .event = EffectEvent::UltimateCommitted, .actions = {copy}});
    }
    // The shield reveals any accidental second activation on the child.
    definition.rules.push_back({.id = {2}, .event = EffectEvent::UltimateCommitted, .actions = {
        ChangeResourceAction{.resource = BattleResource::Shield, .amount = {.flat = 7}, .kind = ResourceChangeKind::Grant},
    }});
    input.magicEffectDefinitions.push_back(std::move(definition));
    auto state = startScenario(std::move(input));
    stunOthers(state, scenario.freezeCopier ? -1 : 0);
    return state;
}

const BattleAttackInstance* copiedRuntimeAttack(const BattleRuntimeState& state)
{
    for (const auto& attack : state.attacks.active)
        if (attack.provenance.cast.origin == CastOriginKind::CopiedAttack) return &attack;
    return nullptr;
}

void settleCopyBattle(BattleRuntimeState& state, size_t expectedCasts)
{
    stunOthers(state, -1);
    REQUIRE(runUntil(state, 180, [](const auto& runtime, const auto&) {
        return runtime.castLifecycle.activeCastIds().empty();
    }));
    CHECK(state.effectIntegration.casts.empty());
    CHECK(state.castLifecycle.work().empty());
    CHECK(state.castLifecycle.casts().size() == expectedCasts);
    CHECK(state.units.require(0).shield == 7);
}

}  // namespace

TEST_CASE("BattleRuntimeScenario_EffectExecutionIsDeterministicForTheSameSeed", "[battle][scenario][determinism]")
{
    for (const auto& definition : {
             rangedStunDefinition(), reducedCostShieldDefinition(), mpRecoveryHealingDefinition()})
    {
        CAPTURE(definition.magicId);
        auto input = singleUltimateInput(definition, 3, 1, { 220, 100, 0 });
        // Compare the opening ultimate and its aftermath, including random draws.
        constexpr int frames = 120;
        input.rules.maximumFrames = frames;
        const auto first = KysChess::HeadlessBattleRunner::run(input);
        const auto second = KysChess::HeadlessBattleRunner::run(std::move(input));
        CHECK(first.summary.endFrame == frames);
        CHECK(std::ranges::any_of(first.digestEvents, [&](const auto& event)
        {
            return event.type == BattleGameplayEventType::CastStarted
                && event.sourceUnitId == 0 && event.skillId == definition.magicId;
        }));
        CHECK(second.summary.endFrame == first.summary.endFrame);
        CHECK(first.digest == second.digest);
        CHECK(first.finalRuntime.random.rawDrawCount() > 0);
        CHECK(second.finalRuntime.random.rawDrawCount() == first.finalRuntime.random.rawDrawCount());
    }
}

TEST_CASE("Battle digest distinguishes a pending revival and an already spent revival",
    "[battle][scenario][determinism][feigned-death]")
{
    auto input = basicSessionInput();
    input.rules.maximumFrames = 2;
    auto battle = HeadlessBattleRunner::run(std::move(input));
    auto& record = battle.finalRuntime.units.require(0);
    record.damage.feignedDeath = BattleFeignedDeath{.config = {100, 40, 80, 50}};
    const auto available = HeadlessBattleRunner::digest(battle);
    record.damage.feignedDeath->used = true;
    const auto spent = HeadlessBattleRunner::digest(battle);
    CHECK(available != spent);
    record.alive = false;
    record.vitals.hp = 0;
    record.feignedDeathFrames = 100;
    const auto pending = HeadlessBattleRunner::digest(battle);
    --record.feignedDeathFrames;
    CHECK(pending != HeadlessBattleRunner::digest(battle));
}

TEST_CASE("BattleRuntimeScenario_ActionProjectileDamageClearsCastState", "[battle][scenario][runtime]")
{
    auto creation = BattleRuntimeSession::createInitialized(actionProjectileSessionInput());
    auto session = std::move(creation.session);

    const auto& runtime = session.runtime();
    bool sawDamage = false;
    for (int frame = 0; frame < 80; ++frame)
    {
        const auto damage = BattlePresentationTest::damageLogsFor(session.runFrame());
        if (!sawDamage && !damage.empty())
        {
            REQUIRE(damage.size() == 1);
            CHECK(damage.front().targetUnitId == 1);
            sawDamage = true;
        }
        const auto& caster = runtime.units.require(0);
        if (sawDamage && !caster.animation.acting() && runtime.units.pendingCastCount() == 0)
        {
            CHECK(runtime.pending.attacks.empty());
            return;
        }
    }
    FAIL("Expected projectile damage and a completed cast within 80 frames");
}

TEST_CASE("BattleRuntimeScenario_ConfiguredHealTargetsLowestHpRatioAlly", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    auto input = scenarioSetup();
    input.randomSeed = 12345;

    auto caster = verticalSliceUnit(
        0, 0, 1000, 1000, 100, { 100, 100, 0 });
    equipVerticalSliceUltimate(caster, 127);
    input.units.push_back(caster);
    input.units.push_back(verticalSliceUnit(
        1, 0, 400, 2000, 0, { 120, 120, 0 }));
    input.units.push_back(verticalSliceUnit(
        2, 0, 300, 1000, 0, { 140, 120, 0 }));
    input.units.push_back(verticalSliceUnit(
        3, 1, 10000, 10000, 0, { 300, 100, 0 }));
    REQUIRE(parseMagicEffects(YAML::Load(R"(
絕招:
  - 武功: 127
    名稱: 測試低血比例治療
    效果:
      - 類型: 治療解毒止血
        友軍數: 1
        生命治療百分比: 7
)"), input.magicEffectDefinitions, "低血比例治療測試"));

    auto state = startScenario(std::move(input));
    REQUIRE(runUntil(state, 180, [](const auto&, const auto& frame)
    {
        return std::ranges::any_of(frame.logEvents, [](const auto& event)
        {
            return event.type == BattleLogEventType::Heal && event.sourceUnitId == 0
                && event.targetUnitId == 1 && event.amount == 140;
        });
    }));
    CHECK(state.units.require(1).vitals.hp == 540);
    CHECK(state.units.require(2).vitals.hp == 300);
}

TEST_CASE("BattleRuntimeScenario_RangedOverrideAppliesOnlyToItsBoundUltimate",
          "[battle][scenario][runtime][ultimate-effect][vertical][exact-runtime]")
{
    constexpr int DivineFlickMagicId = 18;
    constexpr int OtherMagicId = 19;

    SECTION("matching ultimate acquires and casts on a ranged target")
    {
        auto state = divineFlickBattle(100);
        const auto& initialCaster = state.units.require(0);
        CHECK(initialCaster.style == CombatStyle::Melee);
        CHECK(state.units.require(1).motion.position.x
              - initialCaster.motion.position.x
              > state.movement.config.meleeAttackReach);

        BattleFrameRunner runner;
        const auto started = runner.runFrame(state);

        const auto& caster = state.units.require(0);
        CHECK(caster.style == CombatStyle::Ranged);
        CHECK(caster.reach
              > state.units.require(1).motion.position.x
                  - caster.motion.position.x);
        CHECK(caster.motion.position.x == 100.0f);
        const auto& pending = state.units.require(0).pendingCast;
        REQUIRE(pending.has_value());
        CHECK(pending->targetUnitId == 1);
        CHECK(pending->effectCast.provenance.ultimate);
        CHECK(caster.animation.operation == BattleOperationType::RangedProjectile);
        CHECK(pending->effectCast.provenance.magicId == DivineFlickMagicId);
        CHECK(pending->skillPlan.form == BattleAttackForm::Ranged);
        CHECK(std::ranges::any_of(started.gameplayEvents, [](const auto& event)
        {
            return event.type == BattleGameplayEventType::CastStarted
                && event.sourceUnitId == 0
                && event.targetUnitId == 1;
        }));

        const auto released = runUntil(state, 60, [](const auto& runtime, const auto&)
        {
            return std::ranges::any_of(runtime.attacks.active, [](const auto& attack)
            {
                return attack.provenance.valid()
                    && attack.provenance.cast.magicId == DivineFlickMagicId;
            });
        });

        REQUIRE(released);
        const auto attack = std::ranges::find_if(
            state.attacks.active,
            [](const auto& candidate)
            {
                return candidate.provenance.valid()
                    && candidate.provenance.cast.magicId
                        == DivineFlickMagicId;
        });
        REQUIRE(attack != state.attacks.active.end());
        CHECK(attack->state.operationType
              == BattleOperationType::RangedProjectile);
        CHECK(attack->provenance.cast.ultimate);
        const auto castContext = state.effectIntegration.casts.find(
            attack->provenance.cast.castId);
        REQUIRE(castContext != state.effectIntegration.casts.end());
        CHECK(castContext->second.originalTargetUnitId == 1);
    }

    SECTION("a different ultimate does not inherit the bound magic rule")
    {
        auto state = divineFlickBattle(100);
        auto& plan = *state.units.require(0).actionPlan;
        plan.ultimateSkill.id = OtherMagicId;
        plan.ultimateSkill.visualEffectId = OtherMagicId;
        state.units.require(0).actionPlan = std::move(plan);

        BattleFrameRunner runner;
        runner.runFrame(state);

        const auto& caster = state.units.require(0);
        CHECK(caster.vitals.mp == caster.vitals.maxMp);
        CHECK(caster.style == CombatStyle::Melee);
        CHECK(caster.reach == state.movement.config.meleeAttackReach);
        CHECK_FALSE(state.units.require(0).pendingCast);
    }

    SECTION("a normal cast of the same magic does not inherit its ultimate rule")
    {
        auto state = divineFlickBattle(
            0,
            DivineFlickMagicId);

        BattleFrameRunner runner;
        runner.runFrame(state);

        const auto& caster = state.units.require(0);
        CHECK(caster.vitals.mp < caster.vitals.maxMp);
        CHECK(caster.style == CombatStyle::Melee);
        CHECK(caster.reach == state.movement.config.meleeAttackReach);
        CHECK_FALSE(state.units.require(0).pendingCast);
    }
}

TEST_CASE("BattleRuntimeScenario_MpRecoveryHealsAlliesToppedUpByItsRecovery", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    auto input = singleUltimateInput(mpRecoveryHealingDefinition(), 3, 1, { 220, 100, 0 });
    input.units.push_back(verticalSliceUnit(2, 0, 400, 1000, 80, { 100, 180, 0 }));
    input.units.push_back(verticalSliceUnit(3, 0, 400, 1000, 20, { 100, 260, 0 }));
    auto state = startScenario(std::move(input));
    REQUIRE(runUntil(state, 180, [](const auto& runtime, const auto&)
    {
        return runtime.units.require(2).vitals.mp == 100;
    }));
    CHECK(state.units.require(2).vitals.hp == 499);
    CHECK(state.units.require(3).vitals.mp >= 40);
    CHECK(state.units.require(3).vitals.mp < 100);
    CHECK(state.units.require(3).vitals.hp == 400);
    CHECK(state.units.require(2).shield == 0);
    CHECK(state.units.require(3).shield == 0);
}

TEST_CASE("BattleRuntimeScenario_ReducedCostCastSpends75MpAndGrantsStarShield", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    auto state = startScenario(singleUltimateInput(
        reducedCostShieldDefinition(),
        3,
        1,
        { 220, 100, 0 }));

    const auto committed = runUntil(state, 180, [](const auto& runtime, const auto&)
    {
        return runtime.units.require(0).shield > 0;
    });

    CAPTURE(
        state.movement.frame,
        state.units.require(0).vitals.hp,
        state.units.require(0).vitals.mp,
        state.units.require(0).shield,
        state.units.require(0).animation.acting(),
        state.units.pendingCastCount(),
        state.result.ended,
        state.result.winningTeam);
    REQUIRE(committed);
    CHECK(state.units.require(0).vitals.mp == 25);
    CHECK(state.units.require(0).shield == 300);
}

TEST_CASE("BattleRuntimeScenario_SingleSkillRequiresFullMpForUltimateEffects", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    for (const int openingMp : {0, 75, 99, 100})
    {
        CAPTURE(openingMp);
        auto input = singleUltimateInput(reducedCostShieldDefinition(), 3, 1, { 220, 100, 0 });
        // 避開第 0 幀回內，讓首次出招確實以指定內力判定。
        input.battleFrame = 1;
        auto& caster = input.units.front();
        caster.vitals.mp = openingMp;
        caster.actionPlan->normalSkill = caster.actionPlan->ultimateSkill;
        auto state = startScenario(std::move(input));

        REQUIRE(runUntil(state, 180, [](const auto& runtime, const auto&)
        {
            return std::ranges::any_of(runtime.attacks.active, [](const auto& attack)
            {
                return attack.provenance.valid()
                    && attack.provenance.cast.sourceUnitId == 0
                    && attack.provenance.cast.magicId == 94;
            });
        }));

        const bool fullMp = openingMp == 100;
        for (const auto& attack : state.attacks.active)
        {
            if (attack.provenance.valid() && attack.provenance.cast.sourceUnitId == 0)
            {
                CHECK(attack.provenance.cast.ultimate == fullMp);
            }
        }
        const auto& runtimeCaster = state.units.require(0);
        CHECK(runtimeCaster.shield == (fullMp ? 300 : 0));
        if (fullMp)
        {
            CHECK(runtimeCaster.vitals.mp == 25);
        }
        else
        {
            CHECK(runtimeCaster.vitals.mp >= openingMp);
        }
    }
}

TEST_CASE("BattleRuntimeScenario_GlobalStunTargetsEveryLivingEnemyAndLogsEachApplication",
          "[battle][scenario][runtime][ultimate-effect][vertical][logging]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(92,
        "[{類型: 出招全體眩暈, 持續幀數: 70}]"), 1, 1, { 220, 100, 0 });
    input.units.push_back(verticalSliceUnit(
        2, 0, 10000, 10000, 0, { 220, 220, 0 }));
    input.units.push_back(verticalSliceUnit(
        3, 1, 10000, 10000, 0, { 220, 340, 0 }));
    input.units.push_back(verticalSliceUnit(
        4, 1, 0, 10000, 0, { 220, 460, 0 }));
    auto state = startScenario(std::move(input));

    const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&)
    {
        return runtime.units.require(1).controlled()
            && runtime.units.require(3).controlled();
    });

    CHECK(state.units.require(1).controlled());
    CHECK(state.units.require(3).controlled());
    CHECK_FALSE(state.units.require(2).controlled());
    CHECK_FALSE(state.units.require(4).controlled());

    std::vector<const BattleLogEvent*> stunLogs;
    int impactFrames{};
    for (const auto& log : logs)
    {
        if (log.statusId != BattleStatusSemanticId::Stun) continue;
        if (log.semanticSourceKind == "magic")
            stunLogs.push_back(&log);
        else
            impactFrames += log.amount;
    }
    CHECK(impactFrames == 10);
    REQUIRE(stunLogs.size() == 2);
    CHECK(std::ranges::all_of(stunLogs, [](const auto* log)
    {
        return log->type == BattleLogEventType::Status
            && log->sourceUnitId == 0
            && log->semanticSourceTeam == 0
            && log->semanticSourceKind == "magic"
            && log->semanticSourceName == "測試效果"
            && log->frame >= 0
            && log->amount == 70;
    }));
    CHECK(std::ranges::any_of(stunLogs, [](const auto* log)
    {
        return log->targetUnitId == 1;
    }));
    CHECK(std::ranges::any_of(stunLogs, [](const auto* log)
    {
        return log->targetUnitId == 3;
    }));
}

TEST_CASE("BattleRuntimeScenario_HealingAndStackingPureDamageLogTheirEffects",
          "[battle][scenario][runtime][ultimate-effect][vertical][logging]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(106, R"(
- {類型: 出招治療自身, 固定治療: 60, 生命治療百分比: 3}
- {類型: 出招疊加純粹傷害, 每次層數: 1, 層數上限: 10, 每層純粹傷害: 9}
)"), 1, 1, { 220, 100, 0 });
    input.units.front().vitals.hp = 500;
    auto state = startScenario(std::move(input));

    auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&)
    {
        return runtime.units.require(0).status.has(BattleStatusKind::TrueQi)
            && runtime.units.require(0).vitals.hp > 500;
    });
    REQUIRE(state.units.require(0).status.has(BattleStatusKind::TrueQi));
    REQUIRE(state.units.require(0).vitals.hp > 500);

    BattleFrameRunner runner;
    for (int frame = 0; frame < 100 && !state.result.ended; ++frame)
    {
        auto presentation = runner.runFrame(state);
        logs.insert(logs.end(), presentation.logEvents.begin(), presentation.logEvents.end());
    }

    const auto heal = std::ranges::find_if(logs, [](const auto& log)
    {
        return log.type == BattleLogEventType::Heal
            && log.resourceId == BattleResourceSemanticId::HitPoints
            && log.sourceUnitId == 0
            && log.targetUnitId == 0
            && log.semanticSourceKind == "magic"
            && log.semanticSourceName == "測試效果";
    });
    REQUIRE(heal != logs.end());
    CHECK(heal->amount > 0);
    CHECK(heal->frame >= 0);

    const auto trueQi = std::ranges::find_if(logs, [](const auto& log)
    {
        return log.type == BattleLogEventType::Status
            && log.statusId == BattleStatusSemanticId::TrueQi
            && log.sourceUnitId == 0
            && log.targetUnitId == 0
            && log.semanticSourceKind == "magic"
            && log.semanticSourceName == "測試效果"
            && log.stackCount == 1;
    });
    REQUIRE(trueQi != logs.end());
    CHECK(trueQi->frame >= 0);

    CHECK(std::ranges::any_of(logs, [](const auto& log)
    {
        return log.type == BattleLogEventType::Damage
            && log.sourceUnitId == 0
            && log.targetUnitId == 1
            && log.amount > 0
            && log.skillId == 106
            && log.skillName == "測試效果"
            && log.semanticSourceKind == "magic"
            && log.semanticSourceName == "測試效果";
    }));
}

TEST_CASE("BattleRuntimeScenario_StackingDamageBuffLogsBattleSpiritAndPersistentModifiers",
          "[battle][scenario][runtime][ultimate-effect][vertical][logging]")
{
    auto state = startScenario(singleUltimateInput(parsedMagicDefinition(26,
        "[{類型: 出招疊加增傷減傷, 每次層數: 1, 層數上限: 10, 每層增傷百分比: 5, 每層承傷百分比: -1}]"),
        1,
        1,
        { 220, 100, 0 }));

    const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&)
    {
        return runtime.units.require(0).status.has(BattleStatusKind::BattleSpirit);
    });

    const auto* battleSpirit = state.units.require(0).status.find(
        BattleStatusKind::BattleSpirit);
    REQUIRE(battleSpirit != nullptr);
    CHECK(battleSpirit->stacks == 1);

    const auto status = BattleStatusSystem::persistentModifiers(state.units.require(0).status);
    CHECK(status.skillDamagePct == 5);
    CHECK(status.damageReductionPct == 1);

    std::vector<const BattleLogEvent*> modifierLogs;
    for (const auto& log : logs)
    {
        if (log.type == BattleLogEventType::Status
            && log.statusId == BattleStatusSemanticId::DamageModifier
            && log.sourceUnitId == 0
            && log.targetUnitId == 0
            && log.semanticSourceKind == "magic"
            && log.semanticSourceName == "測試效果")
        {
            modifierLogs.push_back(&log);
        }
    }
    REQUIRE(modifierLogs.size() == 2);
    CHECK(std::ranges::all_of(modifierLogs, [](const auto* log)
    {
        return log->stackCount == 1 && log->frame >= 0;
    }));
    CHECK(std::ranges::any_of(modifierLogs, [](const auto* log)
    {
        return log->amount == 5;
    }));
    CHECK(std::ranges::any_of(modifierLogs, [](const auto* log)
    {
        return log->amount == -1;
    }));
}

TEST_CASE("BattleRuntimeScenario_DefenseBypassLogsOnHit", "[battle][scenario][ultimate-effect][logging]")
{
    auto state = startScenario(singleUltimateInput(parsedMagicDefinition(15,
        "[{類型: 命中忽略防禦, 忽略防禦百分比: 100}]"), 1, 1, { 220, 100, 0 }));
    const auto logs = runUntilCollectingLogs(state, 180, [](const auto&, const auto& frame)
    {
        return std::ranges::any_of(frame.logEvents, [](const auto& log)
        {
            return log.statusId == BattleStatusSemanticId::DamageModifier;
        });
    });
    const auto modifier = std::ranges::find_if(logs, [](const auto& log)
    {
        return log.statusId == BattleStatusSemanticId::DamageModifier
            && log.semanticSourceName == "測試效果";
    });
    REQUIRE(modifier != logs.end());
    CHECK(modifier->amount == 100);
    CHECK(modifier->sourceUnitId == 0);
    CHECK(modifier->targetUnitId == 1);
    CHECK(std::ranges::any_of(logs, [&](const auto& log)
    {
        return log.type == BattleLogEventType::Damage
            && log.frame == modifier->frame && log.targetUnitId == 1;
    }));
}

TEST_CASE("A free repeat logs its skill and original target", "[battle][scenario][ultimate-effect][logging]")
{
    auto state = startScenario(singleUltimateInput(parsedMagicDefinition(42,
        "[{類型: 機率免費再出招, 機率百分比: 100}]"), 1, 1, {220, 100}));
    const auto repeated = runUntil(state, 180, [](const auto&, const auto& frame) {
        return std::ranges::contains(frame.logEvents, BattleStatusSemanticId::FreeCast, &BattleLogEvent::statusId);
    });
    REQUIRE(repeated);
    const auto& log = *std::ranges::find(repeated->logEvents, BattleStatusSemanticId::FreeCast, &BattleLogEvent::statusId);
    CHECK(log.semanticSourceName == "測試效果");
    CHECK(log.sourceUnitId == 0);
    CHECK(log.targetUnitId == 1);
    CHECK(log.skillId == 42);
}

TEST_CASE("BattleRuntimeScenario_HitDebuffModifiesDamageAndHealTransactions", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    const auto dealtDamage = [](const auto& frame)
    {
        return std::ranges::any_of(frame.logEvents, [](const auto& event)
        {
            return event.type == BattleLogEventType::Damage
                && event.sourceUnitId == 0
                && event.targetUnitId == 1;
        });
    };

    auto input = singleUltimateInput(parsedMagicDefinition(11,
        "[{類型: 命中易傷減療, 持續幀數: 120}]"),
        1,
        1,
        { 220, 100, 0 });
    input.units[1].vitals.hp = 5000;
    auto state = startScenario(std::move(input));
    const auto hit = runUntil(state, 100, [&](const auto&, const auto& frame)
    {
        return dealtDamage(frame);
    });
    REQUIRE(hit);
    const auto damage = std::ranges::find_if(
        hit->logEvents,
        [](const auto& event)
        {
            return event.type == BattleLogEventType::Damage
                && event.sourceUnitId == 0
                && event.targetUnitId == 1;
        });
    REQUIRE(damage != hit->logEvents.end());
    CHECK(damage->amount == 53);

    const auto& effects = state.units.require(1).status;
    CHECK(effects.has(BattleStatusKind::WitheredBone));
    const auto status = BattleStatusSystem::persistentModifiers(effects);
    CHECK(status.damageTakenPct == 25);
    CHECK(restoreBattleHp(state, state.units.require(1), 1000) == 250);
}

TEST_CASE("Opening damage blocks recover on schedule after exhaustion and stay within their initial capacity",
          "[battle][scenario][damage-block][recovery]")
{
    auto input = damageBlockRecoveryInput(
        "[{類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 4}]");
    auto state = startScenario(std::move(input));
    stunOthers(state, -1);
    const auto charges = [&] { return damageBlockChargeCount(state); };
    BattleFrameRunner runner;
    const auto advanceTo = [&](int frame)
    {
        while (state.movement.frame < frame) runner.runFrame(state);
    };

    REQUIRE(charges() == 2);
    state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    CHECK(charges() == 1);
    advanceTo(3);
    CHECK(charges() == 1);
    advanceTo(4);
    CHECK(charges() == 2);
    advanceTo(12);
    CHECK(charges() == 2);

    for (int i = 0; i < 3; ++i)
        state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    CHECK(charges() == 0);
    CHECK(state.units.require(0).vitals.hp == 990);
    advanceTo(15);
    CHECK(charges() == 0);
    advanceTo(16);
    CHECK(charges() == 1);
    advanceTo(20);
    CHECK(charges() == 2);
    advanceTo(28);
    CHECK(charges() == 2);
}

TEST_CASE("Timed invincibility preserves opening damage blocks while recovery continues",
          "[battle][scenario][damage-block][recovery][invincibility]")
{
    auto input = damageBlockRecoveryInput(
        "[{類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 4}]");
    auto state = startScenario(std::move(input));
    stunOthers(state, -1);
    const auto charges = [&] { return damageBlockChargeCount(state); };
    BattleFrameRunner runner;
    state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    REQUIRE(charges() == 1);
    state.units.require(0).invincible = 6;
    for (int i = 0; i < 5; ++i)
    {
        state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
        runner.runFrame(state);
        CHECK(charges() == (state.movement.frame < 4 ? 1 : 2));
        CHECK(state.units.require(0).vitals.hp == 1000);
    }
    state.units.require(0).invincible = 0;
    state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    CHECK(charges() == 1);
    CHECK(state.units.require(0).vitals.hp == 1000);
}

TEST_CASE("Opening damage block sources recover separately and consume only one charge per hit",
          "[battle][scenario][damage-block][recovery][sources]")
{
    auto input = damageBlockRecoveryInput(R"(
- {類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 4}
- {類型: 開場傷害抵擋, 抵擋次數: 3, 恢復間隔幀數: 6}
)");
    auto state = startScenario(std::move(input));
    stunOthers(state, -1);
    const auto charges = [&](std::uint64_t family) { return damageBlockChargeCount(state, EffectRuleId{family}); };
    BattleFrameRunner runner;
    REQUIRE(charges(0) == 2);
    REQUIRE(charges(2) == 3);
    state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    CHECK(charges(0) == 1);
    CHECK(charges(2) == 3);
    for (int i = 0; i < 4; ++i)
        state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    runner.runFrame(state);
    CHECK(charges(0) == 0);
    CHECK(charges(2) == 0);
    while (state.movement.frame < 4) runner.runFrame(state);
    CHECK(charges(0) == 1);
    CHECK(charges(2) == 0);
    while (state.movement.frame < 6) runner.runFrame(state);
    CHECK(charges(0) == 1);
    CHECK(charges(2) == 1);
    while (state.movement.frame < 24) runner.runFrame(state);
    CHECK(charges(0) == 2);
    CHECK(charges(2) == 3);
    CHECK(state.units.require(0).vitals.hp == 1000);
}

TEST_CASE("Opening recovery does not refill or cap cast-generated damage blocks from the same source",
          "[battle][scenario][damage-block][recovery][sources][cast]")
{
    auto input = damageBlockRecoveryInput(R"(
- {類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 60}
- {類型: 出招累積傷害抵擋, 每次抵擋數: 3, 抵擋上限: 3}
)");
    auto state = startScenario(std::move(input));
    stunOthers(state);
    const auto charges = [&](std::uint64_t family) { return damageBlockChargeCount(state, EffectRuleId{family}); };
    REQUIRE(runUntil(state, 100, [&](const auto&, const auto&) { return charges(2) == 3; }));
    CHECK(charges(0) == 2);
    KysChess::Battle::Test::seedStatusClock(state.units.require(0).status, BattleStatusKind::Stun, 1000, 1000);
    for (int i = 0; i < 3; ++i)
        state.pending.damage.push_back(scenarioPreResolvedDamage(1, 0, 10));
    BattleFrameRunner runner;
    runner.runFrame(state);
    CHECK(charges(0) == 0);
    CHECK(charges(2) == 2);
    while (state.movement.frame < 180) runner.runFrame(state);
    CHECK(charges(0) == 2);
    CHECK(charges(2) == 2);
    CHECK(state.units.require(0).vitals.hp == 1000);
}

TEST_CASE("BattleRuntimeScenario_PiercingFanSpawnsAndDebuffsDefence", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(59, R"(
- {類型: 扇形貫穿攻擊, 彈道數: 5, 展開角度: 180, 傷害百分比: 60}
- {類型: 命中降低防禦, 防禦百分比: -30, 持續幀數: 90}
)"),
        1,
        3,
        { 220, 100, 0 });
    input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {220, 260, 0}));
    auto state = startScenario(std::move(input));

    const auto spawned = runUntil(state, 180, [](const auto& runtime, const auto&) {
        return std::ranges::any_of(runtime.attacks.active, [](const auto& attack) { return attack.state.skillId == 59; });
    });
    REQUIRE(spawned);
    int blades{};
    for (const auto& attack : state.attacks.active)
    {
        if (attack.state.skillId != 59) continue;
        ++blades;
        CHECK(attack.state.through);
        CHECK(attack.provenance.mainHit);
        CHECK(attack.state.strengthPct == 60);
        CHECK(attack.state.additionalHitStrengthPcts.empty());
        CHECK(attack.provenance.sharedHitGroupId > 0);
    }
    REQUIRE(blades == 5);

    std::map<int, int> bladeByTarget;
    const auto recordHits = [&](const BattlePresentationFrame& frame)
    {
        for (const auto& hit : frame.visualEvents)
        {
            if (hit.type == BattleVisualEventType::ProjectileHit && hit.skillId == 59)
            {
                CHECK_FALSE(bladeByTarget.contains(hit.targetUnitId));
                bladeByTarget[hit.targetUnitId] = hit.effectId;
            }
        }
    };
    recordHits(*spawned);
    REQUIRE(runUntil(state, 100, [&](const auto&, const auto& frame) {
        recordHits(frame);
        return bladeByTarget.size() == 2;
    }));
    CHECK(bladeByTarget.at(1) != bladeByTarget.at(2));
    for (int target : {1, 2})
    {
        const auto& modifiers = state.effectCommands.attributeModifiers;
        const auto debuff = std::ranges::find_if(modifiers, [&](const auto& modifier) {
            return modifier.targetUnitId == target && modifier.attribute == BattleAttribute::Defence;
        });
        REQUIRE(debuff != modifiers.end());
        CHECK(debuff->operation == AttributeOperation::PercentAdd);
        CHECK(debuff->amount == -30);
        CHECK(debuff->expiresFrameExclusive == debuff->appliedFrame + 90);
        CHECK(BattleEffectCommandSystem::queryAttribute(state, {
            .unitId = target, .attribute = BattleAttribute::Defence, .baseValue = 100, .frame = state.movement.frame,
        }) == 70);
    }
}

TEST_CASE("Melody heals once on each new enemy and compares allied health again at each bounce",
          "[battle][scenario][runtime][ultimate-effect][melody]")
{
    const int star = GENERATE(1, 2, 3, 4);
    auto input = singleUltimateInput(parsedMagicDefinition(73, "[{類型: 琴音療傷, 每星治療: 30}]"),
        star, 4, {220, 100, 0});
    input.units[0].actionPlan->ultimateSkill.form = BattleAttackForm::Chain;
    input.units[0].vitals.hp = 200;
    const int heal = 30 * star;
    const int partnerHp = 2 * (200 + heal) + heal + 1;
    input.units.push_back(verticalSliceUnit(2, 0, partnerHp, 2000, 0, {100, 200}));
    for (int i = 0; i < 3; ++i)
        input.units.push_back(verticalSliceUnit(3 + i, 1, 10000, 10000, 0, {300.0f + i * 80, 100}));
    auto state = startScenario(std::move(input));
    // Keep the same health ratio comparison after initial star growth.
    state.units.require(2).vitals.maxHp = 2 * state.units.require(0).vitals.maxHp;
    stunOthers(state);
    std::vector<int> casterHealth, partnerHealth;
    runUntil(state, 160, [&](const auto& runtime, const auto& frame) {
        if (std::ranges::any_of(frame.logEvents, [](const auto& log) {
            return log.type == BattleLogEventType::Damage && log.skillId == 73;
        }))
        {
            casterHealth.push_back(runtime.units.require(0).vitals.hp);
            partnerHealth.push_back(runtime.units.require(2).vitals.hp);
        }
        return casterHealth.size() == 4;
    });
    CHECK(casterHealth == std::vector<int>{200 + heal, 200 + 2 * heal, 200 + 2 * heal, 200 + 3 * heal});
    CHECK(partnerHealth == std::vector<int>{partnerHp, partnerHp, partnerHp + heal, partnerHp + heal});
}

TEST_CASE("A charged ring deals the stored hit to each enemy it reaches and starts a new charge",
          "[battle][scenario][runtime][ultimate-effect]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(16,
        "[{類型: 承傷蓄力加傷, 傷害轉換百分比: 100}]"), 1, 1, {200, 100});
    input.units[0].actionPlan->ultimateSkill.form = BattleAttackForm::Ring;
    input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {100, 300}));
    input.units.push_back(verticalSliceUnit(3, 1, 10000, 10000, 0, {100, 540}));
    auto state = startScenario(std::move(input));
    stunOthers(state);
    state.units.require(0).damage.highestHitSinceLastUltimate = 80;

    const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&) {
        return runtime.units.require(2).vitals.hp < 10000;
    });
    std::vector<std::pair<int, int>> bonuses;
    for (const auto& event : logs)
        if (event.type == BattleLogEventType::Damage && event.damageKind == BattleDamageKind::Pure)
            bonuses.emplace_back(event.targetUnitId, event.amount);
    const std::vector<std::pair<int, int>> expected{{1, 80}, {2, 80}};
    CHECK(bonuses == expected);
    CHECK(state.units.require(3).vitals.hp == 10000);
    CHECK(state.units.require(0).damage.highestHitSinceLastUltimate == 0);
}

TEST_CASE("A piercing strike strips each enemy's shield before damage without spilling into HP",
          "[battle][scenario][runtime][ultimate-effect]")
{
    const int star = GENERATE(1, 2, 3);
    const auto fight = [&](int frontShield) {
        auto input = singleUltimateInput(parsedMagicDefinition(59, R"(
- {類型: 命中削減護盾, 每星削盾: 40}
- {類型: 命中降低防禦, 防禦百分比: -20, 持續幀數: 75}
)"), star, 3, {250, 100, 0});
        input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {410, 100, 0}));
        input.units.push_back(verticalSliceUnit(3, 1, 10000, 10000, 0, {250, 300, 0}));
        auto state = startScenario(std::move(input));
        stunOthers(state);
        state.units.require(1).setShield(frontShield);
        state.units.require(2).setShield(1000);
        state.units.require(3).setShield(1000);
        const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&) {
            return runtime.units.require(2).shield < 1000;
        });
        std::vector<std::pair<int, int>> reductions;
        for (const auto& log : logs)
            if (log.resourceId == BattleResourceSemanticId::Shield && log.statusId == BattleStatusSemanticId::ResourceChanged)
                reductions.emplace_back(log.targetUnitId, log.amount);
        std::vector<std::pair<int, int>> expected;
        if (frontShield) expected.emplace_back(1, -frontShield);
        expected.emplace_back(2, -40 * star);
        CHECK(reductions == expected);
        CHECK(state.units.require(2).vitals.hp == 10000);
        CHECK(state.units.require(3).shield == 1000);
        const auto& modifiers = state.effectCommands.attributeModifiers;
        REQUIRE(modifiers.size() == 2);
        for (const auto& modifier : modifiers)
        {
            CHECK(modifier.attribute == BattleAttribute::Defence);
            CHECK(modifier.amount == -20);
            CHECK(modifier.expiresFrameExclusive == modifier.appliedFrame + 75);
        }
        return state.units.require(1).vitals.hp;
    };
    const int unshieldedHp = fight(0);
    CHECK(unshieldedHp < 10000);
    CHECK(fight(15) == unshieldedHp);
}

TEST_CASE("A ranged ultimate's tracking shot deals fixed damage once to the farthest enemy",
          "[battle][scenario][runtime][ultimate-effect]")
{
    const int star = GENERATE(1, 2, 3);
    auto input = singleUltimateInput(parsedMagicDefinition(40,
        "[{類型: 最遠敵人追蹤純粹傷害, 每星傷害: 70}]"), star, 2, {260, 100, 0});
    input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {100, 420, 0}));
    auto state = startScenario(std::move(input));
    stunOthers(state);

    const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&) {
        return runtime.units.require(2).vitals.hp < 10000;
    });
    CHECK(std::ranges::count_if(logs, [](const auto& event) {
        return event.type == BattleLogEventType::Damage && event.skillId == 40
            && event.damageKind == BattleDamageKind::Skill && event.targetUnitId == 1;
    }) == 4);
    CHECK(std::ranges::count_if(logs, [](const auto& event) {
        return event.type == BattleLogEventType::Damage && event.damageKind == BattleDamageKind::Pure;
    }) == 1);
    CHECK(state.units.require(2).vitals.hp == 10000 - 70 * star);
}

TEST_CASE("An assisted blade contact identifies both attackers", "[battle][scenario][runtime][ultimate-effect]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(62,
        "[{類型: 同武功友軍合擊, 友軍傷害百分比: 75, 自身傷害百分比: 25}]"), 1, 3, {220, 100, 0});
    auto ally = verticalSliceUnit(2, 0, 1000, 1000, 0, {220, 180, 0});
    equipVerticalSliceUltimate(ally, 62, 3);
    input.units.push_back(ally);
    auto state = startScenario(std::move(input));
    REQUIRE(runUntil(state, 180, [](const auto&, const auto& frame) {
        return std::ranges::any_of(frame.visualEvents, [](const auto& e) {
            return e.type == BattleVisualEventType::ProjectileHit && e.skillId == 62
                && e.sourceUnitId == 2 && e.jointCasterId == 0 && e.targetUnitId == 1;
        });
    }));
}

TEST_CASE("The bell cord snaps when the pull impulse is accepted", "[battle][scenario][runtime][ultimate-effect]")
{
    auto state = startScenario(singleUltimateInput(parsedMagicDefinition(79,
        "[{類型: 命中牽引眩暈, 敵人數: 3, 半徑單位: 108, 牽引距離單位: 108, 眩暈幀數: 5}]"), 1, 3, {220, 100, 0}));
    REQUIRE(runUntil(state, 180, [](const auto&, const auto& frame) {
        return std::ranges::any_of(frame.visualEvents, [](const auto& e) {
            return e.type == BattleVisualEventType::PullContact && e.skillId == 79
                && e.sourceUnitId == 0 && e.targetUnitId == 1 && e.velocity.x > 0;
        });
    }));
}

TEST_CASE("BattleRuntimeScenario_AfterimagesSpawnWithTheRootAttack", "[battle][scenario][runtime][ultimate-effect][vertical]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(105, R"(
- {類型: 出招臨時屬性加成, 屬性: 速度, 百分比: 40, 持續幀數: 100}
- {類型: 出招臨時屬性加成, 屬性: 閃避率, 百分比: 20, 持續幀數: 100}
- {類型: 出招殘影攻擊, 持續幀數: 100, 敵人數: 3, 殘影數: 2, 殘影傷害百分比: 50}
)"),
        1,
        1,
        { 300, 100, 0 });
    input.units.push_back(verticalSliceUnit(
        2, 1, 10000, 10000, 0, { 320, 40, 0 }));
    input.units.push_back(verticalSliceUnit(
        3, 1, 10000, 10000, 0, { 320, 160, 0 }));
    auto state = startScenario(std::move(input));

    const auto spawned = runUntil(state, 180, [](const auto&, const auto& frame)
    {
        return std::ranges::any_of(frame.gameplayEvents, [](const auto& event)
        {
            return event.type == BattleGameplayEventType::AttackSpawned
                && event.sourceUnitId == 0;
        });
    });

    REQUIRE(spawned);
    CHECK(state.pending.attacks.empty());

    const auto& attacks = state.attacks.active;
    const auto root = std::ranges::find_if(attacks, [](const auto& attack) {
        return attack.state.skillId == 105 && attack.provenance.rootAttack;
    });
    REQUIRE(root != attacks.end());
    CHECK(root->provenance.mainHit);
    CHECK(root->provenance.propagation == CastPropagationPolicy::SourceRules);
    CHECK(root->state.strengthPct == 100);
    std::vector<int> echoTargets;
    for (const auto& attack : attacks)
    {
        if (attack.state.attackSourceUnitId != 0 || attack.state.skillId != 105) continue;
        CHECK(std::ranges::any_of(spawned->gameplayEvents, [&](const auto& event) {
            return event.type == BattleGameplayEventType::AttackSpawned && event.effectId == attack.id;
        }));
        if (attack.id == root->id) continue;
        CHECK(attack.provenance.origin == BattleAttackOriginKind::Echo);
        CHECK_FALSE(attack.provenance.mainHit);
        CHECK(attack.state.strengthPct == 50);
        CHECK(attack.provenance.parentAttackId == root->provenance.attackId);
        CHECK(attack.provenance.propagation == CastPropagationPolicy::NoEffectRules);
        echoTargets.push_back(attack.state.preferredTargetUnitId);
        const auto visual = std::ranges::find_if(spawned->visualEvents, [&](const auto& event) {
            return event.type == BattleVisualEventType::ProjectileSpawned && event.effectId == attack.id;
        });
        REQUIRE(visual != spawned->visualEvents.end());
        CHECK(visual->visualEffectId == root->state.visualEffectId);
        CHECK(visual->velocity.norm() > 0.0f);
    }
    std::ranges::sort(echoTargets);
    CHECK(echoTargets == std::vector<int>{2, 3});
}

TEST_CASE("Manual and automatic ultimates copy one ally attack at no additional cost",
          "[battle][scenario][runtime][ultimate-effect][copy][auto-ultimate]")
{
    const bool automatic = GENERATE(false, true);
    const auto setup = [&](bool enableCopy)
    {
        auto state = copyBattle({.freezeCopier = automatic, .enableCopy = enableCopy});
        if (automatic)
        {
            state.units.require(0).vitals.mp = 37;
            state.effectRules.append({EffectSourceKind::Combo, 9001, 0, 0}, EffectRule{
                .id = {1}, .event = EffectEvent::FrameAdvanced, .maxActivations = 1, .intervalFrames = 1,
                .actions = {AutoUltimateCastRequest{.announce = true}},
            });
        }
        return state;
    };
    auto state = setup(true);
    auto control = setup(false);
    const auto logs = runUntilCollectingLogs(state, 180, [&](const auto& runtime, const auto&) {
        runBattleFrame(control);
        return copiedRuntimeAttack(runtime) != nullptr;
    });
    const auto* copied = copiedRuntimeAttack(state);
    REQUIRE(copied);
    CHECK(state.units.require(0).vitals.mp == control.units.require(0).vitals.mp);
    CHECK(state.units.require(0).vitals.mp < 100);
    CHECK(copied->state.attackSourceUnitId == 0);
    CHECK(copied->state.skillId == CopyRuntimeCandidateMagicId);
    CHECK(copied->state.skillMagicPower == 140);
    CHECK(copied->state.visualEffectId == CopyRuntimeCandidateMagicId);

    const auto& child = copied->provenance.cast;
    REQUIRE(child.parentCastId);
    CHECK(child.rootCastId == *child.parentCastId);
    CHECK(child.castId != child.rootCastId);
    CHECK(child.ultimate);
    CHECK(child.propagation == CastPropagationPolicy::SuppressUltimateRules);
    CHECK(state.castLifecycle.runtime(*child.parentCastId).provenance.magicId == CopyRuntimeMagicId);
    CHECK(state.effectIntegration.casts.at(child.castId).originalTargetUnitId == CopyRuntimeOriginalTargetUnitId);
    int roots{};
    for (const auto& attack : state.attacks.active)
    {
        if (attack.provenance.cast.origin != CastOriginKind::CopiedAttack) continue;
        CHECK(attack.provenance.cast.castId == child.castId);
        CHECK(attack.provenance.propagation == CastPropagationPolicy::SuppressUltimateRules);
        if (attack.provenance.rootAttack) ++roots;
    }
    CHECK(roots == 1);
    const auto log = std::ranges::find(logs, BattleStatusSemanticId::AttackCopied, &BattleLogEvent::statusId);
    REQUIRE(log != logs.end());
    CHECK(log->semanticSourceName == "測試複製武功");
    CHECK(log->sourceUnitId == 0);
    CHECK(log->targetUnitId == CopyRuntimeCandidateUnitId);
    CHECK(log->skillId == CopyRuntimeCandidateMagicId);
    CHECK(log->skillName == "候選者絕招");
    if (automatic)
        CHECK(std::ranges::any_of(logs, [](const auto& entry) {
            return BattleLogTest::textOf(entry) == "自動絕招·複製者原招";
        }));
    settleCopyBattle(state, 2);
}

TEST_CASE("Losing a copy target during windup retargets both casts or cancels the battle",
          "[battle][scenario][runtime][ultimate-effect][copy]")
{
    const bool fallback = GENERATE(false, true);
    auto state = copyBattle({.includeFallback = fallback});
    state.units.require(CopyRuntimeOriginalTargetUnitId).vitals.hp = 10;
    state.pending.damage.push_back(scenarioPreResolvedDamage(
        CopyRuntimeCandidateUnitId, CopyRuntimeOriginalTargetUnitId, 10));
    runBattleFrame(state);
    REQUIRE_FALSE(state.units.require(CopyRuntimeOriginalTargetUnitId).alive);
    const auto& pending = state.units.require(0).pendingCast;
    if (!fallback)
    {
        CHECK(state.result.ended);
        CHECK(state.result.winningTeam == 0);
        CHECK_FALSE(pending);
        CHECK(state.pending.attacks.empty());
        CHECK(state.effectIntegration.casts.empty());
        CHECK(state.castLifecycle.activeCastIds().empty());
        CHECK(state.castLifecycle.work().empty());
        REQUIRE(state.castLifecycle.casts().size() == 1);
        CHECK(state.castLifecycle.runtime(BattleCastId{1}).terminalReason == BattleCastTerminalReason::BattleEnded);
        return;
    }
    REQUIRE(pending);
    CHECK(pending->targetUnitId == CopyRuntimeOriginalTargetUnitId);
    REQUIRE(runUntil(state, 180, [](const auto& runtime, const auto&) { return copiedRuntimeAttack(runtime); }));
    const auto& child = copiedRuntimeAttack(state)->provenance.cast;
    REQUIRE(child.parentCastId);
    for (const auto id : {child.castId, *child.parentCastId})
        CHECK(state.effectIntegration.casts.at(id).originalTargetUnitId == CopyRuntimeFallbackTargetUnitId);
}

TEST_CASE("A copy with no eligible ultimate produces only the original cast and no copy log",
          "[battle][scenario][runtime][ultimate-effect][copy]")
{
    const bool allyPresent = GENERATE(false, true);
    auto state = copyBattle({.includeCandidate = allyPresent, .candidateHasUltimate = false});
    const auto logs = runUntilCollectingLogs(state, 180, [](const auto& runtime, const auto&) {
        return !runtime.attacks.active.empty();
    });
    REQUIRE_FALSE(state.attacks.active.empty());
    CHECK(state.attacks.active.front().provenance.cast.magicId == CopyRuntimeMagicId);
    CHECK_FALSE(copiedRuntimeAttack(state));
    CHECK_FALSE(std::ranges::contains(logs, BattleStatusSemanticId::AttackCopied, &BattleLogEvent::statusId));
    settleCopyBattle(state, 1);
}

TEST_CASE("A fan rolls once when a middle blade reaches the original target", "[battle][scenario][cast][bounce]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(59, R"(
        - {類型: 扇形貫穿攻擊, 彈道數: 5, 展開角度: 180, 傷害百分比: 60}
        - {類型: 攻擊機率彈射, 追加命中次數: 1, 機率百分比: 100, 半徑單位: 180}
        - {類型: 絕招追加彈道, 彈道數: 1}
    )"), 1, 3, {300, 100});
    input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {300, 250}));
    auto state = startScenario(std::move(input));
    stunOthers(state);
    REQUIRE(runUntil(state, 90, [](const auto& runtime, const auto&)
    {
        return std::ranges::any_of(runtime.attacks.active, [](const auto& attack)
        {
            return attack.provenance.sharedHitGroupId && std::ranges::contains(attack.hitUnitIds, 1);
        });
    }));
    const auto& active = state.attacks.active;
    CHECK(active.front().hitUnitIds.empty());
    const auto isBounce = [](const auto& shot) { return shot.provenance.origin == BattleAttackOriginKind::Bounce; };
    REQUIRE(std::ranges::count_if(active, isBounce) == 1);
    const auto path = std::ranges::find_if(active, isBounce);
    CHECK(path->provenance.parentAttackId == active.at(2).provenance.attackId);
    CHECK(path->state.preferredTargetUnitId == 2);

    REQUIRE(runUntil(state, 20, [](const auto& runtime, const auto&)
    {
        return std::ranges::any_of(runtime.attacks.active, [](const auto& shot)
        {
            return shot.state.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile
                && shot.hitUnitIds == std::vector{1};
        });
    }));
    const auto shot = std::ranges::find_if(active, [](const auto& attack)
    {
        return attack.state.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile;
    });
    REQUIRE(shot != active.end());
    CHECK(shot->provenance.sharedHitGroupId == 0);
    CHECK_FALSE(shot->provenance.mainHit);
    CHECK(shot->state.strengthPct == 100);
}

TEST_CASE("A melee ultimate launches two piercing shots and only its direct hit starts a bounce", "[battle][scenario][cast][bounce]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(42, R"(
        - {類型: 絕招追加彈道, 彈道數: 2}
        - {類型: 攻擊機率彈射, 追加命中次數: 1, 機率百分比: 100, 半徑單位: 150}
    )"), 1, 1, {200, 100});
    input.units.front().actionPlan->ultimateSkill.form = BattleAttackForm::Melee;
    input.units.push_back(verticalSliceUnit(2, 1, 10000, 10000, 0, {320, 100}));
    auto state = startScenario(std::move(input));
    stunOthers(state);
    const auto release = runUntil(state, 90, [](const auto& runtime, const auto&)
    {
        return !runtime.attacks.active.empty();
    });
    REQUIRE(release);
    const auto& active = state.attacks.active;
    REQUIRE(active.size() == 2);
    CHECK(active[0].state.attackForm == BattleAttackForm::Melee);
    CHECK(active[0].state.sharedMeleeSplashCount == 1);
    CHECK(active[1].provenance.origin == BattleAttackOriginKind::Bounce);
    CHECK(active[1].provenance.parentAttackId == active[0].provenance.attackId);
    CHECK_FALSE(active[1].provenance.mainHit);
    CHECK(active[1].state.sharedMeleeSplashCount == 0);
    CHECK(active[1].state.preferredTargetUnitId == 2);
    for (int delay : {6, 12})
    {
        const auto launch = runUntil(state, 12, [](const auto&, const auto& frame)
        {
            return std::ranges::any_of(frame.visualEvents, [](const auto& event)
            {
                return event.type == BattleVisualEventType::ProjectileSpawned
                    && event.launch == BattleProjectileLaunch::FollowUp;
            });
        });
        REQUIRE(launch);
        CHECK(launch->frame == release->frame + delay);
        const auto& shot = active.back();
        CHECK(shot.state.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile);
        CHECK(shot.state.primaryTargetUnitId == 1);
        CHECK(shot.hitUnitIds == std::vector{1});
        CHECK_FALSE(shot.provenance.mainHit);
    }
    REQUIRE(runUntil(state, 20, [](const auto& runtime, const auto&)
    {
        return std::ranges::count_if(runtime.attacks.active, [](const auto& shot)
        {
            return shot.state.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile
                && shot.hitUnitIds == std::vector{1, 2};
        }) == 2;
    }));
}

TEST_CASE("Free repeats keep the skill's own hits without the extra ultimate projectiles", "[battle][scenario][cast]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(42, R"(
        - { 類型: 機率免費再出招, 機率百分比: 100 }
        - { 類型: 絕招追加彈道, 彈道數: 2 }
    )"));
    input.units.front().actionPlan->ultimateSkill.form = BattleAttackForm::Ranged;
    auto state = startScenario(std::move(input));
    bool sawBonus = false;
    for (int i = 0; i < 180; ++i)
    {
        runBattleFrame(state);
        sawBonus |= std::ranges::count_if(state.attacks.active, [](const auto& attack)
        {
            return attack.provenance.cast.origin == CastOriginKind::Ultimate
                && attack.state.castSubrequestKind == BattleAttackCastSubrequestKind::ExtraProjectile
                && !attack.provenance.mainHit && attack.state.additionalHitStrengthPcts.empty();
        }) == 2;
        for (const auto& attack : state.pending.attacks)
        {
            if (attack.provenance.cast.origin != CastOriginKind::FreeRepeat) continue;
            REQUIRE(sawBonus);
            CHECK(std::ranges::count_if(state.pending.attacks, [](const auto& shot)
            {
                return shot.provenance.cast.origin == CastOriginKind::FreeRepeat;
            }) == 1);
            CHECK(attack.initial.additionalHitStrengthPcts == std::vector<int>{ 35, 35, 35 });
            return;
        }
    }
    FAIL("Expected the guaranteed free repeat");
}

TEST_CASE("A free repeat of a sliding attack repeats only the ordinary strike", "[battle][scenario][ultimate-effect][dash]")
{
    auto input = singleUltimateInput(parsedMagicDefinition(42, "[{類型: 機率免費再出招, 機率百分比: 100}]"));
    auto& plan = *input.units.front().actionPlan;
    plan.normalSkill.form = BattleAttackForm::Melee;
    plan.ultimateSkill.form = BattleAttackForm::Melee;
    auto state = startScenario(std::move(input));
    addTestCastMobilityRule(state, 0, CastMobilityPolicy::DashAttack);
    runUntil(state, 180, [](const auto& runtime, const auto&)
    {
        return std::ranges::any_of(runtime.pending.attacks, [](const auto& request)
        {
            return request.provenance.cast.origin == CastOriginKind::FreeRepeat;
        });
    });
    std::vector<BattleAttackCastSubrequestKind> hits;
    for (const auto& request : state.pending.attacks)
    {
        if (request.provenance.cast.origin == CastOriginKind::FreeRepeat)
            hits.push_back(request.initial.castSubrequestKind);
    }
    using enum BattleAttackCastSubrequestKind;
    CHECK(hits == std::vector{SkillHit});
}
