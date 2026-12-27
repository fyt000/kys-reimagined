#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessGameContentData.h"
#include "ChessGameContent.h"
#include "ChessGameSessionTestHelpers.h"
#include "ChessSessionTypes.h"
#include "battle/BattleInitialization.h"
#include "battle/BattleRuntimeState.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <utility>

using namespace KysChess;
using namespace KysChess::Battle;
using namespace KysChess::Test;

namespace
{

struct TestPiece
{
    int instanceId{};
    int roleId{};
    int star = 1;
    int cost{};
    int weaponItemId = -1;
    int armorItemId = -1;
    std::optional<ChessProtagonist> protagonist;
};

ChessRoleDefinition testRole(int roleId, int cost)
{
    ChessRoleDefinition role;
    role.ID = roleId;
    role.Cost = cost;
    role.MaxHP = 100;
    return role;
}

EffectRule attributeRule(BattleAttribute attribute, int amount)
{
    EffectRule rule;
    rule.event = EffectEvent::BattleInitialized;
    ModifyAttributeAction action;
    action.attribute = attribute;
    action.amount.flat = amount;
    action.operation = AttributeOperation::FlatAdd;
    rule.actions.push_back({ action });
    return rule;
}

ComboDef testCombo(
    int id,
    std::string name,
    std::vector<int> memberRoleIds,
    int threshold,
    EffectRule rule,
    bool antiCombo = false,
    bool starSynergyBonus = false)
{
    ComboDef combo;
    combo.id = id;
    combo.name = std::move(name);
    combo.memberRoleIds = std::move(memberRoleIds);
    combo.thresholds.push_back({ threshold, "測試門檻", { std::move(rule) } });
    combo.isAntiCombo = antiCombo;
    combo.starSynergyBonus = starSynergyBonus;
    return combo;
}

std::shared_ptr<const ChessGameContent> testContent(
    const std::vector<TestPiece>& pieces,
    ComboDef combo,
    std::vector<EquipmentDef> equipment = {},
    std::vector<EquipmentSynergyDef> equipmentSynergies = {})
{
    ChessGameContentData data;
    for (const auto& piece : pieces)
    {
        data.roles.emplace(piece.roleId, testRole(piece.roleId, piece.cost));
    }
    data.combos.push_back(std::move(combo));
    data.equipment = std::move(equipment);
    data.equipmentSynergies = std::move(equipmentSynergies);
    return std::make_shared<const ChessGameContent>(std::move(data), "combo-parity-test");
}

ChessSessionState sessionState(const std::vector<TestPiece>& pieces)
{
    ChessSessionState state;
    int nextEquipmentInstanceId = 1;
    for (const auto& source : pieces)
    {
        ChessSessionPiece piece;
        piece.instanceId = source.instanceId;
        piece.roleId = source.roleId;
        piece.star = source.star;
        piece.protagonist = source.protagonist;
        piece.deployed = true;
        if (source.weaponItemId >= 0)
        {
            ChessEquipmentInstance equipment;
            equipment.instanceId = nextEquipmentInstanceId++;
            equipment.itemId = source.weaponItemId;
            equipment.assignedChessInstanceId = source.instanceId;
            piece.weaponInstanceId = equipment.instanceId;
            state.equipmentInventory.emplace(equipment.instanceId, equipment);
        }
        if (source.armorItemId >= 0)
        {
            ChessEquipmentInstance equipment;
            equipment.instanceId = nextEquipmentInstanceId++;
            equipment.itemId = source.armorItemId;
            equipment.assignedChessInstanceId = source.instanceId;
            piece.armorInstanceId = equipment.instanceId;
            state.equipmentInventory.emplace(equipment.instanceId, equipment);
        }
        state.roster.emplace(piece.instanceId, piece);
    }
    return state;
}

BattleSetupComboDefinition battleCombo(const ComboDef& combo)
{
    BattleSetupComboDefinition result;
    result.id = combo.id;
    result.name = combo.name;
    result.memberRoleIds = combo.memberRoleIds;
    result.isAntiCombo = combo.isAntiCombo;
    result.starSynergyBonus = combo.starSynergyBonus;
    for (const auto& threshold : combo.thresholds)
    {
        result.thresholds.push_back({
            threshold.count,
            threshold.rules,
            sumFightWinGrowth(threshold.managementRules),
        });
    }
    return result;
}

BattleRuntimeUnits initializedUnits(
    const std::vector<TestPiece>& pieces,
    const ComboDef& combo,
    const std::vector<EquipmentDef>& equipment = {},
    const std::vector<EquipmentSynergyDef>& equipmentSynergies = {},
    std::span<const ComboDef> otherCombos = {})
{
    BattleSetup setup;
    setup.comboDefinitions.push_back(battleCombo(combo));
    for (const auto& other : otherCombos) setup.comboDefinitions.push_back(battleCombo(other));
    for (const auto& definition : equipment)
    {
        setup.equipmentDefinitions.push_back({
            definition.itemId,
            definition.equipType,
            countsAsComboNames(definition.managementRules),
            definition.rules,
        });
    }
    for (const auto& synergy : equipmentSynergies)
    {
        setup.equipmentSynergies.push_back({
            synergy.roleIds,
            synergy.equipmentId,
            countsAsComboNames(synergy.managementRules),
            synergy.rules,
        });
    }

    BattleRuntimeState runtime;
    runtime.gridTransform = {36.0, 18};
    for (const auto& piece : pieces)
    {
        auto& unit = setup.units.emplace_back();
        unit.id = piece.instanceId;
        unit.realRoleId = piece.roleId;
        unit.vitals = {100, 100, 0, 0};
        unit.star = piece.star;
        unit.cost = piece.cost;
        unit.weaponId = piece.weaponItemId;
        unit.armorId = piece.armorItemId;
        unit.chessInstanceId = piece.instanceId;
        unit.learnedComboIds = chessLearnedCombos(piece);
    }
    initializeBattle(runtime, setup);
    return std::move(runtime.units);
}

}

