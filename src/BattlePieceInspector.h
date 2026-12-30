#ifndef KYS_SRC_BATTLE_PIECE_INSPECTOR_H
#define KYS_SRC_BATTLE_PIECE_INSPECTOR_H

#include "ChessBattleEffectSemantics.h"
#include "ChessBattleTerms.h"
#include "ChessGlossary.h"
#include "ChessSynergyRules.h"
#include "battle/BattleRuntimeEffects.h"
#include "battle/BattleRuntimeSession.h"

#include <algorithm>
#include <format>

namespace KysChess
{
// Matches fixed icon indices in the chess-status icon pack.
enum class BattleEffectIcon
{
    Poison,
    Bleed,
    Stun,
    MpBlocked,
    ColdPoison,
    WitheredBone,
    SevenStarMark,
    NeutralizeForce,
    Blinded,
    NextAttackMiss,
    DamageBlock,
    SingleHitCap,
    BattleSpirit,
    TrueQi,
    PoisonExplosion,
    Shadowless,
    SwordGuard,
    Critical,
    Berserk,
    Shield,
    Health,
    Attack,
    Defence,
    Speed,
};

// Display priority: timed effects, consumable shields/charges, persistent modifiers.
enum class BattleEffectLifetime
{
    Timed,
    Consumable,
    Ongoing
};

struct BattlePieceEffectRow
{
    std::string name;
    std::string value;
    std::string quantity;
    std::optional<int> remainingFrames;
    std::optional<int> durationBudgetFrames;
    std::string source;
    std::string detail;
    BattleEffectIcon icon{ };
    bool negative{ };
    BattleEffectLifetime lifetime{ };
};

inline const char* battleInspectorLifetimeLabel(BattleEffectLifetime lifetime)
{
    switch (lifetime)
    {
    case BattleEffectLifetime::Timed: return "限時";
    case BattleEffectLifetime::Consumable: return "可消耗";
    case BattleEffectLifetime::Ongoing: return "常駐";
    }
    std::unreachable();
}

inline ChessAnnotatedText battleInspectorValue(const BattlePieceEffectRow& effect)
{
    ChessAnnotatedText value{.text = effect.value};
    if (effect.durationBudgetFrames)
    {
        value.text = "剩餘可抵銷 ";
        appendChessDuration(value, *effect.durationBudgetFrames);
    }
    if (!effect.quantity.empty()) value.text += (value.text.empty() ? "" : " · ") + effect.quantity;
    annotateChessGlossaryTerms(value);
    return value;
}

inline ChessAnnotatedText battleInspectorMetadata(const BattlePieceEffectRow& effect)
{
    ChessAnnotatedText metadata{.text = effect.source.empty() ? "" : "來源 " + effect.source};
    if (effect.remainingFrames)
    {
        metadata.text += metadata.text.empty() ? "剩 " : " · 剩 ";
        appendChessDuration(metadata, *effect.remainingFrames);
    }
    return metadata;
}

inline BattleEffectIcon battleInspectorStatusIcon(BattleStatusKind status)
{
    switch (status)
    {
    case BattleStatusKind::Poison: return BattleEffectIcon::Poison;
    case BattleStatusKind::Bleed: return BattleEffectIcon::Bleed;
    case BattleStatusKind::Ice: return BattleEffectIcon::ColdPoison;
    case BattleStatusKind::InternalInjury: return BattleEffectIcon::Bleed;
    case BattleStatusKind::LifeDeathSeal:
    case BattleStatusKind::Stun: return BattleEffectIcon::Stun;
    case BattleStatusKind::MpBlocked: return BattleEffectIcon::MpBlocked;
    case BattleStatusKind::HealingBlocked:
    case BattleStatusKind::ColdPoison: return BattleEffectIcon::ColdPoison;
    case BattleStatusKind::WitheredBone: return BattleEffectIcon::WitheredBone;
    case BattleStatusKind::SevenStarMark: return BattleEffectIcon::SevenStarMark;
    case BattleStatusKind::NeutralizeForce: return BattleEffectIcon::NeutralizeForce;
    case BattleStatusKind::Blinded: return BattleEffectIcon::Blinded;
    case BattleStatusKind::NextAttackMiss: return BattleEffectIcon::NextAttackMiss;
    case BattleStatusKind::DamageBlockLayer: return BattleEffectIcon::DamageBlock;
    case BattleStatusKind::SingleHitCapLayer: return BattleEffectIcon::SingleHitCap;
    case BattleStatusKind::BattleSpirit: return BattleEffectIcon::BattleSpirit;
    case BattleStatusKind::TransmittedPower:
    case BattleStatusKind::TrueQi: return BattleEffectIcon::TrueQi;
    case BattleStatusKind::PoisonExplosion: return BattleEffectIcon::PoisonExplosion;
    case BattleStatusKind::Shadowless: return BattleEffectIcon::Shadowless;
    case BattleStatusKind::BladeParry:
    case BattleStatusKind::SwordGuard: return BattleEffectIcon::SwordGuard;
    case BattleStatusKind::Exposed:
    case BattleStatusKind::NextAttackCritical: return BattleEffectIcon::Critical;
    case BattleStatusKind::Huagong: return BattleEffectIcon::Poison;
    case BattleStatusKind::Berserk: return BattleEffectIcon::Berserk;
    case BattleStatusKind::Count: break;
    }
    std::unreachable();
}

inline BattleEffectIcon battleInspectorAttributeIcon(BattleAttribute attribute)
{
    switch (attribute)
    {
    case BattleAttribute::MaxHp: return BattleEffectIcon::Health;
    case BattleAttribute::Attack: return BattleEffectIcon::Attack;
    case BattleAttribute::Defence: return BattleEffectIcon::Defence;
    case BattleAttribute::CriticalChance:
    case BattleAttribute::CriticalDamage:
    case BattleAttribute::CriticalAfterDodge: return BattleEffectIcon::Critical;
    case BattleAttribute::DodgeChance:
    case BattleAttribute::MissChance: return BattleEffectIcon::Shadowless;
    case BattleAttribute::BlockChance:
    case BattleAttribute::DamageReduction:
    case BattleAttribute::ControlResistance: return BattleEffectIcon::Shield;
    case BattleAttribute::SkillDamage: return BattleEffectIcon::BattleSpirit;
    case BattleAttribute::MpRecoveryBonus: return BattleEffectIcon::TrueQi;
    case BattleAttribute::ProjectileReflectChance:
    case BattleAttribute::SkillReflectPercent:
    case BattleAttribute::DodgeCounterPower:
    case BattleAttribute::CounterUltimateBlockChance: return BattleEffectIcon::SwordGuard;
    case BattleAttribute::GuaranteedHit: return BattleEffectIcon::SevenStarMark;
    case BattleAttribute::Speed:
    case BattleAttribute::DashChance:
    case BattleAttribute::AttackSpeed: return BattleEffectIcon::Speed;
    }
    std::unreachable();
}

inline std::string_view battleInspectorAttributeLabel(BattleAttribute attribute)
{
    switch (attribute)
    {
    case BattleAttribute::MaxHp: return "生命上限";
    case BattleAttribute::Speed: return "輕功";
    case BattleAttribute::CriticalAfterDodge: return "閃避後暴擊";
    default: return battleAttributeInfo(attribute).label;
    }
}

inline std::string battleInspectorAttributeAmount(BattleAttribute attribute, AttributeOperation operation, int amount)
{
    const bool rate = battleAttributeInfo(attribute).percentagePoints;
    const auto unit = rate ? "%" : "";
    switch (operation)
    {
    case AttributeOperation::FlatAdd: return std::format("{:+}{}", amount, rate ? " 個百分點" : "");
    case AttributeOperation::PercentAdd: return std::format("{:+}%", amount);
    case AttributeOperation::PercentagePointAdd:
        return attribute == BattleAttribute::AttackSpeed
            ? std::format("{:+}%", amount)
            : std::format("{:+} 個百分點", amount);
    case AttributeOperation::Override: return std::format("設為 {}{}", amount, unit);
    case AttributeOperation::Multiply: return std::format("×{}%", amount);
    case AttributeOperation::AtLeast: return std::format("至少 {}{}", amount, unit);
    }
    std::unreachable();
}

// Lightweight metadata for compact HUD badges and the full inspector.
struct BattlePieceBadge
{
    std::string_view name;
    BattleEffectIcon icon;
    int amount{};
    int remainingFrames{};
    int durationBudgetFrames{};
    std::string_view counter;
    std::string_view detail;
    int source = -1;
    bool negative{};
    BattleEffectLifetime lifetime = BattleEffectLifetime::Consumable;
};

inline void forEachBattleBadge(const Battle::BattleRuntimeUnitRecord& record, auto visit, bool includeInvincibility = true)
{
    const auto protection = [&](std::string_view name, int amount, bool timed, BattleEffectIcon icon, bool budget = false) {
        if (amount > 0)
            visit(BattlePieceBadge{.name = name, .icon = icon, .amount = timed || budget ? 0 : amount,
                .remainingFrames = timed ? amount : 0, .durationBudgetFrames = budget ? amount : 0,
                .lifetime = timed ? BattleEffectLifetime::Timed : BattleEffectLifetime::Consumable});
    };
    protection("護盾", record.shield, false, BattleEffectIcon::Shield);
    if (includeInvincibility) protection("無敵", record.invincible, true, BattleEffectIcon::DamageBlock);
    protection("假死復甦", record.feignedDeathFrames, true, BattleEffectIcon::DamageBlock);
    protection("狀態護盾", record.status.statusShield, false, BattleEffectIcon::DamageBlock, true);
    protection("控制護盾", record.status.controlShield, false, BattleEffectIcon::SingleHitCap, true);
    protection("雙持格擋次數", record.damage.dualWieldBlocksRemaining, false, BattleEffectIcon::SwordGuard);
    for (const auto& status : record.status.statuses)
    {
        const auto& catalog = statusCatalogEntry(status.kind);
        const bool charges = catalog.quantity == StatusQuantityModel::TriggerCharges
            || catalog.quantity == StatusQuantityModel::DamageBlockCharges;
        const auto counter = statusQuantityCounter(catalog.quantity);
        const bool injury = status.kind == BattleStatusKind::InternalInjury;
        visit(BattlePieceBadge{.name = catalog.label, .icon = battleInspectorStatusIcon(status.kind),
            .amount = counter.empty() ? 0 : status.stacks, .remainingFrames = status.remainingFrames,
            .counter = counter, .detail = catalog.detail, .source = status.source.binding.ownerUnitId,
            .negative = catalog.negative(), .lifetime = status.remainingFrames > 0 ? BattleEffectLifetime::Timed :
                charges || injury ? BattleEffectLifetime::Consumable : BattleEffectLifetime::Ongoing});
    }
}

inline std::vector<BattlePieceEffectRow> battlePieceEffectRows(
    const Battle::BattleRuntimeState& runtime, int unitId)
{
    using namespace Battle;
    const auto& record = runtime.units.require(unitId);
    std::vector<BattlePieceEffectRow> rows;
    const auto source = [&](int id) -> std::string
    {
        if (id < 0)
        {
            return { };
        }
        return runtime.units.require(id).name;
    };
    forEachBattleBadge(record, [&](const BattlePieceBadge& badge) {
        rows.push_back({.name = std::string(badge.name),
            .value = badge.amount && badge.counter.empty() ? std::to_string(badge.amount) : std::string(badge.detail),
            .quantity = badge.counter.empty() ? std::string{} : std::format("{}{}", badge.amount, badge.counter),
            .remainingFrames = badge.remainingFrames > 0 ? std::optional{badge.remainingFrames} : std::nullopt,
            .durationBudgetFrames = badge.durationBudgetFrames ? std::optional{badge.durationBudgetFrames} : std::nullopt,
            .source = source(badge.source), .icon = badge.icon, .negative = badge.negative, .lifetime = badge.lifetime});
    });
    const auto immunity = [&](std::string_view name, int frames, BattleEffectIcon icon) {
        if (frames > 0) rows.push_back({.name = std::string(name), .remainingFrames = frames,
            .icon = icon, .lifetime = BattleEffectLifetime::Timed});
    };
    const auto& synergy = record.synergy;
    const auto ongoing = [&](std::string name, std::string value, BattleEffectIcon icon, bool negative = false)
    {
        rows.push_back({.name = std::move(name), .value = std::move(value), .icon = icon,
            .negative = negative, .lifetime = BattleEffectLifetime::Ongoing});
    };
    if (synergy.lastFeudAttackerId >= 0)
        ongoing("飛狐印記", std::format("上次出手：{}", source(synergy.lastFeudAttackerId)), BattleEffectIcon::SevenStarMark, true);
    if (synergy.feudTier)
        ongoing("飛狐恩仇", synergy.feudTier == 4 ? "同仇敵愾" : "刀劍接力", BattleEffectIcon::Attack);
    if (synergy.chill) ongoing("寒氣", std::format("{}層", synergy.chill), BattleEffectIcon::ColdPoison, true);
    if (synergy.chillImmune)
        ongoing("寒氣免疫", "不會累積寒氣", BattleEffectIcon::ColdPoison);
    else if (synergy.chillReadyFrame > runtime.movement.frame)
        immunity("寒氣免疫", synergy.chillReadyFrame - runtime.movement.frame, BattleEffectIcon::ColdPoison);
    if (synergy.yinTier)
    {
        const int frame = runtime.movement.frame;
        const auto yin = SynergyRules::nineYin(synergy.yinTier);
        const bool combined = synergy.combined(frame);
        const bool upper = synergy.upperVolumeActive(frame);
        rows.push_back({.name = combined ? "雙卷合璧" : upper ? "上卷·鍛骨" : "下卷·療傷",
            .value = upper ? std::format("武功減傷{}%，受主擊反施內傷", yin.reductionPct) : "主擊命中施加內傷",
            .remainingFrames = combined ? synergy.combinedUntil - frame : yin.remainingFrames(frame),
            .detail = combined ? std::format("主擊施加內傷，普攻鍛骨並回血{}%", yin.healPct)
                : upper ? "普攻疊加攻防與輕功" : std::format("普攻回復最大生命{}%", yin.healPct),
            .icon = upper ? BattleEffectIcon::SwordGuard : BattleEffectIcon::Health,
            .lifetime = BattleEffectLifetime::Timed});
    }
    immunity("移魂免疫", synergy.soulShiftReadyFrame - runtime.movement.frame, BattleEffectIcon::Shadowless);
    if (synergy.protectorTier)
        ongoing("首徒守護", std::format("格擋率+{}%{}", SynergyRules::protectorBlockPct(synergy.protectorTier),
            synergy.protectorTier == 4 ? "，免受側擊和背擊的額外傷害" : ""), BattleEffectIcon::Defence);
    if (synergy.escape && record.vitals.hp * 2 <= record.vitals.maxHp)
        ongoing("避禍", "免受波及", BattleEffectIcon::Shadowless);
    if (synergy.fortuneUntil > runtime.movement.frame)
        rows.push_back({.name = "因禍得福", .value = std::format("下一招武功傷害+{}%", SynergyRules::fortuneDamagePct),
            .remainingFrames = synergy.fortuneUntil - runtime.movement.frame, .icon = BattleEffectIcon::Attack,
            .lifetime = BattleEffectLifetime::Timed});
    if (synergy.ensembleTier)
        ongoing("合奏", std::format("成員合計 {}/{} 招", runtime.teamSynergies[record.team].beats,
            SynergyRules::ensembleInterval), BattleEffectIcon::TrueQi);
    if (synergy.windTier)
        ongoing("回風", std::format("每次出招有{}%機率觸發", SynergyRules::windChancePct(synergy.windTier)), BattleEffectIcon::Shadowless);
    const auto remaining = [&](const auto& modifier) -> std::optional<int>
    {
        return modifier.expiresFrameExclusive
            ? std::optional{static_cast<int>(*modifier.expiresFrameExclusive - runtime.movement.frame)} : std::nullopt;
    };
    const auto active = [&](const auto& modifier)
    {
        return modifier.targetUnitId == unitId
            && (!modifier.expiresFrameExclusive || *modifier.expiresFrameExclusive > runtime.movement.frame);
    };
    for (const auto& modifier : runtime.effectCommands.attributeModifiers)
    {
        if (!active(modifier))
        {
            continue;
        }
        // Training changes the three attributes together. Show one stack count and the total bonus.
        if (synergy.yinTier && modifier.binding.kind == EffectSourceKind::Combo
            && modifier.binding.sourceId == synergy.yinComboId)
        {
            if (modifier.attribute == BattleAttribute::Attack)
                ongoing("易筋鍛骨", std::format("攻防、輕功+{}% · {}層", modifier.amount * modifier.stackCount,
                    modifier.stackCount), BattleEffectIcon::BattleSpirit);
            continue;
        }
        rows.push_back({ .name = std::string(battleInspectorAttributeLabel(modifier.attribute)),
            .value = battleInspectorAttributeAmount(modifier.attribute, modifier.operation, modifier.amount),
            .quantity = modifier.stackCount > 1 ? std::format("{}層", modifier.stackCount) : std::string{},
            .remainingFrames = remaining(modifier),
            .source = source(modifier.binding.ownerUnitId),
            .detail = modifier.eventSourceUnitId >= 0 ? "限定對象：" + runtime.units.require(modifier.eventSourceUnitId).name : "",
            .icon = battleInspectorAttributeIcon(modifier.attribute),
            .negative = modifier.negative,
            .lifetime = modifier.expiresFrameExclusive ? BattleEffectLifetime::Timed : BattleEffectLifetime::Ongoing });
    }
    for (const auto& modifier : runtime.effectCommands.damageModifiers)
    {
        if (!active(modifier))
        {
            continue;
        }
        std::string amount;
        switch (modifier.operation)
        {
        case DamageModifierOperation::FlatAdd: amount = std::format("{:+}", modifier.amount); break;
        case DamageModifierOperation::PercentAdd: amount = std::format("{:+}%", modifier.amount); break;
        case DamageModifierOperation::Multiply: amount = std::format("×{}%", modifier.amount); break;
        case DamageModifierOperation::IgnoreDefensePercent: amount = std::format("無視防禦 {}%", modifier.amount); break;
        case DamageModifierOperation::CapSingleHitAtMaxHpPercent: amount = std::format("單次上限：生命 {}%", modifier.amount); break;
        case DamageModifierOperation::CapSingleHitAtValue: amount = std::format("單次上限 {}", modifier.amount); break;
        case DamageModifierOperation::ExecuteBelowMaxHpPercent: amount = std::format("斬殺線 {}%", modifier.amount); break;
        }
        const auto stage = modifier.stage == DamageModifierStage::BeforeDefense ? "防禦前" : modifier.stage == DamageModifierStage::AfterDefense ? "防禦後" :
                                                                                                                                                   "最終";
        rows.push_back({ .name = std::format("{}{}",
                             modifier.perspective == DamageModifierPerspective::Outgoing ? "造成" : "承受",
                             chessDamageChannelLabel(modifier.channel)),
            .value = amount,
            .quantity = modifier.stackCount > 1 ? std::format("{}層", modifier.stackCount) : std::string{},
            .remainingFrames = remaining(modifier),
            .source = source(modifier.binding.ownerUnitId),
            .detail = stage,
            .icon = modifier.perspective == DamageModifierPerspective::Outgoing ? BattleEffectIcon::Attack : BattleEffectIcon::Defence,
            .negative = modifier.negative,
            .lifetime = modifier.expiresFrameExclusive ? BattleEffectLifetime::Timed : BattleEffectLifetime::Ongoing });
    }
    for (const auto& absorption : runtime.effectCommands.damageAbsorptions)
    {
        if (absorption.targetUnitId != unitId || absorption.expiresFrameExclusive <= runtime.movement.frame)
        {
            continue;
        }
        rows.push_back({ .name = "傷害吸收", .value = std::format("{}%", absorption.absorbedPct),
            .remainingFrames = static_cast<int>(absorption.expiresFrameExclusive - runtime.movement.frame),
            .source = source(absorption.source.binding.ownerUnitId), .detail = std::format("已吸收 {}", absorption.accumulatedDamage),
            .icon = BattleEffectIcon::Shield, .lifetime = BattleEffectLifetime::Timed });
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b)
        {
            if (a.lifetime != b.lifetime)
            {
                return a.lifetime < b.lifetime;
            }
            return a.negative < b.negative;
        });
    return rows;
}
}    //namespace KysChess

#endif // KYS_SRC_BATTLE_PIECE_INSPECTOR_H
