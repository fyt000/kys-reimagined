#include "ChessMenuFormatting.h"
#include "ChessGameContentData.h"
#include "ChessGameGuide.h"
#include "ChessGameSession.h"
#include "ChessSelectionLayout.h"
#include "ChessTalentUi.h"
#include "ChessUiCommon.h"
#include "UiScrollArea.h"

#include <catch2/catch_test_macros.hpp>

using namespace KysChess;

TEST_CASE("glyph warmup consumes only the remaining bytes of a truncated UTF-8 sequence", "[font]")
{
    const std::string_view text = "A\xf0\x9f";
    std::size_t offset = 1;
    CHECK(nextDisplayGlyph(text, offset) == text.substr(1));
    CHECK(offset == text.size());
}

TEST_CASE("UTF-8 display traversal resumes after malformed bytes", "[font]")
{
    const std::string_view text = "\xff甲😀";
    std::size_t offset{};
    CHECK(nextDisplayGlyph(text, offset) == "\xff");
    CHECK(nextDisplayGlyph(text, offset) == "甲");
    CHECK(nextDisplayGlyph(text, offset) == "😀");
    CHECK(offset == text.size());
    CHECK(displayTextWidth(text) == 4);
}

namespace
{

int displayColumnBefore(const std::string& text, const std::string& marker)
{
    return displayTextWidth(text.substr(0, text.find(marker)));
}

const ChessGameGuideSection& guideSection(
    const std::vector<ChessGameGuideSection>& sections,
    const std::string& title)
{
    const auto found = std::ranges::find(sections, title, &ChessGameGuideSection::title);
    REQUIRE(found != sections.end());
    return *found;
}

}

TEST_CASE("save rows align legacy timestamps and full-width separators", "[chess][menu-formatting][save]")
{
    CHECK(displayTextWidth("·") == 2);
    CHECK(displayTextWidth("賭徒 · 第2關") == 13);
    std::vector<std::string> rows{
        "進度01  2026-09-10 23:48:11  賭徒 · 第2關",
        "進度02  2026-07-27 00:19:32",
        "進度03  -------------------",
        "自動檔  2026-09-11 00:46:42  大器晚成 · 第12關",
    };
    const auto original = rows;
    alignDisplayTextRows(rows);
    for (std::size_t index = 0; index < rows.size(); ++index)
    {
        CHECK(rows[index].starts_with(original[index]));
        CHECK(displayTextWidth(rows[index]) == displayTextWidth(original.back()));
        CHECK(displayColumnBefore(rows[index], "  ") == 6);
    }
}

TEST_CASE("card prose wrapping preserves punctuation and avoids orphaned introductions",
          "[chess][menu-formatting][panel-text][player-card]")
{
    const std::string text = "觸發時，其原攻擊目標獲得每星100護盾。";
    for (int width : {18, 24, 30, 40})
    {
        const auto lines = wrapDisplayText(text, width, true, DisplayTextWrapping::Prose);
        REQUIRE_FALSE(lines.empty());
        CHECK(lines.front() != "觸發時，");
        std::string joined;
        for (const auto& line : lines)
        {
            CHECK(displayTextWidth(line) <= width);
            CHECK_FALSE(line.starts_with("，"));
            CHECK_FALSE(line.starts_with("。"));
            joined += line;
        }
        CHECK(joined == text);
        CHECK(std::ranges::any_of(lines, [](const auto& line) { return line.contains("100"); }));
    }
    CHECK(wrapDisplayText("天地玄黃。", 8, true, DisplayTextWrapping::Prose)
        == std::vector<std::string>{"天地玄", "黃。"});
    const std::vector<PanelTextSourceRow> rows{
        {.text = text, .wrapping = DisplayTextWrapping::Prose},
    };
    const auto layout = layoutPanelText(rows, 168, 14);
    CHECK(layout.lines.front().text == wrapDisplayText(text, 24, true, DisplayTextWrapping::Prose).front());
}

