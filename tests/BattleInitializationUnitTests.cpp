#include "EffectCommandTestHelpers.h"
#include "battle/BattleInitialization.h"
#include "battle/BattleEffectEventBridge.h"
#include "battle/BattleMath.h"
#include "battle/BattleRuntimeEffects.h"
#include "battle/BattleRuntimeSession.h"
#include "BattleCoreTestHelpers.h"
#include "ChessGameSessionTestHelpers.h"
#include "Find.h"
#include "ChessGameplayEffect.h"
#include <yaml-cpp/yaml.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <utility>

using namespace KysChess::Battle;
using namespace KysChess;
using namespace KysChess::Battle::Test;

namespace
{

BattleSetupUnit fighter(int id, int roleId, int team = 0, int star = 1)
{
    BattleSetupUnit seed;
    seed.id = id;
    seed.realRoleId = roleId;
    seed.team = team;
    seed.star = star;
    seed.cost = 1;
    seed.vitals = {100, 100, 0, 100};
    seed.stats = {20, 30, 40};
    return seed;
}

BattleRuntimeState startBattle(const BattleSetup& setup, int frame = 0)
{
    auto runtime = testBattle({});
    runtime.gridTransform = {36.0, 18};
    runtime.movement.frame = frame;
    initializeBattle(runtime, setup);
    return runtime;
}

BattleSetupComboThreshold gameplayThreshold(
    int count,
    const std::string& yaml,
    std::uint64_t& nextRuleId)
{
    BattleSetupComboThreshold threshold;
    threshold.count = count;
    std::vector<GameplayEffect> effects;
    REQUIRE(parseGameplayEffects(YAML::Load(yaml), effects, threshold.rules, nextRuleId, "羈絆互動測試"));
    return threshold;
}

BattleCastSkillState makeHadesTestSkillSeed(
    int attackAreaType = 0,
    int travelUnits = 180,
    std::string name = "普通攻擊",
    int soundId = 55,
    int visualEffectId = 44)
{
    BattleCastSkillState seed;
    seed.id = 1;
    seed.name = std::move(name);
    seed.soundId = soundId;
    seed.form = attackAreaType == 0 ? BattleAttackForm::Melee : BattleAttackForm::Ranged;
    seed.magicType = 1;
    seed.travelUnits = travelUnits;
    seed.visualEffectId = visualEffectId;
    seed.actProperty = 40;
    seed.magicPower = 40;
    return seed;
}

void addInitializedRuntimeTestUnit(
    BattleSetup& input,
    int unitId,
    int realRoleId,
    int team,
    int gridX,
    int gridY,
    int faceTowards,
    BattleCastSkillState normalSkill = makeHadesTestSkillSeed(),
    BattleCastSkillState ultimateSkill = makeHadesTestSkillSeed())
{
    auto& seed = input.units.emplace_back(fighter(unitId, realRoleId, team));
    seed.grid = {gridX, gridY};
    seed.vitals = { 120, 120, 0, 100 };
    seed.stats = { 30, 20, 40 };
    seed.motion.position = areaGridWorldPosition(input.rules.gridTransform, gridX, gridY);
    seed.motion.facing = faceTowards == Towards_LeftUp ? Pointf{ -1.0f, 0.0f, 0.0f } : Pointf{ 1.0f, 0.0f, 0.0f };
    seed.physicalPower = 100;
    seed.actionPlan = BattleActionPlanSeed{
        .hasEquippedSkill = true,
        .normalSkill = std::move(normalSkill),
        .ultimateSkill = std::move(ultimateSkill),
    };
}

}  // namespace

TEST_CASE("Nine Yin starts before the first tick for every delivery form and only its members",
    "[battle][initialization][synergy]")
{
    BattleSetup setup;
    std::uint64_t next = 1;
    setup.comboDefinitions.push_back({905, "九陰傳人", {10, 20, 30, 40},
        {gameplayThreshold(2, "[{類型: 分卷同修}]", next), gameplayThreshold(4, "[{類型: 雙卷合璧}]", next)}});
    setup.units = {fighter(0, 10), fighter(1, 20), fighter(2, 50), fighter(3, 10, 1)};
    setup.units[0].actionPlan.emplace().normalSkill.form = BattleAttackForm::Ranged;
    setup.units[1].actionPlan.emplace().normalSkill.form = BattleAttackForm::Ring;
    SECTION("Two start with protection")
    {
        auto runtime = startBattle(setup);
        for (int id : {0, 1})
        {
            const auto& synergy = runtime.units.require(id).synergy;
            CHECK(synergy.upperVolumeActive(0));
            CHECK_FALSE(synergy.lowerVolumeActive(0));
        }
    }
    SECTION("Four start with both volumes and then enter the upper volume")
    {
        setup.units.push_back(fighter(4, 30));
        setup.units.push_back(fighter(5, 40));
        auto runtime = startBattle(setup);
        for (int id : {0, 1, 4, 5})
        {
            const auto& synergy = runtime.units.require(id).synergy;
            CHECK(synergy.upperVolumeActive(0));
            CHECK(synergy.lowerVolumeActive(0));
            CHECK(synergy.combined(119));
            CHECK_FALSE(synergy.combined(120));
            CHECK(synergy.upperVolumeActive(120));
            CHECK_FALSE(synergy.lowerVolumeActive(120));
        }
        for (int id : {2, 3})
            CHECK(runtime.units.require(id).synergy.yinTier == 0);
    }
}

TEST_CASE("A shared weapon grants both named exclusives on both wielders at battle start",
    "[battle][initialization][yue-sword]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 10), fighter(1, 20), fighter(2, 10, 1)};
    setup.units[1].weaponId = 700;
    std::uint64_t next = 1;
    setup.comboDefinitions.push_back({7, "雙劍", {10, 20},
        {gameplayThreshold(2, "[{類型: 一劍雙傳, 武器ID: 700}]", next)}});
    setup.equipmentSynergies.push_back({{10}, 700, {},
        gameplayThreshold(1, "[{類型: 探海斬蛟, 威力百分比: 43}]", next).rules});
    setup.equipmentSynergies.push_back({{20}, 700, {},
        gameplayThreshold(1, "[{類型: 開場內力, 內力百分比: 78}, {類型: 驚鴻一現, 返回幀數: 9}]", next).rules});
    const auto runtime = startBattle(setup);
    for (int id : {0, 1, 2})
    {
        CHECK(effectAdjustedAttribute(runtime, id, BattleAttribute::DodgeCounterPower, 0) == (id == 2 ? 0 : 43));
        CHECK(runtime.units.require(id).vitals.mp == (id == 2 ? 0 : 78));
    }
}

TEST_CASE("A disguised sliding wielder sweeps nearby enemies before retreating and still hits at range",
    "[battle][initialization][movement][fan-wave]")
{
    BattleSetup setup;
    setup.rules = makeHadesBattleRuntimeRules(36, 64);
    setup.terrain.resize(64);
    std::uint64_t next = 1;
    setup.comboDefinitions.push_back({7, "千面", {10, 20},
        {gameplayThreshold(2, "[{類型: 冒名頂替}]", next)}});
    setup.comboDefinitions.push_back({8, "踏雪無痕", {20},
        {gameplayThreshold(2, "[{類型: 滑步攻擊}]", next)}});
    setup.equipmentDefinitions.push_back({701, 1, {"踏雪無痕"}});
    setup.equipmentSynergies.push_back({{99}, 700, {},
        gameplayThreshold(1, "[{類型: 扇形氣浪, 彈速百分比: 500}]", next).rules});

    const auto add = [&](int id, int role, int team, Pointf position)
    {
        auto& unit = setup.units.emplace_back(fighter(id, role, team));
        unit.motion.position = position;
        unit.motion.facing = {1, 0};
        unit.grid = setup.rules.gridTransform.toGrid(position);
        unit.stats.speed = 0;
        unit.vitals = {1000, 1000, 0, 100};
    };
    add(0, 10, 0, {2304, 1080});
    add(1, 20, 0, {2304, 1440});
    add(2, 30, 1, {2364, 1080}); // Between the wielder and the fan apex, 72 units ahead.
    add(3, 31, 1, {2604, 1080});
    add(4, 32, 1, {2214, 1080});
    auto& wielder = setup.units.front();
    wielder.weaponId = 700;
    wielder.armorId = 701;
    wielder.stats.speed = 120;
    auto skill = makeHadesTestSkillSeed(1, 288);
    skill.magicPower = 450;
    wielder.actionPlan = BattleActionPlanSeed{.normalSkill = skill, .ultimateSkill = skill};
    bool ultimate{};
    SECTION("Normal attack") {}
    SECTION("Ultimate") { ultimate = true; }
    wielder.openingMp = ultimate ? 100 : 0;

    auto battle = BattleRuntimeSession::createInitialized(std::move(setup));
    const auto& runtime = battle.session.runtime();
    const auto& caster = runtime.units.require(0);
    for (int i = 0; i < 40 && runtime.attacks.active.empty(); ++i) battle.session.runFrame();
    REQUIRE(runtime.attacks.active.size() == 1);
    REQUIRE(runtime.attacks.active.front().state.attackForm == BattleAttackForm::Fan);
    CHECK(runtime.attacks.active.front().provenance.cast.ultimate == ultimate);
    const int closeHp = runtime.units.require(2).vitals.hp;
    CHECK(closeHp < 1000);
    CHECK(runtime.units.require(3).vitals.hp == 1000);
    battle.session.runFrame();
    CHECK(caster.motion.movementDashFrames > 0);
    for (int i = 0; i < runtime.movement.config.dashFrames; ++i) battle.session.runFrame();
    CHECK(caster.motion.position.x < 2304);
    CHECK(runtime.units.require(2).vitals.hp == closeHp);
    CHECK(runtime.units.require(3).vitals.hp < 1000);
    CHECK(runtime.units.require(4).vitals.hp == 1000);
}

