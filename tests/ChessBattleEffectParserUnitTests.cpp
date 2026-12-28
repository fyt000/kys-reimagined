#include "ChessBattleEffectTestHelpers.h"
#include "ChessBattleEffectParser.h"
#include "ChessBattleEffectSemantics.h"
#include "ChessEffectDescription.h"

#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

using namespace KysChess;
using namespace KysChess::Battle::Test;

TEST_CASE("High-speed ranged attack uses an explicit positive range", "[chess][effects][named][ranged]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 高速遠程攻擊, 彈速百分比: 275, 行程單位: 288}]"),
        effects, rules, id, "固定射程測試"));
    REQUIRE(effects.size() == 1);
    REQUIRE(rules.size() == 1);
    const auto& action = std::get<CastDeliveryAction>(rules.front().actions.front());
    CHECK(action.rangeMode == CastRangeMode::Ranged);
    CHECK(action.travelUnitsOverride == 288);
    CHECK(action.projectileSpeedPct == 275);
    const auto compact = effects.front()->describe(EffectDescriptionStyle::Compact);
    CHECK(compact.contains("普攻與絕招改為遠程"));
    CHECK(compact.contains("行程288單位"));
    CHECK(compact.contains("275%"));
    CHECK(effects.front()->describe(EffectDescriptionStyle::Full) == compact);

    effects.clear();
    rules.clear();
    REQUIRE_FALSE(parseGameplayEffects(YAML::Load(
        "[{類型: 高速遠程攻擊, 彈速百分比: 275, 行程單位: 0}]"),
        effects, rules, id, "無效固定射程"));
}

TEST_CASE("Opening damage blocks share recovery capacity only within their own effect",
          "[chess][effects][named][damage-block][recovery]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id = 200;
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- {類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 4}
- {類型: 開場傷害抵擋, 抵擋次數: 3, 恢復間隔幀數: 6}
- {類型: 出招累積傷害抵擋, 每次抵擋數: 1, 抵擋上限: 5}
)"), effects, rules, id, "抵擋恢復測試"));

    REQUIRE(rules.size() == 5);
    CHECK(rules[1].statusProducerFamilyRuleId == rules[0].id);
    CHECK(rules[3].statusProducerFamilyRuleId == rules[2].id);
    CHECK(rules[1].statusProducerFamilyRuleId != rules[3].statusProducerFamilyRuleId);
    CHECK_FALSE(rules[4].statusProducerFamilyRuleId);
    CHECK(rules[1].intervalFrames == 4);
    CHECK(rules[3].intervalFrames == 6);
    const auto& recovery = std::get<ApplyStatusAction>(rules[1].actions.front());
    CHECK(recovery.stack == EffectStackPolicy::AddStack);
    CHECK(recovery.stacks == 1);
    CHECK(recovery.stackLimit == 2);

    const auto doubled = doubledGameplayEffectRules(effects, rules);
    CHECK(doubled[1].statusProducerFamilyRuleId == rules[0].id);
    CHECK(doubled[3].statusProducerFamilyRuleId == rules[2].id);
    CHECK(doubled[1].intervalFrames == 4);

    const auto full = effects.front()->describe(EffectDescriptionStyle::Full);
    CHECK(full.contains("每0.07秒恢復1次，最多2次"));
    CHECK(full.contains("抵擋2次非處決傷害"));
    CHECK(effects.front()->describe(EffectDescriptionStyle::Compact) == full);
}

TEST_CASE("Opening damage block recovery can be disabled and rejects invalid intervals",
          "[chess][effects][named][damage-block][recovery]")
{
    const auto disabled = parsedMagicDefinition(42,
        "[{類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 0}]");
    REQUIRE(disabled.rules.size() == 1);
    CHECK(disabled.rules.front().event == EffectEvent::BattleInitialized);

    for (const auto* yaml : {
        "[{類型: 開場傷害抵擋, 抵擋次數: 2}]",
        "[{類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: -1}]",
        "[{類型: 開場傷害抵擋, 抵擋次數: 2, 恢復間隔幀數: 1000001}]"})
    {
        std::vector<GameplayEffect> effects;
        std::vector<EffectRule> rules;
        std::uint64_t id{};
        REQUIRE_FALSE(parseGameplayEffects(YAML::Load(yaml), effects, rules, id, "無效恢復間隔"));
    }
}