TEST_CASE("combo resolution preserves highest-star counting for duplicate roles in both paths",
          "[chess][combo][parity][battle]")
{
    const std::vector<TestPiece> pieces{
        {1, 10, 2, 2},
        {2, 10, 1, 2},
    };
    const auto combo = testCombo(
        7,
        "同門",
        {10},
        2,
        attributeRule(BattleAttribute::Attack, 9),
        false,
        true);
    const auto content = testContent(pieces, combo);
    const auto state = sessionState(pieces);

    const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());
    CHECK(progress.memberRoleIds == std::set<int>{10});
    CHECK(progress.physicalCount == 1);
    CHECK(progress.effectiveCount == 2);
    CHECK(progress.activeThresholdIndex == 0);

    const auto units = initializedUnits(pieces, combo);
    CHECK(units.require(1).stats.attack == 24);
    CHECK(units.require(2).stats.attack == 9);
}

TEST_CASE("anti-combo resolution grants only one highest-star duplicate unit initially",
          "[chess][combo][parity][battle][anti][regression]")
{
    const std::vector<TestPiece> pieces{
        {1, 20, 1, 4},
        {2, 20, 3, 4},
        {3, 10, 2, 2},
    };
    const auto combo = testCombo(
        9,
        "獨行",
        {10, 20},
        1,
        attributeRule(BattleAttribute::MaxHp, 17),
        true);
    const auto content = testContent(pieces, combo);
    const auto state = sessionState(pieces);

    const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());
    CHECK(progress.memberRoleIds == std::set<int>{20});
    CHECK(progress.physicalCount == 1);
    CHECK(progress.effectiveCount == 1);
    REQUIRE(progress.contributions.size() == 1);
    CHECK(progress.contributions.front().unitIds == std::vector<int>{2});

    const auto units = initializedUnits(pieces, combo);
    CHECK_FALSE(units.require(1).comboFacts.hasApplied(9));
    CHECK(units.require(2).comboFacts.hasApplied(9));
    CHECK_FALSE(units.require(3).comboFacts.hasApplied(9));
    CHECK(units.require(1).vitals.maxHp == 100);
    CHECK(units.require(2).vitals.maxHp == 677);
    CHECK(units.require(3).vitals.maxHp == 380);
}