TEST_CASE("Shared and disguised weapon blinks leave the ultimate's flanks directional",
    "[battle][initialization][blink][yue-sword][attack_cast]")
{
    BattleSetup setup;
    setup.rules = makeHadesBattleRuntimeRules(36, 64);
    std::uint64_t next = 1;
    auto skill = makeHadesTestSkillSeed(1, 360);
    skill.id = 123;
    addInitializedRuntimeTestUnit(setup, 0, 10, 0, 10, 10, Towards_RightDown, makeHadesTestSkillSeed(1), skill);
    addInitializedRuntimeTestUnit(setup, 1, 20, 0, 10, 12, Towards_RightDown);
    addInitializedRuntimeTestUnit(setup, 2, 30, 1, 32, 32, Towards_LeftUp);
    addInitializedRuntimeTestUnit(setup, 3, 31, 1, 34, 34, Towards_LeftUp);
    for (auto& unit : setup.units)
    {
        unit.vitals = {10000, 10000, 0, 100};
        unit.stats.speed = 0;
        if (unit.id != 0) unit.actionPlan.reset();
    }
    int owner = 20;
    SECTION("shared weapon")
    {
        setup.units[1].weaponId = 700;
        setup.comboDefinitions.push_back({7, "雙劍", {10, 20},
            {gameplayThreshold(2, "[{類型: 一劍雙傳, 武器ID: 700}]", next)}});
    }
    SECTION("disguised wielder")
    {
        owner = 99;
        setup.units[0].weaponId = 700;
        setup.comboDefinitions.push_back({8, "千面", {10, 20},
            {gameplayThreshold(2, "[{類型: 冒名頂替}]", next)}});
    }
    setup.equipmentSynergies.push_back({{owner}, 700, {},
        gameplayThreshold(1, "[{類型: 開場內力, 內力百分比: 100}, {類型: 驚鴻一現, 返回幀數: 9}]", next).rules});
    setup.magicEffectDefinitions.push_back({skill.id, "測試劍術", gameplayThreshold(1,
        "[{類型: 追加側翼攻擊, 側翼數: 2, 展開角度: 60, 傷害百分比: 50}]", next).rules});

    auto battle = BattleRuntimeSession::createInitialized(std::move(setup));
    const auto& runtime = battle.session.runtime();
    const auto& attacks = runtime.attacks.active;
    for (int i = 0; attacks.empty() && i < 40; ++i) battle.session.runFrame();
    REQUIRE(attacks.size() == 3);
    const auto& wave = attacks.front().state;
    REQUIRE(runtime.units.require(0).blinkReturn);
    REQUIRE(wave.attackForm == BattleAttackForm::Ring);
    CHECK(wave.strengthPct == 100);
    const auto aim = normalizedTo(wave.velocity, 1, 0.01);
    const auto speed = runtime.castGeometry.projectileSpeed;
    const auto origin = wave.travelOrigin + scaled(aim, runtime.castGeometry.projectileSpawnOffset);
    for (int i : {1, 2})
    {
        const auto& shot = attacks[i].state;
        CHECK(shot.delivery == BattleAttackDelivery::Projectile);
        CHECK(shot.attackForm == BattleAttackForm::Ranged);
        CHECK(shot.strengthPct == 50);
        CHECK(shot.additionalHitStrengthPcts.empty());
        CHECK(shot.primaryTargetUnitId == wave.primaryTargetUnitId);
        CHECK(shot.totalFrame == static_cast<int>(skill.travelUnits / speed));
        CHECK(shot.velocity.norm() == Catch::Approx(speed));
        CHECK((shot.travelOrigin - origin).norm() < 0.01);
        const auto direction = normalizedTo(shot.velocity, 1, 0.01);
        CHECK(aim.x * direction.x + aim.y * direction.y == Catch::Approx(0.8660254));
        CHECK(aim.x * direction.y - aim.y * direction.x == Catch::Approx(i == 1 ? -0.5 : 0.5));
    }
}

TEST_CASE("Opening shields and protection carry over to clones with new source identities",
    "[battle][initialization][clone]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 1001)};
    setup.units[0].chessInstanceId = 77;

    ModifyDamageAction incomingDamage;
    incomingDamage.perspective = DamageModifierPerspective::Incoming;
    incomingDamage.stage = DamageModifierStage::BeforeDefense;
    incomingDamage.channel = DamageChannel::All;
    incomingDamage.amount.flat = -12;
    incomingDamage.operation = DamageModifierOperation::FlatAdd;

    ApplyStatusAction damageBlock;
    damageBlock.status = BattleStatusKind::DamageBlockLayer;
    damageBlock.stacks = 3;
    damageBlock.behavior = damageBlockStatusBehavior();

    ChangeResourceAction shield;
    shield.resource = BattleResource::Shield;
    shield.kind = ResourceChangeKind::Grant;
    shield.amount.flat = 45;
    int expectedShield = 45;
    SECTION("固定護盾") {}
    SECTION("附加星級項與初始化生命上限共同求值")
    {
        shield.amount.base = EffectNumberBase::TargetMaxHp;
        shield.amount.percent = 10;
        shield.additionalAmount = EffectNumber{.base = EffectNumberBase::SourceStar, .percent = 7000};
        expectedShield = 125;
    }

    ChangeResourceAction statusShield;
    statusShield.resource = BattleResource::StatusShield;
    statusShield.kind = ResourceChangeKind::Grant;
    statusShield.amount.flat = 80;

    EffectRule initializedRule;
    initializedRule.id = EffectRuleId{ 7001 };
    initializedRule.event = EffectEvent::BattleInitialized;
    initializedRule.actions = {
        { incomingDamage },
        { shield },
        { statusShield },
        { damageBlock },
        { GenerateClonesAction{ 1 } },
        { ConfigureGuardChargesAction{2, 5, 30, 10, 1} },
        { ConfigurePoisonConversionAction{30, 10, 4} },
        { PreventDeathAction{90} },
        { FeignDeathAction{90, 40, 80, 50} },
        { ConfigureSynergyAction{ SynergyMechanic::Feud, 4 } },
    };

    BattleSetupComboDefinition combo;
    combo.id = 701;
    combo.name = "初始化繼承測試";
    combo.memberRoleIds = { 1001 };
    combo.thresholds.push_back({
        .count = 1,
        .rules = { initializedRule },
    });
    setup.comboDefinitions.push_back(std::move(combo));
    setup.cloneCells.push_back({ 3, 4, true, false, 0 });

    auto runtime = startBattle(setup);

    REQUIRE(runtime.units.size() == 2);
    const auto& source = runtime.units.require(0);
    const auto& clone = runtime.units.require(1);
    CHECK(clone.cloneSourceUnitId == 0);
    REQUIRE(source.damage.feignedDeath);
    CHECK(source.damage.deathPrevention);
    CHECK(source.damage.deathPreventionFrames == 90);
    CHECK_FALSE(source.damage.deathPreventionUsed);
    CHECK(source.damage.feignedDeath->config == (FeignDeathAction{90, 40, 80, 50}));
    CHECK(source.synergy.feudTier == 4);
    CHECK(source.shield == expectedShield);
    CHECK(source.status.statusShield == 80);

    auto expectedCloneStatus = source.status;
    rewriteBattleStatusSourceUnitId(expectedCloneStatus, 0, 1);
    CHECK(clone.status == expectedCloneStatus);
    auto expectedCloneDefenses = source.damage;
    expectedCloneDefenses.feignedDeath->binding.ownerUnitId = clone.id;
    CHECK(clone.damage == expectedCloneDefenses);
    CHECK(clone.synergy.feudTier == source.synergy.feudTier);
    REQUIRE(clone.guardCharges);
    CHECK(clone.guardCharges->charges == 2);
    REQUIRE(clone.poisonConversion);
    CHECK(clone.poisonConversion->binding.ownerUnitId == clone.id);
    CHECK(clone.poisonConversion->binding.runtimeInstanceId == 0);
    CHECK(clone.shield == source.shield);

    REQUIRE(runtime.effectCommands.damageModifiers.size() == 2);
    const auto& cloneDamage = runtime.effectCommands.damageModifiers[1];
    CHECK(cloneDamage.binding.ownerUnitId == 1);
    CHECK(cloneDamage.targetUnitId == 1);
    CHECK(cloneDamage.amount == -12);
    REQUIRE(clone.status.statuses.size() == 1);
    CHECK(clone.status.statuses[0].source.binding.ownerUnitId == 1);
    CHECK(clone.status.statuses[0].stacks == 3);
}

