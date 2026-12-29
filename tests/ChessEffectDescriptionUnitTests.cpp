#include "ChessEffectDescription.h"
#include "ChessGameplayEffect.h"
#include "ChessUiCommon.h"
#include "battle/BattleEffectSystem.h"

#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <regex>

using namespace KysChess;

namespace
{
std::vector<GameplayEffect> configured(std::string_view yaml)
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    std::uint64_t id{};
    REQUIRE(parseGameplayEffects(YAML::Load(std::string(yaml)), effects, rules, id, "描述測試"));
    return effects;
}
}

TEST_CASE("Effect rows omit terminal punctuation and abbreviated summaries follow wording conventions", "[chess][effects][description][catalog]")
{
    const std::regex periodicPrefix("^每[0-9]+幀[^：]");
    for (const auto& entry : gameplayEffectCatalog())
    {
        std::vector<int> values;
        for (const auto& parameter : entry.parameters)
            values.insert(values.end(), parameter.count, parameter.choices.empty() ? std::clamp(20, parameter.minimum, parameter.maximum) : 0);

        const auto checkDescription = [&] {
            const auto effect = entry.create(values);
            for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
            {
                const auto description = effect->describe(style);
                INFO(entry.name << " | " << description);
                CHECK_FALSE(description.empty());
                CHECK_FALSE(description.ends_with("。"));
                CHECK_FALSE(description.ends_with("；"));
                CHECK(joinEffectDescriptionRows(describeGameplayEffects(
                    std::span<const GameplayEffect>(&effect, 1), style)) == description);
            }
            const auto text = joinEffectDescriptionRows(describeGameplayEffects(
                std::span<const GameplayEffect>(&effect, 1), EffectDescriptionStyle::Compact));
            INFO(entry.name << " | " << text);
            CHECK_FALSE(text.empty());
            for (const auto detail : {"至少1", "最低1", "每次最低", "非無敵", "重複施加", "刷新時間", "此來源", "保留當前", "不影響自身", "遇障礙停止"})
                CHECK_FALSE(text.contains(detail));
            if (text == effect->describe(EffectDescriptionStyle::Full)) return;
            for (const auto trigger : {"出招", "命中", "技能命中", "主擊命中", "受擊", "擊殺", "開場", "破盾", "陣亡", "絕招"})
            {
                if (text.starts_with(trigger) && !text.starts_with("出招結束：") && !text.starts_with("絕招就緒："))
                    CHECK(text.starts_with(std::string(trigger) + "："));
            }
            CHECK_FALSE(std::regex_search(text, periodicPrefix));
            CHECK_FALSE(text.contains("。"));
            CHECK_FALSE(text.contains("，持續"));
        };
        checkDescription();
        std::size_t index = 0;
        for (const auto& parameter : entry.parameters)
        {
            for (int choice = 1; choice < static_cast<int>(parameter.choices.size()); ++choice)
            {
                values[index] = choice;
                checkDescription();
            }
            if (!parameter.choices.empty()) values[index] = 0;
            index += parameter.count;
        }
    }
}

TEST_CASE("Descriptions belong to reusable effects and follow their parameters", "[chess][effects][description]")
{
    auto first = configured("[{類型: 技能增傷, 百分比: 15}]");
    auto second = configured("[{類型: 技能增傷, 百分比: 25}]");
    CHECK(first.front()->describe(EffectDescriptionStyle::Compact) == "武功傷害+15%");
    CHECK(second.front()->describe(EffectDescriptionStyle::Compact) == "武功傷害+25%");
    CHECK(joinEffectDescriptionRows(describeGameplayEffects(first, EffectDescriptionStyle::Compact))
        == "武功傷害+15%");
    CHECK(first.front()->describe(EffectDescriptionStyle::Full) == "武功傷害+15%");
}

TEST_CASE("Equipment and movement descriptions link their mechanics in both styles", "[chess][effects][description][glossary]")
{
    CHECK_FALSE(chessTermDefinition(ChessTerm::ExclusiveEffect).description.contains("千面"));
    const auto effects = configured("[{類型: 冒名頂替}, {類型: 滑步攻擊}, {類型: 閃擊}]");
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, style));
        REQUIRE(rows.size() == 3);
        for (const auto& row : rows) REQUIRE(row.terms.size() == 1);
        CHECK(rows[0].terms.front().topic == ChessGlossaryTopic{ChessTerm::ExclusiveEffect});
        CHECK(rows[1].terms.front().topic == ChessGlossaryTopic{ChessTerm::Slide});
        CHECK(rows[2].terms.front().topic == ChessGlossaryTopic{ChessTerm::Blink});
    }
}