TEST_CASE("假死復甦 exposes its delay, restored HP, and revival stun", "[chess][effects][named][feigned-death]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(
        "[{類型: 假死復甦, 假死幀數: 73, 復甦生命百分比: 41, 眩暈半徑單位: 80, 眩暈幀數: 51}]"),
        effects, rules, id, "假死測試"));
    REQUIRE(effects.size() == 1);
    REQUIRE(rules.size() == 1);
    CHECK(rules.front().event == EffectEvent::BattleInitialized);
    const auto& machine = rules.front().actions.front();
    CHECK(std::get<FeignDeathAction>(machine) == (FeignDeathAction{73, 41, 80, 51}));
    const auto description = effects.front()->describe(EffectDescriptionStyle::Full);
    CHECK(description.contains("1.22秒"));
    CHECK(description.contains("41%生命"));
    CHECK(description.contains("全滿內力"));
    CHECK(description.contains("半徑80單位"));
    CHECK(description.contains("0.85秒"));
}

TEST_CASE("Combo point attribute bonuses compile to flat opening bonuses from their own combo",
          "[chess][effects][named][combo-points]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextRuleId{};
    REQUIRE(parseGameplayEffects(YAML::Load(R"([
        {類型: 羈絆值攻擊加成, 每點攻擊: 13},
        {類型: 羈絆值生命上限加成, 每點生命: 17}
    ])"), effects, rules, nextRuleId, "羈絆值測試"));
    REQUIRE(rules.size() == 2);
    for (const auto& rule : rules)
    {
        CHECK(rule.event == EffectEvent::BattleInitialized);
        CHECK(rule.selector.kind == EffectSelectorKind::Self);
        REQUIRE(rule.actions.size() == 1);
        const auto& action = std::get<ModifyAttributeAction>(rule.actions.front());
        CHECK(action.operation == AttributeOperation::FlatAdd);
        CHECK(action.amount.base == EffectNumberBase::SourceComboPoints);
        CHECK(action.durationFrames == 0);
    }
    const auto& attack = std::get<ModifyAttributeAction>(rules[0].actions.front());
    CHECK(attack.attribute == BattleAttribute::Attack);
    CHECK(attack.amount.percent == 1300);
    const auto& health = std::get<ModifyAttributeAction>(rules[1].actions.front());
    CHECK(health.attribute == BattleAttribute::MaxHp);
    CHECK(health.amount.percent == 1700);
}

TEST_CASE("Named effect loading rejects malformed parameters atomically", "[chess][effects][named][config]")
{
    const std::string_view invalid[]{
        R"([{類型: 不存在的效果}])",
        R"([{類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 0}])",
        R"([{類型: 目標周圍純粹傷害, 每星傷害: 40, 半徑單位: 0}])",
        R"([{類型: 命中使敵攻擊回內, 觸發次數: 2, 固定回內: 0, 每星回內: 0}])",
        R"([{類型: 蓄積死亡毒爆, 每次層數: 1, 層數上限: 1000, 半徑單位: 1, 每星每層傷害: 1000000, 中毒次數: 5, 中毒生命百分比: 1}])",
        R"([{類型: 技能增傷}])",
        R"([{類型: 技能增傷, 百分比: abc}])",
        R"([{類型: 技能增傷, 百分比: 15, 時機: 開場}])",
        R"([{類型: 技能增傷, 百分比: 15, 百分比: 20}])",
        R"([{時機: 開場, 屬性修正: {屬性: 技能傷害, 數值: 15}}])",
        R"([{類型: 機率命中眩暈, 機率百分比: 101, 持續幀數: 20}])",
        R"([{類型: 定時生命回復, 間隔幀數: 0, 生命百分比: 5}])",
        R"([{類型: 出招疊加屬性, 屬性: 格擋率, 每層百分比: 2, 層數上限: 0}])",
        R"([{類型: 命中施毒, 中毒次數: 3, 生命傷害百分比: 7, 中毒間隔幀數: 30}])",
        R"([{類型: 技能增傷, 百分比: 15}, {類型: 不存在的效果}])",
    };
    for (const auto text : invalid)
    {
        INFO(text);
        std::vector<GameplayEffect> effects;
        std::vector<EffectRule> rules;
        std::uint64_t id = 40;
        REQUIRE(parseGameplayEffects(YAML::Load("[{類型: 技能增傷, 百分比: 15}]"),
            effects, rules, id, "有效效果"));
        const auto original = effects.front();
        const auto next = id;
        ChessDiagnosticCollector diagnostics;
        CHECK_FALSE(parseGameplayEffects(YAML::Load(std::string(text)), effects, rules,
            id, "不合法效果", diagnostics.sink()));
        CHECK(diagnostics.hasErrors());
        REQUIRE(effects.size() == 1);
        CHECK(effects.front() == original);
        CHECK(id == next);
    }
}

TEST_CASE("Star siphon requires one value per star and describes them in order", "[chess][effects][named][siphon]")
{
    auto node = YAML::Load(R"([{
        類型: 命中吸星, 奪內: [4, 6, 9, 13], 回內上限: [7, 8, 12, 17],
        每點回血: [2, 3, 4, 5], 每點加攻: [1, 1, 3, 3], 攻擊上限: [9, 20, 40, 40]
    }])");
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(node, effects, rules, id, "吸星"));
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto text = effects.front()->describe(style);
        for (const auto values : {"4/6/9/13", "7/8/12/17", "2/3/4/5", "1/1/3/3", "9/20/40/40"})
            CHECK(text.contains(values));
    }
    for (const auto invalid : {"4", "[4, 6, 9]", "[4, 6, 9, 13, 15]", "[4, 6, 9, 0]", "[4, 6, 9, x]"})
    {
        CAPTURE(invalid);
        node[0]["奪內"] = YAML::Load(invalid);
        CHECK_FALSE(parseGameplayEffects(node, effects, rules, id, "吸星"));
    }
}