TEST_CASE("equipment combo substitution resolves the same role-restricted members in both paths",
          "[chess][combo][parity][battle][equipment]")
{
    const std::vector<TestPiece> pieces{
        {1, 10, 1, 1},
        {2, 20, 1, 1, 500},
        {3, 30, 1, 1, 500},
    };
    const auto combo = testCombo(
        8,
        "劍客",
        { 10 },
        2,
        attributeRule(BattleAttribute::Defence, 11));
    const std::vector<EquipmentDef> equipment{{500, 1, 0}};
    const std::vector<EquipmentSynergyDef> synergies{
        {{20}, 500, {}, {CountsAsComboRule{"劍客"}}},
    };
    const auto content = testContent(pieces, combo, equipment, synergies);
    const auto state = sessionState(pieces);

    const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());
    CHECK(progress.memberRoleIds == std::set<int>{10, 20});
    CHECK(progress.physicalCount == 2);
    CHECK(progress.effectiveCount == 2);
    CHECK(progress.activeThresholdIndex == 0);
    REQUIRE(progress.contributions.size() == 2);
    const auto equippedContribution = std::ranges::find(
        progress.contributions,
        20,
        &ResolvedChessComboContribution::roleId);
    REQUIRE(equippedContribution != progress.contributions.end());
    CHECK_FALSE(equippedContribution->naturalMember);
    CHECK(equippedContribution->equipmentItemIds == std::vector<int>{500});
    CHECK(equippedContribution->physicalPoints == 1);
    CHECK(equippedContribution->starBonusPoints == 0);

    const auto units = initializedUnits(pieces, combo, equipment, synergies);
    CHECK(units.require(1).stats.defence == 11);
    CHECK(units.require(2).stats.defence == 11);
    CHECK(units.require(3).stats.defence == 0);
}

TEST_CASE("Equipment qualifies its wearer for combo targeting before the first threshold",
          "[chess][combo][equipment][parry]")
{
    const std::vector<TestPiece> pieces{{1, 10, 1, 1}, {2, 20, 1, 1, 500}, {3, 20, 1, 1}};
    const auto combo = testCombo(11, "測試羈絆", {10}, 3, attributeRule(BattleAttribute::Defence, 11));
    EquipmentDef equipment{500, 3, 0};
    equipment.managementRules = {CountsAsComboRule{"測試羈絆"}};
    const auto units = initializedUnits(pieces, combo, {equipment});
    CHECK(units.require(1).comboFacts.isMember(11));
    CHECK(units.require(2).comboFacts.isMember(11));
    CHECK_FALSE(units.require(3).comboFacts.isMember(11));
    CHECK_FALSE(units.require(2).comboFacts.hasApplied(11));
    CHECK(units.require(2).stats.defence == 0);
}

TEST_CASE("equipment combo substitution does not double-count an existing member",
          "[chess][combo][equipment][provenance]")
{
    const std::vector<TestPiece> pieces{{1, 10, 1, 1, 500}};
    const auto combo = testCombo(
        11,
        "真武七截陣",
        { 10 },
        2,
        attributeRule(BattleAttribute::Defence, 11));
    EquipmentDef equipment{500, 3, 0};
    equipment.managementRules = {CountsAsComboRule{"真武七截陣"}};
    const auto content = testContent(pieces, combo, {equipment});
    const auto state = sessionState(pieces);

    const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());

    CHECK(progress.physicalCount == 1);
    CHECK(progress.effectiveCount == 1);
    REQUIRE(progress.contributions.size() == 1);
    CHECK(progress.contributions.front().naturalMember);
    CHECK(progress.contributions.front().equipmentItemIds == std::vector<int>{500});
}