TEST_CASE("Exact frame counts follow converted durations through glossary layout", "[chess][effects][description][glossary]")
{
    const auto effects = configured(R"(
- {類型: 定時無敵, 間隔幀數: 17, 持續幀數: 2}
- {類型: 御劍友軍必中, 持續幀數: 60}
- {類型: 定時無敵, 間隔幀數: 17, 持續幀數: 2}
)");
    auto description = describeGameplayEffects(effects, EffectDescriptionStyle::Full);
    appendStandaloneDescriptionRow(description, "每秒1次");
    const auto rows = panelTextRowsForEffectDescription(description);
    const auto layout = layoutPanelText(rows, 160, 18, true);
    REQUIRE(layout.height > 54);
    std::vector<std::pair<int, std::string>> durations;
    for (const auto& line : layout.lines)
        for (const auto& link : line.terms)
            if (const auto* duration = std::get_if<ChessDurationLink>(&link.topic))
                durations.emplace_back(duration->frames, line.text.substr(link.start, link.end - link.start));

    const std::vector<std::pair<int, std::string>> expected{
        {17, "0.28秒"}, {2, "0.03秒"}, {60, "1秒"}, {17, "0.28秒"}, {2, "0.03秒"}};
    CHECK(durations == expected);
}

TEST_CASE("Execute and afterimage summaries describe the actual outcomes", "[chess][effects][description][glossary]")
{
    const auto effects = configured(R"(
- {類型: 低血機率處決, 機率百分比: 37, 生命門檻百分比: 45, 處決生命百分比: 100}
- {類型: 出招殘影攻擊, 持續幀數: 90, 敵人數: 4, 殘影數: 3, 殘影傷害百分比: 45}
)");
    const auto rows = effectDescriptionTextRows(describeGameplayEffects(effects, EffectDescriptionStyle::Compact));
    REQUIRE(rows.size() == 2);
    CHECK(rows[0] == "主擊命中：敵人生命≤45%時，37%機率處決");
    CHECK(rows[1] == "出招：1.5秒內，每次出手向最近4敵中的其他目標發出最多3道殘影，每道45%威力");
    CHECK(effects[0]->describe(EffectDescriptionStyle::Full).contains("每招對每名敵人只判定一次"));
    CHECK(effects[1]->describe(EffectDescriptionStyle::Full).contains("向其餘敵人各發1道殘影，最多3道"));
}

TEST_CASE("Equipment and synergy wording preserves the actual trigger in both views", "[chess][effects][description]")
{
    const auto effects = configured(R"(
- {類型: 出招生成分身, 分身數: 2}
- {類型: 機率命中眩暈, 機率百分比: 37, 持續幀數: 19}
- {類型: 命中施毒, 中毒次數: 4, 生命傷害百分比: 3}
)");
    const auto rows = effectDescriptionTextRows(describeGameplayEffects(effects, EffectDescriptionStyle::Full));
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].contains("開場時全隊最多生成2個"));
    CHECK(rows[0].contains("分身不繼承裝備及裝備賦予的羈絆"));
    CHECK(rows[1] == "主擊命中時有37%機率使目標眩暈0.32秒");
    CHECK(rows[2].contains("當前生命3%的中毒傷害，共4次"));
    CHECK(effectDescriptionTextRows(describeGameplayEffects(effects, EffectDescriptionStyle::Compact)) == rows);
}