TEST_CASE("Battle initialization preserves status producer identity for all clone combo tiers",
          "[battle][initialization][effect_rule][status][clone][tiers]")
{
    // 測試自有羈絆：成員數 3/5/7 與各疇克隆數 1/2/3 都屬於本測試資料，
    // 只受本測試提供的克隆格數（3）約束，不依賴頂層設定的羈絆內容。
    constexpr std::array memberCounts{3, 5, 7};
    constexpr std::array cloneCounts{1, 2, 3};
    constexpr std::array memberRoleIds{1, 2, 3, 4, 5, 6, 7};

    for (std::size_t tier = 0; tier < cloneCounts.size(); ++tier)
    {
        CAPTURE(tier);
        const int memberCount = memberCounts[tier];
        const int expectedClones = cloneCounts[tier];
        BattleSetup setup;
        BattleSetupComboDefinition combo{
            .id = 77,
            .name = "測試克隆羈絆",
            .memberRoleIds = {memberRoleIds.begin(), memberRoleIds.end()},
        };
        for (std::size_t index = 0; index < cloneCounts.size(); ++index)
        {
            EffectRule cloneRule;
            cloneRule.id = EffectRuleId{9100 + index};
            cloneRule.event = EffectEvent::BattleInitialized;
            cloneRule.actions.push_back(GenerateClonesAction{.count = cloneCounts[index]});
            combo.thresholds.push_back({
                .count = memberCounts[index],
                .rules = {cloneRule},
            });
        }

        ApplyStatusAction trueQi;
        trueQi.status = BattleStatusKind::TrueQi;
        trueQi.stacks = 1;
        trueQi.stack = EffectStackPolicy::AddStack;
        trueQi.stackLimit = 2;
        trueQi.behavior = trueQiStatusBehavior(9);
        EffectRule inheritedStatusRule;
        inheritedStatusRule.id = EffectRuleId{ 99001 };
        inheritedStatusRule.event = EffectEvent::HitBeforeDamage;
        inheritedStatusRule.selector.kind = EffectSelectorKind::HitTarget;
        inheritedStatusRule.actions.push_back(trueQi);
        for (auto& threshold : combo.thresholds)
            threshold.rules.push_back(inheritedStatusRule);
        setup.comboDefinitions.push_back(std::move(combo));

        for (int index = 0; index < memberCount; ++index)
            setup.units.push_back(fighter(index, memberRoleIds[index]));
        setup.cloneCells = {
            { .x = 10, .y = 10, .walkable = true, .team = 0 },
            { .x = 11, .y = 10, .walkable = true, .team = 0 },
            { .x = 12, .y = 10, .walkable = true, .team = 0 },
        };

        auto runtime = startBattle(setup);
        std::vector<int> cloneUnitIds;
        for (const auto& spawn : runtime.units.all())
        {
            if (spawn.cloneSourceUnitId >= 0)
                cloneUnitIds.push_back(spawn.id);
        }
        REQUIRE(cloneUnitIds.size()
            == static_cast<std::size_t>(expectedClones));

        auto& holder = runtime.units.require(0);
        std::set<int> logicalOwners;
        for (std::size_t cloneIndex = 0; cloneIndex < cloneUnitIds.size(); ++cloneIndex)
        {
            const int cloneUnitId = cloneUnitIds[cloneIndex];
            const BattleCastProvenance cast{
                .rootCastId = BattleCastId(100 + cloneIndex),
                .castId = BattleCastId(100 + cloneIndex),
                .sourceUnitId = cloneUnitId,
                .magicId = 0,
                .ultimate = false,
                .origin = CastOriginKind::Normal,
                .propagation = CastPropagationPolicy::SourceRules,
            };
            const BattleAttackProvenance attack{
                .cast = cast,
                .propagation = cast.propagation,
                .origin = BattleAttackOriginKind::Initial,
                .attackId = BattleAttackId(100 + cloneIndex),
                .rootAttack = true,
                .mainHit = true,
            };
            const auto dispatched = dispatchEffects(
                runtime,
                {
                    .frame = 1,
                    .eventOrdinal = 1 + cloneIndex,
                    .ownerUnitId = cloneUnitId,
                },
                EffectEvent::HitBeforeDamage,
                AttackEventData{
                    .provenance = attack,
                    .targetUnitId = 0,
                    .originalTargetUnitId = 0,
                });
            REQUIRE(dispatched.size() == 1);
            const auto& command = dispatched.front();
            CHECK(command.metadata.binding.kind == EffectSourceKind::Combo);
            CHECK(command.metadata.binding.sourceId == 77);
            CHECK(command.metadata.binding.ownerUnitId == cloneUnitId);
            CHECK(command.metadata.ruleId == EffectRuleId{ 99001 });
            BattleStatusSystem::apply(holder, std::get<ApplyStatusAction>(command.value), command.metadata.statusSource());
            logicalOwners.insert(holder.status.statuses.back().source.binding.ownerUnitId);
        }

        CHECK(logicalOwners.size() == cloneUnitIds.size());
        REQUIRE(holder.status.statuses.size() == cloneUnitIds.size());
        for (const auto& contribution : holder.status.statuses)
        {
            CHECK(contribution.stacks == 1);
            CHECK(contribution.stackLimit == 2);
        }
    }
}