TEST_CASE("Glossary marks survive card wrapping and pagination without repeating", "[chess][ui][glossary]")
{
    const std::string text = "ABC 武功傷害返還+32%\n必中、狀態護盾";
    const std::string later = "必中、護盾、殘影、非處決傷害、處決";
    const std::vector<PanelTextSourceRow> rows{
        {.text = text, .wrapping = DisplayTextWrapping::Prose, .terms = chessEffectTerms(text)},
        {.text = later, .wrapping = DisplayTextWrapping::Prose, .terms = chessEffectTerms(later)},
    };
    const auto layout = layoutPanelText(rows, 145, 19, true);
    CHECK(layout.terms == std::vector{
        ChessTerm::DamageReturn, ChessTerm::GuaranteedHit, ChessTerm::StatusShield,
        ChessTerm::Shield, ChessTerm::Afterimage, ChessTerm::ExecuteDamage});
    const auto pages = paginatePanelText(layout, 38);
    REQUIRE(pages.size() > 1);
    std::vector<std::string> marked;
    for (const auto& page : pages)
        for (const auto& row : page)
            for (const auto& term : row.terms)
                marked.push_back(row.text.substr(term.start, term.end - term.start));
    CHECK(marked == std::vector<std::string>{
        "武功傷害返還", "必中", "狀態護盾", "護盾", "殘影", "處決傷害"});
}

TEST_CASE("Damage labels open the matching glossary definition", "[chess][ui][glossary]")
{
    using enum BattleDamageKind;
    for (const auto& [kind, label] : std::array<std::pair<BattleDamageKind, std::string_view>, 7>{{
        {Physical, "打擊傷害"}, {Skill, "打擊傷害"}, {Poison, "中毒傷害"}, {Bleed, "流血傷害"},
        {Effect, "效果傷害"}, {Pure, "純粹傷害"}, {Execute, "處決傷害"}}})
    {
        const auto term = chessDamageTerm(kind);
        CHECK(chessTermDefinition(term).label == label);
        const auto spans = chessEffectTerms(label);
        REQUIRE(spans.size() == 1);
        CHECK(spans.front().topic == ChessGlossaryTopic{term});
        CHECK(spans.front().end == label.size());
    }
    CHECK(chessDamageChannelLabel(battleDamageChannel(Skill)) == "打擊傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Physical)) == "打擊傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Poison)) == "持續傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Bleed)) == "持續傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Effect)) == "效果傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Pure)) == "效果傷害");
    CHECK(chessDamageChannelLabel(battleDamageChannel(Execute)) == "效果傷害");
    CHECK(chessDamageChannelLabel(DamageChannel::All) == "全部傷害");
    const auto dot = chessEffectTerms("持續傷害");
    REQUIRE(dot.size() == 1);
    CHECK(dot.front().topic == ChessGlossaryTopic{ChessTerm::DamageOverTime});
    const auto execute = chessEffectTerms("處決");
    REQUIRE(execute.size() == 1);
    CHECK(execute.front().topic == ChessGlossaryTopic{chessDamageTerm(Execute)});

    const auto stagger = chessEffectTerms("僵直護盾可抵銷僵直（受擊硬直）");
    REQUIRE(stagger.size() == 3);
    CHECK(stagger[0].topic == ChessGlossaryTopic{ChessTerm::StaggerShield});
    CHECK(stagger[1].topic == ChessGlossaryTopic{ChessTerm::Stagger});
    CHECK(stagger[2].topic == ChessGlossaryTopic{ChessTerm::Stagger});
}

TEST_CASE("Piece tiers follow complete names across wrapped panel lines", "[chess][ui][reward]")
{
    PanelTextSourceRow row{.wrapping = DisplayTextWrapping::Prose};
    row.appendPiece("甲乙", 2);
    row.text += "、";
    row.appendPiece("丙丁戊", 5);
    row.text += "  2★";
    const auto rows = std::span(&row, 1);
    const auto wide = layoutPanelText(rows, 300, 18);
    REQUIRE(wide.lines.size() == 1);
    REQUIRE(wide.lines[0].pieces.size() == 2);
    CHECK(wide.lines[0].pieces[0].end == std::string_view("甲乙").size());
    CHECK(wide.lines[0].pieces[1].start == std::string_view("甲乙、").size());

    const auto wrapped = layoutPanelText(rows, 99, 18, true);
    REQUIRE(wrapped.lines.size() == 2);
    CHECK(wrapped.lines[0].text == "甲乙、");
    CHECK(wrapped.lines[1].text == "丙丁戊  2★");
    REQUIRE(wrapped.lines[0].pieces.size() == 1);
    REQUIRE(wrapped.lines[1].pieces.size() == 1);
    CHECK(wrapped.lines[0].pieces.front().tier == 2);
    CHECK(wrapped.lines[1].pieces.front().tier == 5);
    CHECK(wrapped.lines[1].pieces.front().start == 0);
    CHECK(wrapped.lines[1].pieces.front().end == std::string_view("丙丁戊").size());
    CHECK(wrapped.terms.empty());
}

