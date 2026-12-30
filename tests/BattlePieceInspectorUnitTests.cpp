#include "BattleRuntimeStateTestHelpers.h"
#include "BattlePieceInspector.h"
#include "ChessBattleTerms.h"
#include "battle/BattleCastSystem.h"
#include "battle/BattleCoreActions.h"
#include "battle/BattleRuntimeRules.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace KysChess;
using namespace KysChess::Battle;

TEST_CASE("Compact badges retain inspector quantities and protection budgets", "[battle_inspector][swarm]")
{
    BattleRuntimeUnitRecord actor;
    actor.shield = 23;
    actor.invincible = 12;
    actor.status.controlShield = 7;
    actor.status.statusShield = 9;
    Test::seedStatusClock(actor.status, BattleStatusKind::Stun, 17, 21, 0);
    std::vector<BattlePieceBadge> badges;
    forEachBattleBadge(actor, [&](auto badge) { badges.push_back(badge); });
    REQUIRE(badges.size() == 5);
    CHECK(badges[0].amount == 23);
    CHECK(badges[1].remainingFrames == 12);
    CHECK(badges[2].durationBudgetFrames == 9);
    CHECK(badges[3].durationBudgetFrames == 7);
    CHECK(badges[4].icon == BattleEffectIcon::Stun);
    CHECK(badges[4].negative);
    CHECK(badges[4].amount == 0);
    CHECK(badges[4].remainingFrames == 17);
}

TEST_CASE("Battle piece inspector reads live effects and keeps unit identity distinct", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord first;
    first.id = 3;
    first.name = "同名棋子";
    first.shield = 200;
    KysChess::Battle::Test::seedStatusClock(first.status, BattleStatusKind::Stun, 18, 30, 3);
    runtime.units.append(std::move(first));
    BattleRuntimeUnitRecord clone;
    clone.id = 9;
    clone.cloneSourceUnitId = 3;
    clone.name = "同名棋子";
    runtime.units.append(std::move(clone));

    auto rows = battlePieceEffectRows(runtime, 3);
    REQUIRE(rows.size() == 2);
    CHECK(rows[1].name == "護盾");
    CHECK(rows[1].value == "200");
    CHECK(rows[1].icon == BattleEffectIcon::Shield);
    CHECK_FALSE(rows[1].negative);
    CHECK(rows[0].negative);
    CHECK(rows[0].lifetime == BattleEffectLifetime::Timed);
    CHECK(rows[1].lifetime == BattleEffectLifetime::Consumable);
    CHECK(rows[0].name == "眩暈");
    CHECK(rows[0].icon == BattleEffectIcon::Stun);
    CHECK(rows[0].remainingFrames == 18);
    CHECK(rows[0].source == "同名棋子");
    CHECK(battleInspectorMetadata(rows[0]).text == "來源 同名棋子 · 剩 0.3秒");
    CHECK(battleInspectorValue(rows[1]).text == "200");
    CHECK(battlePieceEffectRows(runtime, 9).empty());

    runtime.units.require(3).status.clear(BattleStatusKind::Stun);
    runtime.units.require(3).shield = 0;
    runtime.units.require(3).alive = false;
    CHECK(battlePieceEffectRows(runtime, 3).empty());
}

TEST_CASE("Nine Yin shows the live volume, a single training total and the lockout on its victim",
    "[battle_inspector][synergy]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord member;
    member.id = 0;
    member.synergy = {.yinTier = 2, .yinComboId = 905, .combinedUntil = 60};
    runtime.units.append(std::move(member));
    for (auto attribute : {BattleAttribute::Attack, BattleAttribute::Defence, BattleAttribute::Speed})
    {
        auto& modifier = runtime.effectCommands.attributeModifiers.emplace_back();
        modifier.targetUnitId = 0;
        modifier.binding = {.kind = EffectSourceKind::Combo, .sourceId = 905, .ownerUnitId = 0};
        modifier.attribute = attribute;
        modifier.operation = AttributeOperation::PercentAdd;
        modifier.amount = 2;
        modifier.stackCount = 4;
    }
    auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "雙卷合璧");
    CHECK(rows[0].remainingFrames == 60);
    CHECK(rows[1].name == "易筋鍛骨");
    CHECK(rows[1].value.contains("+8%"));
    runtime.movement.frame = 60;
    rows = battlePieceEffectRows(runtime, 0);
    CHECK(rows.at(0).name.starts_with("上卷"));
    CHECK(rows.at(0).remainingFrames == 60);
    runtime.movement.frame = 120;
    rows = battlePieceEffectRows(runtime, 0);
    CHECK(rows.at(0).name.starts_with("下卷"));
    CHECK(rows.at(0).remainingFrames == 120);
    BattleRuntimeUnitRecord victim;
    victim.id = 1;
    victim.synergy.soulShiftReadyFrame = 150;
    runtime.units.append(std::move(victim));
    CHECK(battlePieceEffectRows(runtime, 1).at(0).remainingFrames == 30);
    runtime.movement.frame = 150;
    CHECK(battlePieceEffectRows(runtime, 1).empty());
}