TEST_CASE("Named poison effects own the canonical interval", "[chess][effects][named][poison]")
{
    const auto configured = YAML::Load(R"(
- 類型: 蓄積死亡毒爆
  每次層數: 1
  層數上限: 5
  半徑單位: 5
  每星每層傷害: 60
  中毒次數: 4
  中毒生命百分比: 10
- 類型: 全體引毒再施毒
  中毒次數: 3
  生命傷害百分比: 7
- 類型: 命中施毒
  中毒次數: 3
  生命傷害百分比: 7
)");
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};

    REQUIRE(parseGameplayEffects(configured, effects, rules, id, "固定中毒間隔測試"));
    REQUIRE(effects.size() == 3);
    for (const auto& effect : effects)
    {
        CHECK(effect->describe(EffectDescriptionStyle::Full).find("每0.5秒")
            != std::string::npos);
    }
}

TEST_CASE("Named effects bind parameters to ordered runtime rules", "[chess][effects][named]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id = 200;
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- 類型: 承傷蓄力加傷
  傷害轉換百分比: 75
- 類型: 命中回血
  生命: 23
)"), effects, rules, id, "可重用效果"));
    REQUIRE(rules.size() == 3);
    CHECK(rules[0].event == EffectEvent::AttackCommitted);
    CHECK(rules[1].event == EffectEvent::MainHitBeforeDamage);
    CHECK(rules[2].event == EffectEvent::DamageResolved);
    for (std::size_t i = 0; i < rules.size(); ++i) CHECK(rules[i].id.value == 200 + i);
    const auto& action = rules[1].actions.front();
    CHECK(std::get<ApplyRecordedMaximumAction>(action).percent == 75);
    CHECK(std::get<ChangeResourceAction>(rules[2].actions.front()).amount.flat == 23);
    CHECK(effects[0]->describe(EffectDescriptionStyle::Compact).find("75%") != std::string::npos);
}