TEST_CASE("A reverse bond passes opening bonuses to successive owners without scaling live buffs",
    "[battle][initialization][anti_combo]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 1001), fighter(1, 1002), fighter(2, 1003), fighter(3, 2001, 1)};
    for (auto& seed : setup.units) seed.stats.attack = 101;
    setup.units[0].cost = 3;
    setup.units[1].cost = 2;
    setup.units[0].vitals.maxHp = 200;
    std::uint64_t nextId{};
    setup.comboDefinitions.push_back({
        .id = 7, .name = "同門", .memberRoleIds = {1001, 1002},
        .thresholds = {gameplayThreshold(1, "[{類型: 攻擊百分比加成, 百分比: 10}]", nextId)}});
    setup.comboDefinitions.push_back({
        .id = 8, .name = "獨行", .memberRoleIds = {1001, 1002, 1003},
        .thresholds = {gameplayThreshold(1, R"([
            {類型: 攻擊百分比加成, 百分比: 10},
            {類型: 攻擊加成, 點數: 5},
            {類型: 攻速加成, 百分比: 7},
            {類型: 開場生命護盾, 生命百分比: 20},
            {類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 0}
        ])", nextId)}, .isAntiCombo = true});
    auto state = startBattle(setup);
    CHECK(state.units.require(0).stats.attack == 127);
    CHECK(state.units.require(1).stats.attack == 111);
    state.units.require(1).stats.attack += 13;
    for (int owner : {0, 1})
    {
        BattlePendingDamageIntent lethal;
        lethal.request.attackerUnitId = 3;
        lethal.request.defenderUnitId = owner;
        lethal.request.baseDamage = 1000;
        lethal.request.executeThresholdPct = 100;
        state.pending.damage.push_back(std::move(lethal));
        runBattleFrame(state);

        const auto& next = state.units.require(owner + 1);
        REQUIRE(next.comboFacts.hasApplied(8));
        CHECK(next.stats.attack == (owner == 0 ? 140 : 116));
        CHECK(next.shield == 40);
        CHECK(BattleEffectCommandSystem::queryAttribute(state, {
            .unitId = next.id, .attribute = BattleAttribute::AttackSpeed, .frame = state.movement.frame}) == 7);
        const auto* block = next.status.find(BattleStatusKind::DamageBlockLayer);
        REQUIRE(block);
        CHECK(block->source.binding.ownerUnitId == next.id);
        CHECK(block->stacks == 2);
    }
}

TEST_CASE("Equipping the same normal and ultimate binds its rules once", "[battle][initialization]")
{
    BattleSetup input;
    input.rules = makeHadesBattleRuntimeRules(36.0, 18);
    auto skill = makeHadesTestSkillSeed();
    skill.id = 59;
    addInitializedRuntimeTestUnit(input, 7, 1001, 1, 3, 4, Towards_LeftUp, skill, skill);
    std::uint64_t nextId = 100;
    const auto threshold = gameplayThreshold(1, "[{類型: 命中眩暈, 持續幀數: 70}]", nextId);
    input.magicEffectDefinitions = {{.magicId = 59, .rules = threshold.rules},
                                    {.magicId = 26, .rules = threshold.rules}};
    const auto created = BattleRuntimeSession::createInitialized(std::move(input));
    const auto rules = created.session.runtime().effectRules.rules();
    REQUIRE(rules.size() == 1);
    CHECK(rules.front().binding.sourceId == 59);
    CHECK(rules.front().binding.ownerUnitId == 7);
    CHECK(rules.front().binding.sourceTeam == 1);
}

TEST_CASE("Clones keep innate and learned effects but lose equipment and item-only combos",
    "[battle][initialization][clone][equipment]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 1001), fighter(1, 1002)};
    auto& wearer = setup.units.front();
    wearer.weaponId = 700;
    wearer.armorId = 701;
    wearer.learnedComboIds[0] = 13;
    wearer.openingMp = 8;
    wearer.openingStatusShield = 12;
    wearer.fightsWon = 3;
    wearer.stats.attack = 40;
    setup.starGrowth.attackPerWin = 0;
    setup.starGrowth.defencePerWin = 0;
    std::uint64_t next = 1;
    setup.comboDefinitions = {
        {.id = 10, .name = "分身", .memberRoleIds = {1002},
            .thresholds = {gameplayThreshold(2, "[{類型: 出招生成分身, 分身數: 1}]", next)}},
        {.id = 11, .name = "護甲羈絆", .memberRoleIds = {1002},
            .thresholds = {gameplayThreshold(2, R"([
                {類型: 攻擊百分比加成, 百分比: 25}, {類型: 閃擊}])", next)}},
        {.id = 12, .name = "本門", .memberRoleIds = {1001},
            .thresholds = {gameplayThreshold(1, R"([
                {類型: 攻擊加成, 點數: 10}, {類型: 全隊防禦加成, 點數: 7}])", next),
                gameplayThreshold(2, "[{類型: 防禦加成, 點數: 100}]", next)}},
        {.id = 13, .name = "傳授", .thresholds = {gameplayThreshold(1, R"([
                {類型: 攻擊百分比加成, 百分比: 20}, {類型: 命中回內, 內力: 7}])", next)}},
    };
    setup.comboDefinitions[1].thresholds[0].fightWinGrowth.maxHp = 9;
    setup.equipmentDefinitions = {
        {700, 0, {"分身", "本門"}, gameplayThreshold(1, R"([
            {類型: 攻擊加成, 點數: 10}, {類型: 暴擊率加成, 百分比: 35}, {類型: 閃擊}])", next).rules},
        {701, 1, {"護甲羈絆"}, gameplayThreshold(1, R"([
            {類型: 寒氣免疫}, {類型: 開場狀態護盾, 護盾點數: 50}])", next).rules},
    };
    setup.equipmentSynergies.push_back({{1001}, 700, {}, gameplayThreshold(1, R"([
        {類型: 開場內力, 內力百分比: 50}, {類型: 命中回內, 內力: 20}])", next).rules});
    setup.obtainedNeigongMagicIdsByTeam[0] = {750};
    setup.neigongDefinitions.push_back({750, gameplayThreshold(1, "[{類型: 速度加成, 點數: 5}]", next).rules});
    setup.cloneCells.push_back({3, 4, true, false, 0});
    const auto runtime = startBattle(setup);
    REQUIRE(runtime.units.size() == 3);
    const auto& original = runtime.units.require(0);
    const auto& clone = runtime.units.require(2);
    REQUIRE(clone.cloneSourceUnitId == original.id);
    CHECK(original.weaponId == 700);
    CHECK(original.armorId == 701);
    CHECK(clone.weaponId == -1);
    CHECK(clone.armorId == -1);
    CHECK(original.comboFacts.hasApplied(10));
    CHECK(original.comboFacts.hasApplied(11));
    CHECK_FALSE(clone.comboFacts.hasApplied(10));
    CHECK_FALSE(clone.comboFacts.hasApplied(11));
    CHECK(clone.comboFacts.hasApplied(12));
    CHECK(clone.comboFacts.hasApplied(13));
    CHECK(clone.comboFacts.memberComboIds().empty());
    CHECK(original.stats.attack == 87);
    CHECK(clone.stats.attack == 60);
    CHECK(clone.stats.defence == 37);
    CHECK(original.stats.defence == 37);
    CHECK(runtime.units.require(1).stats.defence == 37);
    CHECK(clone.stats.speed == 45);
    CHECK(original.vitals.maxHp == clone.vitals.maxHp + 27);
    CHECK(original.vitals.mp == 58);
    CHECK(clone.vitals.mp == 8);
    CHECK(original.status.statusShield == 50);
    CHECK(clone.status.statusShield == 12);
    CHECK(original.synergy.chillImmune);
    CHECK_FALSE(clone.synergy.chillImmune);
    CHECK(effectAdjustedAttribute(runtime, 0, BattleAttribute::CriticalChance, 0) == 35);
    CHECK(effectAdjustedAttribute(runtime, 2, BattleAttribute::CriticalChance, 0) == 0);
    bool inheritedTrigger = false;
    for (const auto& bound : runtime.effectRules.rules())
    {
        if (bound.binding.ownerUnitId != clone.id) continue;
        CHECK(bound.binding.kind != EffectSourceKind::Equipment);
        CHECK(bound.binding.kind != EffectSourceKind::EquipmentSynergy);
        if (bound.binding.kind != EffectSourceKind::Combo) continue;
        CHECK(bound.binding.sourceId != 11);
        if (bound.binding.sourceId == 13 && bound.rule().event != EffectEvent::BattleInitialized)
            inheritedTrigger = true;
    }
    CHECK(inheritedTrigger);
}

TEST_CASE("Clone selection uses original power and prefers distinct pieces over duplicates",
    "[battle][initialization][clone]")
{
    BattleSetup setup;
    std::uint64_t id{};
    setup.comboDefinitions.push_back({
        .id = 99, .memberRoleIds = {1000, 1001, 1002, 1003},
        .thresholds = {gameplayThreshold(1, "[{類型: 出招生成分身, 分身數: 3}]", id)}});
    setup.units = {fighter(3, 1003), fighter(2, 1002), fighter(1, 1001), fighter(0, 1000)};
    for (auto& seed : setup.units)
    {
        seed.star = seed.id == 0 ? 1 : 2;
        seed.chessInstanceId = seed.id >= 2 ? 42 : seed.id;
    }
    setup.units[0].stats.attack = 80;
    setup.units[1].stats.attack = 70;
    setup.units[2].fightsWon = 100;
    setup.units[3].stats.attack = 1000;
    for (int x = 0; x < 3; ++x) setup.cloneCells.push_back({x, 10, true, false, 0});

    const auto runtime = startBattle(setup);
    REQUIRE(runtime.units.size() == 7);
    CHECK(runtime.units.require(4).cloneSourceUnitId == 3);
    CHECK(runtime.units.require(5).cloneSourceUnitId == 1);
    CHECK(runtime.units.require(6).cloneSourceUnitId == 0);
}

TEST_CASE("talent initialization amplifies complete growth and adds opening MP and independent strengthening", "[battle][talent][initialization]")
{
    BattleSetup setup;
    auto& seed = setup.units.emplace_back(fighter(0, 1001, 0, 2));
    seed.vitals.mp = 25;
    seed.fightsWon = 3;
    seed.amplifiedGrowthPercent = 100;
    seed.openingMp = 50;
    seed.openingStrengthening = {3, 3, 50};
    seed.lethalRecovery = BattleLethalRecovery{70, 1, 120};
    seed.openingStatusShield = 810;
    BattleSetupComboDefinition combo;
    combo.id = 99;
    combo.name = "開場與勝場";
    combo.memberRoleIds = {1001};
    ChangeResourceAction mp;
    mp.resource = BattleResource::Mp;
    mp.kind = ResourceChangeKind::Restore;
    mp.amount.flat = 60;
    EffectRule rule;
    rule.id = {1};
    rule.event = EffectEvent::BattleInitialized;
    rule.selector.kind = EffectSelectorKind::Self;
    rule.actions = {{mp}};
    combo.thresholds.push_back({.count = 1, .rules = {rule}, .fightWinGrowth = {2, 1, 3}});
    setup.comboDefinitions.push_back(combo);
    auto runtime = startBattle(setup);
    REQUIRE(runtime.units.size() == 1);
    const auto& spawn = runtime.units.require(0);
    CHECK(spawn.vitals.mp == 100);
    CHECK(spawn.damage.strengthening == BattleStrengthening{3, 3, 50});
    const auto expected = computeStarBoostedStats({100, 20, 30, 40}, setup.starGrowth, 2, 3, 2, 1, 3, 100);
    CHECK(spawn.vitals.maxHp == expected.hp);
    CHECK(spawn.stats.attack == expected.atk);
    CHECK(spawn.stats.defence == expected.def);
    REQUIRE(spawn.damage.lethalRecovery);
    CHECK(spawn.damage.lethalRecovery->chancePercent == 70);
    CHECK(spawn.status.statusShield == 810);
}

TEST_CASE("Chill immunity from armor only protects its wearer", "[battle][initialization][equipment]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 1001), fighter(1, 1002), fighter(2, 1001, 1)};
    setup.units[0].armorId = 777;
    setup.equipmentDefinitions.push_back({.itemId = 777, .equipType = 1,
        .rules = namedRules("[{類型: 寒氣免疫}]")});
    const auto runtime = startBattle(setup);
    CHECK(runtime.units.require(0).synergy.chillImmune);
    CHECK_FALSE(runtime.units.require(1).synergy.chillImmune);
    CHECK_FALSE(runtime.units.require(2).synergy.chillImmune);
}

TEST_CASE("Equipment opening MP scales with the matching wearer's MP cap on either team",
          "[battle][initialization][lore-equipment][yue]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 1001), fighter(1, 1002), fighter(2, 1001, 1), fighter(3, 1001, 1)};
    for (auto& unit : setup.units)
    {
        unit.vitals.maxMp = 160;
        unit.openingMp = 20;
    }
    setup.units[0].weaponId = setup.units[1].weaponId = setup.units[2].weaponId = 777;
    setup.equipmentDefinitions.push_back({.itemId = 777});
    auto& bonus = setup.equipmentSynergies.emplace_back();
    bonus.roleIds = {1001};
    bonus.equipmentId = 777;
    int expected = 160;
    SECTION("full opening MP caps the combined grant")
    {
        bonus.rules = namedRules("[{類型: 開場內力, 內力百分比: 100}]");
    }
    SECTION("partial opening MP adds to other sources")
    {
        bonus.rules = namedRules("[{類型: 開場內力, 內力百分比: 25}]");
        expected = 60;
    }
    const auto runtime = startBattle(setup);
    CHECK(runtime.units.require(0).vitals.mp == expected);
    CHECK(runtime.units.require(1).vitals.mp == 20);
    CHECK(runtime.units.require(2).vitals.mp == expected);
    CHECK(runtime.units.require(3).vitals.mp == 20);
}

TEST_CASE("Lore equipment initializes its configurable defense and conversion only for the bonded wearer",
          "[battle][initialization][lore-equipment]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(R"([
      {類型: 輪轉護身, 開場層數: 2, 層數上限: 7, 減傷百分比: 42, 回復間隔幀數: 9, 每次回復層數: 3},
      {類型: 化毒養身, 毒傷轉化百分比: 33, 治療上限窗口幀數: 11, 治療上限生命百分比: 4}
    ])"), effects, rules, nextId, "測試"));
    BattleSetup setup;
    setup.units = {fighter(0, 1001), fighter(1, 1002)};
    for (auto& seed : setup.units) seed.weaponId = 777;
    setup.equipmentDefinitions.push_back({.itemId = 777});
    setup.equipmentSynergies.push_back({.roleIds = {1001}, .equipmentId = 777, .rules = rules});
    auto runtime = startBattle(setup, 5);
    auto& wearer = runtime.units.require(0);
    REQUIRE(wearer.guardCharges);
    REQUIRE(wearer.poisonConversion);
    CHECK_FALSE(runtime.units.require(1).guardCharges);
    CHECK_FALSE(runtime.units.require(1).poisonConversion);
    auto& guard = *wearer.guardCharges;
    CHECK(guard.charges == 2);
    guard.advanceTo(13);
    CHECK(guard.charges == 2);
    guard.advanceTo(14);
    CHECK(guard.charges == 5);
    guard.advanceTo(23);
    CHECK(guard.charges == 7);
    CHECK(guard.config.reductionPct == 42);
    const auto& poison = *wearer.poisonConversion;
    CHECK(poison.config.conversionPct == 33);
    CHECK(poison.config.healingWindowFrames == 11);
    CHECK(poison.config.healingMaxHpPct == 4);
    CHECK(poison.binding.ownerUnitId == 0);
}

TEST_CASE("Combo point attack and max HP bonuses unlock at their tier and scale beyond it for either team",
          "[battle][initialization][combo-points][regression]")
{
    struct Case
    {
        std::vector<int> stars;
        int talentPoints{};
        int expectedPoints{};
        int expectedBonus{};
    };
    const std::vector cases{
        Case{{1, 1, 1}, 0, 3, 0},
        Case{{2, 2, 1}, 0, 5, 0},
        Case{{2, 2, 2}, 0, 6, 0},
        Case{{3, 2, 2}, 0, 7, 70},
        Case{{3, 3, 2}, 0, 8, 80},
        Case{{3, 3, 3}, 0, 9, 90},
        Case{{4, 3, 3}, 0, 10, 100},
        Case{{3, 3, 3, 3, 3, 3}, 0, 18, 180},
        Case{{4, 4, 4, 4, 4, 4, 4}, 0, 28, 280},
        Case{{2, 2, 2}, 1, 7, 70},
        Case{{3, 2, 2}, 1, 8, 80},
    };
    for (const auto& test : cases)
    {
        for (int team : {0, 1})
        {
            CAPTURE(test.stars, test.talentPoints, test.expectedPoints, team);
            std::uint64_t nextRuleId{};
            BattleSetup setup;
            setup.comboDefinitions.push_back({
                .id = 77,
                .name = "測試星級羈絆",
                .memberRoleIds = {100, 101, 102, 103, 104, 105, 106},
                .thresholds = {
                    gameplayThreshold(3, "[{類型: 防禦加成, 點數: 11}]", nextRuleId),
                    gameplayThreshold(5, "[{類型: 防禦加成, 點數: 22}]", nextRuleId),
                    gameplayThreshold(7, R"([
                        {類型: 防禦加成, 點數: 33},
                        {類型: 羈絆值攻擊加成, 每點攻擊: 10},
                        {類型: 羈絆值生命上限加成, 每點生命: 10}
                    ])", nextRuleId),
                },
                .starSynergyBonus = true,
            });
            setup.comboModifiersByTeam[team] = {.selectedComboId = 77,
                .selectedComboBonus = test.talentPoints};

            const auto addUnit = [&](int id, int roleId, int unitTeam, int star)
            {
                setup.units.push_back(fighter(id, roleId, unitTeam, star));
            };
            for (int index = 0; index < static_cast<int>(test.stars.size()); ++index)
                addUnit(index, 100 + index, team, test.stars[index]);
            addUnit(90, 999, team, 1);
            for (int index = 0; index < 3; ++index)
                addUnit(100 + index, 100 + index, 1 - team, 1);

            const auto resolved = resolveBattleSetupCombos(setup, team);
            REQUIRE(resolved.size() == 1);
            CHECK(resolved.front().effectiveMemberCount == test.expectedPoints);

            auto runtime = startBattle(setup);
            for (int index = 0; index < static_cast<int>(test.stars.size()); ++index)
            {
                const auto& unit = runtime.units.require(index);
                const auto base = computeStarBoostedStats({100, 20, 30, 40}, setup.starGrowth, test.stars[index]);
                CHECK(unit.stats.attack == base.atk + test.expectedBonus);
                CHECK(unit.vitals.maxHp == base.hp + test.expectedBonus);
                CHECK(unit.vitals.hp == unit.vitals.maxHp);
                CHECK(unit.stats.defence == base.def
                    + (test.expectedPoints >= 7 ? 33 : test.expectedPoints >= 5 ? 22 : 11));
            }
            CHECK(runtime.units.require(90).stats.attack == 20);
            CHECK(runtime.units.require(90).vitals.maxHp == 100);
            for (int index = 0; index < 3; ++index)
            {
                CHECK(runtime.units.require(100 + index).stats.attack == 20);
                CHECK(runtime.units.require(100 + index).vitals.maxHp == 100);
            }
        }
    }
}

TEST_CASE("Alliance synergy points activate suppression tiers without adding debuff owners",
          "[battle][initialization][alliance][enemy-top-debuff][regression]")
{
    // 測試自有門檻與效果數值，不依賴頂層設定。
    for (const auto [memberCount, selected] : {std::pair{1, true}, {3, true}, {4, true}, {5, false}})
    {
        CAPTURE(memberCount, selected);
        std::uint64_t nextRuleId{};
        BattleSetup input;
        input.rules = makeHadesBattleRuntimeRules(36.0, 18);
        input.comboModifiersByTeam[0] = {selected ? 7 : -1, 1, 6, 1};
        input.comboDefinitions.push_back({
            .id = 7,
            .name = "陰險",
            .memberRoleIds = {1001, 1002, 1003, 1004, 1005},
            .thresholds = {
                gameplayThreshold(2, "[{類型: 壓制最強敵人, 敵人數: 1, 攻擊點數: -7, 防禦點數: -7}]", nextRuleId),
                gameplayThreshold(4, "[{類型: 壓制最強敵人, 敵人數: 2, 攻擊點數: -11, 防禦點數: -11}]", nextRuleId),
                gameplayThreshold(6, "[{類型: 壓制最強敵人, 敵人數: 3, 攻擊點數: -13, 防禦點數: -13}]", nextRuleId),
            },
        });
        for (int id = 1; id <= memberCount; ++id)
            addInitializedRuntimeTestUnit(input, id, 1000 + id, 0, 10 + id, 10, Towards_RightDown);
        for (int id = 10; id < 14; ++id)
            addInitializedRuntimeTestUnit(input, id, 2000 + id, 1, 30 + id, 30, Towards_LeftUp);

        const int tier = memberCount == 1 ? 0 : memberCount == 3 ? 1 : 2;
        const int targetCount = tier + 1;
        const int amount = std::array{7, 11, 13}[tier];
        const auto resolved = resolveBattleSetupCombos(input, 0);
        REQUIRE(resolved.size() == 1);
        CHECK(resolved.front().physicalMemberCount == memberCount);
        CHECK(resolved.front().effectiveMemberCount == memberCount + (selected ? 1 : 0));
        CHECK(resolved.front().activeThresholdIndex == tier);
        CHECK(resolved.front().requiredCounts == std::vector<int>{2, 4, 5});
        auto created = BattleRuntimeSession::createInitialized(std::move(input));
        auto runtime = created.session.runtime();
        CHECK(runtime.units.size() == memberCount + 4);

        const auto dispatch = [&](int frame, int livingOwners)
        {
            const auto event = BattleEffectOwnedEvent(runtime,
                {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
                EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1});
            const auto dispatched = dispatchEffects(runtime, event);
            REQUIRE(dispatched.size() == livingOwners * targetCount * 2);
            for (const auto& command : dispatched)
            {
                CHECK(command.metadata.binding.ownerUnitId >= 1);
                CHECK(command.metadata.binding.ownerUnitId <= livingOwners);
                CHECK(command.metadata.targetUnitId >= 10);
                CHECK(command.metadata.targetUnitId < 10 + targetCount);
            }
            KysChess::Battle::Test::applyEffects(runtime, dispatched);
            for (int id = 10; id < 14; ++id)
                for (const auto attribute : {BattleAttribute::Attack, BattleAttribute::Defence})
                    CHECK(BattleEffectCommandSystem::queryAttribute(runtime,
                        {.unitId = id, .attribute = attribute, .baseValue = 200, .frame = frame})
                        == 200 - (id < 10 + targetCount ? livingOwners * amount : 0));
        };
        dispatch(1, memberCount);
        if (memberCount > 1)
        {
            runtime.units.require(memberCount).alive = false;
            runtime.units.require(memberCount).vitals.hp = 0;
            dispatch(2, memberCount - 1);
        }
    }
}

TEST_CASE("Alliance Mingjiao counts real and equipment members for deaths and last survivor",
          "[battle][initialization][alliance][berserk][death-heal][regression]")
{
    std::uint64_t nextRuleId{};
    BattleSetup input;
    input.rules = makeHadesBattleRuntimeRules(36.0, 18);
    input.comboModifiersByTeam[0] = {7, 1, 6, 1};
    input.comboDefinitions.push_back({
        .id = 7,
        .name = "明教",
        .memberRoleIds = {1001, 1002},
        .thresholds = {{.count = 2}, gameplayThreshold(4, R"([
            {類型: 同羈絆陣亡屬性加成, 屬性: 攻擊, 點數: 17},
            {類型: 同羈絆陣亡屬性加成, 屬性: 防禦, 點數: 17},
            {類型: 陣亡治療羈絆成員, 生命百分比: 13},
            {類型: 最後羈絆成員狂暴, 暴擊百分比: 50, 攻速加成百分比: 20, 吸血百分比: 40, 持續幀數: 9}
        ])", nextRuleId)},
    });
    for (int id = 1; id <= 4; ++id)
        addInitializedRuntimeTestUnit(input, id, 1000 + id, 0, 10 + id, 10, Towards_RightDown);
    input.units[2].weaponId = 777;
    input.equipmentDefinitions.push_back({.itemId = 777, .countsAsComboNames = {"明教"}});
    addInitializedRuntimeTestUnit(input, 10, 1001, 1, 40, 30, Towards_LeftUp);

    const auto resolved = resolveBattleSetupCombos(input, 0);
    REQUIRE(resolved.size() == 1);
    CHECK(resolved.front().physicalMemberCount == 3);
    CHECK(resolved.front().effectiveMemberCount == 4);
    CHECK(resolved.front().memberRoleIds == std::set<int>{1001, 1002, 1003});
    CHECK(resolved.front().activeThresholdIndex == 1);
    auto created = BattleRuntimeSession::createInitialized(std::move(input));
    auto runtime = created.session.runtime();
    REQUIRE(runtime.units.size() == 5);
    for (int id : {2, 3, 4, 10}) runtime.units.require(id).vitals.hp = 60;

    const auto kill = [&](int id, int frame, std::vector<int> survivingMemberIds)
    {
        const auto before = makeEffectUnitSnapshot(runtime, runtime.units.require(id));
        auto& dead = runtime.units.require(id);
        dead.alive = false;
        dead.vitals.hp = 0;
        const DamageEventData death{
            .origin = std::monostate{},
            .defenderBefore = before,
            .killed = true,
        };
        const auto healed = dispatchEffects(runtime,
            {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame * 2), .ownerUnitId = id},
            EffectEvent::UnitDied, death);
        REQUIRE(healed.size() == survivingMemberIds.size());
        for (const auto& command : healed)
        {
            CHECK(std::ranges::find(survivingMemberIds, command.metadata.targetUnitId) != survivingMemberIds.end());
            CHECK(std::get<ChangeResourceEffectCommand>(command.value).resolvedAmount() == 15);
        }
        KysChess::Battle::Test::applyEffects(runtime, healed);
        for (const int ownerId : survivingMemberIds)
        {
            const auto buffs = dispatchEffects(runtime,
                {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame * 10 + ownerId), .ownerUnitId = ownerId},
                EffectEvent::AllyDied, death);
            REQUIRE(buffs.size() == 2 + (survivingMemberIds.size() == 1 ? 5 : 0));
            for (const auto& command : buffs) CHECK(command.metadata.targetUnitId == ownerId);
            KysChess::Battle::Test::applyEffects(runtime, buffs);
        }
    };
    kill(1, 1, {2, 3});
    CHECK_FALSE(runtime.units.require(2).status.has(BattleStatusKind::Berserk));
    CHECK(runtime.units.require(2).vitals.hp == 75);
    CHECK(runtime.units.require(3).vitals.hp == 75);
    kill(3, 2, {2});
    CHECK(runtime.units.require(2).status.remainingFrames(BattleStatusKind::Berserk) == 9);
    CHECK(runtime.units.require(2).vitals.hp == 90);
    for (int id : {4, 10})
    {
        CHECK(runtime.units.require(id).vitals.hp == 60);
        CHECK_FALSE(runtime.units.require(id).status.has(BattleStatusKind::Berserk));
    }
    for (const auto attribute : {BattleAttribute::Attack, BattleAttribute::Defence})
        CHECK(BattleEffectCommandSystem::queryAttribute(runtime,
            {.unitId = 2, .attribute = attribute, .baseValue = 100, .frame = 2}) == 134);
}

TEST_CASE("Alliance equipment membership excludes unequipped duplicates on either team",
          "[battle][initialization][alliance][equipment][berserk][death-heal][regression]")
{
    for (const int dyingTeam : {0, 1})
    {
        std::uint64_t nextRuleId{};
        BattleSetup input;
        input.rules = makeHadesBattleRuntimeRules(36.0, 18);
        input.starGrowth.hpPerWin = 3;
        input.starGrowth.attackPerWin = 2;
        input.starGrowth.defencePerWin = 1;
        auto threshold = gameplayThreshold(4, R"([
            {類型: 同羈絆陣亡屬性加成, 屬性: 攻擊, 點數: 17},
            {類型: 陣亡治療羈絆成員, 生命百分比: 13},
            {類型: 最後羈絆成員狂暴, 暴擊百分比: 50, 攻速加成百分比: 20, 吸血百分比: 40, 持續幀數: 9}
        ])", nextRuleId);
        threshold.fightWinGrowth = {2, 3, 4};
        input.comboDefinitions.push_back({
            .id = 7, .name = "明教", .memberRoleIds = {1001, 1002},
            .thresholds = {{.count = 2}, std::move(threshold)},
        });
        input.equipmentDefinitions.push_back({.itemId = 777, .countsAsComboNames = {"明教"}});
        for (const int team : {0, 1})
        {
            input.comboModifiersByTeam[team] = {7, 1, 6, 1};
            for (int offset = 1; offset <= 4; ++offset)
            {
                const int roleId = offset == 4 ? 1003 : 1000 + offset;
                addInitializedRuntimeTestUnit(input, team * 10 + offset, roleId, team,
                    10 + team * 20 + offset, 10 + team * 20,
                    team == 0 ? Towards_RightDown : Towards_LeftUp);
                input.units.back().fightsWon = 2;
                if (offset == 3) input.units.back().weaponId = 777;
            }
            const auto resolved = resolveBattleSetupCombos(input, team);
            REQUIRE(resolved.size() == 1);
            CHECK(resolved.front().physicalMemberCount == 3);
            CHECK(resolved.front().effectiveMemberCount == 4);
            CHECK(resolved.front().activeThresholdIndex == 1);
            REQUIRE(resolved.front().contributions.size() == 3);
            CHECK(resolved.front().contributions.back().unitIds == std::vector<int>{team * 10 + 3});
        }
        auto created = BattleRuntimeSession::createInitialized(std::move(input));
        auto runtime = created.session.runtime();
        REQUIRE(runtime.units.size() == 8);
        for (const int team : {0, 1})
        {
            for (int offset = 1; offset <= 4; ++offset)
            {
                const int id = team * 10 + offset;
                CHECK(runtime.units.require(id).comboFacts.hasApplied(7) == (offset != 4));
                CHECK(runtime.units.require(id).vitals.maxHp == (offset != 4 ? 130 : 126));
                CHECK(runtime.units.require(id).stats.attack == (offset != 4 ? 40 : 34));
                CHECK(runtime.units.require(id).stats.defence == (offset != 4 ? 30 : 22));
                runtime.units.require(id).vitals.hp = 60;
            }
        }

        const int base = dyingTeam * 10;
        for (const int offset : {1, 2})
        {
            const int deadId = base + offset;
            const auto before = makeEffectUnitSnapshot(runtime, runtime.units.require(deadId));
            auto& dead = runtime.units.require(deadId);
            dead.alive = false;
            dead.vitals.hp = 0;
            const DamageEventData death{
                .origin = std::monostate{},
                .defenderBefore = before,
                .killed = true,
            };
            const auto heal = dispatchEffects(runtime,
                {.frame = offset, .eventOrdinal = static_cast<std::uint64_t>(offset), .ownerUnitId = deadId},
                EffectEvent::UnitDied, death);
            REQUIRE(heal.size() == 3 - offset);
            for (const auto& command : heal)
            {
                CHECK(command.metadata.binding.sourceTeam == dyingTeam);
                CHECK(command.metadata.targetUnitId > deadId);
                CHECK(command.metadata.targetUnitId <= base + 3);
                CHECK(std::get<ChangeResourceEffectCommand>(command.value).resolvedAmount() == 16);
            }
            KysChess::Battle::Test::applyEffects(runtime, heal);
            const auto buffs = dispatchEffects(runtime,
                {.frame = offset, .eventOrdinal = static_cast<std::uint64_t>(10 + offset), .ownerUnitId = base + 3},
                EffectEvent::AllyDied, death);
            REQUIRE(buffs.size() == (offset == 2 ? 6 : 1));
            for (const auto& command : buffs)
                CHECK(command.metadata.targetUnitId == base + 3);
            KysChess::Battle::Test::applyEffects(runtime, buffs);
            const auto plainBuffs = dispatchEffects(runtime,
                {.frame = offset, .eventOrdinal = static_cast<std::uint64_t>(20 + offset), .ownerUnitId = base + 4},
                EffectEvent::AllyDied, death);
            CHECK(plainBuffs.empty());
            CHECK(runtime.units.require(base + 3).status.has(BattleStatusKind::Berserk) == (offset == 2));
            CHECK(runtime.units.require(base + 3).vitals.hp == 60 + offset * 16);
        }
        CHECK(runtime.units.require(base + 3).status.remainingFrames(BattleStatusKind::Berserk) == 9);
        for (const int id : {base + 4, (1 - dyingTeam) * 10 + 1, (1 - dyingTeam) * 10 + 2,
                            (1 - dyingTeam) * 10 + 3, (1 - dyingTeam) * 10 + 4})
        {
            CHECK(runtime.units.require(id).vitals.hp == 60);
            CHECK_FALSE(runtime.units.require(id).status.has(BattleStatusKind::Berserk));
        }
    }
}