TEST_CASE("Only linked effect cards use glossary abbreviations", "[chess][ui][glossary]")
{
    const std::string text = "受遠程彈道命中時，發出回擊彈道的機率+15%";
    const std::vector<PanelTextSourceRow> rows{{.text = text, .terms = chessEffectTerms(text),
        .glossary = {"彈道回擊機率+15%", chessEffectTerms("彈道回擊機率+15%")}}};
    const auto plain = layoutPanelText(rows, 600, 18);
    CHECK(plain.terms.empty());
    CHECK(plain.lines.front().text == text);
    const auto annotated = layoutPanelText(rows, 600, 18, true);
    CHECK(annotated.terms == std::vector{ChessTerm::ProjectileCounter});
    REQUIRE(annotated.lines.front().terms.size() == 1);
    CHECK(annotated.lines.front().text == "彈道回擊機率+15%");
}

TEST_CASE("talent selection can scroll facts that exceed its logical viewport",
          "[chess][menu-formatting][talent]")
{
    ChessTalentPresentation presentation;
    presentation.facts.assign(16, {"賭運", "戰鬥重擲", "依賭運，用原成功率重擲一次",
        ChessTalentFactKind::Mechanic});
    const auto frame = chessTalentSelectionTableFrame;
    const ChessTalentTable table(presentation, frame.w, chessTalentSelectionTableFontSize);
    const int height = table.pages.front().height;
    REQUIRE(height > frame.h);

    UiScrollArea scroll;
    scroll.layout(frame, {frame.w, height});
    scroll.setFollowLatest(true);
    CHECK(scroll.offset().y == height - frame.h);
    CHECK(frame.y - scroll.offset().y + height == frame.y + frame.h);
}