TEST_CASE("equipment membership and star points only use qualifying duplicate instances",
          "[chess][combo][parity][battle][equipment][regression]")
{
    std::vector<EquipmentDef> equipment{{500, 1, 0}};
    std::vector<EquipmentSynergyDef> synergies;
    SECTION("equipment grants membership directly")
    {
        equipment.front().managementRules = {CountsAsComboRule{"測試羈絆"}};
    }
    SECTION("role restricted equipment grants membership")
    {
        synergies.push_back({{20}, 500, {}, {CountsAsComboRule{"測試羈絆"}}});
    }
    for (const int plainStar : {1, 3})
    {
        const std::vector<TestPiece> pieces{
            {1, 10, 1, 1},
            {2, 10, 1, 1},
            {3, 20, 2, 1, 500},
            {4, 20, plainStar, 1},
        };
        const auto combo = testCombo(7, "測試羈絆", {10}, 3,
            attributeRule(BattleAttribute::Defence, 11), false, true);
        const auto content = testContent(pieces, combo, equipment, synergies);
        const auto state = sessionState(pieces);
        const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());
        CHECK(progress.physicalCount == 2);
        CHECK(progress.effectiveCount == 3);
        CHECK(progress.activeThresholdIndex == 0);
        REQUIRE(progress.contributions.size() == 2);
        CHECK(progress.contributions[0].unitIds == std::vector<int>{1, 2});
        CHECK(progress.contributions[0].naturalMember);
        CHECK(progress.contributions[1].unitIds == std::vector<int>{3});
        CHECK(comboHasContributor(progress, 3));
        CHECK_FALSE(comboHasContributor(progress, 4));
        CHECK_FALSE(progress.contributions[1].naturalMember);
        CHECK(progress.contributions[1].countedStar == 2);
        CHECK(progress.contributions[1].starBonusPoints == 1);
        CHECK(progress.contributions[1].equipmentItemIds == std::vector<int>{500});

        const auto units = initializedUnits(pieces, combo, equipment, synergies);
        for (const int id : {1, 2, 3})
            CHECK(units.require(id).comboFacts.hasApplied(7));
        CHECK(units.require(1).stats.defence == 11);
        CHECK(units.require(2).stats.defence == 11);
        CHECK(units.require(3).stats.defence == 21);
        CHECK_FALSE(units.require(4).comboFacts.hasApplied(7));
        CHECK(units.require(4).stats.defence == 10 * (plainStar - 1));
    }
}

TEST_CASE("victory gold requires a surviving qualifying equipment instance",
          "[chess][combo][gold][equipment][regression]")
{
    const std::vector<TestPiece> pieces{
        {1, 10, 1, 1},
        {2, 20, 2, 1, 500},
        {3, 20, 3, 1},
    };
    ComboDef combo;
    combo.id = 7;
    combo.name = "獎勵羈絆";
    combo.memberRoleIds = {10};
    combo.thresholds.push_back({2, "測試門檻", {}, {VictoryGoldRule{2}}});
    EquipmentDef equipment{500, 1, 0};
    equipment.managementRules = {CountsAsComboRule{"獎勵羈絆"}};
    const auto content = testContent(pieces, combo, {equipment});
    const auto state = sessionState(pieces);

    CHECK(calculateChessComboGoldBonus(state, *content, {3}) == 0);
    CHECK(calculateChessComboGoldBonus(state, *content, {2}) == 4);
    CHECK(calculateChessComboGoldBonus(state, *content, {2, 3}) == 4);
    CHECK(calculateChessComboGoldBonus(state, *content, {1, 3}) == 4);
}

TEST_CASE("anti-combo resolution selects the same highest-cost deterministic member in both paths",
          "[chess][combo][parity][battle][anti]")
{
    const std::vector<TestPiece> pieces{
        {1, 10, 1, 2},
        {2, 20, 1, 4},
        {3, 30, 1, 4},
    };
    const auto combo = testCombo(
        9,
        "獨行",
        {10, 20, 30},
        1,
        attributeRule(BattleAttribute::MaxHp, 17),
        true);
    const auto content = testContent(pieces, combo);
    const auto state = sessionState(pieces);

    const auto progress = evaluateChessComboProgress(state, *content, content->combos().front());
    CHECK(progress.memberRoleIds == std::set<int>{20});
    CHECK(progress.physicalCount == 1);
    CHECK(progress.effectiveCount == 1);
    CHECK(progress.activeThresholdIndex == 0);

    const auto units = initializedUnits(pieces, combo);
    CHECK(units.require(1).vitals.maxHp == 100);
    CHECK(units.require(2).vitals.maxHp == 117);
    CHECK(units.require(3).vitals.maxHp == 100);
}