TEST_CASE("Shendiao low health buffs only other allied combo members including with Alliance",
          "[battle][initialization][alliance][member-team-attack][regression]")
{
    for (const int team : {0, 1})
    for (const int sourceRoleId : {1001, 1002})
    for (const bool solo : {false, true})
    {
        CAPTURE(team, sourceRoleId, solo);
        std::uint64_t nextRuleId{};
        BattleSetup input;
        input.rules = makeHadesBattleRuntimeRules(36.0, 18);
        if (solo) input.comboModifiersByTeam[team] = {7, 1, 6, 1};
        input.comboDefinitions.push_back({
            .id = 7,
            .name = "神雕俠侶",
            .memberRoleIds = {1001, 1002},
            .thresholds = {gameplayThreshold(2,
                "[{類型: 成員低血全員增攻, 生命門檻百分比: 50, 攻擊百分比: 23, 持續幀數: 9}]", nextRuleId)},
        });
        const int partnerRoleId = sourceRoleId == 1001 ? 1002 : 1001;
        addInitializedRuntimeTestUnit(input, 1, sourceRoleId, team, 11, 10, Towards_RightDown);
        if (!solo) addInitializedRuntimeTestUnit(input, 2, partnerRoleId, team, 12, 10, Towards_RightDown);
        addInitializedRuntimeTestUnit(input, 3, 2002, team, 13, 10, Towards_RightDown);
        addInitializedRuntimeTestUnit(input, 10, partnerRoleId, 1 - team, 40, 30, Towards_LeftUp);
        const auto resolved = resolveBattleSetupCombos(input, team);
        REQUIRE(resolved.size() == 1);
        CHECK(resolved.front().physicalMemberCount == (solo ? 1 : 2));
        CHECK(resolved.front().effectiveMemberCount == 2);
        CHECK(resolved.front().activeThresholdIndex == 0);
        auto created = BattleRuntimeSession::createInitialized(std::move(input));
        auto runtime = created.session.runtime();
        const auto dispatch = [&](int frame)
        {
            const auto event = BattleEffectOwnedEvent(runtime,
                {.frame = frame, .eventOrdinal = static_cast<std::uint64_t>(frame), .ownerUnitId = 1},
                EffectEvent::FrameAdvanced, FrameTickEventData{.deltaFrames = 1});
            return dispatchEffects(runtime, event);
        };
        const auto attack = [&](int id, int frame)
        {
            return BattleEffectCommandSystem::queryAttribute(runtime,
                {.unitId = id, .attribute = BattleAttribute::Attack, .baseValue = 100, .frame = frame});
        };

        runtime.units.require(1).vitals.hp = 60;
        CHECK(dispatch(1).empty());
        runtime.units.require(1).vitals.hp = 59;
        const auto first = dispatch(2);
        REQUIRE(first.size() == (solo ? 0 : 1));
        if (!solo)
        {
            CHECK(first.front().metadata.binding.ownerUnitId == 1);
            CHECK(first.front().metadata.targetUnitId == 2);
        }
        KysChess::Battle::Test::applyEffects(runtime, first);
        for (int id : {1, 3, 10}) CHECK(attack(id, 2) == 100);
        if (!solo)
        {
            CHECK(attack(2, 2) == 123);
            runtime.units.require(2).vitals.hp = 59;
            const auto second = dispatch(3);
            REQUIRE(second.size() == 1);
            CHECK(second.front().metadata.binding.ownerUnitId == 2);
            CHECK(second.front().metadata.targetUnitId == 1);
            KysChess::Battle::Test::applyEffects(runtime, second);
            CHECK(attack(1, 3) == 123);
            CHECK(attack(2, 3) == 123);
            CHECK(attack(3, 3) == 100);
            CHECK(attack(10, 3) == 100);
            CHECK(attack(2, 10) == 123);
            CHECK(attack(2, 11) == 100);
            CHECK(attack(1, 11) == 123);
            CHECK(attack(1, 12) == 100);
        }
        CHECK(dispatch(204).empty());
    }
}