TEST_CASE("talent presentation exposes an equipment reward table and descriptive mechanics",
          "[chess][menu-formatting][talent]")
{
    BalanceConfig balance;
    balance.talents.clear();
    balance.playerEquipmentRewards = {{11, 2, 2, 4, 1}, {3, 2, 2, 4, 1}};
    balance.talentEquipmentRewards[ChessTalentId::DivineArms] = {
        {15, 4, 6, 6, 2},
        {7, 3, 4, 6, 2},
    };
    balance.legendaryShop = {9, 27};

    ChessTalentDefinition divineArms;
    divineArms.description = "神兵說明來自設定";
    divineArms.legendaryShop = true;
    balance.talents.emplace(ChessTalentId::DivineArms, divineArms);

    ChessTalentDefinition lateBloomer;
    lateBloomer.description = "晚成說明來自設定";
    lateBloomer.evolutionWins = 29;
    lateBloomer.evolutionStatusShields = {81, 41, 21, 0, 0};
    balance.talents.emplace(ChessTalentId::LateBloomer, lateBloomer);

    ChessTalentDefinition gambler;
    gambler.description = "賭徒說明來自設定";
    gambler.openingBans = 8;
    gambler.banMinTier = 1;
    gambler.banMaxTier = 4;
    gambler.luckLastFight = 19;
    gambler.luckMinTier = 2;
    gambler.luckMaxTier = 5;
    gambler.luckPerRefresh = 3;
    gambler.luckChancePerStack = 11;
    gambler.luckStackCap = 7;
    gambler.luckSurvivalHp = 2;
    gambler.luckInvincibleFrames = 121;
    balance.talents.emplace(ChessTalentId::Gambler, gambler);

    ChessTalentDefinition backbone;
    backbone.description = "中堅說明來自設定";
    backbone.targetTier = 3;
    backbone.mpPerExtraStar = 12;
    backbone.strengtheningChargesPerExtraStar = 2;
    backbone.strengtheningDamagePercent = 37;
    backbone.extraStarCap = 6;
    backbone.guaranteeStar = 2;
    backbone.guaranteeCount = 2;
    balance.talents.emplace(ChessTalentId::Backbone, backbone);

    const auto fact = [](const ChessTalentPresentation& presentation,
                         const std::string& category,
                         const std::string& label) -> const ChessTalentFactRow& {
        const auto found = std::ranges::find_if(presentation.facts, [&](const auto& row) {
            return row.category == category && row.label == label;
        });
        REQUIRE(found != presentation.facts.end());
        return *found;
    };

    const auto divinePresentation = buildChessTalentPresentation(balance, ChessTalentId::DivineArms);
    CHECK(divinePresentation.tagline == chessTalentTagline(ChessTalentId::DivineArms));
    CHECK(divinePresentation.description == "神兵說明來自設定");
    REQUIRE(divinePresentation.facts.size() == 5);
    CHECK(divinePresentation.facts[0].category == "基本獎勵");
    CHECK(divinePresentation.facts[0].label == "第3關");
    CHECK(divinePresentation.facts[0].value == "1～2階 · 免費3選1");
    CHECK(divinePresentation.facts[0].kind == ChessTalentFactKind::Equipment);
    CHECK(divinePresentation.facts[1].category == "天賦額外");
    CHECK(divinePresentation.facts[1].label == "第7關");
    CHECK(divinePresentation.facts[1].value == "2～3階 · 免費4選1");
    CHECK(divinePresentation.facts[1].kind == ChessTalentFactKind::TalentEquipment);
    CHECK(divinePresentation.facts[2].category == "神兵商店");
    CHECK(divinePresentation.facts[2].label == "第9關後");
    CHECK(divinePresentation.facts[2].value == "直購傳說裝備，每件27金");
    CHECK(divinePresentation.facts[2].kind == ChessTalentFactKind::Shop);
    CHECK(divinePresentation.facts[3].label == "第11關");
    CHECK(divinePresentation.facts[4].label == "第15關");
    CHECK(chessTalentDescription(balance, ChessTalentId::DivineArms).contains("第9關後：直購傳說裝備，每件27金"));
    CHECK_FALSE(divinePresentation.description.contains("追加4金"));
    CHECK(chessTalentPresentationUsesEquipmentTable(divinePresentation));

    const auto latePresentation = buildChessTalentPresentation(balance, ChessTalentId::LateBloomer);
    CHECK(latePresentation.description == "晚成說明來自設定");
    REQUIRE(latePresentation.facts.size() == 4);
    CHECK(fact(latePresentation, "選定培養", "每局一次").value.contains("不限費用與星級"));
    CHECK(fact(latePresentation, "突破四星", "三星 + 29勝").value.contains("突破四星"));
    CHECK(fact(latePresentation, "合成繼承", "保留資格").value.contains("最高勝場"));
    CHECK(fact(latePresentation, "低費護盾", "四星開場").value.contains("1費 1.35秒"));
    CHECK(chessTalentPresentationUsesEquipmentTable(latePresentation) == false);
    CHECK_FALSE(latePresentation.description.contains("神兵商店"));

    const auto gamblerPresentation = buildChessTalentPresentation(balance, ChessTalentId::Gambler);
    REQUIRE(gamblerPresentation.facts.size() == 4);
    CHECK(fact(gamblerPresentation, "開局禁棋", "額外8名").value == "開局額外封禁 8 名1～4費棋子");
    CHECK(fact(gamblerPresentation, "累積賭運", "前19關 · 付費刷新").value
        == "付費刷新隨機使一名未滿層的2～5費棋子 +3 層（優先出戰）。每層 +11% 機率，上限 7 層（77%），升星合併");
    CHECK(fact(gamblerPresentation, "機率重擲", "判定失敗時").value
        == "戰鬥中機率效果失敗時，依賭運機率獲得重擲機會，以原成功率再判一次");
    CHECK(fact(gamblerPresentation, "致命免死", "每戰一次").value
        == "受致命傷害時依賭運判定，成功保留 2 生命、無敵 2.02秒，並立即嘗試施放絕招");
    CHECK_FALSE(chessTalentPresentationUsesEquipmentTable(gamblerPresentation));
    CHECK(ChessTalentTable(gamblerPresentation, chessTalentSelectionTableFrame.w,
        chessTalentSelectionTableFontSize).pages.front().height <= chessTalentSelectionTableFrame.h);

    const auto backbonePresentation = buildChessTalentPresentation(balance, ChessTalentId::Backbone);
    REQUIRE(backbonePresentation.facts.size() == 4);
    CHECK(fact(backbonePresentation, "開局轉費", "改為3費").value.contains("永久轉為3費"));
    CHECK(fact(backbonePresentation, "開場內力", "3費友軍").value
        == "出戰的非3費友軍每高出 1 星，所有3費友軍開場 +12 內力（最多計 6 星，最高 +72）");
    CHECK(fact(backbonePresentation, "攻防強化", "3費友軍").value
        == "同上星級，每星攻防各 +2 次（各最多 12 次）：直接傷害 +37%、受擊減傷 -37%，攻防獨立消耗");
    CHECK(fact(backbonePresentation, "定向增援", "升至2星時").value
        == "未封禁的3費棋子升至2星後，下次刷新必出 2 枚同名棋子（封禁或升至 3 星時取消）");
    CHECK_FALSE(chessTalentPresentationUsesEquipmentTable(backbonePresentation));
    CHECK(chessTalentDescription(balance, ChessTalentId::Backbone).contains("+12 內力"));
    CHECK(ChessTalentTable(backbonePresentation, chessTalentSelectionTableFrame.w,
        chessTalentSelectionTableFontSize).pages.front().height <= chessTalentSelectionTableFrame.h);
    balance.talents.emplace(ChessTalentId::Alliance, ChessTalentDefinition{
        .description = "合縱設定說明", .selectedComboBonus = 1,
        .reducedThresholdMinimum = 7, .thresholdReduction = 2});
    const auto alliance = buildChessTalentPresentation(balance, ChessTalentId::Alliance);
    CHECK(alliance.description == "合縱設定說明");
    CHECK(fact(alliance, "開局結盟", "永久 +1 計點").value.contains("+1 人計點"));
    CHECK(fact(alliance, "高階降檻", "門檻 -2 人").value.contains("達 7 人"));
    CHECK(fact(alliance, "高階降檻", "門檻 -2 人").value.contains("降低 2 人"));
    CHECK_FALSE(chessTalentPresentationUsesEquipmentTable(alliance));
    CHECK(ChessTalentTable(alliance, chessTalentSelectionTableFrame.w,
        chessTalentSelectionTableFontSize).pages.front().height <= chessTalentSelectionTableFrame.h);
}

