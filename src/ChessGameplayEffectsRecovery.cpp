#include "ChessGameplayEffectsRecovery.h"

#include "ChessGameplayEffectInternal.h"

namespace KysChess::GameplayEffects
{
namespace
{

struct CastSelfHeal : EffectFields
{
    static constexpr std::string_view Name = "出招治療自身";
    int 固定治療 = field({"固定治療", 0, 1000000, {}, 0});
    int 每星治療 = field({"每星治療", 0, 1000000, {}, 0});
    int 生命治療百分比 = field({"生命治療百分比", 0, 1000000, {}, 0});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {recoveryAmount(
                BattleResource::Hp, 固定治療, 每星治療, 生命治療百分比, EffectNumberBase::SourceMaxHp)}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("出招：回血{}", recoveryDescription(固定治療, 每星治療, 生命治療百分比));
    }
};

template <BattleResource Resource, bool Team = false>
struct CastShield : EffectFields
{
    static constexpr std::string_view Name = [] {
        if constexpr (Resource == BattleResource::Shield) return "出招護盾";
        if constexpr (Resource == BattleResource::StatusShield) return "出招狀態護盾";
        if constexpr (Team) return "出招全隊控制護盾";
        return "出招控制護盾";
    }();
    int 固定護盾 = field({"固定護盾", 0, 1000000, {}, 0});
    int 每星護盾 = field({"每星護盾", 0, 1000000, {}, 0});
    int 生命護盾百分比 = field({"生命護盾百分比", 0, 1000000, {}, 0}, Resource == BattleResource::Shield);

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = Team ? EffectSelectorKind::Allies : EffectSelectorKind::Self},
            .actions = {recoveryAmount(
                Resource, 固定護盾, 每星護盾, 生命護盾百分比)}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        const auto label = Resource == BattleResource::Shield ? "護盾"
            : Resource == BattleResource::StatusShield ? "狀態護盾" : "控制護盾";
        const auto amount = Resource == BattleResource::Shield
            ? recoveryDescription(固定護盾, 每星護盾, 生命護盾百分比)
            : recoveryDurationDescription(context, 固定護盾, 每星護盾);
        return std::format("出招：{}{}+{}", Team ? "全隊" : "", label, amount);
    }
};

template <bool Team>
struct CastCleanse : EffectFields
{
    static constexpr std::string_view Name = Team ? "出招全隊解控" : "出招淨化自身";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = Team ? EffectSelectorKind::Allies : EffectSelectorKind::Self},
            .actions = {Team ? RemoveStatusAction{.controlOnly = true} :
                               RemoveStatusAction{.negativeOnly = true}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if constexpr (Team) return "出招解除全隊的眩暈與冰封";
        return style == EffectDescriptionStyle::Compact ? "出招：清除負面" : "出招清除自身所有負面效果";
    }
};

struct CastRestoreAndHeal : EffectFields
{
    static constexpr std::string_view Name = "出招回內療癒";
    int 回復內力 = field({"回復內力", 0, 1000000});
    int 每星治療 = field({"每星治療", 0, 1000000});
    int 友軍數 = field({"友軍數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        const auto restore = [&](EffectSelector selector)
        {
            return EffectRule{.event = EffectEvent::AttackCommitted, .selector = selector, .actions = {
                ChangeResourceAction{.resource = BattleResource::Mp, .amount = {.flat = 回復內力}},
                ChangeResourceAction{.amount = {.base = EffectNumberBase::SourceStar, .percent = 每星治療 * 100},
                    .healRequiresFullMp = true},
            }};
        };
        return {restore({}), restore({.kind = EffectSelectorKind::LowestMpAllies,
            .count = 友軍數, .excludeOwner = true})};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時，自身與內力最低的{}名友軍回復{}內力；回復後滿內力者再回復每星{}"
                "生命；不包含自身在友軍名額內，先回內再判斷是否滿內",
                友軍數,
                回復內力,
                每星治療);
        }
        return std::format(
            "出招：自身及內力最低{}名友軍回{}內，滿內者每星回{}血", 友軍數, 回復內力, 每星治療);
    }
};

