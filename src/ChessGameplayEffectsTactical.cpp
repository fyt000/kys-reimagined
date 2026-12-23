#include "ChessGameplayEffectsTactical.h"

#include "ChessGameplayEffectInternal.h"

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
                .mainProjectile = false,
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
            return std::format("一次出招命中至少{}名敵人後，全隊速度{:+}%，持續{}；重複觸發刷新持續時間",
                               命中人數,
                               速度百分比,
                               style.duration(持續幀數));
        }
        return std::format("單次出招命中≥{}敵：全隊速度{:+}%，{}", 命中人數, 速度百分比, style.duration(持續幀數));
    }
};

struct ShareAllyDamageArea : EffectFields
{
    static constexpr std::string_view Name = "友軍傷害分擔區域";
    int 半徑格數 = field({"半徑格數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 轉移減傷百分比 = field({"轉移減傷百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {CreateAreaAction{.radiusTiles = {.flat = 半徑格數},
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
                "出招建立半徑{}格的區域，持續{}；替區域內友軍承受傷害，轉移傷害減少{}%"
                "；不替自身分擔，分擔傷害不再連鎖分擔；來源死亡時區域消失",
                半徑格數,
                style.duration(持續幀數),
                轉移減傷百分比);
        }
        return std::format("出招：半徑{}格，{}；代友軍承傷，轉移傷害-{}%",
                           半徑格數,
                           style.duration(持續幀數),
                           轉移減傷百分比);
    }
};

struct HitDisruptionArea : EffectFields
{
    static constexpr std::string_view Name = "命中減速干擾區域";
    int 半徑格數 = field({"半徑格數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 速度百分比 = field({"速度百分比", -1000000, 1000000});
    int 彈速百分比 = field({"彈速百分比", -1000000, 1000000});
    int 落空機率百分比 = field({"落空機率百分比", 0, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainProjectileBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {CreateAreaAction{.radiusTiles = {.flat = 半徑格數},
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
                "命中：半徑{}格，{}內敵人速度{:+}%、彈速{:+}%並禁止追蹤，可被閃避的攻擊有{}%機率落空",
                半徑格數, style.duration(持續幀數), 速度百分比, 彈速百分比, 落空機率百分比);

        return std::format(
            "命中建立半徑{}格的區域，持續{}。區域內敵人速度{:+}%，敵方彈速{:+}%，並禁止追蹤。區域內敵人可被閃避的攻擊有{}%機率落空",
            半徑格數,
            style.duration(持續幀數),
            速度百分比,
            彈速百分比,
            落空機率百分比);
    }
};

struct ProtectiveArea : EffectFields
{
    static constexpr std::string_view Name = "格擋抗退護陣";
    int 半徑格數 = field({"半徑格數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 格擋百分比 = field({"格擋百分比", -1000000, 1000000});
    int 敵方傷害百分比 = field({"敵方傷害百分比", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {CreateAreaAction{.radiusTiles = {.flat = 半徑格數},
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
                "出招建立半徑{}格的護陣，持續{}；友軍格擋率{:+}%且免疫擊退，敵人造成傷害{:+}%；來源死亡時護陣消失",
                半徑格數,
                style.duration(持續幀數),
                格擋百分比,
                敵方傷害百分比);
        }
        return std::format("出招：護陣半徑{}格，{}；友軍格擋{:+}%、免擊退，敵人傷害{:+}%",
                           半徑格數,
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
    static constexpr std::string_view Name = BeforeDamage ? "主彈命中弱化傷害" : "命中削弱敵方傷害";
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
            return {{.event = EffectEvent::MainProjectileBeforeDamage,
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
        return std::format("{}時有{}%機率使{}攻速-{}%，持續{}（同來源不疊加）",
            Trigger.eventLabel, 機率百分比, Trigger.targetLabel, 攻速降低百分比, context.duration(持續幀數));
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
    std::string describe(EffectDescriptionContext) const
    {
        return "將生命比例最低且不高於25%的友軍挪至安全處（自身留在原地），我方首次救援另回復10%最大生命並無敵0.17秒。牽引生命比例最低的敵人至身旁再發出環形氣勁，我方首次施展另使其眩暈0.83秒";
    }
};

struct SynergyTier
{
    SynergyMechanic mechanic;
    int tier;
    std::string_view name;
    std::string_view description;
};

template <const SynergyTier& Tier>
struct SynergyEffect : EffectFields
{
    static constexpr auto Name = Tier.name;
    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ConfigureSynergyAction{Tier.mechanic, Tier.tier}}}};
    }
    std::string describe(EffectDescriptionContext) const { return std::string(Tier.description); }
};

constexpr SynergyTier Disguise2{SynergyMechanic::Disguise, 2, "冒名頂替",
    "穿戴裝備時可冒充原主，啟動該裝備所有角色專屬戰鬥效果，不借用專屬羈絆點數"};
constexpr SynergyTier Feud2{SynergyMechanic::Feud, 2, "患難與共",
    "成員被敵方武功擊傷時，生命比例最低的另一名成員也獲得該次基礎受傷回內，每招限首次擊傷"};
constexpr SynergyTier Feud4{SynergyMechanic::Feud, 4, "恩仇了斷",
    "保留患難與共。敵人以武功擊傷成員時獲得仇印。我方擊殺任一仇敵時，生命比例最低的兩名成員各回復22%最大生命，清除所有仇印"};
constexpr SynergyTier Frost3{SynergyMechanic::Frost, 3, "寒氣入體",
    "主擊命中疊加寒氣，每招每敵限一次。滿3層嘗試冰封0.75秒，另造成最大生命7.5%的效果傷害（上限150），4秒內不再累積"};
constexpr SynergyTier Frost5{SynergyMechanic::Frost, 5, "冰封連環",
    "主擊命中疊加寒氣，每招每敵限一次。滿2層嘗試冰封1秒，另造成最大生命10%的效果傷害（上限200），4秒內不再累積。冰封自然結束時向3格內其他敵人散發1層寒氣"};
constexpr SynergyTier NineYin2{SynergyMechanic::NineYin, 2, "分卷同修",
    "原有近戰或環形普攻持上卷，武功承傷降低30%。其餘持下卷，每招首名命中且無內傷的敵人，下次出招反噬威力6%（至少20）。施展絕招時換卷並雙卷合璧1.5秒"};
constexpr SynergyTier NineYin4{SynergyMechanic::NineYin, 4, "雙卷合璧",
    "原有近戰或環形普攻持上卷，武功承傷降低35%。其餘持下卷，每招首名命中且無內傷的敵人，下次出招反噬威力9%（至少30）。施展絕招時自身換卷，全體傳人雙卷合璧2秒"};
constexpr SynergyTier Protector2{SynergyMechanic::Protector, 2, "同門相護",
    "首徒及與其共同啟用其他羈絆的友軍，格擋率提高15個百分點，不疊加"};
constexpr SynergyTier Protector4{SynergyMechanic::Protector, 4, "守望相助",
    "首徒及與其共同啟用其他羈絆的友軍，格擋率提高25個百分點，免受側擊與背擊的方位加成傷害，不疊加"};
constexpr SynergyTier Escape2{SynergyMechanic::Escape, 2, "避禍",
    "生命不高於50%時免受敵方普攻與絕招的波及。直接指定該成員的攻擊仍可命中"};
constexpr SynergyTier Ensemble2{SynergyMechanic::Ensemble, 2, "博學多才",
    "和聲：自主出招時有25%機率使全隊回復9內力。合奏：成員每合計出招4次（含自動絕招），對所有敵人造成其當前生命2%的效果傷害"};
constexpr SynergyTier Ensemble4{SynergyMechanic::Ensemble, 4, "藝絕當世",
    "和聲：自主出招時有25%機率使全隊回復16內力。合奏：成員每合計出招4次（含自動絕招），對所有敵人造成其當前生命2%的效果傷害，全隊護盾至少提高至50點"};
constexpr SynergyTier Ensemble6{SynergyMechanic::Ensemble, 6, "四藝合鳴",
    "和聲：自主出招時有25%機率使全隊回復16內力。合奏：成員每合計出招4次（含自動絕招），對所有敵人造成其當前生命2%的效果傷害，全隊護盾至少提高至50點。生命比例最低的兩名友軍立即準備下次出招，各淨化1項負面效果"};
constexpr SynergyTier ReturnWind4{SynergyMechanic::ReturnWind, 4, "回風",
    "每第3招附帶回風（含自動絕招）。主擊命中主目標時，勁風從目標後方3格捲回發招處，對沿途敵人各造成發招時自身速度30%的效果傷害，每招限一次"};
constexpr SynergyTier ReturnWind6{SynergyMechanic::ReturnWind, 6, "無痕",
    "每第2招附帶回風（含自動絕招）。主擊命中主目標時，勁風從目標後方3格捲回發招處，對沿途敵人各造成發招時自身速度30%的效果傷害，每招限一次"};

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
    entries.push_back(registration<SynergyEffect<Disguise2>>());
    entries.push_back(registration<SynergyEffect<Feud2>>());
    entries.push_back(registration<SynergyEffect<Feud4>>());
    entries.push_back(registration<SynergyEffect<Frost3>>());
    entries.push_back(registration<SynergyEffect<Frost5>>());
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