TEST_CASE("御劍護身 grants sword allies one refreshing direct-hit guard", "[chess][effects][named][sword-guard]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(
        YAML::Load("[{類型: 御劍護身, 減傷百分比: 40, 持續幀數: 100}]"),
        effects,
        rules,
        id,
        "御劍護身測試"));

    REQUIRE(effects.size() == 1);
    REQUIRE(rules.size() == 1);
    const auto& rule = rules.front();
    CHECK(rule.event == EffectEvent::AttackCommitted);
    CHECK(rule.selector.kind == EffectSelectorKind::AlliesUsingMartialCategory);
    CHECK(rule.selector.requiredMartialCategory == EffectMartialCategory::Sword);
    REQUIRE(rule.actions.size() == 1);
    const auto& application = std::get<ApplyStatusAction>(rule.actions.front());
    CHECK(application.status == BattleStatusKind::SwordGuard);
    CHECK(application.durationFrames == 100);
    CHECK(application.stack == EffectStackPolicy::Refresh);
    CHECK(application.stacks == 1);
    REQUIRE(application.behavior);
    REQUIRE(application.behavior->rules.size() == 1);
    const auto& guard = application.behavior->rules.front();
    CHECK(guard.event == EffectEvent::HitBeforeDamage);
    CHECK(guard.observation == EffectObservationScope::StatusHolderEventTarget);
    CHECK(guard.selector.kind == EffectSelectorKind::StatusHolder);
    REQUIRE(guard.actions.size() == 2);
    const auto& reduction = std::get<ModifyDamageAction>(guard.actions.front());
    CHECK(reduction.perspective == DamageModifierPerspective::Incoming);
    CHECK(reduction.stage == DamageModifierStage::Final);
    CHECK(reduction.channel == DamageChannel::All);
    CHECK(reduction.amount.flat == -40);
    CHECK(reduction.operation == DamageModifierOperation::PercentAdd);
    CHECK(std::holds_alternative<ConsumeThisStatusAction>(guard.actions.back()));
    CHECK(effects.front()->describe(EffectDescriptionStyle::Full).contains("40%"));
    CHECK(effects.front()->describe(EffectDescriptionStyle::Full).contains("中毒與流血不會觸發"));
}

TEST_CASE("Magic loader rejects duplicate identities and invalid source attachments", "[chess][effects][named][magic]")
{
    // 測試自有設定樣本，不讀取頂層設定檔。
    const std::string_view fixture = R"(
絕招:
  - 武功: 1
    名稱: 測試武學
    效果:
      - 類型: 命中忽略防禦
        忽略防禦百分比: 100
  - 武功: 2
    名稱: 測試內功
    效果:
      - 類型: 出招減傷
        減傷百分比: 40
        持續幀數: 100
)";
    std::vector<ChessMagicEffectDefinition> definitions;
    auto root = YAML::Load(std::string(fixture));
    REQUIRE(parseMagicEffects(root, definitions, "設定樣本"));
    REQUIRE(definitions.size() == 2);
    root["絕招"].push_back(YAML::Clone(root["絕招"][0]));
    CHECK_FALSE(parseMagicEffects(root, definitions, "重複武功"));
    for (const auto effect : {"[{類型: 技能增傷, 百分比: 15}]",
                             "[{類型: 成員低血全員增攻, 生命門檻百分比: 30, 攻擊百分比: 100, 持續幀數: 200}]"})
    {
        auto invalid = YAML::Load("絕招: [{武功: 1, 名稱: 測試, 效果: []}]");
        invalid["絕招"][0]["效果"] = YAML::Load(effect);
        CHECK_FALSE(parseMagicEffects(invalid, definitions, "不相容的效果來源"));
    }
}