TEST_CASE("Nine Yin keeps each rule on one line and links its details in the overview", "[chess][effects][description][glossary]")
{
    const auto effects = configured("[{類型: 分卷同修}, {類型: 雙卷合璧}]");
    const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, EffectDescriptionStyle::Full), 0, 6);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].text.contains("該招威力6%"));
    CHECK(rows[0].text.contains("至少20點"));
    CHECK(rows[1].text.contains("該招威力10%"));
    CHECK(rows[1].text.contains("至少40點"));
    for (int i : {0, 1})
    {
        const auto& row = rows[i];
        CHECK(row.text.contains("下次出招後消耗全部內傷"));
        CHECK_FALSE(row.glossary.text.contains("下次出招"));
        CHECK(row.glossary.text.contains("每次普攻使攻擊、防禦、輕功各+2%，最多10層"));
        CHECK(row.glossary.text.contains("普攻回復2%最大生命"));
        const auto layout = layoutPanelText(std::span(&row, 1), 616, 18, true);
        REQUIRE(layout.lines.size() == (i == 0 ? 5 : 6));
        for (auto term : {ChessTerm::BoneTraining, ChessTerm::WillowForce, ChessTerm::NineYinHealing,
                 ChessTerm::SkillDamage, ChessTerm::MainHit, ChessTerm::Injury, ChessTerm::CombinedVolumes})
            CHECK(std::ranges::contains(layout.terms, term));
        for (auto term : {ChessTerm::SoulShift, ChessTerm::Stun})
            CHECK(std::ranges::contains(layout.terms, term) == (i == 1));
        std::vector<int> durations;
        for (const auto& line : layout.lines)
            for (const auto& link : line.terms)
            {
                const auto label = line.text.substr(link.start, link.end - link.start);
                if (const auto* duration = std::get_if<ChessDurationLink>(&link.topic))
                {
                    durations.push_back(duration->frames);
                    CHECK(label == BattleTerms::formatBattleSeconds(duration->frames));
                }
                else
                    CHECK(label == chessTermDefinition(std::get<ChessTerm>(link.topic)).label);
            }
        if (i == 0) CHECK(durations == std::vector{120, 60});
        else CHECK(durations == std::vector{120, 120, 120, 30, 240});
    }
    CHECK(rows[0].glossary.text.contains("開場用上卷"));
    CHECK(rows[0].glossary.text.contains("自身雙卷合璧1秒"));
    CHECK(rows[0].glossary.text.contains("受到的武功傷害降低20%"));
    CHECK(rows[1].glossary.text.contains("開場雙卷合璧2秒"));
    CHECK(rows[1].glossary.text.contains("全體九陰傳人雙卷合璧2秒"));
    CHECK(rows[1].glossary.text.contains("受到的武功傷害降低32%"));
    CHECK(rows[1].glossary.text.contains("已有內傷的原目標"));
    CHECK(rows[1].glossary.text.contains("同一敵人每4秒限一次"));
    const auto injury = chessTermDefinition(ChessTerm::Injury).description;
    CHECK(injury.contains("最多5層"));
    CHECK(injury.contains("每層6%（至少20點）"));
    CHECK(injury.contains("每層10%（至少40點）"));
    CHECK(std::ranges::contains(chessEffectTerms(injury), ChessGlossaryTopic{ChessTerm::EffectDamage}, &ChessTermSpan::topic));
    CHECK(chessTermDefinition(ChessTerm::BoneTraining).description.contains("保留至戰鬥結束"));
    CHECK(chessTermDefinition(ChessTerm::BoneTraining).description.contains("各提高20%"));
    CHECK(chessTermDefinition(ChessTerm::SoulShift).description.contains("控制護盾"));
}