struct CastStackPureDamage : EffectFields
{
    static constexpr std::string_view Name = "出招疊加純粹傷害";
    int 每次層數 = field({"每次層數", 1, 1000});
    int 層數上限 = field({"層數上限", 1, 1000});
    int 每層純粹傷害 = field({"每層純粹傷害", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto behavior = statusBehavior({{
            .event = EffectEvent::HitBeforeDamage,
            .observation = EffectObservationScope::StatusHolderEventSource,
            .selector = {EffectSelectorKind::HitTarget},
            .actions = {DealDamageAction{.amount = {.flat = 每層純粹傷害,
                .statusScale = StatusNumberScale::PerContributionLayer}, .kind = BattleDamageKind::Pure}},
        }});
        return {{.event = EffectEvent::AttackCommitted,
            .actions = {stackingStatus(BattleStatusKind::TrueQi, 每次層數, 層數上限, std::move(behavior))}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：疊{}層，上限{}層；每層命中+{}純粹傷害", 每次層數, 層數上限, 每層純粹傷害);

        return std::format("出招疊{}層（上限{}）；每層命中+{}純粹傷害；此來源獨立累積層數",
            每次層數, 層數上限, 每層純粹傷害);
    }
};

struct CastTeamMp : EffectFields
{
    static constexpr std::string_view Name = "出招全隊回內";
    int 回復內力 = field({"回復內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .actions = {
                ChangeResourceAction{.resource = BattleResource::Mp, .amount = EffectNumber{.flat = 回復內力}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：全隊回{}內", 回復內力);
        return std::format("出招時全隊回復{}內力", 回復內力);
    }
};

struct TransferEnemyMp : EffectFields
{
    static constexpr std::string_view Name = "奪內援助友軍";
    int 轉移內力 = field({"轉移內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::HighestMpEnemy},
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp,
                .amount = EffectNumber{.flat = 轉移內力},
                .kind = ResourceChangeKind::Transfer,
                .transferDestination = EffectSelector{.kind = EffectSelectorKind::LowestMpAllies, .count = 1}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("出招時，從內力最高的敵人轉移{}內力給內力最低的友軍", 轉移內力);
        }
        return std::format("出招：轉移{}內力，敵方最高→友方最低", 轉移內力);
    }
};

struct HealAndCleanseLowest : EffectFields
{
    static constexpr std::string_view Name = "治療淨化低血友軍";
    int 友軍數 = field({"友軍數", 1, 1000000});
    int 固定治療 = field({"固定治療", 0, 1000000, {}, 0});
    int 每星治療 = field({"每星治療", 0, 1000000, {}, 0});
    int 生命治療百分比 = field({"生命治療百分比", 0, 1000000});
    int 淨化數 = field({"淨化數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::LowestHpAllies, .count = 友軍數},
            .actions = {recoveryAmount(BattleResource::Hp, 固定治療, 每星治療, 生命治療百分比),
                RemoveStatusAction{.negativeOnly = true, .count = 淨化數}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        return std::format("出招：血比最低{}名友軍，回血{}，清除{}個負面{}", 友軍數,
            recoveryDescription(固定治療, 每星治療, 生命治療百分比), 淨化數,
            style == EffectDescriptionStyle::Full ? "；優先清除剩餘時間最長的負面效果" : "");
    }
};

struct CastDamageShield : EffectFields
{
    static constexpr std::string_view Name = "出招傷害轉盾";
    int 一星護盾轉換百分比 = field({"一星護盾轉換百分比", 0, 1000000});
    int 每升星增加百分點 = field({"每升星增加百分點", 0, 1000000});

    ApplyRecordedMaximumAction conversion() const
    {
        return {.percent = 一星護盾轉換百分比, .percentPerExtraStar = 每升星增加百分點, .asShield = true};
    }

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
                    .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AttackDamage},
                    .actions = {RecordMaximumDamageAction{}}},
            EffectRule{.event = EffectEvent::CastSettled, .actions = {conversion()}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
        {
            const auto rate = conversion();
            return std::format("出招結束：單次最高生命傷害的{}%／{}%／{}%轉為護盾",
                rate.percentAtStar(1), rate.percentAtStar(2), rate.percentAtStar(3));
        }
        return std::format("出招結束時，取本次命中使敵人損失生命的最高值，按比例轉為護盾。一星為{}%，每升一星增加{}個百分點",
            一星護盾轉換百分比, 每升星增加百分點);
    }
};

struct HealRemovePoisonBleed : EffectFields
{
    static constexpr std::string_view Name = "治療解毒止血";
    int 友軍數 = field({"友軍數", 1, 1000000});
    int 生命治療百分比 = field({"生命治療百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::LowestHpAllies, .count = 友軍數},
            .actions = {ChangeResourceAction{
                            .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命治療百分比}},
                RemoveStatusAction{.statuses = {BattleStatusKind::Poison}},
                RemoveStatusAction{.statuses = {BattleStatusKind::Bleed}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
            "出招時，生命比例最低的{}名友軍回復最大生命的{}%，並移除中毒與流血", 友軍數, 生命治療百分比);
        }
        return std::format(
            "出招：血比最低{}名友軍回血上限{}%，解毒、止血", 友軍數, 生命治療百分比);
    }
};

struct ReceivedDamageShield : EffectFields
{
    static constexpr std::string_view Name = "承傷蓄力護盾";
    int 護盾轉換百分比 = field({"護盾轉換百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
                .actions = {ApplyRecordedMaximumAction{
                    .percent = 護盾轉換百分比, .asShield = true}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "記下自上次施放絕招以來單次受擊損失生命的最高值，施放絕招時將記錄值的{}%轉為護盾並重新記錄。護盾吸收的傷害不計入",
                護盾轉換百分比);
        }
        return std::format("記下單次受擊損失生命的最高值，下次施放絕招時將其{}%轉為護盾", 護盾轉換百分比);
    }
};

struct SkillLifeSteal : EffectFields
{
    static constexpr std::string_view Name = "技能生命傷害吸血";
    int 吸血百分比 = field({"吸血百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AttackDamage},
            .actions = {ChangeResourceAction{
                .amount = EffectNumber{.base = EffectNumberBase::FinalHpDamage, .percent = 吸血百分比}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("攻擊吸血{}%，生命回復量按目標實際損失的生命計算", 吸血百分比);
        }
        return std::format("攻擊吸血{}%", 吸血百分比);
    }
    std::string describeWithGlossary(EffectDescriptionContext context) const
    {
        return describe(context.withStyle(EffectDescriptionStyle::Compact));
    }
};

struct OnHitRecovery
{
    std::string_view name;
    std::string_view resourceName;
    BattleResource resource;
    EffectHealKind healKind = EffectHealKind::Direct;
};

constexpr OnHitRecovery recoverMp{"命中回內", "內力", BattleResource::Mp};
constexpr OnHitRecovery recoverHp{"命中回血", "生命", BattleResource::Hp, EffectHealKind::OnHit};

template<const OnHitRecovery& Recovery>
struct HitRecovery : EffectFields
{
    static constexpr auto Name = Recovery.name;
    int 回復量 = field({Recovery.resourceName, 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::DamageResolved,
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AcceptedHit},
            .actions = {ChangeResourceAction{.resource = Recovery.resource,
                .amount = {.flat = 回復量}, .healKind = Recovery.healKind}}}};
    }

    std::string describe(EffectDescriptionContext) const
    {
        return std::format("命中時回復{}{}", 回復量, Recovery.resourceName);
    }
};

struct PeriodicHealthRecovery : EffectFields
{
    static constexpr std::string_view Name = "定時生命回復";
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});
    int 生命百分比 = magnitude({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .intervalFrames = 間隔幀數,
            .actions = {ChangeResourceAction{
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比},
                .healKind = EffectHealKind::Regeneration}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每{}回復自身最大生命的{}%", context.duration(間隔幀數), 生命百分比);
    }
};

template <bool Berserk = false>
struct LowHealthEmergencyHeal : EffectFields
{
    static constexpr std::string_view Name = Berserk ? "低血緊急回血狂暴" : "低血緊急回血";
    int 生命門檻百分比 = field({"生命門檻百分比", 0, 100});
    int 治療生命百分比 = field({"治療生命百分比", 0, 1000000});
    int 暴擊百分比 = field({"暴擊百分比", 0, 1000000}, Berserk);
    int 攻速加成百分比 = field({"攻速加成百分比", 0, 1000000}, Berserk);
    int 吸血百分比 = field({"吸血百分比", 0, 1000000}, Berserk);
    int 持續幀數 = field({"持續幀數", 1, 1000000}, Berserk);

    std::vector<EffectRule> buildRules() const
    {
        std::vector<EffectAction> actions{ChangeResourceAction{
            .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 治療生命百分比}}};
        if constexpr (Berserk)
        {
            auto berserk = berserkActions(暴擊百分比, 攻速加成百分比, 吸血百分比, 持續幀數, true);
            actions.insert(actions.end(), std::make_move_iterator(berserk.begin()), std::make_move_iterator(berserk.end()));
        }
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .conditions = {SourceHpRatioBelowCondition{.percent = 生命門檻百分比}},
            .maxActivations = 1,
            .actions = std::move(actions)}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        auto text = std::format("每戰生命首次低於{}%時，回復最大生命的{}%", 生命門檻百分比, 治療生命百分比);
        if constexpr (Berserk)
            text += "，" + berserkDescription(context, 暴擊百分比, 攻速加成百分比, 吸血百分比, 持續幀數);
        return text;
    }
};

struct StarSiphon : EffectFields
{
    static constexpr std::string_view Name = "命中吸星";

    std::array<int, 3> byStar(std::string_view one, std::string_view two, std::string_view three)
    {
        return {field({one, 1, 10000}), field({two, 1, 10000}), field({three, 1, 10000})};
    }

    StarSiphonAction siphon{
        .drain = byStar("一星奪內", "二星奪內", "三星奪內"),
        .restoreLimit = byStar("一星回內上限", "二星回內上限", "三星回內上限"),
        .hpPerMp = byStar("一星每點回血", "二星每點回血", "三星每點回血"),
        .attackPerMp = byStar("一星每點加攻", "二星每點加攻", "三星每點加攻"),
        .attackLimit = byStar("一星攻擊上限", "二星攻擊上限", "三星攻擊上限"),
    };

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::HitBeforeDamage,
            .selector = {EffectSelectorKind::HitTarget},
            .conditions = {IsUltimateCondition{}},
            .activationLimit = EffectActivationLimit{.scope = EffectActivationScope::PerCastPerTarget, .maxEvaluations = 1},
            .actions = {siphon}}};
    }

    std::string describe(EffectDescriptionContext style) const
    {
        const auto ranks = [](const auto& v) { return std::format("{}/{}/{}", v[0], v[1], v[2]); };
        if (style == EffectDescriptionStyle::Compact)
            return std::format("每敵奪{}內，每招最多回{}內；每點回{}血、+{}攻，上限{}攻",
                ranks(siphon.drain), ranks(siphon.restoreLimit), ranks(siphon.hpPerMp),
                ranks(siphon.attackPerMp), ranks(siphon.attackLimit));
        return std::format("每招首次命中各敵人時奪取{}點內力，每招最多回復{}點內力。"
            "每實際奪取1點內力，回復{}點生命，攻擊增加{}點，整場最多增加{}點攻擊",
            ranks(siphon.drain), ranks(siphon.restoreLimit), ranks(siphon.hpPerMp),
            ranks(siphon.attackPerMp), ranks(siphon.attackLimit));
    }
};