TEST_CASE("Composable effects validate named choices and default omitted formula terms", "[chess][effects][composition]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load("[{類型: 出招護盾, 每星護盾: 70}]"), effects, rules, id, "可選數值"));
    REQUIRE(rules.size() == 1);
    const auto& shield = std::get<ChangeResourceAction>(rules[0].actions[0]);
    CHECK(shield.amount.flat == 0);
    CHECK(shield.amount.percent == 0);
    REQUIRE(shield.additionalAmount);
    CHECK(shield.additionalAmount->base == EffectNumberBase::SourceStar);
    CHECK(shield.additionalAmount->percent == 7000);
    CHECK(effects[0]->describe(EffectDescriptionStyle::Compact).find("70×星級") != std::string::npos);

    effects.clear();
    rules.clear();
    id = 0;
    REQUIRE(parseGameplayEffects(
        YAML::Load("[{類型: 出招全隊攻擊加成, 每星攻擊: 66, 持續幀數: 100}]"),
        effects,
        rules,
        id,
        "每星全隊攻擊"));
    REQUIRE(rules.size() == 1);
    const auto& attack = std::get<ModifyAttributeAction>(rules[0].actions[0]);
    CHECK(attack.amount.base == EffectNumberBase::SourceStar);
    CHECK(attack.amount.percent == 6600);
    CHECK(attack.amount.flat == 0);
    CHECK(effects[0]->describe(EffectDescriptionStyle::Compact).find("66×星級") != std::string::npos);

    effects.clear();
    rules.clear();
    id = 0;
    REQUIRE(parseGameplayEffects(
        YAML::Load("[{類型: 出招全隊防禦加成, 每星防禦: 66, 持續幀數: 100}]"),
        effects,
        rules,
        id,
        "每星全隊防禦"));
    REQUIRE(rules.size() == 1);
    const auto& defence = std::get<ModifyAttributeAction>(rules[0].actions[0]);
    CHECK(rules[0].event == EffectEvent::AttackCommitted);
    CHECK(rules[0].selector.kind == EffectSelectorKind::Allies);
    CHECK(defence.attribute == BattleAttribute::Defence);
    CHECK(defence.amount.base == EffectNumberBase::SourceStar);
    CHECK(defence.amount.percent == 6600);
    CHECK(defence.amount.flat == 0);
    CHECK(defence.durationFrames == 100);
    CHECK(defence.stack == EffectStackPolicy::Refresh);
    CHECK(effects[0]->describe(EffectDescriptionStyle::Compact).find("66×星級") != std::string::npos);

    for (const auto invalid : {
        "[{類型: 出招臨時屬性加成, 屬性: 不存在, 百分比: 25, 持續幀數: 60}]",
        "[{類型: 出招臨時屬性加成, 屬性: 3, 百分比: 25, 持續幀數: 60}]",
        "[{類型: 出招臨時屬性加成, 百分比: 25, 持續幀數: 60}]",
        "[{類型: 出招護盾, 每星護盾: -1}]",
        "[{類型: 出招格擋護盾, 格擋百分比: 25, 持續幀數: 60, 每星護盾: 70}]"})
    {
        CHECK_FALSE(parseGameplayEffects(YAML::Load(invalid), effects, rules, id, "錯誤組合"));
    }
}

TEST_CASE("Authored star-scaled spiral lifetime and target fire area preserve their formulas",
          "[chess][effects][composition][star]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(
        YAML::Load(R"(
- {類型: 機率螺旋流血攻擊, 機率百分比: 10, 彈道數: 3, 流血層數: 1, 基礎幀數: 20, 每星幀數: 15}
- {類型: 持續傷害區域, 基礎半徑單位: 2, 每星半徑單位: 3, 基礎持續幀數: 40, 每星持續幀數: 20, 每星傷害: 25, 每星目標生命上限百分比: 2, 間隔幀數: 20}
)"),
        effects,
        rules,
        id,
        "星級效果"));
    REQUIRE(rules.size() == 2);

    const auto& spiral = std::get<ModifyAttackAction>(rules[0].actions[0]);
    const auto& behavior = std::get<ExpandingSpiralAttackBehavior>(spiral.runtimeBehavior);
    CHECK(behavior.baseFrames == 20);
    CHECK(behavior.framesPerStar == 15);

    CHECK(rules[1].event == EffectEvent::MainHitBeforeDamage);
    const auto& area = std::get<CreateAreaAction>(rules[1].actions[0]);
    CHECK(area.anchor == AreaAnchor::HitPosition);
    CHECK(area.radiusUnits.base == EffectNumberBase::SourceStar);
    CHECK(area.radiusUnits.flat == 2);
    CHECK(area.radiusUnits.percent == 300);
    CHECK(area.durationFrames.base == EffectNumberBase::SourceStar);
    CHECK(area.durationFrames.flat == 40);
    CHECK(area.durationFrames.percent == 2000);
    CHECK(area.sourceDeath == AreaSourceDeathPolicy::PersistUntilExpiry);
    CHECK(area.merge == AreaMergePolicy::Independent);
    REQUIRE(area.modifiers.size() == 1);
    CHECK(area.modifiers[0].amount.base == EffectNumberBase::SourceStar);
    CHECK(area.modifiers[0].amount.percent == 2500);
    CHECK(area.modifiers[0].targetMaxHpPercent.base == EffectNumberBase::SourceStar);
    CHECK(area.modifiers[0].targetMaxHpPercent.percent == 200);
    CHECK(effects[1]->describe(EffectDescriptionStyle::Compact).contains("目標生命上限的2%"));
    CHECK(effects[1]->describe(EffectDescriptionStyle::Full).contains("該敵人生命上限的2%"));
}