TEST_CASE("Synergy and rescue descriptions expose their actual durations and shared terms", "[chess][effects][description][glossary]")
{
    const auto effects = configured(R"(
- {類型: 寒氣入體}
- {類型: 冰封連環}
- {類型: 分卷同修}
- {類型: 雙卷合璧}
- {類型: 乾坤救援}
- {類型: 出招全隊解控}
- {類型: 回風}
- {類型: 無痕}
)");
    const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, EffectDescriptionStyle::Compact));
    REQUIRE(rows.size() == 8);
    std::vector<int> durations;
    for (const auto& row : rows)
        for (const auto& term : row.terms)
            if (const auto* link = std::get_if<ChessDurationLink>(&term.topic)) durations.push_back(link->frames);
    CHECK(durations == std::vector{45, 240, 60, 180, 120, 60, 120, 120, 120, 30, 10, 50});
    CHECK(rows[0].text.contains("滿3層"));
    CHECK(rows[1].text.contains("滿2層"));
    CHECK(rows[1].text.contains("最多350點"));
    CHECK(rows[1].text.contains("108單位內"));
    CHECK(rows[2].text.contains("上卷起手"));
    CHECK(rows[2].text.contains("自身雙卷合璧"));
    CHECK(rows[3].text.contains("全體九陰傳人合璧"));
    CHECK(rows[3].text.contains("已有內傷的原目標"));
    CHECK(rows[5].text.contains("眩暈與冰封"));
    REQUIRE(rows[5].terms.size() == 2);
    CHECK(rows[5].terms[0].topic == ChessGlossaryTopic{ChessTerm::Stun});
    CHECK(rows[5].terms[1].topic == ChessGlossaryTopic{ChessTerm::Ice});
    CHECK(rows[6].text.contains("35%機率觸發回風"));
    CHECK(rows[7].text.contains("55%機率觸發回風"));
    CHECK(chessTermDefinition(ChessTerm::ReturnWind).description.contains("目標後方最多144單位"));
    for (const auto i : {6, 7})
    {
        REQUIRE_FALSE(rows[i].terms.empty());
        CHECK(rows[i].terms.front().topic == ChessGlossaryTopic{ChessTerm::ReturnWind});
        CHECK(rows[i].text.contains("輕功40%"));
    }
}

TEST_CASE("Poison puts the hit chance explanation on the linked word", "[chess][effects][description][glossary]")
{
    const auto effects = configured("[{類型: 機率命中施毒, 機率百分比: 100, 中毒次數: 3, 生命傷害百分比: 7}]");
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, style));
        REQUIRE(rows.size() == 1);
        const auto& row = rows.front();
        CHECK(row.text == "命中有100%機率施毒，每0.5秒造成目標當前生命7%的中毒傷害，共3次");
        auto link = std::ranges::find(row.terms, ChessGlossaryTopic{ChessTerm::Chance}, &ChessTermSpan::topic);
        REQUIRE(link != row.terms.end());
        CHECK(row.text.substr(link->start, link->end - link->start) == "機率");
    }
}

TEST_CASE("Only chance-based forced misses link to the hit chance explanation", "[chess][effects][description][glossary]")
{
    const auto effects = configured(R"(
- {類型: 機率命中使下次出招落空, 機率百分比: 100, 次數: 1}
- {類型: 命中使下次出招落空, 次數: 2}
)");
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, style));
        REQUIRE(rows.size() == 2);
        CHECK(rows[0].text.contains("100%機率"));
        CHECK(rows[0].text.contains("1次出招落空"));
        CHECK(std::ranges::contains(rows[0].terms, ChessGlossaryTopic{ChessTerm::Chance}, &ChessTermSpan::topic));
        CHECK_FALSE(rows[1].text.contains("機率"));
        CHECK(rows[1].text.contains("2次出招落空"));
    }
}

TEST_CASE("Only attacker hit chances link to the power explanation", "[chess][effects][description][glossary]")
{
    const auto effects = configured(R"(
- {類型: 命中降低敵方攻速, 機率百分比: 35, 攻速降低百分比: 15, 持續幀數: 60}
- {類型: 受擊降低敵方攻速, 機率百分比: 35, 攻速降低百分比: 15, 持續幀數: 60}
- {類型: 機率出招全隊回內, 機率百分比: 35, 內力: 10}
)");
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, style));
        REQUIRE(rows.size() == effects.size());
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            CHECK(rows[i].text.contains("35%機率"));
            CHECK(std::ranges::contains(rows[i].terms, ChessGlossaryTopic{ChessTerm::Chance}, &ChessTermSpan::topic) == (i == 0));
        }
    }
}

TEST_CASE("Bounce and ultimate projectile descriptions distinguish their triggers", "[chess][effects][description][bounce]")
{
    const auto effects = configured(R"(
- {類型: 攻擊機率彈射, 追加命中次數: 2, 機率百分比: 37, 半徑單位: 160}
- {類型: 絕招追加彈道, 彈道數: 3}
)");
    for (const auto style : {EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full})
    {
        const auto rows = panelTextRowsForEffectDescription(describeGameplayEffects(effects, style));
        REQUIRE(rows.size() == 2);
        CHECK(rows[0].text == "主擊命中原目標時，有37%機率彈射，最多2跳\n每跳選160單位內最近的敵人，不重複命中");
        CHECK(std::ranges::contains(rows[0].terms, ChessGlossaryTopic{ChessTerm::MainHit}, &ChessTermSpan::topic));
        CHECK_FALSE(std::ranges::contains(rows[0].terms, ChessGlossaryTopic{ChessTerm::Chance}, &ChessTermSpan::topic));
        CHECK(rows[1].text == "施放絕招時，向主目標多射出3枚貫穿彈，不算主擊");
        for (auto term : {ChessTerm::Pierce, ChessTerm::MainHit})
            CHECK(std::ranges::contains(rows[1].terms, ChessGlossaryTopic{term}, &ChessTermSpan::topic));
    }
}