struct HitStealMp : EffectFields
{
    static constexpr std::string_view Name = "命中奪內";
    int 內力 = field({"內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AcceptedHit},
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp,
                .amount = EffectNumber{.flat = 內力},
                .kind = ResourceChangeKind::Drain}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("命中時從目標奪取{}內力", 內力);
    }
};

struct KillHeal : EffectFields
{
    static constexpr std::string_view Name = "擊殺回血";
    int 生命百分比 = magnitude({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::KilledTarget},
            .actions = {ChangeResourceAction{
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比},
                .healKind = EffectHealKind::KillReward}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("擊殺敵人時，回復自身最大生命的{}%", 生命百分比);
    }
};

struct HealingAura : EffectFields
{
    static constexpr std::string_view Name = "友軍治療光環";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});
    int 治療點數 = field({"治療點數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .selector = EffectSelector{.kind = EffectSelectorKind::UnitsInRadius,
                .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Ally,
                .excludeOwner = true},
            .intervalFrames = 間隔幀數,
            .actions = {
                ChangeResourceAction{.amount = EffectNumber{.flat = 治療點數}, .healKind = EffectHealKind::Aura}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每{}為{}單位內的其他友軍回復{}生命", context.duration(間隔幀數), 半徑單位, 治療點數);
    }
};