TEST_CASE("one surviving member earns victory gold at the highest deployed member's star",
          "[chess][combo][gold][progression]")
{
    const std::vector<TestPiece> pieces{
        {1, 10, 1, 1},
        {2, 20, 2, 1},
        {3, 30, 3, 1},
        {4, 40, 1, 1},
        {5, 50, 3, 1},
    };
    ComboDef combo;
    combo.id = 10;
    combo.name = "獎勵羈絆";
    combo.memberRoleIds = {10, 20, 30, 40};
    combo.thresholds.push_back({2, "測試門檻", {}, {VictoryGoldRule{1}}});
    combo.thresholds.push_back({4, "高階獎勵", {}, {VictoryGoldRule{2}}});
    const auto content = testContent(pieces, combo);
    auto state = sessionState(pieces);

    const ChessComboGoldBonus expectedBonus{6, 10};
    CHECK(resolveChessComboGoldBonus(state, *content, {1, 2, 5}) == expectedBonus);
    CHECK(calculateChessComboGoldBonus(state, *content, {1, 5}) == 6);
    CHECK(calculateChessComboGoldBonus(state, *content, {5}) == 0);
    state.roster.at(3).deployed = false;
    CHECK(calculateChessComboGoldBonus(state, *content, {1, 5}) == 2);
}

TEST_CASE("Disguise borrows each equipped exclusive once and counts the wearer in the granted combo",
          "[chess][combo][parity][battle][synergy]")
{
    const std::vector<TestPiece> pieces{{1, 10, 1, 1, 500, 501}, {2, 20, 1, 1, 500}, {3, 30, 1, 1, 500},
        {4, 40, 1, 1}, {5, 10, 1, 1}};
    const auto combo = testCombo(7, "千面", {10, 20}, 2,
        EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::Disguise, 2}}});
    const std::vector<EquipmentDef> items{{500, 1, 0}, {501, 1, 1}};
    const std::vector<EquipmentSynergyDef> bonuses{
        {{20, 40}, 500, {attributeRule(BattleAttribute::Defence, 11)}, {CountsAsComboRule{"劍客"}}},
        {{50}, 501, {attributeRule(BattleAttribute::Attack, 19)}},
        {{50}, 501, {}, {CountsAsComboRule{"反叛者"}}},
    };
    ChessGameContentData data;
    for (const auto& piece : pieces) data.roles.emplace(piece.roleId, testRole(piece.roleId, 1));
    data.combos = {
        testCombo(9, "劍客", {20}, 2, attributeRule(BattleAttribute::Speed, 5)),
        combo,
        testCombo(11, "反叛者", {40}, 2, attributeRule(BattleAttribute::Attack, 3)),
    };
    data.equipment = items;
    data.equipmentSynergies = bonuses;
    const auto units = initializedUnits(pieces, data.combos.front(), items, bonuses, std::span(data.combos).subspan(1));
    const ChessGameContent content{std::move(data), "disguise-parity"};
    auto state = sessionState(pieces);
    const auto preview = evaluateChessComboProgresses(state, content);
    CHECK(preview[0].physicalCount == 2);
    CHECK(preview[0].memberRoleIds == std::set<int>{10, 20});
    CHECK(preview[2].memberRoleIds == std::set<int>{10, 40});
    CHECK(evaluateChessComboProgress(state, content, content.combos()[0]).contributions == preview[0].contributions);
    for (const auto& unit : units.all())
    {
        CHECK(unit.comboFacts.hasApplied(9) == comboHasContributor(preview[0], unit.id));
        CHECK(unit.comboFacts.hasApplied(11) == comboHasContributor(preview[2], unit.id));
    }
    CHECK(units.require(1).stats.attack == 22);
    CHECK(units.require(1).stats.defence == 11);
    CHECK(units.require(1).stats.speed == 5);
    CHECK(units.require(2).stats.defence == 11);
    CHECK(units.require(3).stats.defence == 0);
    CHECK_FALSE(units.require(5).comboFacts.hasApplied(9));

    state.roster.at(2).deployed = false;
    const auto inactive = evaluateChessComboProgresses(state, content);
    CHECK_FALSE(inactive[1].active);
    CHECK(inactive[0].physicalCount == 0);
    CHECK(inactive[2].physicalCount == 1);
    CHECK_FALSE(evaluateChessComboProgress(state, content, content.combos()[2]).active);

    const std::array roster{ChessComboResolverUnit{10, 1, 1, 500, 501, 1}};
    const auto boosted = resolveChessRosterCombos(content, roster, {.selectedComboId = 7, .selectedComboBonus = 1});
    CHECK(boosted[1].activeThresholdIndex == 0);
    CHECK(boosted[0].physicalMemberCount == 1);
    CHECK(boosted[0].activeThresholdIndex == -1);
    CHECK(boosted[2].physicalMemberCount == 1);
}

