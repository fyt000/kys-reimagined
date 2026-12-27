#include "ChessGameplayEffectsTactical.h"

#include "ChessGameplayEffectInternal.h"
#include "ChessSynergyRules.h"
#include "battle/BattleLimits.h"

namespace KysChess::GameplayEffects
{
namespace
{

struct SevenStarVolley : EffectFields
{
    static constexpr std::string_view Name = "七星歸一";
    int 出招次數 = field({"出招次數", 2, 1000});
    int 武功威力 = field({"武功威力", 0, 1000000});
    int 特效編號 = field({"特效編號", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .observation = EffectObservationScope::ComboMemberEventSource,
            .selector = EffectSelector{.kind = EffectSelectorKind::OriginalAttackTarget},
            .everyNthEvent = 出招次數,
            .actions = {ModifyAttackAction{{.through = false,
                .tracking = true,
                .mainHit = false,
                .targets = AttackTargetPolicy::SelectedTargets,
                .propagation = CastPropagationPolicy::NoEffectRules,
                .addToBaseAttack = true,
                .damageKind = BattleDamageKind::Physical,
                .independentProjectile =
                    IndependentProjectile{
                        .visualEffectId = 特效編號, .speed = 18, .lifetimeFrames = 120, .magicPower = 武功威力},
                .activationLog = "七星歸一"}, EffectSelector{.kind = EffectSelectorKind::Self}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("羈絆成員合計每出招{}次，各向同一目標發出一道威力{}的追蹤劍氣，打擊傷害按各自攻擊與目標防禦計算", 出招次數, 武功威力);
    }
};

struct MemberDeathShield : EffectFields
{
    static constexpr std::string_view Name = "同羈絆陣亡補盾";
    int 陣亡人數 = field({"陣亡人數", 2, 1000});
    int 生命百分比 = field({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AllyDied,
            .conditions = {EffectCheck::EventTargetInCombo},
            .everyNthEvent = 陣亡人數,
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比},
                .kind = ResourceChangeKind::Grant}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每有{}名其他羈絆成員陣亡，自身獲得最大生命{}%的護盾", 陣亡人數, 生命百分比);
    }
};

struct MemberDeathAttribute : EffectFields
{
    static constexpr std::string_view Name = "同羈絆陣亡屬性加成";
    static constexpr std::array<std::string_view, 2> Choices{ "攻擊", "防禦" };
    int 屬性 = field({"屬性", 0, 1, Choices});
    int 點數 = field({"點數", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AllyDied,
            .conditions = {EffectCheck::EventTargetInCombo},
            .actions = {
                ModifyAttributeAction{.attribute = 屬性 == 0 ? BattleAttribute::Attack : BattleAttribute::Defence,
                    .amount = EffectNumber{.flat = 點數}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每有一名其他羈絆成員陣亡，自身{}{:+}", Choices[屬性], 點數);
    }
};

struct LastComboMemberBerserk : EffectFields
{
    static constexpr std::string_view Name = "最後羈絆成員狂暴";
    int 暴擊百分比 = field({"暴擊百分比", 0, 1000000});
    int 攻速加成百分比 = field({"攻速加成百分比", 0, 1000000});
    int 吸血百分比 = field({"吸血百分比", 0, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AllyDied,
            .selector = EffectSelector{.kind = EffectSelectorKind::ComboMembers, .team = EffectTeamFilter::Ally},
            .conditions = {EffectCheck::EventTargetInCombo, EffectCheck::LastLivingComboMember},
            .maxActivations = 1,
            .actions = berserkActions(暴擊百分比, 攻速加成百分比, 吸血百分比, 持續幀數)}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每戰首次成為最後存活的羈絆成員時，{}",
            berserkDescription(context, 暴擊百分比, 攻速加成百分比, 吸血百分比, 持續幀數));
    }
};

struct MultiTargetTeamHaste : EffectFields
{
    static constexpr std::string_view Name = "多目標命中加速";
    int 命中人數 = field({"命中人數", 1, 1000});
    int 速度百分比 = field({"速度百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastSettled,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .conditions = {CastDistinctTargetCountAtLeastCondition{.count = 命中人數}},
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::Speed,
                .amount = EffectNumber{.flat = 速度百分比},
                .operation = AttributeOperation::PercentAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("一次出招命中至少{}名敵人後，全隊輕功{:+}%，持續{}；重複觸發刷新持續時間",
                               命中人數,
                               速度百分比,
                               style.duration(持續幀數));
        }
        return std::format("單次出招命中≥{}敵：全隊輕功{:+}%，{}", 命中人數, 速度百分比, style.duration(持續幀數));
    }
};

struct ShareAllyDamageArea : EffectFields
{
    static constexpr std::string_view Name = "友軍傷害分擔區域";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 轉移減傷百分比 = field({"轉移減傷百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {CreateAreaAction{.radiusUnits = {.flat = 半徑單位},
                .anchor = AreaAnchor::FollowSourceUnit,
                .durationFrames = {.flat = 持續幀數},
                .sourceDeath = AreaSourceDeathPolicy::RemoveImmediately,
                .merge = AreaMergePolicy::RefreshSameSource,
                .modifiers = {AreaModifier{.kind = AreaModifierKind::DamageRedirect,
                    .relation = EffectTeamFilter::Ally,
                    .percent = 轉移減傷百分比}}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招建立半徑{}單位的區域，持續{}；替區域內友軍承受傷害，轉移傷害減少{}%"
                "；不替自身分擔，分擔傷害不再連鎖分擔；來源死亡時區域消失",
                半徑單位,
                style.duration(持續幀數),
                轉移減傷百分比);
        }
        return std::format("出招：半徑{}單位，{}；代友軍承傷，轉移傷害-{}%",
                           半徑單位,
                           style.duration(持續幀數),
                           轉移減傷百分比);
    }
};

struct HitDisruptionArea : EffectFields
{
    static constexpr std::string_view Name = "命中減速干擾區域";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 速度百分比 = field({"速度百分比", -1000000, 1000000});
    int 彈速百分比 = field({"彈速百分比", -1000000, 1000000});
    int 落空機率百分比 = field({"落空機率百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {CreateAreaAction{.radiusUnits = {.flat = 半徑單位},
                .durationFrames = {.flat = 持續幀數},
                .merge = AreaMergePolicy::RefreshSameSource,
                .modifiers = {AreaModifier{.relation = EffectTeamFilter::Enemy,
                                  .attribute = BattleAttribute::Speed,
                                  .amount = EffectNumber{.flat = 速度百分比}},
                    AreaModifier{.kind = AreaModifierKind::AttackSpawn,
                        .relation = EffectTeamFilter::Enemy,
                        .tracking = false,
                        .overlap = AreaOverlapPolicy::Any,
                        .trackingOverlap = AreaOverlapPolicy::Any},
                    AreaModifier{.kind = AreaModifierKind::AttackSpawn,
                        .relation = EffectTeamFilter::Enemy,
                        .speedPct = 彈速百分比,
                        .speedOverlap = AreaOverlapPolicy::KeepStrongest},
                    AreaModifier{.relation = EffectTeamFilter::Enemy,
                        .attribute = BattleAttribute::MissChance,
                        .amount = EffectNumber{.flat = 落空機率百分比},
                        .overlap = AreaOverlapPolicy::KeepStrongest}}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format(
                "主擊命中：半徑{}單位，{}內敵人輕功{:+}%、彈速{:+}%並禁止追蹤，可被閃避的攻擊有{}%機率落空",
                半徑單位, style.duration(持續幀數), 速度百分比, 彈速百分比, 落空機率百分比);

        return std::format(
            "主擊命中建立半徑{}單位的區域，持續{}。區域內敵人輕功{:+}%，敵方彈速{:+}%，並禁止追蹤。區域內敵人可被閃避的攻擊有{}%機率落空",
            半徑單位,
            style.duration(持續幀數),
            速度百分比,
            彈速百分比,
            落空機率百分比);
    }
};

struct ProtectiveArea : EffectFields
{
    static constexpr std::string_view Name = "格擋抗退護陣";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 格擋百分比 = field({"格擋百分比", -1000000, 1000000});
    int 敵方傷害百分比 = field({"敵方傷害百分比", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {CreateAreaAction{.radiusUnits = {.flat = 半徑單位},
                .anchor = AreaAnchor::FollowSourceUnit,
                .durationFrames = {.flat = 持續幀數},
                .sourceDeath = AreaSourceDeathPolicy::RemoveImmediately,
                .merge = AreaMergePolicy::RefreshSameSource,
                .modifiers = {AreaModifier{.relation = EffectTeamFilter::Ally,
                                  .attribute = BattleAttribute::BlockChance,
                                  .amount = EffectNumber{.flat = 格擋百分比}},
                    AreaModifier{.kind = AreaModifierKind::ForcedMoveImmunity,
                        .relation = EffectTeamFilter::Ally,
                        .blockedDirection = ForceMoveDirection::AwayFromSource,
                        .overlap = AreaOverlapPolicy::Any},
                    AreaModifier{.kind = AreaModifierKind::OutgoingDamage,
                        .relation = EffectTeamFilter::Enemy,
                        .percent = 敵方傷害百分比}}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招建立半徑{}單位的護陣，持續{}；友軍格擋率{:+}%且免疫擊退，敵人造成傷害{:+}%；來源死亡時護陣消失",
                半徑單位,
                style.duration(持續幀數),
                格擋百分比,
                敵方傷害百分比);
        }
        return std::format("出招：護陣半徑{}單位，{}；友軍格擋{:+}%、免擊退，敵人傷害{:+}%",
                           半徑單位,
                           style.duration(持續幀數),
                           格擋百分比,
                           敵方傷害百分比);
    }
};

struct LowHealthMemberTeamAttack : EffectFields
{
    static constexpr std::string_view Name = "成員低血全員增攻";
    int 生命門檻百分比 = field({"生命門檻百分比", 0, 100});
    int 攻擊百分比 = field({"攻擊百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .selector =
                EffectSelector{
                    .kind = EffectSelectorKind::ComboMembers, .team = EffectTeamFilter::Ally, .excludeOwner = true},
            .conditions = {SourceHpRatioBelowCondition{.percent = 生命門檻百分比}},
            .maxActivations = 1,
            .sharedCooldownFrames = 200,
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::Attack,
                .amount = EffectNumber{.flat = 攻擊百分比},
                .operation = AttributeOperation::PercentAdd,
                .durationFrames = 持續幀數}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每名成員每戰首次生命低於{}%時，其他羈絆成員攻擊{:+}%，持續{}",
            生命門檻百分比, 攻擊百分比, context.duration(持續幀數));
    }
};

template <bool BeforeDamage>
struct HitOutgoingDamagePenalty : EffectFields
{
    static constexpr std::string_view Name = BeforeDamage ? "主擊命中弱化傷害" : "命中削弱敵方傷害";
    int 傷害百分比 = field({"傷害百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        ModifyDamageAction penalty{.channel = DamageChannel::All, .amount = {.flat = 傷害百分比},
            .operation = DamageModifierOperation::PercentAdd, .durationFrames = 持續幀數};
        if constexpr (BeforeDamage)
        {
            penalty.stage = DamageModifierStage::Final;
            penalty.stack = EffectStackPolicy::Refresh;
            return {{.event = EffectEvent::MainHitBeforeDamage,
                .selector = {EffectSelectorKind::HitTarget}, .actions = {penalty}}};
        }
        return {{.event = EffectEvent::DamageResolved,
            .selector = {EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::PositiveHit},
            .actions = {penalty}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        if constexpr (BeforeDamage)
            return std::format("主擊命中時，目標造成的傷害{:+}%，持續{}", 傷害百分比, context.duration(持續幀數));
        return std::format("使目標損失生命時，目標造成的傷害{:+}%，持續{}，可疊加", 傷害百分比, context.duration(持續幀數));
    }
};

struct AdaptToAttacker : EffectFields
{
    static constexpr std::string_view Name = "適應攻擊者";
    int 每層承傷百分比 = field({"每層承傷百分比", -1000000, 1000000});
    int 層數上限 = field({"層數上限", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .observation = EffectObservationScope::EventTarget,
            .actions = {ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                .stage = DamageModifierStage::AfterDefense,
                .amount = EffectNumber{.flat = 每層承傷百分比},
                .operation = DamageModifierOperation::PercentAdd,
                .stack = EffectStackPolicy::AddStack,
                .stackLimit = 層數上限,
                .stackScope = EffectStackScope::EventSource}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每次受擊，自身受到該敵人的打擊傷害{:+}%，每名敵人最多{}層",
            每層承傷百分比, 層數上限);
    }
};

struct SlowTrigger
{
    std::string_view name;
    EffectCheck condition;
    EffectSelectorKind target;
    std::string_view eventLabel;
    std::string_view targetLabel;
};

constexpr SlowTrigger slowAttacker{
    "受擊降低敵方攻速", EffectCheck::OwnerReceivedDamage, EffectSelectorKind::SourceUnit, "受擊", "攻擊者"};
constexpr SlowTrigger slowDefender{
    "命中降低敵方攻速", EffectCheck::OwnerDealtDamage, EffectSelectorKind::HitTarget, "命中", "目標"};

template<const SlowTrigger& Trigger>
struct AttackSpeedPenalty : EffectFields
{
    static constexpr auto Name = Trigger.name;
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 攻速降低百分比 = field({"攻速降低百分比", 0, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::DamageResolved,
            .selector = {Trigger.target},
            .conditions = {Trigger.condition, EffectCheck::AcceptedHit,
                EffectCheck::AttackDamage, EffectCheck::TargetNotInvincible},
            .chancePct = 機率百分比,
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::AttackSpeed,
                .amount = {.flat = -攻速降低百分比},
                .operation = AttributeOperation::PercentagePointAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::KeepStrongest,
                .stackScope = EffectStackScope::SharedSourceAttribute}}}};
    }

    std::string describe(EffectDescriptionContext context) const
    {
        const auto chance = Trigger.condition == EffectCheck::OwnerDealtDamage
            ? context.hitChance(機率百分比) : std::format("{}%機率", 機率百分比);
        return std::format("{}時有{}使{}攻速-{}%，持續{}（同來源不疊加）",
            Trigger.eventLabel, chance, Trigger.targetLabel, 攻速降低百分比, context.duration(持續幀數));
    }
};

struct AdaptDodgeToAttacker : EffectFields
{
    static constexpr std::string_view Name = "對攻擊者累積閃避";
    int 每層閃避百分比 = field({"每層閃避百分比", -1000000, 1000000});
    int 層數上限 = field({"層數上限", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .observation = EffectObservationScope::EventTarget,
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::DodgeChance,
                .amount = EffectNumber{.flat = 每層閃避百分比},
                .stack = EffectStackPolicy::AddStack,
                .stackLimit = 層數上限,
                .stackScope = EffectStackScope::EventSource}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("受擊：對該敵閃避{:+}%，上限{}層", 每層閃避百分比, 層數上限);
        return std::format("每次受擊，對攻擊者的閃避率{:+}%，每名敵人最多{}層", 每層閃避百分比, 層數上限);
    }
};

struct WeakenStrongestEnemies : EffectFields
{
    static constexpr std::string_view Name = "壓制最強敵人";
    int 敵人數 = field({"敵人數", 1, 1000});
    int 攻擊點數 = field({"攻擊點數", -1000000, 1000000});
    int 防禦點數 = field({"防禦點數", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .selector = EffectSelector{.kind = EffectSelectorKind::StrongestEnemies, .count = 敵人數},
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::Attack,
                            .amount = EffectNumber{.flat = 攻擊點數},
                            .durationFrames = 1,
                            .stack = EffectStackPolicy::AddStack,
                            .stackLimit = 10},
                ModifyAttributeAction{.attribute = BattleAttribute::Defence,
                    .amount = EffectNumber{.flat = 防禦點數},
                    .durationFrames = 1,
                    .stack = EffectStackPolicy::AddStack,
                    .stackLimit = 10}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每名存活成員使最強的{}名敵人攻擊{:+}、防禦{:+}，依敵人費用與星級選定", 敵人數, 攻擊點數, 防禦點數);
    }
};

struct PeriodicFreeUltimate : EffectFields
{
    static constexpr std::string_view Name = "定時免費絕招";
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .intervalFrames = 間隔幀數,
            .actions = {AutoUltimateCastRequest{.announce = true}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每{}免費施放一次絕招", context.duration(間隔幀數));
    }
};

struct TransferRescue : EffectFields
{
    static constexpr std::string_view Name = "乾坤救援";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::UltimateCommitted, .actions = {TransferRescueAction{}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("將生命比例最低的友軍移至安全處（生命≤25%，自己不移動）。我方首次救援時，該友軍回復10%最大生命並無敵{}。"
            "將生命比例最低的敵人拉到身旁，再發出環形氣勁。我方首次拉人時，該敵人眩暈{}",
            context.duration(SynergyRules::rescueInvincibleFrames), context.duration(SynergyRules::pullStunFrames));
    }
};

struct ShareWeapons : EffectFields
{
    static constexpr std::string_view Name = "一劍雙傳";
    int 武器ID = field({"武器ID", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ConfigureSynergyAction{SynergyMechanic::ShareWeapons, 2, 武器ID}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return "任一成員裝備越女劍時，全體成員共享武器戰鬥效果及彼此的武器專屬效果";
        return "至少兩名不同角色出戰且其中一人裝備越女劍時，所有成員（含拜師傳承者）共享武器戰鬥效果及彼此的武器專屬效果。"
            "每名角色只提供一把武器，相同武器只生效一次，防具與羈絆點數不共享";
    }
};

struct DodgeCounter : EffectFields
{
    static constexpr std::string_view Name = "探海斬蛟";
    int 威力百分比 = field({"威力百分比", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyAttributeAction{.attribute = BattleAttribute::DodgeCounterPower,
            .amount = EffectNumber{.flat = 威力百分比}, .operation = AttributeOperation::PercentagePointAdd}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("探海斬蛟：成功閃避後，立即以普攻{}%威力反擊攻擊者。反擊不會引發連環反擊", 威力百分比);
    }
};

std::string describeNineYin(int tier, EffectDescriptionContext context, bool glossary)
{
    const auto rule = SynergyRules::nineYin(tier);
    const auto interval = context.duration(rule.volumeFrames);
    const auto combined = context.duration(rule.combinedFrames);
    if (context == EffectDescriptionStyle::Compact)
    {
        if (rule.share)
            return std::format("前{}雙卷合璧，之後每{}換卷，絕招使全體九陰傳人合璧{}，可使已有內傷的原目標眩暈{}",
                interval, interval, combined, context.duration(rule.stunFrames));
        return std::format("上卷起手，每{}換卷，上卷鍛骨減傷，下卷療傷並施加內傷，絕招使自身雙卷合璧{}", interval, combined);
    }

    auto text = rule.share ? std::format("開場雙卷合璧{}，之後從上卷起每{}換卷", interval, interval)
                           : std::format("開場用上卷，每{}換卷", interval);
    text += std::format("。上卷 · 易筋鍛骨　每次普攻使攻擊、防禦、輕功各+{}%，最多{}層"
        "。上卷 · 飛絮勁　受到的武功傷害降低{}%，受主擊時反施內傷"
        "。下卷 · 九陰療傷篇　普攻回復{}%最大生命，主擊命中施加內傷",
        rule.trainingPct, rule.trainingLimit, rule.reductionPct, rule.healPct);
    if (!glossary)
        text += std::format("。每招對同一敵人最多施加1層內傷，每人最多{}層。敵人下次出招後消耗全部內傷，每層造成該招威力{}%的效果傷害（至少{}點）",
            Battle::kInternalInjuryStackLimit, rule.injuryPct, rule.minimumDamage);
    text += std::format("。施放絕招時，{}雙卷合璧{}", rule.share ? "全體九陰傳人" : "自身", combined);
    if (rule.share)
        text += std::format("。移魂大法　絕招主擊使已有內傷的原目標眩暈{}，同一敵人每{}限一次",
            context.duration(rule.stunFrames), context.duration(rule.stunCooldown));
    return text;
}

struct SynergyTier
{
    SynergyMechanic mechanic;
    int tier;
    std::string_view name;

    std::string describe(EffectDescriptionContext context) const
    {
        using enum SynergyMechanic;
        switch (mechanic)
        {
        case Disguise:
            return "可借用自身裝備及共享武器的所有專屬效果";
        case Feud:
        {
            auto text = std::format("{}以武功輪流對同一敵人造成生命或護盾傷害時，若敵人仍存活，追加其最大生命{}%的效果傷害，"
                                    "接力雙方各回復自身最大生命{}%",
                tier == 4 ? "成員及與其共同啟用其他羈絆的友軍" : "成員", SynergyRules::feudDamagePct, SynergyRules::feudHealPct);
            if (tier == 4) text += std::format("及{}點內力", SynergyRules::feudFourMp);
            return text;
        }
        case ChillImmunity:
            return "免疫玄陰寒勁的寒氣累積、冰封與額外傷害";
        case Frost:
        {
            const auto rule = SynergyRules::frost(tier);
            auto text = std::format("主擊命中使敵人累積1層寒氣，每招對同一敵人限一次。滿{}層冰封{}，另造成目標最大生命{}%的效果傷害（最多{}點）。{}內不再累積寒氣",
                rule.layers, context.duration(rule.iceFrames), rule.damagePerThousand / 10.0, rule.damageCap,
                context.duration(rule.cooldownFrames));
            if (rule.spreadRadiusUnits)
                text += std::format("。冰封到期時，{}單位內其他敵人各加1層寒氣", rule.spreadRadiusUnits);
            return text;
        }
        case NineYin: return describeNineYin(tier, context, false);
        case Protector:
            return std::format("首徒及與其共同啟用其他羈絆的友軍格擋率+{}%{}，不疊加",
                SynergyRules::protectorBlockPct(tier), tier == 4 ? "，免受側擊、背擊的額外傷害" : "");
        case Escape:
            if (context == EffectDescriptionStyle::Compact)
                return std::format("生命≤50%時免受武功波及，避禍後{}內下一招武功傷害+{}%",
                    context.duration(SynergyRules::fortuneFrames), SynergyRules::fortuneDamagePct);
            return std::format("生命≤50%時，敵人的普攻與絕招若瞄準別人，就不會波及自己。避禍成功後獲得「因禍得福」，"
                "{}內下一招武功傷害+{}%，再次避禍刷新時間，不疊加", context.duration(SynergyRules::fortuneFrames),
                SynergyRules::fortuneDamagePct);
        case Ensemble:
        {
            auto text = std::format("普攻或內力滿時施放絕招，有25%機率讓全隊回復{}點內力。成員合計每出招{}次（含自動絕招），所有敵人各受到當前生命2%的效果傷害",
                SynergyRules::ensembleMp(tier), SynergyRules::ensembleInterval);
            if (tier >= 4) text += "，全隊護盾至少補至50點";
            if (tier == 6) text += "。同時，生命比例最低的兩名友軍立即準備下次出招，各淨化1項負面效果";
            return text;
        }
        case ReturnWind:
            return std::format("出招時有{}%機率觸發回風，對沿途敵人造成輕功{}%的效果傷害",
                SynergyRules::windChancePct(tier), SynergyRules::windDamagePct);
        }
        std::unreachable();
    }
};

template <const SynergyTier& Tier>
struct SynergyEffect : EffectFields
{
    static constexpr auto Name = Tier.name;
    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ConfigureSynergyAction{Tier.mechanic, Tier.tier}}}};
    }
    std::string describe(EffectDescriptionContext context) const { return Tier.describe(context); }
    std::string describeWithGlossary(EffectDescriptionContext context) const
    {
        if (Tier.mechanic == SynergyMechanic::NineYin && context == EffectDescriptionStyle::Full)
            return describeNineYin(Tier.tier, context, true);
        return {};
    }
};

constexpr SynergyTier Disguise2{SynergyMechanic::Disguise, 2, "冒名頂替"};
constexpr SynergyTier Feud2{SynergyMechanic::Feud, 2, "刀劍接力"};
constexpr SynergyTier Feud4{SynergyMechanic::Feud, 4, "同仇敵愾"};
constexpr SynergyTier Frost3{SynergyMechanic::Frost, 3, "寒氣入體"};
constexpr SynergyTier Frost5{SynergyMechanic::Frost, 5, "冰封連環"};
constexpr SynergyTier ChillImmunity{SynergyMechanic::ChillImmunity, 1, "寒氣免疫"};
constexpr SynergyTier NineYin2{SynergyMechanic::NineYin, 2, "分卷同修"};
constexpr SynergyTier NineYin4{SynergyMechanic::NineYin, 4, "雙卷合璧"};
constexpr SynergyTier Protector2{SynergyMechanic::Protector, 2, "同門相護"};
constexpr SynergyTier Protector4{SynergyMechanic::Protector, 4, "守望相助"};
constexpr SynergyTier Escape2{SynergyMechanic::Escape, 2, "避禍"};
constexpr SynergyTier Ensemble2{SynergyMechanic::Ensemble, 2, "博學多才"};
constexpr SynergyTier Ensemble4{SynergyMechanic::Ensemble, 4, "藝絕當世"};
constexpr SynergyTier Ensemble6{SynergyMechanic::Ensemble, 6, "四藝合鳴"};
constexpr SynergyTier ReturnWind4{SynergyMechanic::ReturnWind, 4, "回風"};
constexpr SynergyTier ReturnWind6{SynergyMechanic::ReturnWind, 6, "無痕"};

struct RevolvingGuard : EffectFields
{
    static constexpr std::string_view Name = "輪轉護身";
    int 開場層數 = field({"開場層數", 0, 1000});
    int 層數上限 = field({"層數上限", 1, 1000});
    int 減傷百分比 = field({"減傷百分比", 0, 100});
    int 回復間隔幀數 = field({"回復間隔幀數", 1, 1000000});
    int 每次回復層數 = field({"每次回復層數", 1, 1000});