TEST_CASE("Reflection descriptions distinguish the damage ratio from the projectile chance", "[chess][effects][description]")
{
    const auto effects = configured(R"(
- {類型: 技能反彈加成, 百分比: 32}
- {類型: 彈道反射, 百分比: 15}
)");
    const std::vector<std::string> expected{
        "武功傷害返還比例+32%",
        "受遠程彈道命中時，發出回擊彈道的機率+15%",
    };
    for (const auto style : { EffectDescriptionStyle::Compact, EffectDescriptionStyle::Full })
        CHECK(effectDescriptionTextRows(describeGameplayEffects(effects, style)) == expected);
}

TEST_CASE("Afflicted hit shield descriptions retain the cap and cast limit in one short sentence",
          "[chess][effects][description][afflicted-shield]")
{
    const auto effect = configured(
        "[{類型: 命中負面敵人護盾, 生命百分比: 5, 護盾上限百分比: 20}]").front();
    CHECK(effect->describe(EffectDescriptionStyle::Full)
        == "每招首次命中有負面狀態的敵人時，獲得最大生命5%的護盾，上限為最大生命的20%");
    CHECK(effect->describe(EffectDescriptionStyle::Compact)
        == effect->describe(EffectDescriptionStyle::Full));
}

TEST_CASE("Combo point attribute descriptions explain total points beyond the highest tier",
          "[chess][effects][description][combo-points]")
{
    const auto effects = configured(R"([
        {類型: 羈絆值攻擊加成, 每點攻擊: 13},
        {類型: 羈絆值生命上限加成, 每點生命: 17}
    ])");
    REQUIRE(effects.size() == 2);
    for (const auto style : {EffectDescriptionStyle::Full, EffectDescriptionStyle::Compact})
    {
        CHECK(effects[0]->describe(style) == "此羈絆每有1點羈絆值，攻擊+13，超出最高門檻仍計入");
        CHECK(effects[1]->describe(style) == "此羈絆每有1點羈絆值，最大生命+17，超出最高門檻仍計入");
    }
}

TEST_CASE("Low health combo attack descriptions specify other members",
          "[chess][effects][description][member-team-attack]")
{
    const auto effect = configured(
        "[{類型: 成員低血全員增攻, 生命門檻百分比: 50, 攻擊百分比: 23, 持續幀數: 9}]").front();
    CHECK(effect->describe(EffectDescriptionStyle::Full)
        == "每名成員每戰首次生命低於50%時，其他羈絆成員攻擊+23%，持續0.15秒");
    CHECK(effect->describe(EffectDescriptionStyle::Compact)
        == effect->describe(EffectDescriptionStyle::Full));
}

TEST_CASE("Xuanming descriptions restrict reapplied poison to poisoned enemies",
          "[chess][effects][description][poison][xuanming]")
{
    const auto effect = configured(
        "[{類型: 全體引毒再施毒, 中毒次數: 3, 生命傷害百分比: 4}]").front();
    CHECK(effect->describe(EffectDescriptionStyle::Full)
        == "出招立即結算所有中毒敵人的剩餘中毒傷害，僅對這些敵人再施加持續1.5秒的中毒；"
           "新中毒每0.5秒造成目標當前生命4%的中毒傷害，最低1點，共3次；取代原有中毒");
    CHECK(effect->describe(EffectDescriptionStyle::Compact)
        == "出招：結算全敵剩餘中毒傷害，僅對中毒者再施毒1.5秒");
}