TEST_CASE("Lore equipment tuning rejects invalid windows and accepts activation on every cast",
          "[chess][effects][lore-equipment]")
{
    for (const auto text : {
        "[{類型: 輪轉護身, 開場層數: 6, 層數上限: 5, 減傷百分比: 30, 回復間隔幀數: 60, 每次回復層數: 1}]",
        "[{類型: 輪轉護身, 開場層數: 5, 層數上限: 5, 減傷百分比: 30, 回復間隔幀數: 0, 每次回復層數: 1}]",
        "[{類型: 化毒養身, 毒傷轉化百分比: 101, 治療上限窗口幀數: 30, 治療上限生命百分比: 2}]",
        "[{類型: 化毒養身, 毒傷轉化百分比: 25, 治療上限窗口幀數: 0, 治療上限生命百分比: 2}]"})
    {
        std::vector<GameplayEffect> effects;
        std::vector<EffectRule> rules;
        std::uint64_t id{};
        CHECK_FALSE(parseGameplayEffects(YAML::Load(text), effects, rules, id, "測試"));
    }
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(R"([
        {類型: 清音護心, 出招次數: 1, 生命護盾百分比: 12},
        {類型: 五輪齊發, 出招次數: 1, 目標數: 5, 傷害百分比: 40}
    ])"), effects, rules, id, "測試"));
}

