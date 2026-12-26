#include "ChessGameplayEffectsAttack.h"

#include "ChessVfxIds.h"
#include "ChessGameplayEffectInternal.h"
#include "battle/BattleAttackDelivery.h"

namespace KysChess::GameplayEffects
{
namespace
{

struct SideAttacks : EffectFields
{
    static constexpr std::string_view Name = "追加側翼攻擊";
    int 側翼數 = field({"側翼數", 1, 1000000});
    int 展開角度 = field({"展開角度", 0, 1000000});
    int 傷害百分比 = field({"傷害百分比", 0, 1000000});
    int 側翼起點偏移單位 = field({"側翼起點偏移單位", 0, 1000000, {}, 0});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{{.pattern = AttackPattern{.kind = AttackPatternKind::Flanks,
                                               .projectileCount = 側翼數,
                                               .spreadDegrees = 展開角度,
                                               .flankSpawnOffsetUnits = 側翼起點偏移單位},
                .strengthPct = 傷害百分比,
                .propagation = CastPropagationPolicy::SourceHitRulesOnly,
                .addToBaseAttack = true}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        const auto launchNote = 側翼起點偏移單位 > 0 ? "，從身側發出" : "";
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時追加{}道側翼攻擊，每道{}%傷害，展開{}度{}。側翼可觸發此來源的命中效果，不觸發其他追加攻擊",
                側翼數,
                傷害百分比,
                展開角度,
                launchNote);
        }
        return std::format("出招：{}道側翼攻擊，各{}%傷害，展開{}度{}", 側翼數, 傷害百分比, 展開角度, launchNote);
    }
};

struct PiercingFan : EffectFields
{
    static constexpr std::string_view Name = "扇形貫穿攻擊";
    int 彈道數 = field({"彈道數", 1, 1000});
    int 展開角度 = field({"展開角度", 0, 1000000});
    int 傷害百分比 = field({"傷害百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{{.pattern = AttackPattern{.kind = AttackPatternKind::Fan,
                                               .projectileCount = 彈道數,
                                               .spreadDegrees = 展開角度},
                .strengthPct = 傷害百分比,
                .through = true,
                .tracking = false,
                .sameTargetHitLimit = 1,
                .propagation = CastPropagationPolicy::SourceHitRulesOnly}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "將{}道貫穿攻擊展開{}度，每道造成{}%傷害，同一目標只受擊一次，近戰施放時追加攻擊由命中點附近的敵人分攤",
                彈道數, 展開角度, 傷害百分比);
        }
        return std::format(
            "{}道扇形貫穿，各{}%傷害，同一目標只受擊一次", 彈道數, 傷害百分比);
    }
};

struct CopyLivingAttack : EffectFields
{
    static constexpr std::string_view Name = "複製存活角色攻擊";
    int 來源數 = field({"來源數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::UltimateCommitted,
            .actions = {
                CopyAttackDefinitionAction{.sourceUnits = EffectSelector{.kind = EffectSelectorKind::AllLivingUnits,
                                               .tieBreak = EffectTieBreak::BattleRandom,
                                               .excludeOwner = true},
                    .copyCount = 來源數}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "施放絕招時，隨機複製其他存活角色的{}"
                "個絕招攻擊；只複製攻擊本身，不複製其絕招效果；排除複製來源，避免遞迴複製",
                來源數);
        }
        return std::format("絕招：追加隨機其他存活角色的{}個絕招攻擊，不含絕招效果", 來源數);
    }
};