TEST_CASE("Battle piece inspector shows the remaining fortune window", "[battle_inspector][escape]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord member;
    member.id = 0;
    member.synergy.fortuneUntil = 48;
    runtime.units.append(std::move(member));
    runtime.movement.frame = 20;
    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 1);
    CHECK(rows.front().name == "因禍得福");
    CHECK(rows.front().remainingFrames == 28);
    runtime.movement.frame = 48;
    CHECK(battlePieceEffectRows(runtime, 0).empty());
}

TEST_CASE("Battle piece inspector shows the last partner on each marked target", "[battle_inspector][feud]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord member;
    member.id = 0;
    member.name = "刀客";
    member.synergy.feudTier = 4;
    runtime.units.append(std::move(member));
    BattleRuntimeUnitRecord enemy;
    enemy.id = 1;
    enemy.team = 1;
    enemy.synergy.lastFeudAttackerId = 0;
    runtime.units.append(std::move(enemy));
    const auto members = battlePieceEffectRows(runtime, 0);
    REQUIRE(members.size() == 1);
    CHECK(members.front().value == "同仇敵愾");
    const auto targets = battlePieceEffectRows(runtime, 1);
    REQUIRE(targets.size() == 1);
    CHECK(targets.front().name == "飛狐印記");
    CHECK(targets.front().value.contains("刀客"));
    CHECK(targets.front().negative);
}

TEST_CASE("Battle piece inspector distinguishes permanent chill immunity from timed healing block", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.synergy.chillImmune = true;
    Test::seedStatusClock(record.status, BattleStatusKind::HealingBlocked, 100);
    runtime.units.append(std::move(record));
    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "禁療");
    CHECK(rows[0].value == "無法回復生命");
    CHECK(rows[0].remainingFrames == 100);
    CHECK(rows[1].name == "寒氣免疫");
    CHECK(rows[1].lifetime == BattleEffectLifetime::Ongoing);
}

TEST_CASE("Battle piece inspector explains both parts of a timed debuff", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    for (auto status : {BattleStatusKind::ColdPoison, BattleStatusKind::WitheredBone})
        record.status.statuses.push_back({.kind = status, .remainingFrames = 30, .maximumFrames = 30});
    runtime.units.append(std::move(record));
    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "無法回復生命");
    CHECK(rows[0].value == "輕功降低25%");
    CHECK(rows[1].name == "受到的傷害+25%");
    CHECK(rows[1].value == "生命回復量-75%");
}

TEST_CASE("Battle piece inspector excludes expired modifiers and describes operations faithfully", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.name = "測試棋子";
    runtime.units.append(std::move(record));
    runtime.movement.frame = 100;
    BattleAttributeModifierInstance modifier;
    modifier.targetUnitId = 0;
    modifier.attribute = BattleAttribute::Attack;
    modifier.operation = AttributeOperation::PercentAdd;
    modifier.amount = -20;
    modifier.negative = true;
    modifier.expiresFrameExclusive = 112;
    modifier.stackCount = 2;
    runtime.effectCommands.attributeModifiers.push_back(modifier);
    modifier.expiresFrameExclusive = 100;
    runtime.effectCommands.attributeModifiers.push_back(modifier);
    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 1);
    CHECK(rows.front().negative);
    CHECK(rows.front().name == "攻擊");
    CHECK(rows.front().value == "-20%");
    CHECK(rows.front().quantity == "2層");
    CHECK(rows.front().remainingFrames == 12);
    CHECK(rows.front().icon == BattleEffectIcon::Attack);
    CHECK(battleInspectorAttributeAmount(BattleAttribute::Attack, AttributeOperation::Multiply, 80) == "×80%");
    CHECK(battleInspectorAttributeAmount(BattleAttribute::Attack, AttributeOperation::Override, 20) == "設為 20");
    CHECK(battleInspectorAttributeAmount(BattleAttribute::CriticalChance, AttributeOperation::FlatAdd, 35) == "+35 個百分點");
}