TEST_CASE("Shared swords require distinct contributors and share only weapon combat effects",
          "[chess][battle][combo][yue-sword]")
{
    const auto combo = testCombo(7, "雙劍", {10, 20}, 2,
        EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::ShareWeapons, 2, 500}}});
    std::vector<TestPiece> pieces{{1, 10, 1, 1, 500, 502}, {2, 20, 1, 1, 501}, {3, 30, 1, 1, 500}};
    const std::vector<EquipmentDef> items{
        {500, 1, 0, {attributeRule(BattleAttribute::Attack, 7)}},
        {501, 1, 0, {attributeRule(BattleAttribute::Speed, -3)}, {CountsAsComboRule{"同盟"}}},
        {502, 1, 1, {attributeRule(BattleAttribute::Defence, 17)}},
    };
    std::vector<EquipmentSynergyDef> bonuses{
        {{10}, 500, {attributeRule(BattleAttribute::Attack, 11)}},
        {{20}, 500, {attributeRule(BattleAttribute::Attack, 13)}},
        {{30}, 500, {attributeRule(BattleAttribute::Attack, 100)}},
        {{10, 20}, 501, {attributeRule(BattleAttribute::Speed, 9)}},
        {{20}, 502, {attributeRule(BattleAttribute::Defence, 50)}},
    };
    for (std::size_t i = 0; i < bonuses.size(); ++i)
        bonuses[i].rules.front().id = EffectRuleId{i + 1};
    bool active = true;
    SECTION("either partner may carry the sword") { std::swap(pieces[0].weaponItemId, pieces[1].weaponItemId); }
    SECTION("both weapons are shared") {}
    SECTION("a second copy does not double the bonuses") { pieces[1].weaponItemId = 500; }
    SECTION("a partner may be unarmed") { pieces[1].weaponItemId = -1; }
    SECTION("a bystander's sword is insufficient") { pieces[0].weaponItemId = -1; active = false; }
    SECTION("extra points and duplicate copies cannot replace a second role")
    {
        const auto content = testContent(pieces, combo, items, bonuses);
        const std::array roster{ChessComboResolverUnit{10, 1, 1, 500, -1, 1},
            ChessComboResolverUnit{10, 1, 1, 501, -1, 3}};
        const auto boosted = resolveChessRosterCombos(*content, roster, {.selectedComboId = 7, .selectedComboBonus = 1});
        CHECK(boosted.front().activeThresholdIndex == -1);
        return;
    }
    SECTION("an equipment contribution qualifies only the wearer")
    {
        auto gear = items;
        gear.back().managementRules.push_back(CountsAsComboRule{"雙劍"});
        const std::vector<TestPiece> lineup{{1, 10, 1, 1, 500}, {2, 30, 1, 1, 501, 502}, {3, 30, 1, 1}};
        const auto units = initializedUnits(lineup, combo, gear, bonuses);
        CHECK(units.require(1).stats.attack == 118);
        CHECK(units.require(2).stats.attack == 118);
        CHECK(units.require(3).stats.attack == 0);
        return;
    }
    SECTION("a duplicate role contributes only one weapon regardless of deployment order")
    {
        const auto content = testContent(pieces, combo, items, bonuses);
        std::array roster{ChessComboResolverUnit{10, 1, 1, 500, -1, 1},
            ChessComboResolverUnit{20, 2, 1, 501, -1, 2}, ChessComboResolverUnit{20, 1, 1, 500, -1, 3}};
        const auto sharedWithFirst = [&] {
            const auto resolved = resolveChessRosterCombos(*content, roster, {});
            const auto& shares = resolved.front().weaponShares;
            const auto first = std::ranges::find(shares, 1, &ChessWeaponShare::unitId);
            REQUIRE(first != shares.end());
            return first->additionalWeapons;
        };
        CHECK(sharedWithFirst() == std::vector{501});
        std::ranges::reverse(roster);
        CHECK(sharedWithFirst() == std::vector{501});
        roster.back().weaponItemId = 501;
        CHECK(sharedWithFirst() == std::vector{500});
        return;
    }

    const auto content = testContent(pieces, combo, items, bonuses);
    auto state = sessionState(pieces);
    const auto preview = evaluateChessComboProgresses(state, *content);
    CHECK(preview.front().active == active);
    const std::array others{testCombo(9, "同盟", {30}, 2, attributeRule(BattleAttribute::Defence, 2))};
    const auto units = initializedUnits(pieces, combo, items, bonuses, others);
    for (int id : {1, 2})
    {
        const auto& unit = units.require(id);
        CHECK(unit.comboFacts.hasApplied(7) == active);
        CHECK(unit.stats.attack == (active ? 31 : 0));
        const bool secondWeapon = unit.weaponId == 501 || (active && pieces[2 - id].weaponItemId == 501);
        CHECK(unit.stats.speed == (secondWeapon ? 6 : 0));
        CHECK(unit.stats.defence == ((id == 1 ? 17 : 0) + (unit.weaponId == 501 ? 2 : 0)));
    }
    CHECK(units.require(3).stats.attack == 107);
    state.roster.at(2).deployed = false;
    CHECK_FALSE(evaluateChessComboProgresses(state, *content).front().active);
}