TEST_CASE("Six member inner force synergy doubles only owned low and mid tier neigong for its contributors",
          "[battle][initialization][neigong][regression]")
{
    BattleSetup input;
    input.rules = makeHadesBattleRuntimeRules(36.0, 18);
    input.comboDefinitions.push_back({
        .id = 7, .name = "內勁測試", .memberRoleIds = {1001, 1002, 1003, 1004, 1005, 1006},
        .thresholds = {{.count = 6, .doubleLowMidTierNeigong = true}}});
    input.equipmentDefinitions.push_back({.itemId = 777, .countsAsComboNames = {"內勁測試"}});
    const std::array<std::string, 4> configured{
        "[{類型: 攻擊加成, 點數: 7}]", "[{類型: 防禦加成, 點數: 11}]",
        "[{類型: 速度加成, 點數: 13}]", "[{類型: 生命上限加成, 點數: 17}]"};
    std::uint64_t nextRuleId{};
    for (int tier = 1; tier <= 4; ++tier)
    {
        std::vector<GameplayEffect> effects;
        std::vector<EffectRule> rules;
        REQUIRE(parseGameplayEffects(YAML::Load(configured[tier - 1]), effects, rules, nextRuleId, "內功翻倍測試"));
        input.neigongDefinitions.push_back({9000 + tier, rules, tier, doubledGameplayEffectRules(effects, rules)});
        input.obtainedNeigongMagicIdsByTeam[0].push_back(9000 + tier);
        input.obtainedNeigongMagicIdsByTeam[1].push_back(9000 + tier);
    }
    // Defined but unowned low-tier neigong must not be applied.
    auto unowned = input.neigongDefinitions.front();
    unowned.magicId = 9999;
    input.neigongDefinitions.push_back(std::move(unowned));
    for (int id = 1; id <= 13; ++id)
    {
        const int team = id <= 8 ? 0 : 1;
        const int roleId = id <= 6 ? 1000 + id : id <= 8 ? 2000 + id : 1000 + id - 8;
        addInitializedRuntimeTestUnit(input, id, roleId, team, id, team * 2, Towards_RightDown);
    }
    input.units[7].weaponId = 777;
    auto created = BattleRuntimeSession::createInitialized(std::move(input));
    const auto& runtime = created.session.runtime();
    for (int id = 1; id <= 13; ++id)
    {
        const auto& unit = runtime.units.require(id);
        const bool doubled = id <= 6 || id == 8;
        INFO("棋子 " << id);
        CHECK(unit.stats.attack == (doubled ? 44 : 37));
        CHECK(unit.stats.defence == (doubled ? 42 : 31));
        CHECK(unit.stats.speed == 53);
        CHECK(unit.vitals.maxHp == 137);
        CHECK(unit.vitals.hp == unit.vitals.maxHp);
    }
}