TEST_CASE("panel text wrapping reserves indentation inside the right boundary", "[chess][ui][wrapping]")
{
    constexpr int fontSize = 22;
    constexpr int pixelWidth = 260;
    constexpr int indent = 22;
    const std::vector<std::string> descriptions{
        "15%擊退130距離並鎖定5幀",
        "絕招觸發：全隊回105HP",
    };

    const int unindentedUnits = displayTextUnitsForPixelWidth(fontSize, pixelWidth);
    const int indentedUnits = displayTextUnitsForPixelWidth(fontSize, pixelWidth, indent);
    CHECK(unindentedUnits == 23);
    CHECK(indentedUnits == 21);
    CHECK(displayTextWidth(descriptions[0]) <= unindentedUnits);
    CHECK(displayTextWidth(descriptions[0]) > indentedUnits);
    CHECK(displayTextWidth(descriptions[1]) <= indentedUnits);
    CHECK(indent + fontSize * indentedUnits / 2 <= pixelWidth);
}

TEST_CASE("equipment inventory keeps owned rows first then tier and item order", "[chess][menu-formatting]")
{
    ChessGameContentData data;
    data.equipment = {{30, 3, 0}, {20, 1, 1}, {10, 1, 0}, {7, 1, 0}, {5, 1, 1}};
    const ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.equipmentInventory = {{1, {1, 30}}, {2, {2, 20}}, {3, {3, 10, 42}}, {4, {4, 10}}};
    const auto order = [&](std::optional<int> slot) {
        std::vector<std::pair<int, int>> items;
        for (const auto& row : chessEquipmentRows(state, content, slot))
            items.emplace_back(row.definition->itemId, row.instanceId());
        return items;
    };
    CHECK(order({}) == std::vector<std::pair<int, int>>{{10, 3}, {10, 4}, {20, 2}, {30, 1}, {5, -1}, {7, -1}});
    CHECK(order(0) == std::vector<std::pair<int, int>>{{10, 4}, {30, 1}, {10, 3}});
    CHECK(order(1) == std::vector<std::pair<int, int>>{{20, 2}});
}