TEST_CASE("Weapon sharing includes inherited members and keeps disguise personal",
          "[chess][combo][parity][battle][yue-sword]")
{
    const auto sharing = testCombo(70, "傳劍", {12, 13}, 2,
        EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::ShareWeapons, 2, 510}}});
    const auto disguise = testCombo(71, "借用", {14, 15}, 2,
        EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::Disguise, 2}}});
    const ChessProtagonist student{.normal = {12, 1, 70}, .ultimate = {14, 2, 71}};
    std::vector<TestPiece> pieces{{1, 12, 1, 1, 510}, {2, 91, 3, 1, 511, -1, student}};
    const std::vector<EquipmentDef> items{
        {510, 1, 0, {attributeRule(BattleAttribute::Attack, 1)}},
        {511, 1, 0, {attributeRule(BattleAttribute::Attack, 2)}},
        {512, 1, 0, {attributeRule(BattleAttribute::Attack, 4)}},
    };
    std::vector<EquipmentSynergyDef> bonuses{
        {{12}, 510, {attributeRule(BattleAttribute::Speed, 10)}},
        {{13}, 510, {attributeRule(BattleAttribute::Speed, 20)}},
        {{99}, 510, {attributeRule(BattleAttribute::Speed, 40)}},
        {{12, 13}, 511, {attributeRule(BattleAttribute::Speed, 1)}},
    };
    for (std::size_t i = 0; i < bonuses.size(); ++i)
        bonuses[i].rules.front().id = EffectRuleId{i + 1};

    SECTION("the teacher carries the sword") {}
    SECTION("the student carries the sword alongside the other original member")
    {
        pieces[0].roleId = 13;
        std::swap(pieces[0].weaponItemId, pieces[1].weaponItemId);
    }
    SECTION("disguise borrows even an absent owner's exclusive on a shared sword")
    {
        pieces.push_back({4, 14, 1, 1});
    }
    SECTION("three members share three weapons with the student as sole sword carrier")
    {
        std::swap(pieces[0].weaponItemId, pieces[1].weaponItemId);
        pieces.push_back({3, 13, 1, 1, 512});
    }
    SECTION("three members share identical weapons and multi-owner bonuses only once")
    {
        pieces.push_back({3, 13, 1, 1, 511});
    }

    ChessGameContentData data;
    for (const auto& piece : pieces) data.roles.emplace(piece.roleId, testRole(piece.roleId, 1));
    data.combos = {sharing, disguise};
    data.equipment = items;
    data.equipmentSynergies = bonuses;
    const ChessGameContent content{std::move(data), "student-sharing"};
    auto state = sessionState(pieces);
    const auto preview = evaluateChessComboProgresses(state, content);
    const auto units = initializedUnits(pieces, sharing, items, bonuses, std::array{disguise});
    const auto baseline = initializedUnits(pieces, sharing);
    const bool third = state.roster.contains(3);
    const bool masked = state.roster.contains(4);
    REQUIRE(preview[0].active);
    CHECK(preview[0].weaponShares.size() == (third ? 3 : 2));
    CHECK(preview[1].active == masked);
    const int attack = third && pieces.back().weaponItemId == 512 ? 7 : 3;
    const int speed = third ? 31 : pieces.front().roleId == 12 ? 11 : 21;
    for (const auto& piece : pieces)
    {
        const auto& unit = units.require(piece.instanceId);
        if (piece.instanceId == 4)
        {
            CHECK(unit.stats.attack == 0);
            CHECK(unit.stats.speed == 0);
            continue;
        }
        CHECK(unit.comboFacts.hasApplied(70));
        CHECK(unit.stats.attack - baseline.require(piece.instanceId).stats.attack == attack);
        const bool borrow = masked && piece.instanceId == 2;
        CHECK(unit.stats.speed == (borrow ? 71 : speed));
        ChessAbilityLoadout loadout{.equipmentItemIds = {piece.weaponItemId, -1}};
        for (std::size_t i = 0; i < preview.size(); ++i)
            if (preview[i].active && comboHasContributor(preview[i], piece.instanceId))
                loadout.addCombo(content.combos()[i].thresholds.front().rules, preview[i].weaponShares, piece.instanceId);
        CHECK(loadout.combatEquipment().size() == (attack == 7 ? 4 : 3));
        CHECK(loadout.appliesExclusive(bonuses[2].roleIds, 510, piece.roleId) == borrow);
    }
    state.roster.at(2).star = 1;
    CHECK(evaluateChessComboProgresses(state, content).front().active == (third && pieces[0].weaponItemId == 510));
}