TEST_CASE("Battle inspector prioritizes temporary effects over ongoing bonuses and consumable protection", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.invincible = 24;
    record.shield = 80;
    KysChess::Battle::Test::seedStatusClock(record.status, BattleStatusKind::Stun, 18, 30);
    runtime.units.append(std::move(record));
    runtime.movement.frame = 100;

    BattleAttributeModifierInstance modifier;
    modifier.targetUnitId = 0;
    modifier.attribute = BattleAttribute::Attack;
    modifier.operation = AttributeOperation::FlatAdd;
    modifier.amount = 10;
    modifier.stackCount = 1;
    runtime.effectCommands.attributeModifiers.push_back(modifier);
    modifier.attribute = BattleAttribute::Defence;
    modifier.amount = 20;
    modifier.expiresFrameExclusive = 112;
    runtime.effectCommands.attributeModifiers.push_back(modifier);

    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 5);
    // 同類效果維持穩定順序；限時減益也必須排在常駐增益之前。
    CHECK(rows[0].name == "無敵");
    CHECK(rows[1].name == "防禦");
    CHECK(rows[2].name == "眩暈");
    for (int i = 0; i < 3; ++i) CHECK(rows[i].lifetime == BattleEffectLifetime::Timed);
    CHECK(rows[1].remainingFrames == 12);
    CHECK(rows[2].negative);
    CHECK(rows[3].name == "護盾");
    CHECK(rows[3].lifetime == BattleEffectLifetime::Consumable);
    CHECK(rows[4].name == "攻擊");
    CHECK(rows[4].lifetime == BattleEffectLifetime::Ongoing);
    CHECK_FALSE(rows[4].remainingFrames);

    runtime.movement.frame = 112;
    runtime.units.require(0).invincible = 0;
    runtime.units.require(0).status.clear(BattleStatusKind::Stun);
    const auto expired = battlePieceEffectRows(runtime, 0);
    REQUIRE(expired.size() == 2);
    CHECK(expired[0].lifetime == BattleEffectLifetime::Consumable);
    CHECK(expired[1].lifetime == BattleEffectLifetime::Ongoing);
}

TEST_CASE("Battle inspector distinguishes timed charges from durationless charges and ongoing layers", "[battle_inspector]")
{
    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.status.statuses.push_back({.kind = BattleStatusKind::BattleSpirit, .stacks = 3});
    record.status.statuses.push_back({.kind = BattleStatusKind::Blinded, .stacks = 2});
    record.status.statuses.push_back({.kind = BattleStatusKind::NextAttackMiss,
        .remainingFrames = 30, .maximumFrames = 30, .stacks = 1});
    runtime.units.append(std::move(record));
    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].lifetime == BattleEffectLifetime::Timed);
    CHECK(rows[0].quantity == "1次");
    CHECK(rows[1].lifetime == BattleEffectLifetime::Consumable);
    CHECK(rows[1].negative);
    CHECK(rows[1].quantity == "2次");
    CHECK(rows[2].lifetime == BattleEffectLifetime::Ongoing);
    CHECK(rows[2].quantity == "3層");
}

TEST_CASE("BattleTerms formats battle seconds cleanly and inspector displays status/control shields in seconds",
          "[battle_inspector][seconds]")
{
    CHECK(BattleTerms::formatBattleSeconds(0) == "0秒");
    CHECK(BattleTerms::formatBattleSeconds(12) == "0.2秒");
    CHECK(BattleTerms::formatBattleSeconds(45) == "0.75秒");
    CHECK(BattleTerms::formatBattleSeconds(50) == "0.83秒");
    CHECK(BattleTerms::formatBattleSeconds(100) == "1.67秒");
    CHECK(BattleTerms::formatBattleSeconds(120) == "2秒");

    BattleRuntimeState runtime;
    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.status.statusShield = 100;
    record.status.controlShield = 120;
    runtime.units.append(std::move(record));

    const auto rows = battlePieceEffectRows(runtime, 0);
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].name == "狀態護盾");
    CHECK(rows[0].lifetime == BattleEffectLifetime::Consumable);
    CHECK(rows[0].durationBudgetFrames == 100);
    const auto value = battleInspectorValue(rows[0]);
    CHECK(value.text == "剩餘可抵銷 1.67秒");
    REQUIRE(value.terms.size() == 1);
    CHECK(std::holds_alternative<ChessDurationLink>(value.terms[0].topic));
    CHECK(battleInspectorMetadata(rows[0]).text.empty());
    CHECK(rows[1].name == "控制護盾");
    CHECK(rows[1].lifetime == BattleEffectLifetime::Consumable);
    CHECK(rows[1].durationBudgetFrames == 120);
}