TEST_CASE("game guide derives economy equipment and reward details from content", "[chess][menu-formatting]")
{
    ChessGameContentData data;
    data.difficulty = Difficulty::Normal;
    data.balance.totalFights = 17;
    data.balance.bossInterval = 3;
    data.balance.battleExp = 6;
    data.balance.bossBattleExp = 11;
    data.balance.shopSlotCount = 4;
    data.balance.tierPrices = {2, 4, 7, 11, 16};
    data.balance.starCostMult = 4;
    data.balance.initialMoney = 23;
    data.balance.refreshCost = 5;
    data.balance.buyExpCost = 7;
    data.balance.buyExpAmount = 9;
    data.balance.interestPercent = 15;
    data.balance.interestMax = 6;
    data.balance.bossRewardBonus = 8;
    data.balance.maxLevel = 8;
    data.balance.benchSize = 12;
    data.balance.minBattleSize = 3;
    data.balance.fightWinGrowthHP = 12;
    data.balance.fightWinGrowthAtk = 1;
    data.balance.fightWinGrowthDef = 1;
    data.balance.fightWinGrowthWeapon = 0.5;
    data.balance.fightWinGrowthSpeed = 0.25;
    data.balance.playerEquipmentRewards = {{9, 2, 1, 0}, {4, 4, 2, 3}};
    data.balance.legendaryShop = {13, 37};
    data.balance.challenges.resize(3);
    data.neigongConfig.choiceCount = 5;
    data.neigongConfig.additionalOptionCost = 6;
    const ChessGameContent content(std::move(data));

    const auto sections = buildChessGameGuideSections(content);

    REQUIRE(sections.size() == 8);
    const auto contains = [&](const std::string& title, const std::string& expected) {
        return std::ranges::any_of(guideSection(sections, title).lines,
            [&](const auto& line) { return line.text.contains(expected); });
    };
    CHECK(contains("基本流程", "共 17 關，每 3 關"));
    CHECK(contains("基本流程", "6 經驗；強敵勝利獲得 11 經驗"));
    CHECK(contains("棋子與升星", "1費 2金、2費 4金、3費 7金、4費 11金、5費 16金"));
    CHECK(contains("棋子與升星", "每增加一星乘 4"));
    CHECK(contains("棋子與升星", "生命 +12、攻擊 +1、防禦 +1、兵器熟練度 +0.5、輕功 +0.25"));
    CHECK(contains("金幣與等級", "開局 23 金；刷新商店 5 金；購買經驗 7 金換 9 點"));
    CHECK(contains("金幣與等級", "15%，小數捨去，上限 6 金"));
    CHECK(contains("金幣與等級", "最高 9 級；等級出戰容量最多 9 人，智將五人門檻另加一名；候補可放 12 人"));
    CHECK(contains("裝備與內功", "共 2 次，最早第 4 關，最高 4 階"));
    CHECK(contains("裝備與內功", "通過第 13 關後"));
    CHECK(contains("裝備與內功", "每件 37 金"));
    CHECK(contains("裝備與內功", "最多 5 本免費候選中選一本"));
    CHECK(contains("裝備與內功", "額外候選需 6 金"));
    CHECK(contains("遠征與對戰", "遠征共 3 關"));
}

TEST_CASE("game guide follows selected talent and disabled rule branches", "[chess][menu-formatting][guide]")
{
    ChessGameContentData data;
    data.difficulty = Difficulty::Hard;
    data.balance.bossInterval = 0;
    data.balance.interestPercent = 0;
    data.balance.banBaseCount = 2;
    data.balance.banCountPerLevel = 1;
    data.balance.banUnlocks = {{8, 1, 3}, {3, 2, 2}};
    data.balance.talents[ChessTalentId::Gambler].openingBans = 4;
    data.balance.talentEquipmentRewards[ChessTalentId::Gambler] = {{5, 3, 1, 0}};
    const ChessGameContent content(std::move(data));
    const auto sections = buildChessGameGuideSections(content, ChessTalentId::Gambler);
    const auto contains = [&](const std::string& title, const std::string& expected) {
        return std::ranges::any_of(guideSection(sections, title).lines,
            [&](const auto& line) { return line.text.contains(expected); });
    };
    REQUIRE(sections.size() == 8);
    CHECK(contains("基本流程", "不設固定強敵戰"));
    CHECK(contains("金幣與等級", "不計存款利息"));
    CHECK(contains("羈絆與禁棋", "開局 2 個名額，每升級增加 1 個"));
    CHECK(contains("羈絆與禁棋", "關卡獎勵共 2 段；本天賦開局另提供 4 個"));
    CHECK(contains("裝備與內功", "共 1 次，最早第 5 關，最高 3 階"));
    CHECK(contains("裝備與內功", "此天賦沒有神兵商店"));
    CHECK(contains("裝備與內功", "沒有固定強敵內功獎勵"));
    CHECK(contains("遠征與對戰", "本局沒有遠征挑戰"));
}