TEST_CASE("Preparation and combat resolve direct protection through active groups only",
          "[chess][battle][synergy]")
{
    const std::vector<TestPiece> pieces{{1, 10}, {2, 20}, {3, 30}, {4, 40}, {5, 50, 1, 1, 500}};
    ChessGameContentData data;
    for (const auto& piece : pieces) data.roles.emplace(piece.roleId, testRole(piece.roleId, 1));
    data.combos = {
        testCombo(40, "首徒", {10,20}, 2, EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::Protector, 2}}}),
        testCombo(41, "同門", {10,30}, 2, attributeRule(BattleAttribute::Attack, 1)),
        testCombo(42, "同盟", {30,40}, 2, attributeRule(BattleAttribute::Attack, 1)),
        testCombo(43, "奇門", {20,40}, 3, attributeRule(BattleAttribute::Attack, 1)),
    };
    data.equipment = {{500, 1, 0, {}, {CountsAsComboRule{"同門"}}}};
    const auto units = initializedUnits(pieces, data.combos.front(), data.equipment, {},
        std::span(data.combos).subspan(1));
    const ChessGameContent content{std::move(data), "protector-parity"};
    const auto preview = evaluateChessComboProgresses(sessionState(pieces), content);
    REQUIRE(preview.front().protectedUnitIds == std::set<int>{1,2,3,5});
    for (const auto& unit : units.all())
        CHECK(unit.synergy.protectorTier == (preview.front().protectedUnitIds.contains(unit.id) ? 2 : 0));
}