TEST_CASE("Battle initialization propagates star-scaled weapon stats into actPropertiesByMagicType and clones",
          "[battle][initialization][weapon-proficiency][clone][regression]")
{
    std::uint64_t nextRuleId{};
    BattleSetup input;
    input.rules = makeHadesBattleRuntimeRules(36.0, 18);
    input.starGrowth.martialMultiplierPerStar = 0.30;
    input.comboDefinitions.push_back({
        .id = 99,
        .name = "分身測試羈絆",
        .memberRoleIds = { 1001 },
        .thresholds = { gameplayThreshold(1, "[{類型: 出招生成分身, 分身數: 1}]", nextRuleId) },
    });
    addInitializedRuntimeTestUnit(input, 1, 1001, 0, 10, 10, Towards_RightDown);
    input.units[0].star = 3;
    input.units[0].actPropertiesByMagicType = {0, 100, 80, 60, 40};
    input.cloneCells.push_back({ 11, 10, true, false, 0 });
    addInitializedRuntimeTestUnit(input, 2, 2001, 1, 30, 30, Towards_LeftUp);

    const auto expectedStats = computeStarBoostedStats(
        { .fist = 100, .sword = 80, .knife = 60, .unusual = 40 },
        input.starGrowth,
        3);

    auto created = BattleRuntimeSession::createInitialized(std::move(input));
    const auto& runtime = created.session.runtime();
    const auto& owner = runtime.units.require(1);
    // 3-star scaling must be written into actPropertiesByMagicType[1..4].
    CHECK(owner.actPropertiesByMagicType.at(1) == expectedStats.fist);
    CHECK(owner.actPropertiesByMagicType.at(2) == expectedStats.sword);
    CHECK(owner.actPropertiesByMagicType.at(3) == expectedStats.knife);
    CHECK(owner.actPropertiesByMagicType.at(4) == expectedStats.unusual);

    // Clone inherits the owner's scaled actPropertiesByMagicType and reports them in roleDeltas.
    const BattleRuntimeUnit* cloneUnit = nullptr;
    for (const auto& u : runtime.units.all())
    {
        if (u.cloneSourceUnitId == 1) cloneUnit = &u;
    }
    REQUIRE(cloneUnit != nullptr);
    CHECK(cloneUnit->actPropertiesByMagicType.at(1) == expectedStats.fist);
    CHECK(cloneUnit->actPropertiesByMagicType.at(2) == expectedStats.sword);
    CHECK(cloneUnit->actPropertiesByMagicType.at(3) == expectedStats.knife);
    CHECK(cloneUnit->actPropertiesByMagicType.at(4) == expectedStats.unusual);

    const auto cloneDelta = std::ranges::find(
        created.initialization.roleDeltas, cloneUnit->id, &BattleInitializationRoleDelta::unitId);
    REQUIRE(cloneDelta != created.initialization.roleDeltas.end());
    CHECK(cloneDelta->fist == expectedStats.fist);
    CHECK(cloneDelta->sword == expectedStats.sword);
    CHECK(cloneDelta->knife == expectedStats.knife);
    CHECK(cloneDelta->unusual == expectedStats.unusual);
}