TEST_CASE("Battle inspector attack speed uses resolved pending operation and idle delivery conversion",
          "[battle_inspector][b7][attack_speed]")
{
    BattleRuntimeState runtime;
    const auto rules = makeHadesBattleRuntimeRules(50.0, 64, {});
    runtime.gridTransform.tileWidth = 50.0;
    runtime.gridTransform.coordCount = 64;
    runtime.castConfig = rules.castConfig;
    runtime.castGeometry = rules.castGeometry;
    runtime.movement.config = rules.movementConfig;

    BattleRuntimeUnitRecord record;
    record.id = 0;
    record.alive = true;
    record.vitals.mp = 0;
    record.vitals.maxMp = 100;
    record.stats.speed = 50;
    record.actPropertiesByMagicType[1] = 100;
    record.actPropertiesByMagicType[2] = 200;

    BattleActionPlanSeed plan;
    plan.normalSkill.id = 10;
    plan.normalSkill.magicType = 1;
    plan.normalSkill.form = BattleAttackForm::Ranged;
    plan.normalSkill.travelUnits = 288;
    plan.ultimateSkill.id = 20;
    plan.ultimateSkill.magicType = 2;
    plan.ultimateSkill.form = BattleAttackForm::Ranged;
    plan.ultimateSkill.travelUnits = 288;
    record.actionPlan = plan;
    runtime.units.append(std::move(record));

    // Baseline idle normal ranged skill: speed=50, prof(fist)=100.
    const double expectedRangedNormal = battleEffectiveAttackSpeed(
        runtime.castConfig, BattleOperationType::RangedProjectile, 50, 100, 0);
    CHECK(CoreDetail::battleRuntimeUnitAttackSpeed(runtime, 0) == Catch::Approx(expectedRangedNormal));

    // Add 空手套-style CastPlanned melee conversion for normal attacks: idle inspector switches to melee cadence.
    runtime.effectRules.append(
        EffectSourceBinding{ .kind = EffectSourceKind::Equipment, .sourceId = 244, .ownerUnitId = 0, .sourceTeam = 0 },
        EffectRule{
            .id = EffectRuleId{ 1 },
            .event = EffectEvent::CastPlanned,
            .conditions = { IsUltimateCondition{ .expected = false } },
            .actions = { CastDeliveryAction{ .rangeMode = CastRangeMode::Melee } },
        });
    const double expectedMeleeNormal = battleEffectiveAttackSpeed(
        runtime.castConfig, BattleOperationType::Melee, 50, 100, 0);
    CHECK(expectedMeleeNormal != Catch::Approx(expectedRangedNormal));
    CHECK(CoreDetail::battleRuntimeUnitAttackSpeed(runtime, 0) == Catch::Approx(expectedMeleeNormal));

    // Full MP while idle selects ultimate skill (unconverted ranged, sword prof=200).
    runtime.units.require(0).vitals.mp = 100;
    const double expectedRangedUltimate = battleEffectiveAttackSpeed(
        runtime.castConfig, BattleOperationType::RangedProjectile, 50, 200, 0);
    CHECK(CoreDetail::battleRuntimeUnitAttackSpeed(runtime, 0) == Catch::Approx(expectedRangedUltimate));

    // Active pending Dash cast reports Dash cadence rather than ordinary skill cadence.
    BattlePendingCastAction pendingDash;
    runtime.units.require(0).animation.operation = BattleOperationType::Dash;
    pendingDash.skillPlan.magicType = 1;
    pendingDash.skillPlan.form = BattleAttackForm::Melee;
    pendingDash.effectCast.provenance = {
        .rootCastId = BattleCastId{ 1 },
        .castId = BattleCastId{ 1 },
        .sourceUnitId = 0,
        .ultimate = false,
        .origin = CastOriginKind::Normal,
    };
    runtime.units.require(0).setPendingCast(pendingDash);
    const double expectedDash = battleEffectiveAttackSpeed(
        runtime.castConfig, BattleOperationType::Dash, 50, 100, 0);
    CHECK(CoreDetail::battleRuntimeUnitAttackSpeed(runtime, 0) == Catch::Approx(expectedDash));
}