    std::string_view parameterError() const
    {
        if (開場層數 > 層數上限) return "開場層數不可超出層數上限";
        return {};
    }

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{
            .actions = {ConfigureGuardChargesAction{開場層數, 層數上限, 減傷百分比, 回復間隔幀數, 每次回復層數}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("開場獲得{}層護身，上限{}層。受到直接攻擊時消耗1層減傷{}%，每{}回復{}層",
            開場層數, 層數上限, 減傷百分比, context.duration(回復間隔幀數), 每次回復層數);
    }
};

}    // namespace

void appendTacticalEffects(std::vector<GameplayEffectRegistration>& entries)
{
    entries.push_back(registration<RevolvingGuard>());
    entries.push_back(registration<SevenStarVolley>());
    entries.push_back(registration<MemberDeathShield>());
    entries.push_back(registration<MemberDeathAttribute>());
    entries.push_back(registration<LastComboMemberBerserk>());
    entries.push_back(registration<HitOutgoingDamagePenalty<true>>());
    entries.push_back(registration<MultiTargetTeamHaste>());
    entries.push_back(registration<ShareAllyDamageArea>());
    entries.push_back(registration<HitDisruptionArea>());
    entries.push_back(registration<ProtectiveArea>());
    entries.push_back(registration<LowHealthMemberTeamAttack>());
    entries.push_back(registration<HitOutgoingDamagePenalty<false>>());
    entries.push_back(registration<AdaptToAttacker>());
    entries.push_back(registration<AttackSpeedPenalty<slowAttacker>>());
    entries.push_back(registration<AttackSpeedPenalty<slowDefender>>());
    entries.push_back(registration<AdaptDodgeToAttacker>());
    entries.push_back(registration<WeakenStrongestEnemies>());
    entries.push_back(registration<PeriodicFreeUltimate>());
    entries.push_back(registration<TransferRescue>());
    entries.push_back(registration<ShareWeapons>());
    entries.push_back(registration<DodgeCounter>());
    entries.push_back(registration<SynergyEffect<Disguise2>>());
    entries.push_back(registration<SynergyEffect<Feud2>>());
    entries.push_back(registration<SynergyEffect<Feud4>>());
    entries.push_back(registration<SynergyEffect<Frost3>>());
    entries.push_back(registration<SynergyEffect<Frost5>>());
    entries.push_back(registration<SynergyEffect<ChillImmunity>>());
    entries.push_back(registration<SynergyEffect<NineYin2>>());
    entries.push_back(registration<SynergyEffect<NineYin4>>());
    entries.push_back(registration<SynergyEffect<Protector2>>());
    entries.push_back(registration<SynergyEffect<Protector4>>());
    entries.push_back(registration<SynergyEffect<Escape2>>());
    entries.push_back(registration<SynergyEffect<Ensemble2>>());
    entries.push_back(registration<SynergyEffect<Ensemble4>>());
    entries.push_back(registration<SynergyEffect<Ensemble6>>());
    entries.push_back(registration<SynergyEffect<ReturnWind4>>());
    entries.push_back(registration<SynergyEffect<ReturnWind6>>());
}

}    // namespace KysChess::GameplayEffects