TEST_CASE("Feud includes only direct partners in active combos and grants no extra membership", "[battle][feud]")
{
    BattleSetup setup;
    setup.units = {fighter(0, 100), fighter(1, 101), fighter(2, 102), fighter(3, 103), fighter(4, 104)};
    std::uint64_t next = 1;
    setup.comboDefinitions = {
        {.id = 801, .memberRoleIds = {100,101}, .thresholds = {gameplayThreshold(2, "- 類型: 同仇敵愾", next)}},
        {.id = 802, .memberRoleIds = {101,102}, .thresholds = {{.count = 2}}},
        {.id = 803, .memberRoleIds = {102,103}, .thresholds = {{.count = 2}}},
        {.id = 804, .memberRoleIds = {100,104,105}, .thresholds = {{.count = 3}}},
    };
    auto runtime = startBattle(setup);
    CHECK(runtime.units.require(0).synergy.feudTier == 4);
    CHECK(runtime.units.require(2).synergy.feudTier == 4);
    CHECK(runtime.units.require(2).synergy.feudComboId == 801);
    CHECK_FALSE(runtime.units.require(2).comboFacts.hasApplied(801));
    CHECK(runtime.units.require(3).synergy.feudTier == 0);
    CHECK(runtime.units.require(4).synergy.feudTier == 0);
}