TEST_CASE("Descriptions distinguish damage channels and explain debuff consequences", "[chess][effects][description]")
{
    auto effects = configured(R"(
- {類型: 固定傷害加成, 點數: 15}
- {類型: 目標周圍純粹傷害, 每星傷害: 100, 半徑單位: 125}
- {類型: 命中禁療減速, 持續幀數: 90}
- {類型: 命中易傷減療, 持續幀數: 120}
)");
    const auto text = joinEffectDescriptionRows(describeGameplayEffects(effects, EffectDescriptionStyle::Full));
    CHECK(text.find("傷害+15點") != std::string::npos);
    CHECK(text.find("每星100純粹傷害") != std::string::npos);
    CHECK(text.contains("主擊命中後，目標無法回復生命、輕功降低25%"));
    CHECK(text.contains("主擊命中後，目標受到的傷害+25%、生命回復量-75%"));
    CHECK(text.find("寒毒") == std::string::npos);
    CHECK(text.find("枯骨") == std::string::npos);
}

TEST_CASE("Compact cards omit terminal punctuation and retain mechanical qualifiers", "[chess][effects][description]")
{
    auto effects = configured(R"(
- {類型: 固定承傷修正, 點數: -15}
- {類型: 命中禁療減速, 持續幀數: 90}
- {類型: 保護低血友軍, 友軍數: 5, 承傷上限百分比: 15}
)");
    const auto rows = effectDescriptionTextRows(describeGameplayEffects(effects, EffectDescriptionStyle::Compact));
    REQUIRE(rows.size() == 3);
    for (const auto& row : rows) CHECK_FALSE(row.ends_with("。"));
    CHECK(rows[0] == "每次承受傷害-15點");
    CHECK(rows[1] == "主擊命中後，目標無法回復生命、輕功降低25%，持續1.5秒");
    CHECK(rows[2] == "出招：血比最低5名友軍，下次承傷≤血上限15%");
    const auto full = joinEffectDescriptionRows(describeGameplayEffects(effects, EffectDescriptionStyle::Full));
    CHECK(full.contains(rows[0]));
    CHECK(full.contains(rows[1]));
    CHECK(full.find("每人抵擋一次傷害") != std::string::npos);
}

TEST_CASE("Combo threshold descriptions append management rules after battle effects", "[chess][effects][description]")
{
    auto effects = configured("[{類型: 技能增傷, 百分比: 15}]");
    const std::vector<ChessNonBattleRule> rules{FreeShopRefreshRule{}, BattleMapChoiceRule{}};

    const auto full = effectDescriptionTextRows(describeGameplayEffectsAndManagementRules(
        effects, rules, EffectDescriptionStyle::Full));
    REQUIRE(full.size() == 3);
    CHECK(full[0] == "武功傷害+15%");
    CHECK(full[1] == "勝利後可免費刷新商店1次，最多保留1次");
    CHECK(full[2] == "戰前可選擇戰場");

    const auto compact = effectDescriptionTextRows(describeGameplayEffectsAndManagementRules(
        effects, rules, EffectDescriptionStyle::Compact));
    CHECK(compact == full);

    const std::vector<ChessNonBattleRule> goldRules{VictoryGoldRule{2}};
    const auto managementOnly = effectDescriptionTextRows(describeGameplayEffectsAndManagementRules(
        {}, goldRules, EffectDescriptionStyle::Compact));
    REQUIRE(managementOnly.size() == 1);
    CHECK(managementOnly[0] == "勝利時若有成員存活，按出戰成員的最高星級，每星獲得2金幣");
}

TEST_CASE("Compound effects describe their complete lifecycle without runtime reconstruction", "[chess][effects][description]")
{
    auto effects = configured("[{類型: 承傷蓄力加傷, 傷害轉換百分比: 75}]");
    const auto compact = effects.front()->describe(EffectDescriptionStyle::Compact);
    const auto full = effects.front()->describe(EffectDescriptionStyle::Full);
    CHECK(compact.find("單次受擊損失生命的最高值") != std::string::npos);
    CHECK(compact.find("75%") != std::string::npos);
    CHECK(compact.find("每名敵人限一次") != std::string::npos);
    CHECK(full.find("主擊命中的每名敵人") != std::string::npos);
    CHECK(full.find("每名敵人限一次") != std::string::npos);
    CHECK(full.find("自上次施放絕招以來") != std::string::npos);
    CHECK(full.find("狀態槽") == std::string::npos);
    CHECK(full.find("太極") == std::string::npos);
}