TEST_CASE("shop emphasis ignores a lone completed three-star", "[chess][menu-formatting][shop]")
{
    ChessSessionState state;
    state.roster.emplace(1, ChessSessionPiece{1, 10, 3});

    CHECK(chessShopRowEmphasis(state, 10) == ChessShopRowEmphasis::None);
    const auto none = chessShopRowOutlineStyle(chessShopRowEmphasis(state, 10));
    CHECK(none.color.a == 0);
    CHECK_FALSE(none.animated);
    CHECK(none.thickness == 1);

    state.roster.emplace(2, ChessSessionPiece{2, 10, 1});
    CHECK(chessShopRowEmphasis(state, 10) == ChessShopRowEmphasis::Owned);
    const auto owned = chessShopRowOutlineStyle(chessShopRowEmphasis(state, 10));
    CHECK(owned.color.r == 100);
    CHECK(owned.color.g == 200);
    CHECK(owned.color.b == 255);
    CHECK(owned.color.a == 220);
    CHECK(owned.animated);
    CHECK(owned.thickness == 1);

    state.roster.emplace(3, ChessSessionPiece{3, 10, 1});
    CHECK(chessShopRowEmphasis(state, 10) == ChessShopRowEmphasis::Merge);
    const auto merge = chessShopRowOutlineStyle(chessShopRowEmphasis(state, 10));
    CHECK(merge.color.r == 255);
    CHECK(merge.color.g == 215);
    CHECK(merge.color.b == 0);
    CHECK(merge.color.a == 255);
    CHECK(merge.animated);
    CHECK(merge.thickness == 3);
}

TEST_CASE("buy experience preview uses config-driven deployment capacity", "[chess][menu-formatting][experience]")
{
    ChessGameContentData data;
    data.balance.maxLevel = 9;
    data.balance.minBattleSize = 4;
    const ChessGameContent content(std::move(data));
    ChessSessionState state;

    state.level = 2;
    const auto plateau = buildChessBuyExpDeploymentPreview(state, content);
    CHECK(plateau.current == 4);
    CHECK_FALSE(plateau.next);

    state.level = 3;
    state.experience = 7;
    state.money = 23;
    const auto increase = buildChessBuyExpDeploymentPreview(state, content);
    CHECK(increase.current == 4);
    REQUIRE(increase.next);
    CHECK(*increase.next == 5);

}

TEST_CASE("chess pool browse order preserves config order within each tier", "[chess][menu-formatting][pool]")
{
    ChessGameContentData data;
    data.poolRoleIds = {30, 11, 20, 10, 40};
    for (const auto [roleId, tier] : std::vector<std::pair<int, int>>{
             {30, 2}, {11, 1}, {20, 2}, {10, 1}, {40, 3}})
    {
        ChessRoleDefinition role;
        role.ID = roleId;
        role.Cost = tier;
        data.roles.emplace(roleId, role);
    }
    const ChessGameContent content(std::move(data));

    CHECK(buildChessPoolBrowseOrder(content) == std::vector<int>{11, 10, 30, 20, 40});
}

TEST_CASE("ban management includes opening bans once and orders by tier then role", "[chess][menu-formatting][ban]")
{
    ChessGameContentData data;
    for (const auto [roleId, tier] : std::vector<std::pair<int, int>>{{30, 3}, {11, 2}, {20, 1}, {10, 2}})
    {
        ChessRoleDefinition role;
        role.ID = roleId;
        role.Cost = tier;
        data.roles.emplace(roleId, role);
    }
    const ChessGameContent content(std::move(data));
    ChessSessionState state;
    state.seenRoleIds = {30, 11, 20, 10};
    state.bannedRoleIds = {11, 30};
    CHECK(chessBanManagementRoleIds(state, content) == std::vector<int>{20, 10, 11, 30});

    // Opening bans can precede the first shop.
    state.seenRoleIds.clear();
    CHECK(chessBanManagementRoleIds(state, content) == std::vector<int>{11, 30});
}