struct AttackSpeedAura : EffectFields
{
    static constexpr std::string_view Name = "友軍攻速光環";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 攻速百分比 = field({"攻速百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .selector = EffectSelector{.kind = EffectSelectorKind::UnitsInRadius,
                .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Ally,
                .excludeOwner = true},
            .intervalFrames = 間隔幀數,
            .initialIntervalFrames = 1,
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::AttackSpeed,
                .amount = EffectNumber{.flat = 攻速百分比},
                .operation = AttributeOperation::PercentagePointAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::KeepStrongest}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("使{}單位內其他友軍攻速+{}%（同來源不疊加）", 半徑單位, 攻速百分比);
    }
};

struct ChanceCastTeamMp : EffectFields
{
    static constexpr std::string_view Name = "機率出招全隊回內";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 內力 = field({"內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .chancePct = 機率百分比,
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp, .amount = EffectNumber{.flat = 內力}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("出招時有{}%機率使全隊各回復{}內力", 機率百分比, 內力);
    }
};

struct ChanceCastTeamShield : EffectFields
{
    static constexpr std::string_view Name = "機率出招全隊護盾";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 護盾點數 = field({"護盾點數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .chancePct = 機率百分比,
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = EffectNumber{.flat = 護盾點數},
                .kind = ResourceChangeKind::RefreshToAtLeast}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("出招時有{}%機率讓全隊每人的護盾至少達到{}點", 機率百分比, 護盾點數);
    }
};

struct HitAfflictedShield : EffectFields
{
    static constexpr std::string_view Name = "命中負面敵人護盾";
    int 生命百分比 = field({"生命百分比", 1, 1000000});
    int 護盾上限百分比 = field({"護盾上限百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::Self},
            .conditions = {EffectCheck::OwnerDealtDamage,
                EffectCheck::AcceptedHit,
                EffectCheck::EnemyHadNegativeStatus},
            .activationLimit =
                EffectActivationLimit{.scope = EffectActivationScope::PerCastPerTarget, .maxEvaluations = 1},
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = EffectNumber{.base = EffectNumberBase::SourceMaxHp, .percent = 生命百分比},
                .kind = ResourceChangeKind::Grant,
                .sourceShieldMaxHpPct = 護盾上限百分比}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每招首次命中有負面狀態的敵人時，獲得最大生命{}%的護盾，上限為最大生命的{}%",
            生命百分比, 護盾上限百分比);
    }
};