struct WaveRadiusBonus : EffectFields
{
    static constexpr std::string_view Name = "擴散半徑加成";
    int 百分比 = field({"百分比", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {
            EffectRule{.event = EffectEvent::CastPlanned, .actions = {CastDeliveryAction{.travelPct = 100 + 百分比}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("擴散半徑+{}%", 百分比);
    }
};

struct RangedAttack : EffectFields
{
    static constexpr std::string_view Name = "武功遠程化";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{
            .event = EffectEvent::CastPlanned, .actions = {CastDeliveryAction{.rangeMode = CastRangeMode::Ranged}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return "改用遠距出招";
    }
};

struct MeleeNormalAttack : EffectFields
{
    static constexpr std::string_view Name = "普攻近戰化";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .conditions = {IsUltimateCondition{.expected = false}},
            .actions = {CastDeliveryAction{.rangeMode = CastRangeMode::Melee}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return "普攻改為近戰";
    }
};

EffectRule mainHitIgnoreDefence(EffectNumber amount)
{
    return EffectRule{.event = EffectEvent::MainHitBeforeDamage,
        .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
        .actions = {ModifyDamageAction{.amount = amount,
            .operation = DamageModifierOperation::IgnoreDefensePercent}}};
}

struct HitIgnoreDefence : EffectFields
{
    static constexpr std::string_view Name = "命中忽略防禦";
    int 忽略防禦百分比 = magnitude({"忽略防禦百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {mainHitIgnoreDefence({.flat = 忽略防禦百分比})};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("主擊命中時忽略目標{}%防禦", 忽略防禦百分比);
    }
};

struct ComboPointIgnoreDefence : EffectFields
{
    static constexpr std::string_view Name = "羈絆值穿甲";
    int 每點忽略防禦百分比 = field({"每點忽略防禦百分比", 1, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {mainHitIgnoreDefence({.base = EffectNumberBase::SourceComboPoints, .percent = 每點忽略防禦百分比 * 100})};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("此羈絆每有1點羈絆值，主擊命中時忽略目標{}%防禦，超出最高門檻仍計入", 每點忽略防禦百分比);
    }
};

struct HitShieldReduction : EffectFields
{
    static constexpr std::string_view Name = "命中削減護盾";
    int 每星削盾 = field({"每星削盾", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = {.kind = EffectSelectorKind::HitTarget},
            .activationLimit = EffectActivationLimit{.scope = EffectActivationScope::PerCastPerTarget, .maxEvaluations = 1},
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = {.base = EffectNumberBase::SourceStar, .percent = 每星削盾 * 100},
                .kind = ResourceChangeKind::Remove}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：先削減最多{}×星級點生命護盾", 每星削盾);
        return std::format("主擊命中時，先削減目標最多{}×星級點生命護盾，再結算傷害。每次出招對每名敵人只生效一次", 每星削盾);
    }
};

struct HitFlatSkillDamage : EffectFields
{
    static constexpr std::string_view Name = "命中技能固定加傷";
    int 傷害點數 = field({"傷害點數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ModifyDamageAction{.amount = EffectNumber{.flat = 傷害點數}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：傷害+{}點", 傷害點數);
        return std::format("主擊命中附加{}點傷害", 傷害點數);
    }
};

struct HitWinScalingDamage : EffectFields
{
    static constexpr std::string_view Name = "命中依勝場加傷";
    int 每勝傷害 = field({"每勝傷害", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ModifyDamageAction{
                .amount = EffectNumber{.base = EffectNumberBase::SourceFightsWon, .percent = 每勝傷害 * 100}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("主擊命中時，每勝一場追加 {} 點傷害", 每勝傷害);
    }
};

struct MissingHealthPureDamage : EffectFields
{
    static constexpr std::string_view Name = "失血追加純粹傷害";
    int 攻擊轉換百分比 = field({"攻擊轉換百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {DealDamageAction{.amount = EffectNumber{.base = EffectNumberBase::AttackByMissingHp,
                                             .percent = 攻擊轉換百分比},
                .kind = BattleDamageKind::Pure}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：追加純粹傷害=攻擊×失血比例×{}%", 攻擊轉換百分比);
        return std::format("主擊命中追加純粹傷害，等於攻擊×已損生命比例×{}%", 攻擊轉換百分比);
    }
};

struct ReceivedDamageCharge : EffectFields
{
    static constexpr std::string_view Name = "承傷蓄力加傷";
    int 傷害轉換百分比 = field({"傷害轉換百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
                .actions = {ChargeCastFromDamageAction{}}},
            EffectRule{.event = EffectEvent::MainHitBeforeDamage,
                .selector = {.kind = EffectSelectorKind::HitTarget, .team = EffectTeamFilter::Enemy},
                .activationLimit = EffectActivationLimit{.scope = EffectActivationScope::PerCastPerTarget, .maxEvaluations = 1},
                .actions = {ApplyRecordedMaximumAction{.percent = 傷害轉換百分比}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "記下自上次施放絕招以來單次受擊損失生命的最高值，護盾吸收的傷害不計入。"
                "施放絕招時重新蓄力，並對本次絕招主擊命中的每名敵人追加記錄值{}%的純粹傷害，每名敵人限一次",
                傷害轉換百分比);
        }
        return std::format("記下單次受擊損失生命的最高值，下次絕招主擊追加其{}%的純粹傷害，每名敵人限一次", 傷害轉換百分比);
    }
};

struct ChanceExecuteWounded : EffectFields
{
    static constexpr std::string_view Name = "低血機率處決";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 生命門檻百分比 = field({"生命門檻百分比", 0, 100});
    int 處決生命百分比 = field({"處決生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {TargetHpRatioAtMostCondition{.percent = 生命門檻百分比}},
            .chancePct = 機率百分比,
            .activationLimit = EffectActivationLimit{.maxEvaluations = 1},
            .actions = {DealDamageAction{
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 處決生命百分比},
                .kind = BattleDamageKind::Execute}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        auto text = std::format("主擊命中：敵人生命≤{}%時，{}處決", 生命門檻百分比, style.hitChance(機率百分比));
        if (style == EffectDescriptionStyle::Full)
            text += "。每招對每名敵人只判定一次";
        return text;
    }
};

struct TargetAreaPureDamage : EffectFields
{
    static constexpr std::string_view Name = "目標周圍純粹傷害";
    int 每星傷害 = field({"每星傷害", 0, 1000000});
    int 半徑單位 = field({"半徑單位", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = {.kind = EffectSelectorKind::UnitsInRadius, .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Enemy},
            .actions = {DealDamageAction{
                .amount = EffectNumber{.base = EffectNumberBase::SourceStar, .percent = 每星傷害 * 100},
                .kind = BattleDamageKind::Pure}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("出招對目標周圍半徑{}單位內的敵人造成每星{}純粹傷害；同次出招對每名目標最多生效一次",
                               半徑單位,
                               每星傷害);
        }
        return std::format("出招：目標周圍半徑{}單位，每星{}純粹傷害", 半徑單位, 每星傷害);
    }
};

struct RingClearProjectiles : EffectFields
{
    static constexpr std::string_view Name = "劍圈清除敵彈";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{{.projectileClearRadiusPct = 100}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return "劍圈向外擴散，清除沿途碰到的敵方彈道（含絕招）";
    }
};

struct ClearEnemyProjectiles : EffectFields
{
    static constexpr std::string_view Name = "貫穿清除敵彈";
    int 清除半徑百分比 = field({"清除半徑百分比", 100, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{{.through = true, .projectileClearRadiusPct = 清除半徑百分比}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("攻擊貫穿敵人，沿途清除敵方彈道，清除半徑為命中半徑的{}%；可以清除敵方絕招彈道",
                               清除半徑百分比);
        }
        return std::format("攻擊貫穿、清除敵方彈道，清除半徑=命中半徑{}%", 清除半徑百分比);
    }
};

struct DelayedSameTargetAttacks : EffectFields
{
    static constexpr std::string_view Name = "延遲追加連擊";
    int 追加次數 = field({"追加次數", 1, 1000});
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});
    int 傷害百分比 = field({"傷害百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{{.pattern = AttackPattern{.kind = AttackPatternKind::SamePointSequence,
                                               .projectileCount = 追加次數,
                                               .intervalFrames = 間隔幀數},
                .strengthPct = 傷害百分比,
                .targets = AttackTargetPolicy::SamePoint,
                .propagation = CastPropagationPolicy::SourceHitRulesOnly,
                .addToBaseAttack = true}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招後每隔{}向相同落點追加攻擊，共{}次，每次{}%傷害；追加攻擊可觸發此來源的命中效果",
                style.duration(間隔幀數),
                追加次數,
                傷害百分比);
        }
        return std::format("出招：每{}追擊同一落點，共{}次，各{}%傷害",
            style.duration(間隔幀數), 追加次數, 傷害百分比);
    }
};

struct AttackOrdinalStun : EffectFields
{
    static constexpr std::string_view Name = "指定連擊眩暈";
    int 第幾道攻擊 = field({"第幾道攻擊", 1, 1000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {AttackOrdinalEqualsCondition{.ordinal = 第幾道攻擊 - 1}},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Stun,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("第{}道攻擊命中使目標眩暈{}；再次眩暈保留較長時間",
                第幾道攻擊, style.duration(持續幀數));
        }
        return std::format("第{}道命中：眩暈{}", 第幾道攻擊, style.duration(持續幀數));
    }
};

struct MatchingAllyFollowup : EffectFields
{
    static constexpr std::string_view Name = "同武功友軍合擊";
    int 友軍傷害百分比 = field({"友軍傷害百分比", 0, 1000000});
    int 自身傷害百分比 = field({"自身傷害百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .actions = {ModifyAttackAction{
                {.strengthPct = 友軍傷害百分比, .targets = AttackTargetPolicy::SameTarget,
                    .propagation = CastPropagationPolicy::SuppressUltimateRules, .addToBaseAttack = true},
                EffectSelector{.kind = EffectSelectorKind::Allies, .count = 1, .excludeOwner = true,
                    .requiredBoundMagic = true},
                自身傷害百分比}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時，若有存活友軍使用相同武功，由該友軍追加{}%傷害攻擊；否則自身追加{}%"
                "傷害攻擊；自身替代攻擊不觸發絕招效果",
                友軍傷害百分比,
                自身傷害百分比);
        }
        return std::format("出招：同武功存活友軍追擊{}%傷害；無則自身追擊{}%傷害",
                           友軍傷害百分比,
                           自身傷害百分比);
    }
};

struct HitKnockback : EffectFields
{
    static constexpr std::string_view Name = "主擊命中擊退";
    int 距離單位 = field({"距離單位", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ForceMoveAction{.distanceUnits = 距離單位}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：擊退{}單位", 距離單位);

        return std::format("主擊命中：擊退{}單位，遇障礙停止", 距離單位);
    }
};

struct FixedCastMpCost : EffectFields
{
    static constexpr std::string_view Name = "設定出招耗內";
    int 消耗內力 = field({"消耗內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {SetCastMpCostAction{消耗內力}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：耗{}內", 消耗內力);
        return std::format("出招消耗{}內力", 消耗內力);
    }
};

struct FarthestPureTracking : EffectFields
{
    static constexpr std::string_view Name = "最遠敵人追蹤純粹傷害";
    int 每星傷害 = field({"每星傷害", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::FarthestEnemy},
            .actions = {ModifyAttackAction{
                {.tracking = true, .mainHit = false, .targets = AttackTargetPolicy::SelectedTargets,
                    .propagation = CastPropagationPolicy::SuppressUltimateRules, .addToBaseAttack = true,
                    .damageKind = BattleDamageKind::Pure},
                {}, {}, EffectNumber{.base = EffectNumberBase::SourceStar, .percent = 每星傷害 * 100}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("出招向最遠敵人追加追蹤攻擊，造成每星{}純粹傷害；追加攻擊不觸發絕招效果", 每星傷害);
        }
        return std::format("出招：追擊最遠敵人，每星{}純粹傷害", 每星傷害);
    }
};

struct HitPullStunGroup : EffectFields
{
    static constexpr std::string_view Name = "命中牽引眩暈";
    int 敵人數 = field({"敵人數", 1, 1000});
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 牽引距離單位 = field({"牽引距離單位", 1, 1000000});
    int 眩暈幀數 = field({"眩暈幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::UnitsInRadius,
                .count = 敵人數,
                .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Enemy,
                .requiredTarget = EffectRequiredTarget::HitTarget},
            .actions = {ForceMoveAction{.direction = ForceMoveDirection::TowardSource,
                            .distanceUnits = 牽引距離單位},
                ApplyStatusAction{.status = BattleStatusKind::Stun,
                    .durationFrames = 眩暈幀數,
                    .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("主擊命中：牽引{}單位內最多{}名敵人{}單位，並眩暈{}。含原目標，遇障礙停止",
                               半徑單位,
                               敵人數,
                               牽引距離單位,
                               style.duration(眩暈幀數));
        }
        return std::format("主擊命中：牽引{}單位內至多{}敵{}單位，眩暈{}",
            半徑單位, 敵人數, 牽引距離單位, style.duration(眩暈幀數));
    }
};

struct BorrowEnemyEffects : EffectFields
{
    static constexpr std::string_view Name = "借用敵方絕招效果";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {BorrowEffectRulesAction{
                .sourceUnits = {.kind = EffectSelectorKind::Enemies, .tieBreak = EffectTieBreak::BattleRandom}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return "施放絕招時，依星級隨機借用1至2名敵人的絕招效果；每兩星增加一個來源，向上取整，最低1、最多2；不借用"
                   "會造成遞迴複製或借用的效果";
        }
        return "絕招：本次出招依星級隨機借用1至2名敵人的絕招效果";
    }
};

struct ChanceRepeatCast : EffectFields
{
    static constexpr std::string_view Name = "機率免費再出招";
    int 機率百分比 = field({"機率百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastContinuation,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .chancePct = 機率百分比,
            .actions = {FreeRepeatAction{}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("出招後有{}%機率免費追加相同出招；追加出招不再次觸發絕招效果", 機率百分比);
        }
        return std::format("出招：{}%機率免費再出招一次", 機率百分比);
    }
};

struct DelayedAlternateFollowup : EffectFields
{
    static constexpr std::string_view Name = "延遲追擊並抵擋";
    int 延遲幀數 = field({"延遲幀數", 1, 1000000});
    int 傷害百分比 = field({"傷害百分比", 1, 1000000});
    int 抵擋機率百分比 = field({"抵擋機率百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {ModifyAttackAction{{.runtimeBehavior = DelayedAlternateAttackBehavior{.delayFrames = 延遲幀數,
                                               .damagePct = 傷害百分比,
                                               .attackerBlockGainChancePct = 抵擋機率百分比}}}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("出招{}後以{}%傷害追擊，優先選附近其他敵人。追擊有{}%機率獲得傷害抵擋，限存1次",
            context.duration(延遲幀數), 傷害百分比, 抵擋機率百分比);
    }
};

struct ChanceHitKnockback : EffectFields
{
    static constexpr std::string_view Name = "機率命中擊退";
    int 機率百分比 = magnitude({"機率百分比", 0, 100});
    int 距離單位 = magnitude({"距離單位", 1, 1000000});
    int 鎖定幀數 = magnitude({"鎖定幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .chancePct = 機率百分比,
            .actions = {ForceMoveAction{.distanceUnits = 距離單位, .resolveOnAttackHit = true,
                .lockFrames = 鎖定幀數}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("主擊命中時有{}擊退敵人{}單位，限制移動{}",
            context.hitChance(機率百分比), 距離單位, context.duration(鎖定幀數));
    }
};

struct EveryNthHitDamage : EffectFields
{
    static constexpr std::string_view Name = "每數次命中倍傷";
    int 命中次數 = field({"命中次數", 2, 1000});
    int 傷害百分比 = field({"傷害百分比", 0, 1000000});
    int 禁療幀數 = field({"禁療幀數", 0, 1000000, {}, 0});

    std::vector<EffectRule> buildRules() const
    {
        EffectRule rule{.event = EffectEvent::HitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .everyNthEvent = 命中次數,
            .actions = {ModifyDamageAction{.stage = DamageModifierStage::AfterDefense,
                .amount = EffectNumber{.flat = 傷害百分比},
                .operation = DamageModifierOperation::Multiply}}};
        if (禁療幀數)
            rule.actions.emplace_back(catalogStatus({.status = BattleStatusKind::HealingBlocked, .durationFrames = 禁療幀數}));
        return {std::move(rule)};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        auto text = std::format("每命中{}次，該次傷害為原本的{}%", 命中次數, 傷害百分比);
        if (禁療幀數)
            text += std::format("，並使目標禁療{}，期間無法回復生命", context.duration(禁療幀數));
        return text;
    }
};

struct PoisonedTargetDamage : EffectFields
{
    static constexpr std::string_view Name = "對中毒敵人增傷";
    int 百分比 = field({"百分比", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::TargetPoisoned},
            .actions = {ModifyDamageAction{.stage = DamageModifierStage::Final,
                .channel = DamageChannel::All,
                .amount = EffectNumber{.flat = 百分比},
                .operation = DamageModifierOperation::PercentAdd}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("對中毒敵人造成的傷害{:+}%", 百分比);
    }
};

struct FlatDamageBonus : EffectFields
{
    static constexpr std::string_view Name = "固定傷害加成";
    int 點數 = field({"點數", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{
            .actions = {ModifyDamageAction{.channel = DamageChannel::All, .amount = EffectNumber{.flat = 點數}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("造成傷害{:+}點", 點數);
    }
};

struct ChanceExecuteAfterDamage : EffectFields
{
    static constexpr std::string_view Name = "傷害後低血處決";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 生命門檻百分比 = field({"生命門檻百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .chancePct = 機率百分比,
            .actions = {ModifyDamageAction{.stage = DamageModifierStage::Final,
                .channel = DamageChannel::All,
                .amount = EffectNumber{.flat = 生命門檻百分比},
                .operation = DamageModifierOperation::ExecuteBelowMaxHpPercent}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("若主擊會使敵人生命低於{}%，有{}處決", 生命門檻百分比, context.hitChance(機率百分比));
    }
};

struct ChanceCastEnemyHealthDamage : EffectFields
{
    static constexpr std::string_view Name = "出招全敵生命傷害";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 生命百分比 = field({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Enemies},
            .chancePct = 機率百分比,
            .actions = {DealDamageAction{
                .amount =
                    EffectNumber{.base = EffectNumberBase::TargetCurrentHp, .percent = 生命百分比, .minimum = 1},
                .kind = BattleDamageKind::Effect,
                .appliesDamageModifiers = false,
                .triggersHurtInvincibility = false}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("出招時有{}%機率對所有敵人各造成其當前生命{}%的效果傷害", 機率百分比, 生命百分比);
    }
};

struct SlidingAttack : EffectFields
{
    static constexpr std::string_view Name = "滑步攻擊";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {CastDeliveryAction{.mobility = CastMobilityPolicy::DashAttack}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return "免疫擊退，近戰、環形滑步進退，其他招式遇近敵時出招後撤";
        return "免疫擊退。近戰、環形滑步切入，出招後撤。其他招式在敵人進入65%射程時才後撤。閃擊可代替切入，自動絕招不滑步";
    }
};

struct MissingHealthAttackDamage : EffectFields
{
    static constexpr std::string_view Name = "失血增加技能傷害";
    int 攻擊百分比 = field({"攻擊百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .actions = {ModifyDamageAction{.amount = EffectNumber{.base = EffectNumberBase::AttackByMissingHp,
                                               .percent = 攻擊百分比}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("依失血比例增加打擊傷害，最高追加攻擊的{}%", 攻擊百分比);
    }
};

struct ChanceSpiralBleedAttack : EffectFields
{
    static constexpr std::string_view Name = "機率螺旋流血攻擊";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 彈道數 = field({"彈道數", 1, 1000});
    int 流血層數 = field({"流血層數", 1, 1000});
    int 基礎幀數 = field({"基礎幀數", 1, 1000000});
    int 每星幀數 = field({"每星幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .chancePct = 機率百分比,
            .actions = {ModifyAttackAction{{.runtimeBehavior = ExpandingSpiralAttackBehavior{.projectileCount = 彈道數,
                                               .bleedStacks = 流血層數,
                                               .baseFrames = 基礎幀數,
                                               .framesPerStar = 每星幀數}}}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("出招時有{}%機率追加{}道螺旋攻擊，持續{}＋星級×{}，每次命中施加{}層流血",
            機率百分比, 彈道數, context.duration(基礎幀數),
            context.duration(每星幀數), 流血層數);
    }
};

struct FastRangedAttack : EffectFields
{
    static constexpr std::string_view Name = "高速遠程攻擊";
    int 彈速百分比 = field({"彈速百分比", 0, 1000000});
    int 行程單位 = field({"行程單位", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {CastDeliveryAction{.rangeMode = CastRangeMode::Ranged,
                .projectileSpeedPct = 彈速百分比,
                .travelUnitsOverride = 行程單位}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("普攻與絕招改為遠程，基礎行程{}單位，彈速為原本的{}%", 行程單位, 彈速百分比);
    }
};

struct FanWaveCast : EffectFields
{
    static constexpr std::string_view Name = "扇形氣浪";
    int 彈速百分比 = field({"彈速百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {CastDeliveryAction{.rangeMode = CastRangeMode::Fan, .projectileSpeedPct = 彈速百分比}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("普攻與絕招改為扇形氣浪，沿用各招行程，波速為基礎彈速的{}%", 彈速百分比);
    }
};

struct ChanceHitTrackingAttack : EffectFields
{
    static constexpr std::string_view Name = "命中追加追蹤攻擊";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 傷害百分比 = field({"傷害百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .chancePct = 機率百分比,
            .actions = {ModifyAttackAction{{
                .runtimeBehavior = NearbyTrackingAttackBehavior{.radiusUnits = 半徑單位, .damagePct = 傷害百分比}}}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("主擊命中時有{}追擊命中點{}單位內的敵人，各{}%威力", context.hitChance(機率百分比), 半徑單位, 傷害百分比);
    }
};

struct ReturningUltimateBlink : EffectFields
{
    static constexpr std::string_view Name = "驚鴻一現";
    int 返回幀數 = field({"返回幀數", 1, 3600});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .conditions = {IsUltimateCondition{}},
            .actions = {CastDeliveryAction{.returnBlinkFrames = 返回幀數}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        return std::format("驚鴻一現：每場首次主動施放絕招時閃入敵人最密集處，{}後返回原位，期間無敵",
            style.duration(返回幀數));
    }
};

struct BlinkAttack : EffectFields
{
    static constexpr std::string_view Name = "閃擊";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .actions = {CastDeliveryAction{.mobility = CastMobilityPolicy::BlinkAttack}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return "出招時瞬移到敵人身旁，交替攻擊隨機敵人與最大生命、防禦綜合最低的敵人";
    }
};

struct CastClones : EffectFields
{
    static constexpr std::string_view Name = "出招生成分身";
    int 分身數 = field({"分身數", 1, 1000});

    std::vector<EffectRule> buildRules() const
    { return {EffectRule{.actions = {GenerateClonesAction{.count = 分身數}}}}; }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("開場時全隊最多生成{}個羈絆成員的分身，優先複製高星成員", 分身數);
    }
};

struct MpRatioDamage : EffectFields
{
    static constexpr std::string_view Name = "內力比例技能增傷";
    int 滿內增傷百分比 = field({"滿內增傷百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .actions = {ModifyDamageAction{.amount = EffectNumber{.base = EffectNumberBase::SourceCurrentMpRatio,
                                               .flat = 100,
                                               .percent = 滿內增傷百分比 * 100},
                .operation = DamageModifierOperation::Multiply}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        return std::format("打擊傷害隨內力比例提高，最多+{}%", 滿內增傷百分比);
    }
};

struct BouncingAttacks : EffectFields
{
    static constexpr std::string_view Name = "攻擊機率彈射";
    int 追加命中次數 = field({"追加命中次數", 1, 1000});
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 半徑單位 = field({"半徑單位", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .actions = {ModifyAttackAction{{
                .runtimeBehavior = ProjectileBounceAttackBehavior{
                    .additionalHits = 追加命中次數, .chancePct = 機率百分比, .radiusUnits = 半徑單位}}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("主擊命中原目標時，有{}%機率彈射，最多{}跳。每跳選{}單位內最近的敵人，不重複命中",
            機率百分比, 追加命中次數, 半徑單位);
    }
};

struct AdditionalUltimateProjectiles : EffectFields
{
    static constexpr std::string_view Name = "絕招追加彈道";
    int 彈道數 = field({"彈道數", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastPlanned,
            .conditions = {IsUltimateCondition{}},
            .actions = {CastDeliveryAction{.additionalProjectiles = 彈道數}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("施放絕招時，向主目標多射出{}枚貫穿彈，不算主擊", 彈道數);
    }
};

struct DeathExplosionTracking : EffectFields
{
    static constexpr std::string_view Name = "陣亡追蹤爆炸";
    int 生命傷害百分比 = field({"生命傷害百分比", 0, 1000000});
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 目標數 = field({"目標數", 0, 1000000});
    int 眩暈幀數 = field({"眩暈幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::UnitDied,
            .actions = {DealDamageAction{
                .amount =
                    EffectNumber{.base = EffectNumberBase::SourceMaxHp, .percent = 生命傷害百分比, .minimum = 1},
                .appliesDamageModifiers = false,
                .triggersHurtInvincibility = false,
                .areaProjectiles = AreaProjectileDamageDelivery{.radiusUnits = 半徑單位,
                    .maximumTargets = 目標數,
                    .stunFrames = 眩暈幀數,
                    .trackEventSource = true}}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("陣亡時追擊半徑{}單位內最近{}名敵人及擊殺者，造成自身最大生命{}%的打擊傷害，無視防禦並眩暈{}",
            半徑單位, 目標數, 生命傷害百分比, context.duration(眩暈幀數));
    }
};

struct FiveWheelVolley : EffectFields
{
    static constexpr std::string_view Name = "五輪齊發";
    int 出招次數 = field({"出招次數", 1, 1000});
    int 目標數 = field({"目標數", 1, 1000});
    int 傷害百分比 = field({"傷害百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::NearestEnemies, .count = 目標數},
            .everyNthEvent = 出招次數 == 1 ? 0 : 出招次數,
            .naturalCastsOnly = true,
            .actions = {ModifyAttackAction{{
                .pattern = AttackPattern{.kind = AttackPatternKind::MultiTarget, .projectileCount = 目標數},
                .strengthPct = 傷害百分比,
                .through = false,
                .tracking = true,
                .sameTargetHitLimit = 1,
                .targets = AttackTargetPolicy::SelectedTargets,
                .propagation = CastPropagationPolicy::NoEffectRules,
                .addToBaseAttack = true,
                .independentProjectile =
                    IndependentProjectile{
                        .visualEffectId = VFX_FIVE_WHEEL, .speed = 18, .lifetimeFrames = 90, .magicPower = 0},
                .activationLog = "五輪齊發"}, EffectSelector{.kind = EffectSelectorKind::Self}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每自主出招{}次，向最近的{}名敵人各發一輪，每輪按自身攻擊與目標防禦計算打擊傷害，倍率{}%", 出招次數, 目標數, 傷害百分比);
    }
};

}    // namespace

void appendAttackEffects(std::vector<GameplayEffectRegistration>& entries)
{
    entries.push_back(registration<FiveWheelVolley>());
    entries.push_back(registration<SideAttacks>());
    entries.push_back(registration<PiercingFan>());
    entries.push_back(registration<CopyLivingAttack>());
    entries.push_back(registration<WaveRadiusBonus>());
    entries.push_back(registration<RangedAttack>());
    entries.push_back(registration<MeleeNormalAttack>());
    entries.push_back(registration<HitIgnoreDefence>());
    entries.push_back(registration<ComboPointIgnoreDefence>());
    entries.push_back(registration<HitShieldReduction>());
    entries.push_back(registration<HitFlatSkillDamage>());
    entries.push_back(registration<HitWinScalingDamage>());
    entries.push_back(registration<MissingHealthPureDamage>());
    entries.push_back(registration<ReceivedDamageCharge>());
    entries.push_back(registration<ChanceExecuteWounded>());
    entries.push_back(registration<TargetAreaPureDamage>());
    entries.push_back(registration<ClearEnemyProjectiles>());
    entries.push_back(registration<RingClearProjectiles>());
    entries.push_back(registration<DelayedSameTargetAttacks>());
    entries.push_back(registration<AttackOrdinalStun>());
    entries.push_back(registration<MatchingAllyFollowup>());
    entries.push_back(registration<HitKnockback>());
    entries.push_back(registration<FixedCastMpCost>());
    entries.push_back(registration<FarthestPureTracking>());
    entries.push_back(registration<HitPullStunGroup>());
    entries.push_back(registration<BorrowEnemyEffects>());
    entries.push_back(registration<ChanceRepeatCast>());
    entries.push_back(registration<DelayedAlternateFollowup>());
    entries.push_back(registration<ChanceHitKnockback>());
    entries.push_back(registration<EveryNthHitDamage>());
    entries.push_back(registration<PoisonedTargetDamage>());
    entries.push_back(registration<FlatDamageBonus>());
    entries.push_back(registration<ChanceExecuteAfterDamage>());
    entries.push_back(registration<ChanceCastEnemyHealthDamage>());
    entries.push_back(registration<SlidingAttack>());
    entries.push_back(registration<MissingHealthAttackDamage>());
    entries.push_back(registration<ChanceSpiralBleedAttack>());
    entries.push_back(registration<FastRangedAttack>());
    entries.push_back(registration<FanWaveCast>());
    entries.push_back(registration<ChanceHitTrackingAttack>());
    entries.push_back(registration<BlinkAttack>());
    entries.push_back(registration<ReturningUltimateBlink>());
    entries.push_back(registration<CastClones>());
    entries.push_back(registration<MpRatioDamage>());
    entries.push_back(registration<BouncingAttacks>());
    entries.push_back(registration<AdditionalUltimateProjectiles>());
    entries.push_back(registration<DeathExplosionTracking>());
}

}    // namespace KysChess::GameplayEffects