TEST_CASE("All description rows retain complete prose for UI wrapping", "[chess][effects][description]")
{
    auto effects = configured(R"(
- {類型: 命中禁療減速, 持續幀數: 90}
- {類型: 命中回血, 生命: 20}
)");
    const auto rendered = describeGameplayEffects(effects, EffectDescriptionStyle::Full);
    REQUIRE(rendered.sections.size() == 1);
    REQUIRE(rendered.sections.front().blocks.size() == 2);
    CHECK(rendered.sections.front().blocks[0].rows[0].wrapping == DisplayTextWrapping::Prose);
    CHECK(rendered.sections.front().blocks[1].rows[0].breakBefore == EffectDescriptionSemanticBreak::Block);
    CHECK(effectDescriptionTextRows(rendered).size() == 2);
    CHECK(describeGameplayEffects({}, EffectDescriptionStyle::Full).sections.empty());
}

TEST_CASE("Ratio descriptions reflect the actual integer combat result", "[chess][effects][description][number]")
{
    using namespace KysChess::Battle;
    EffectUnitSnapshot owner;
    owner.maxHp = 100;
    owner.maxMp = 100;
    EffectEventData context;
    context.header.owner = &owner;

    struct Sample
    {
        std::string_view yaml;
        std::string_view descriptionFragment;
        int emptyResult{};
        int halfResult{};
        int fullResult{};
    };
    const Sample samples[]{
        {"[{類型: 失血固定承傷修正, 點數: -20}]", "依失血比例減少受到的打擊傷害，最多20點", 0, -10, -20},
        {"[{類型: 失血百分比承傷修正, 百分比: -14}]", "依失血比例減少受到的打擊傷害，最多14%", 0, -7, -14},
        {"[{類型: 失血百分比承傷修正, 百分比: -28}]", "依失血比例減少受到的打擊傷害，最多28%", 0, -14, -28},
        {"[{類型: 內力比例技能增傷, 滿內增傷百分比: 35}]",
            "打擊傷害隨內力比例提高，最多+35%", 100, 117, 135},
        {"[{類型: 失血固定承傷修正, 點數: 1}]", "依失血比例增加受到的打擊傷害，最多1點", 0, 0, 1},
        {"[{類型: 失血百分比承傷修正, 百分比: 3}]", "依失血比例增加受到的打擊傷害，最多3%", 0, 1, 3},
    };
    for (const auto& sample : samples)
    {
        INFO(sample.yaml);
        const auto effect = configured(sample.yaml).front();
        CHECK(effect->describe(EffectDescriptionStyle::Compact).find(sample.descriptionFragment) != std::string::npos);
        CHECK(effect->describe(EffectDescriptionStyle::Full).find(sample.descriptionFragment) != std::string::npos);
        const auto rules = effect->buildRules();
        const auto& amount = std::get<ModifyDamageAction>(rules.front().actions.front()).amount;
        owner.hp = 100;
        owner.mp = 0;
        CHECK(BattleEffectSystem::evaluateNumber(amount, context, owner) == sample.emptyResult);
        owner.hp = 50;
        owner.mp = 50;
        CHECK(BattleEffectSystem::evaluateNumber(amount, context, owner) == sample.halfResult);
        owner.hp = 0;
        owner.mp = 100;
        CHECK(BattleEffectSystem::evaluateNumber(amount, context, owner) == sample.fullResult);
    }
}

TEST_CASE("Short compact descriptions preserve full explanations and area qualifiers", "[chess][effects][description]")
{
    auto effects = configured(R"(
- {類型: 出招全隊回內, 回復內力: 30}
- {類型: 目標周圍純粹傷害, 每星傷害: 100, 半徑單位: 125}
)");
    const auto rows = effectDescriptionTextRows(describeGameplayEffects(effects, EffectDescriptionStyle::Compact));
    REQUIRE(rows.size() == 2);
    CHECK(rows[0] == "出招：全隊回30內");
    CHECK(rows[1] == "出招：目標周圍半徑125單位，每星100純粹傷害");
    CHECK(effects[0]->describe(EffectDescriptionStyle::Full) == "出招時全隊回復30內力");
    CHECK(effects[1]->describe(EffectDescriptionStyle::Full).find("同次出招對每名目標最多生效一次") != std::string::npos);
}