struct DeathHealMembers : EffectFields
{
    static constexpr std::string_view Name = "陣亡治療羈絆成員";
    int 生命百分比 = field({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::UnitDied,
            .selector = EffectSelector{.kind = EffectSelectorKind::ComboMembers, .team = EffectTeamFilter::Ally},
            .actions = {ChangeResourceAction{
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比, .minimum = 1},
                .healKind = EffectHealKind::DeathMedical,
                .healSourcePolicy = EffectHealSourcePolicy::AllowDead}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("陣亡時，其他羈絆成員各回復自身最大生命的{}%", 生命百分比);
    }
};

struct UltimateReleaseTeamHeal : EffectFields
{
    static constexpr std::string_view Name = "施放絕招後治療";
    int 生命 = field({"生命", 0, 1000000, {}, 0});
    int 每星治療 = field({"每星治療", 0, 1000000, {}, 0});

    std::vector<EffectRule> buildRules() const
    {
        auto heal = recoveryAmount(BattleResource::Hp, 生命, 每星治療, 0);
        heal.healKind = EffectHealKind::Team;
        return {EffectRule{.event = EffectEvent::UltimateCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .scheduledMpBarReleaseOnly = true,
            .actions = {heal}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("施放絕招後，全隊各回復{}生命", recoveryDescription(生命, 每星治療, 0));
    }
};

struct MelodyHealing : EffectFields
{
    static constexpr std::string_view Name = "琴音療傷";
    int 每星治療 = field({"每星治療", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::HitBeforeDamage,
            .selector = {.kind = EffectSelectorKind::LowestHpAllies, .count = 1},
            .conditions = {EffectCheck::FirstHitOnEnemy},
            .actions = {recoveryAmount(BattleResource::Hp, 0, 每星治療, 0)}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("琴音療傷：每命中一名不同敵人，我方血比最低者回血{}×星級", 每星治療);
        return std::format("琴音療傷：每命中一名不同敵人，立即為我方生命比例最低者回復{}×星級點生命。每招對每名敵人只觸發一次，可治療自身或重複治療同一人",
            每星治療);
    }
};

struct ChanceHitTeamHeal : EffectFields
{
    static constexpr std::string_view Name = "命中機率全隊回血";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 生命百分比 = field({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::Allies},
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AcceptedHit},
            .chancePct = 機率百分比,
            .actions = {ChangeResourceAction{
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比},
                .healKind = EffectHealKind::Team}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("命中時有{}使全隊各回復自身最大生命的{}%", context.hitChance(機率百分比), 生命百分比);
    }
};

struct CastDrainEnemyMp : EffectFields
{
    static constexpr std::string_view Name = "出招全敵扣內";
    int 內力 = field({"內力", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Enemies},
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp,
                .amount = EffectNumber{.flat = 內力},
                .kind = ResourceChangeKind::Remove}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("出招時使所有敵人各失去{}內力", 內力);
    }
};

struct OpeningMp : EffectFields
{
    static constexpr std::string_view Name = "開場內力";
    int 內力百分比 = field({"內力百分比", 1, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::BattleInitialized,
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp,
                .amount = {.base = EffectNumberBase::TargetMaxMp, .percent = 內力百分比},
                .kind = ResourceChangeKind::Grant}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("開場獲得內力上限的{}%", 內力百分比);
    }
};

struct InitialHealthShield : EffectFields
{
    static constexpr std::string_view Name = "開場生命護盾";
    int 生命百分比 = field({"生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                               .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命百分比},
                               .kind = ResourceChangeKind::Grant}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("開場獲得自身最大生命{}%的護盾", 生命百分比);
    }
};

struct ClearMelodyShield : EffectFields
{
    static constexpr std::string_view Name = "清音護心";
    int 出招次數 = field({"出招次數", 1, 1000});
    int 生命護盾百分比 = field({"生命護盾百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::LowestHpAllies, .count = 1},
            .everyNthEvent = 出招次數 == 1 ? 0 : 出招次數,
            .naturalCastsOnly = true,
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = EffectNumber{.base = EffectNumberBase::TargetMaxHp, .percent = 生命護盾百分比},
                .kind = ResourceChangeKind::Grant,
                .sourceShieldMaxHpPct = 生命護盾百分比,
                .activationLog = "清音護心"}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每自主出招{}次，為我方生命比例最低者補足其最大生命{}%的護盾，可選中自身",
            出招次數, 生命護盾百分比);
    }
};

struct BrahmaShield : EffectFields
{
    static constexpr std::string_view Name = "梵音護體";
    int 生命護盾百分比 = field({"生命護盾百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::UltimateCommitted,
            .naturalCastsOnly = true,
            .actions = {ChangeResourceAction{.resource = BattleResource::Shield,
                .amount = {.base = EffectNumberBase::TargetMaxHp, .percent = 生命護盾百分比},
                .kind = ResourceChangeKind::Grant,
                .sourceShieldMaxHpPct = 生命護盾百分比,
                .activationLog = "梵音護體"}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("自主施放絕招時，將此護盾補至自身最大生命的{}%", 生命護盾百分比);
    }
};

struct WitheringBloomMeditation : EffectFields
{
    static constexpr std::string_view Name = "枯榮禪境";
    int 減傷百分比 = field({"減傷百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 生命治療百分比 = field({"生命治療百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        const auto heal = ChangeResourceAction{.resource = BattleResource::Hp,
            .amount = {.base = EffectNumberBase::TargetMaxHp, .percent = 生命治療百分比},
            .kind = ResourceChangeKind::Restore,
            .activationLog = "枯榮禪境・榮"};
        return {EffectRule{.event = EffectEvent::UltimateCommitted,
                    .everyNthEvent = 2,
                    .eventOrdinalOffset = 1,
                    .naturalCastsOnly = true,
                    .actions = {ModifyAttributeAction{.attribute = BattleAttribute::DamageReduction,
                        .amount = {.flat = 減傷百分比},
                        .operation = AttributeOperation::PercentagePointAdd,
                        .durationFrames = 持續幀數,
                        .stack = EffectStackPolicy::Refresh}}},
            EffectRule{.event = EffectEvent::UltimateCommitted,
                .selector = {.kind = EffectSelectorKind::LowestHpAllies,
                    .count = 2,
                    .requiredTarget = EffectRequiredTarget::Self},
                .everyNthEvent = 2,
                .naturalCastsOnly = true,
                .actions = {heal}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("自主絕招交替觸發枯、榮。枯先觸發，減傷{}%持續{}。榮使自身與生命比例最低的另一名友軍各回復最大生命的{}%",
            減傷百分比, context.duration(持續幀數), 生命治療百分比);
    }
};

struct YangFingerSalvation : EffectFields
{
    static constexpr std::string_view Name = "一陽濟世";
    int 每名敵人治療百分比 = field({"每名敵人治療百分比", 1, 1000000});
    int 敵人數上限 = field({"敵人數上限", 1, 100});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::CastSettled,
            .selector = {.kind = EffectSelectorKind::LowestHpAllies, .count = 1},
            .conditions = {CastDistinctTargetCountAtLeastCondition{.count = 1}},
            .naturalCastsOnly = true,
            .actions = {ChangeResourceAction{.resource = BattleResource::Hp,
                .amount = {.base = EffectNumberBase::TargetMaxHp, .percent = 每名敵人治療百分比},
                .kind = ResourceChangeKind::Restore,
                .distinctHitLimit = 敵人數上限,
                .activationLog = "一陽濟世"}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("自主出招結束時，為我方生命比例最低者回血。每命中一名不同敵人，回復受療者最大生命的{}%，最多計{}名",
            每名敵人治療百分比, 敵人數上限);
    }
};

struct PoisonConversion : EffectFields
{
    static constexpr std::string_view Name = "化毒養身";
    int 毒傷轉化百分比 = field({"毒傷轉化百分比", 0, 100});
    int 治療上限窗口幀數 = field({"治療上限窗口幀數", 1, 1000000});
    int 治療上限生命百分比 = field({"治療上限生命百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{
            .actions = {ConfigurePoisonConversionAction{毒傷轉化百分比, 治療上限窗口幀數, 治療上限生命百分比}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("將自身造成的中毒傷害按{}%轉為回血，該次傷害扣除實際回復量。任意{}內最多回復自身最大生命的{}%",
            毒傷轉化百分比, context.duration(治療上限窗口幀數), 治療上限生命百分比);
    }
};

}    // namespace

void appendRecoveryEffects(std::vector<GameplayEffectRegistration>& entries)
{
    entries.push_back(registration<ClearMelodyShield>());
    entries.push_back(registration<BrahmaShield>());
    entries.push_back(registration<WitheringBloomMeditation>());
    entries.push_back(registration<YangFingerSalvation>());
    entries.push_back(registration<PoisonConversion>());
    entries.push_back(registration<CastSelfHeal>());
    entries.push_back(registration<CastShield<BattleResource::Shield>>());
    entries.push_back(registration<CastShield<BattleResource::StatusShield>>());
    entries.push_back(registration<CastShield<BattleResource::ControlShield>>());
    entries.push_back(registration<CastShield<BattleResource::ControlShield, true>>());
    entries.push_back(registration<CastCleanse<false>>());
    entries.push_back(registration<CastCleanse<true>>());
    entries.push_back(registration<CastRestoreAndHeal>());
    entries.push_back(registration<CastStackPureDamage>());
    entries.push_back(registration<CastTeamMp>());
    entries.push_back(registration<TransferEnemyMp>());
    entries.push_back(registration<HealAndCleanseLowest>());
    entries.push_back(registration<CastDamageShield>());
    entries.push_back(registration<HealRemovePoisonBleed>());
    entries.push_back(registration<ReceivedDamageShield>());
    entries.push_back(registration<SkillLifeSteal>());
    entries.push_back(registration<HitRecovery<recoverMp>>());
    entries.push_back(registration<PeriodicHealthRecovery>());
    entries.push_back(registration<LowHealthEmergencyHeal<>>());
    entries.push_back(registration<LowHealthEmergencyHeal<true>>());
    entries.push_back(registration<HitStealMp>());
    entries.push_back(registration<StarSiphon>());
    entries.push_back(registration<KillHeal>());
    entries.push_back(registration<HealingAura>());
    entries.push_back(registration<AttackSpeedAura>());
    entries.push_back(registration<ChanceCastTeamMp>());
    entries.push_back(registration<ChanceCastTeamShield>());
    entries.push_back(registration<HitRecovery<recoverHp>>());
    entries.push_back(registration<HitAfflictedShield>());
    entries.push_back(registration<DeathHealMembers>());
    entries.push_back(registration<UltimateReleaseTeamHeal>());
    entries.push_back(registration<MelodyHealing>());
    entries.push_back(registration<ChanceHitTeamHeal>());
    entries.push_back(registration<CastDrainEnemyMp>());
    entries.push_back(registration<OpeningMp>());
    entries.push_back(registration<InitialHealthShield>());
}

}    // namespace KysChess::GameplayEffects