TEST_CASE("challenge rewards retain configured limits and specific equipment names", "[chess][menu-formatting][challenge]")
{
    ChessGameContentData data;
    ChessItemDefinition item;
    item.id = 99;
    item.name = "倚天劍";
    data.items.emplace(item.id, item);
    ChessItemDefinition armor;
    armor.id = 100;
    armor.name = "金絲甲";
    data.items.emplace(armor.id, armor);
    const ChessGameContent content(std::move(data));
    using Type = BalanceConfig::ChallengeRewardType;

    CHECK(chessChallengeRewardDescription(content, {Type::Gold, 23}) == "獲取23金幣");
    CHECK(chessChallengeRewardDescription(content, {Type::GetPiece, 4}) == "獲取棋子(最高4費)");
    CHECK(chessChallengeRewardDescription(content, {Type::GetNeigong, 3}) == "獲取內功(最高3階)");
    CHECK(chessChallengeRewardDescription(content, {Type::StarUp1to2, 2}) == "升星★→★★(最高2費)");
    CHECK(chessChallengeRewardDescription(content, {Type::StarUp2to3, 5}) == "升星★★→★★★(最高5費)");
    CHECK(chessChallengeRewardDescription(content, {Type::GetEquipment, 4}) == "獲取裝備(最高4階)");
    CHECK(chessChallengeRewardDescription(content, {Type::GetSpecificEquipment, 99}) == "獲取指定裝備: 倚天劍");
}

TEST_CASE("expedition completion requires every configured challenge after rewards", "[chess][menu-formatting][challenge]")
{
    ChessSessionState state;
    state.campaignComplete = true;
    CHECK_FALSE(chessExpeditionProgress(state, ChessGameContent(ChessGameContentData{})).allComplete());

    ChessGameContentData data;
    data.balance.challenges.resize(2);
    data.balance.challenges[0].name = "第一場";
    data.balance.challenges[1].name = "第二場";
    const ChessGameContent content(std::move(data));
    state.completedChallengeNames = {"第一場", "舊挑戰"};
    state.pendingRewards.push_back({.challengeName = "第二場"});
    const auto pending = chessExpeditionProgress(state, content);
    CHECK(pending.completed == 1);
    CHECK(pending.total == 2);
    CHECK_FALSE(pending.allComplete());

    state.pendingRewards.clear();
    state.completedChallengeNames.insert("第二場");
    state.campaignComplete = false;
    const auto cleared = chessExpeditionProgress(state, content);
    CHECK(cleared.completed == 2);
    CHECK(cleared.allComplete());
}

TEST_CASE("star reward title derives one shared source and target pair from session state", "[chess][menu-formatting][reward]")
{
    ChessSessionState state;
    state.roster.emplace(41, ChessSessionPiece{41, 7, 2});
    state.roster.emplace(42, ChessSessionPiece{42, 8, 2});

    ChessPendingReward pending;
    pending.kind = ChessRewardKind::StarUpgrade;
    pending.options = {
        {"star:41", ChessRewardKind::StarUpgrade, 41, 3},
        {"star:42", ChessRewardKind::StarUpgrade, 42, 3},
    };

    CHECK(chessStarUpgradeRewardTitle(state, pending) == "選擇升星 2★→3★");
}

TEST_CASE("victory combo bonus uses the configured source combo name", "[chess][menu-formatting][combo][config]")
{
    ChessGameContentData data;
    ComboDef combo;
    combo.id = 17;
    combo.name = "配置經濟羈絆";
    data.combos.push_back(std::move(combo));
    const ChessGameContent content(std::move(data));
    ChessSemanticEvent gold{ChessSemanticEventType::GoldAwarded, 3, 2, 11, "combo:17"};

    CHECK(chessVictoryComboBonusText(content, gold, 6) == "(配置經濟羈絆+$6)");

    gold.stableId.clear();
    CHECK(chessVictoryComboBonusText(content, gold, 6) == "(羈絆+$6)");
}