TEST_CASE("Neigong doubling scales magnitudes once while preserving original definitions and rule identities",
          "[chess][effects][named][neigong][regression]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextRuleId = 100;
    REQUIRE(parseGameplayEffects(YAML::Load(R"(
- {類型: 生命上限加成, 點數: 123}
- {類型: 防禦加成, 點數: 17}
- {類型: 技能增傷, 百分比: 19}
- {類型: 攻擊加成, 點數: 23}
- {類型: 速度加成, 點數: 29}
- {類型: 閃避率加成, 百分比: 31}
- {類型: 生命上限百分比加成, 百分比: 37}
- {類型: 控制抗性加成, 百分比: 41}
- {類型: 攻擊百分比加成, 百分比: 43}
- {類型: 暴擊率加成, 百分比: 47}
- {類型: 防禦百分比加成, 百分比: 53}
- {類型: 攻速加成, 百分比: 15}
- {類型: 技能反彈加成, 百分比: 21}
- {類型: 格擋率加成, 百分比: 27}
- {類型: 固定承傷修正, 點數: -59}
- {類型: 承傷百分比修正, 百分比: -7}
- {類型: 擊殺回血, 生命百分比: 61}
- {類型: 定時生命回復, 間隔幀數: 75, 生命百分比: 3}
- {類型: 命中忽略防禦, 忽略防禦百分比: 67}
- {類型: 機率命中擊退, 機率百分比: 71, 距離單位: 73, 鎖定幀數: 79}
)"), effects, rules, nextRuleId, "內功強度測試"));
    const auto doubled = doubledGameplayEffectRules(effects, rules);
    REQUIRE(doubled.size() == rules.size());
    const std::array expected{123, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 15, 21, 27};
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        CHECK(std::get<ModifyAttributeAction>(doubled[i].actions.front()).amount.flat == expected[i] * 2);
        CHECK(std::get<ModifyAttributeAction>(rules[i].actions.front()).amount.flat == expected[i]);
    }
    CHECK(std::get<ModifyDamageAction>(doubled[14].actions.front()).amount.flat == -118);
    CHECK(std::get<ModifyDamageAction>(doubled[15].actions.front()).amount.flat == -14);
    CHECK(std::get<ModifyDamageAction>(rules[15].actions.front()).amount.flat == -7);
    CHECK(std::get<ChangeResourceAction>(doubled[16].actions.front()).amount.percent == 122);
    CHECK(std::get<ChangeResourceAction>(doubled[17].actions.front()).amount.percent == 6);
    CHECK(std::get<ChangeResourceAction>(rules[17].actions.front()).amount.percent == 3);
    CHECK(doubled[17].intervalFrames == 75);
    CHECK(std::get<ModifyDamageAction>(doubled[18].actions.front()).amount.flat == 134);
    CHECK(doubled[19].chancePct == 100);
    CHECK(rules[19].chancePct == 71);
    const auto& movement = std::get<ForceMoveAction>(doubled[19].actions.front());
    CHECK(movement.distanceUnits == 146);
    CHECK(movement.lockFrames == 158);
    for (std::size_t i = 0; i < rules.size(); ++i)
    {
        CHECK(doubled[i].id == rules[i].id);
        CHECK(doubled[i].event == rules[i].event);
        CHECK(doubled[i].maxActivations == rules[i].maxActivations);
        CHECK(doubled[i].intervalFrames == rules[i].intervalFrames);
        CHECK(doubled[i].actions.size() == rules[i].actions.size());
    }
    // Recompiling from immutable definitions never double-scales across teams or subsequent battles.
    const auto again = doubledGameplayEffectRules(effects, rules);
    CHECK(std::get<ModifyAttributeAction>(again.front().actions.front()).amount.flat == 246);
    const auto plain = effects.front()->buildRules();
    CHECK(std::get<ModifyAttributeAction>(plain.front().actions.front()).amount.flat == 123);
}

TEST_CASE("Low and mid tier neigong doubling is an explicit setup rule with a player description",
          "[chess][effects][named][neigong][management]")
{
    const auto rule = parseChessNonBattleRule(YAML::Load("{類型: 初階中階內功效果翻倍}"),
        [](std::string_view text) { return std::string(text); }, "內功規則測試", {});
    REQUIRE(rule);
    CHECK(chessNonBattleRuleKind(*rule) == ChessNonBattleRuleKind::LowMidTierNeigongDoubling);
    const std::array rules{*rule};
    CHECK(doublesLowMidTierNeigong(rules));
    CHECK_FALSE(doublesLowMidTierNeigong({}));
    CHECK(isLowMidTierNeigong(1));
    CHECK(isLowMidTierNeigong(2));
    CHECK_FALSE(isLowMidTierNeigong(3));
    CHECK_FALSE(isLowMidTierNeigong(4));
    CHECK(chessNonBattleRuleDescription(*rule).contains("初階／中階內功效果翻倍"));
    CHECK_FALSE(parseChessNonBattleRule(YAML::Load("{類型: 高階內功效果翻倍}"),
        [](std::string_view text) { return std::string(text); }, "舊規則測試", {}));
}

TEST_CASE("Win-scaling hit damage parses and describes per-win bonus damage",
          "[chess][effects][named][attack]")
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t nextRuleId = 200;
    REQUIRE(parseGameplayEffects(
        YAML::Load("[{類型: 命中依勝場加傷, 每勝傷害: 8}]"), effects, rules, nextRuleId, "野球拳測試"));
    REQUIRE(effects.size() == 1);
    REQUIRE(rules.size() == 1);
    CHECK(rules.front().event == EffectEvent::MainHitBeforeDamage);
    CHECK(rules.front().selector.kind == EffectSelectorKind::HitTarget);
    REQUIRE(rules.front().actions.size() == 1);
    const auto& damage = std::get<ModifyDamageAction>(rules.front().actions.front());
    CHECK(damage.operation == DamageModifierOperation::FlatAdd);
    CHECK(damage.amount.base == EffectNumberBase::SourceFightsWon);
    CHECK(damage.amount.percent == 800);
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
        CHECK(effects.front()->describe(style) == "主擊命中時，每勝一場追加 8 點傷害");
}
