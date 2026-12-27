#include "ChessGameplayEffectsAttribute.h"

#include "ChessBattleTerms.h"
#include "ChessGameplayEffectInternal.h"

namespace KysChess::GameplayEffects
{
namespace
{

// Simple attribute bonuses share the same numeric inputs and descriptions.
struct BonusValue
{
    GameplayEffectParameter parameter;
    std::string_view suffix;
    bool doubled{};
};

constexpr BonusValue points{{"點數", -1000000, 1000000}, ""};
constexpr BonusValue percentage{{"百分比", -1000000, 1000000}, "%"};
constexpr BonusValue doubledPoints{points.parameter, points.suffix, true};
constexpr BonusValue doubledPercentage{percentage.parameter, percentage.suffix, true};

enum class BonusTrigger
{
    Opening,
    LastLivingAlly,
    Kill,
};

struct AttributeBonus
{
    std::string_view name;
    std::string_view label;
    BattleAttribute attribute;
    BonusValue value;
    AttributeOperation operation = AttributeOperation::FlatAdd;
    EffectSelectorKind target = EffectSelectorKind::Self;
    BonusTrigger trigger = BonusTrigger::Opening;
    std::string_view glossaryLabel;
};

constexpr AttributeBonus attributeBonuses[]{
    {"生命上限加成", "最大生命", BattleAttribute::MaxHp, doubledPoints},
    {"攻擊加成", "攻擊", BattleAttribute::Attack, doubledPoints},
    {"防禦加成", "防禦", BattleAttribute::Defence, doubledPoints},
    {"速度加成", "輕功", BattleAttribute::Speed, doubledPoints},
    {"生命上限百分比加成", "最大生命", BattleAttribute::MaxHp, doubledPercentage, AttributeOperation::PercentAdd},
    {"攻擊百分比加成", "攻擊", BattleAttribute::Attack, doubledPercentage, AttributeOperation::PercentAdd},
    {"防禦百分比加成", "防禦", BattleAttribute::Defence, doubledPercentage, AttributeOperation::PercentAdd},
    {"速度百分比加成", "輕功", BattleAttribute::Speed, percentage, AttributeOperation::PercentAdd},
    {"控制抗性加成", "控制抗性", BattleAttribute::ControlResistance, doubledPercentage, AttributeOperation::PercentagePointAdd},
    {"攻速加成", "攻速", BattleAttribute::AttackSpeed, doubledPercentage, AttributeOperation::PercentagePointAdd},
    {"回內加成", "內力回復量", BattleAttribute::MpRecoveryBonus, percentage, AttributeOperation::PercentagePointAdd},
    {"閃避率加成", "閃避率", BattleAttribute::DodgeChance, doubledPercentage},
    {"暴擊率加成", "暴擊率", BattleAttribute::CriticalChance, doubledPercentage},
    {"技能增傷", "武功傷害", BattleAttribute::SkillDamage, doubledPercentage},
    {"技能反彈加成", BattleTerms::skillDamageReturnRatio, BattleAttribute::SkillReflectPercent, doubledPercentage},
    {"格擋率加成", "格擋率", BattleAttribute::BlockChance, doubledPercentage},
    {"滑步機率加成", "滑步機率", BattleAttribute::DashChance, percentage},
    {"全隊生命加成", "全隊最大生命", BattleAttribute::MaxHp, points, AttributeOperation::FlatAdd, EffectSelectorKind::Allies},
    {"全隊攻擊加成", "全隊攻擊", BattleAttribute::Attack, points, AttributeOperation::FlatAdd, EffectSelectorKind::Allies},
    {"全隊防禦加成", "全隊防禦", BattleAttribute::Defence, points, AttributeOperation::FlatAdd, EffectSelectorKind::Allies},
    {"擊殺增加攻擊", "每擊殺一名敵人，攻擊", BattleAttribute::Attack, points,
        AttributeOperation::FlatAdd, EffectSelectorKind::Self, BonusTrigger::Kill},
    {"最後存活攻擊加成", "我方僅剩自身時，攻擊", BattleAttribute::Attack, percentage,
        AttributeOperation::PercentAdd, EffectSelectorKind::Self, BonusTrigger::LastLivingAlly},
    {"最後存活格擋加成", "我方僅剩自身時，格擋率", BattleAttribute::BlockChance, percentage,
        AttributeOperation::FlatAdd, EffectSelectorKind::Self, BonusTrigger::LastLivingAlly},
    {"格擋反招加成", "格擋並嘗試施放絕招反擊的機率", BattleAttribute::CounterUltimateBlockChance, percentage,
        AttributeOperation::FlatAdd, EffectSelectorKind::Self, BonusTrigger::Opening, "格擋反擊機率"},
    {"彈道反射", "受遠程彈道命中時，發出回擊彈道的機率", BattleAttribute::ProjectileReflectChance, percentage,
        AttributeOperation::FlatAdd, EffectSelectorKind::Self, BonusTrigger::Opening, BattleTerms::projectileCounterChance},
};

class AttributeBonusEffect final : public GameplayEffectDefinition
{
public:
    AttributeBonusEffect(const AttributeBonus& bonus, int amount) : bonus_(bonus), amount_(amount) {}

    std::string_view typeName() const override { return bonus_.name; }

    std::vector<EffectRule> buildRules() const override
    {
        ModifyAttributeAction modifier{.attribute = bonus_.attribute, .amount = {.flat = amount_},
            .operation = bonus_.operation};
        switch (bonus_.trigger)
        {
        case BonusTrigger::Opening:
            return {{.selector = {bonus_.target}, .actions = {modifier}}};
        case BonusTrigger::Kill:
            return {{.event = EffectEvent::DamageResolved,
                .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::KilledTarget},
                .actions = {modifier}}};
        case BonusTrigger::LastLivingAlly:
            modifier.durationFrames = 1;
            modifier.stack = EffectStackPolicy::Refresh;
            return {{.event = EffectEvent::FrameAdvanced,
                .conditions = {EffectCheck::LastLivingAlly}, .actions = {modifier}}};
        }
        std::unreachable();
    }

    std::vector<EffectRule> doubledRules() const override
    {
        if (!bonus_.value.doubled) return buildRules();
        const auto& field = bonus_.value.parameter;
        return AttributeBonusEffect(bonus_, std::clamp(amount_ * 2, field.minimum, field.maximum)).buildRules();
    }

    std::string describe(EffectDescriptionContext) const override
    {
        return std::format("{}{:+}{}", bonus_.label, amount_, bonus_.value.suffix);
    }

    std::string describeWithGlossary(EffectDescriptionContext) const override
    {
        if (bonus_.glossaryLabel.empty()) return {};
        return std::format("{}{:+}{}", bonus_.glossaryLabel, amount_, bonus_.value.suffix);
    }

private:
    const AttributeBonus& bonus_;
    int amount_;
};

// Attributes are selected from a fixed set of names; bonus operation is determined by attribute semantics.
constexpr std::array<std::string_view, 7> AttributeNames{
    "攻擊", "防禦", "速度", "格擋率", "閃避率", "暴擊率", "暴擊傷害"
};
constexpr std::array<BattleAttribute, 7> Attributes{
    BattleAttribute::Attack, BattleAttribute::Defence, BattleAttribute::Speed,
    BattleAttribute::BlockChance, BattleAttribute::DodgeChance,
    BattleAttribute::CriticalChance, BattleAttribute::CriticalDamage
};

ModifyAttributeAction percentAttribute(int attribute, int percent)
{
    return ModifyAttributeAction{.attribute = Attributes[attribute],
        .amount = EffectNumber{.flat = percent},
        .operation = attribute < 3 ? AttributeOperation::PercentAdd : AttributeOperation::PercentagePointAdd};
}

template <bool Team>
struct CastTemporaryAttribute : EffectFields
{
    static constexpr std::string_view Name = Team ? "出招全隊臨時屬性加成" : "出招臨時屬性加成";
    int 屬性 = field({"屬性", 0, 6, AttributeNames});
    int 百分比 = field({"百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto modifier = percentAttribute(屬性, 百分比);
        modifier.durationFrames = 持續幀數;
        modifier.stack = EffectStackPolicy::Refresh;
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = Team ? EffectSelectorKind::Allies : EffectSelectorKind::Self},
            .actions = {modifier}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：{}{}，{}", Team ? "全隊" : "", compactAttributeDescription(Attributes[屬性], 百分比, true), style.duration(持續幀數));

        return std::format("出招：{}{}{:+}%，持續{}{}", Team ? "全隊" : "", battleAttributeInfo(Attributes[屬性]).label,
            百分比, style.duration(持續幀數), style == EffectDescriptionStyle::Full ? "；重複施加刷新時間" : "");
    }
};

struct CastStackAttribute : EffectFields
{
    static constexpr std::string_view Name = "出招疊加屬性";
    int 屬性 = field({"屬性", 0, 6, AttributeNames});
    int 每層百分比 = field({"每層百分比", -1000000, 1000000});
    int 層數上限 = field({"層數上限", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        auto modifier = percentAttribute(屬性, 每層百分比);
        modifier.stack = EffectStackPolicy::AddStack;
        modifier.stackLimit = 層數上限;
        return {EffectRule{.event = EffectEvent::AttackCommitted, .actions = {modifier}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：{}，上限{}層", compactAttributeDescription(Attributes[屬性], 每層百分比, true), 層數上限);

        return std::format("出招：{}{:+}%，上限{}層", battleAttributeInfo(Attributes[屬性]).label, 每層百分比, 層數上限);
    }
};

struct HitDefencePenalty : EffectFields
{
    static constexpr std::string_view Name = "命中降低防禦";
    int 防禦百分比 = field({"防禦百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::Defence,
                .amount = EffectNumber{.flat = 防禦百分比},
                .operation = AttributeOperation::PercentAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("主擊命中使目標防禦{:+}%，持續{}，重複命中刷新時間", 防禦百分比, style.duration(持續幀數));
        }
        return std::format("主擊命中：目標{:+}%防，{}", 防禦百分比, style.duration(持續幀數));
    }
};

struct SwordAlliesSureHit : EffectFields
{
    static constexpr std::string_view Name = "御劍友軍必中";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::AlliesUsingMartialCategory,
                .requiredMartialCategory = EffectMartialCategory::Sword},
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::GuaranteedHit,
                .amount = EffectNumber{.flat = 1},
                .operation = AttributeOperation::Override,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時，友方御劍角色獲得必中，持續{}；無視閃避與格擋，仍受無敵與護盾限制；重複觸發刷新時間",
                style.duration(持續幀數));
        }
        return std::format("出招：御劍友軍必中{}", style.duration(持續幀數));
    }
    std::string describeWithGlossary(EffectDescriptionContext context) const
    {
        return std::format("出招時，友方御劍角色獲得必中，持續{}；重複觸發刷新時間", context.duration(持續幀數));
    }
};

template<EffectEvent Trigger>
struct TemporaryDamageReduction : EffectFields
{
    static constexpr bool onCast = Trigger == EffectEvent::AttackCommitted;
    static constexpr std::string_view Name = onCast ? "出招減傷" : "攔截敵彈減傷";
    int 減傷百分比 = field({"減傷百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = Trigger,
            .actions = {ModifyAttributeAction{.attribute = BattleAttribute::DamageReduction,
                .amount = EffectNumber{.flat = 減傷百分比},
                .operation = AttributeOperation::PercentagePointAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("{}傷害減免{:+}%，持續{}；重複觸發刷新持續時間",
                onCast ? "出招時" : "成功攔截敵方彈道後，自身", 減傷百分比, style.duration(持續幀數));
        }
        return std::format("{}：減傷{:+}%，{}", onCast ? "出招" : "攔截敵彈", 減傷百分比, style.duration(持續幀數));
    }
};

struct ScaledStat
{
    std::string_view name;
    std::string_view parameter;
    BattleAttribute attribute;
    std::string_view label;
    std::string_view abbreviation{};
};

constexpr ScaledStat teamAttack{"出招全隊攻擊加成", "每星攻擊", BattleAttribute::Attack, "攻擊", "攻"};
constexpr ScaledStat teamDefence{"出招全隊防禦加成", "每星防禦", BattleAttribute::Defence, "防禦", "防"};
constexpr ScaledStat comboAttack{"羈絆值攻擊加成", "每點攻擊", BattleAttribute::Attack, "攻擊"};
constexpr ScaledStat comboMaxHp{"羈絆值生命上限加成", "每點生命", BattleAttribute::MaxHp, "最大生命"};

template<const ScaledStat& Stat>
struct CastTeamBonus : EffectFields
{
    static constexpr auto Name = Stat.name;
    int 每星加成 = field({Stat.parameter, 0, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::AttackCommitted,
            .selector = {EffectSelectorKind::Allies},
            .actions = {ModifyAttributeAction{.attribute = Stat.attribute,
                .amount = {.base = EffectNumberBase::SourceStar, .percent = 每星加成 * 100},
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh}}}};
    }

    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
            return std::format("出招時全隊{}每星{:+}，持續{}；重複觸發刷新持續時間",
                Stat.label, 每星加成, style.duration(持續幀數));
        return std::format("出招：全隊+{}×星級{}，{}", 每星加成, Stat.abbreviation, style.duration(持續幀數));
    }
};

struct BurningArea : EffectFields
{
    static constexpr std::string_view Name = "持續傷害區域";
    int 基礎半徑單位 = field({"基礎半徑單位", 1, 1000000});
    int 每星半徑單位 = field({"每星半徑單位", 0, 1000000});
    int 基礎持續幀數 = field({"基礎持續幀數", 1, 1000000});
    int 每星持續幀數 = field({"每星持續幀數", 0, 1000000});
    int 每星傷害 = field({"每星傷害", 0, 1000000});
    int 每星目標生命上限百分比 = field({"每星目標生命上限百分比", 0, 100});
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .activationLimit = EffectActivationLimit{.scope = EffectActivationScope::PerCast, .maxEvaluations = 1},
            .actions = {CreateAreaAction{.radiusUnits = {.base = EffectNumberBase::SourceStar,
                                             .flat = 基礎半徑單位,
                                             .percent = 每星半徑單位 * 100},
                .anchor = AreaAnchor::HitPosition,
                .durationFrames = {.base = EffectNumberBase::SourceStar,
                    .flat = 基礎持續幀數,
                    .percent = 每星持續幀數 * 100},
                .sourceDeath = AreaSourceDeathPolicy::PersistUntilExpiry,
                .merge = AreaMergePolicy::Independent,
                .modifiers = {AreaModifier{.kind = AreaModifierKind::PeriodicDamage,
                    .relation = EffectTeamFilter::Enemy,
                    .amount = EffectNumber{.base = EffectNumberBase::SourceStar, .percent = 每星傷害 * 100},
                    .targetMaxHpPercent = {.base = EffectNumberBase::SourceStar,
                        .percent = 每星目標生命上限百分比 * 100},
                    .intervalFrames = 間隔幀數,
                    .overlap = AreaOverlapPolicy::Add}}}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        const auto radius = recoveryDescription(基礎半徑單位, 每星半徑單位, 0);
        const auto duration = recoveryDurationDescription(style, 基礎持續幀數, 每星持續幀數);
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("每招主擊首次命中時在目標位置建立半徑（{}）單位的火區，持續（{}）；每{}對各敵人造成（{}＋該敵人生命上限的{}%）×施法者星級的效果傷害；各火區獨立存在並疊加傷害，來源死亡後保留至到期",
                               radius,
                               duration,
                               style.duration(間隔幀數),
                               每星傷害, 每星目標生命上限百分比);
        }
        return std::format(
            "主擊首次命中：火區半徑（{}）單位，（{}）；每{}造成效果傷害（{}＋目標生命上限的{}%）×星級，可疊加、死亡後保留",
            radius, duration, style.duration(間隔幀數), 每星傷害, 每星目標生命上限百分比);
    }
};

struct FlatDamageReduction : EffectFields
{
    static constexpr std::string_view Name = "固定承傷修正";
    int 點數 = magnitude({"點數", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                               .channel = DamageChannel::All,
                               .amount = EffectNumber{.flat = 點數}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("每次承受傷害{:+}點", 點數);
    }
};

struct HitStackDamage : EffectFields
{
    static constexpr std::string_view Name = "命中疊加技能傷害";
    int 每層增傷百分比 = field({"每層增傷百分比", -1000000, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 層數上限 = field({"層數上限", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::HitBeforeDamage,
            .actions = {ModifyDamageAction{.stage = DamageModifierStage::AfterDefense,
                .amount = EffectNumber{.flat = 每層增傷百分比},
                .operation = DamageModifierOperation::PercentAdd,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::AddStack,
                .stackLimit = 層數上限}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每次命中使打擊傷害{:+}%，持續{}，最多{}層", 每層增傷百分比, context.duration(持續幀數), 層數上限);
    }
};

template<const ScaledStat& Stat>
struct ComboPointBonus : EffectFields
{
    static constexpr auto Name = Stat.name;
    int 每點加成 = field({Stat.parameter, 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::BattleInitialized,
            .actions = {ModifyAttributeAction{.attribute = Stat.attribute,
                .amount = EffectNumber{.base = EffectNumberBase::SourceComboPoints, .percent = 每點加成 * 100}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("此羈絆每有1點羈絆值，{}{:+}，超出最高門檻仍計入", Stat.label, 每點加成);
    }
};

struct CriticalAfterDodge : EffectFields
{
    static constexpr std::string_view Name = "閃避後必暴擊";

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyAttributeAction{.attribute = BattleAttribute::CriticalAfterDodge,
                               .amount = EffectNumber{.flat = 1}}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return "閃避後，下次命中必定暴擊";
    }
};

template <bool Percent, bool IncludeDefence = false>
struct LowHealthAttack : EffectFields
{
    static constexpr std::string_view Name = IncludeDefence
        ? (Percent ? "低血攻防百分比加成" : "低血攻防加成")
        : (Percent ? "低血攻擊百分比加成" : "低血攻擊加成");
    int 生命門檻百分比 = field({"生命門檻百分比", 0, 100});
    int 加成 = field({IncludeDefence ? (Percent ? "攻防百分比" : "攻防點數")
                                     : (Percent ? "攻擊百分比" : "攻擊點數"), -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        ModifyAttributeAction bonus{
            .attribute = BattleAttribute::Attack,
            .amount = EffectNumber{.flat = 加成},
            .operation = Percent ? AttributeOperation::PercentAdd : AttributeOperation::FlatAdd,
            .durationFrames = 1,
            .stack = EffectStackPolicy::Refresh};
        std::vector<EffectAction> actions{bonus};
        if constexpr (IncludeDefence)
        {
            bonus.attribute = BattleAttribute::Defence;
            actions.push_back(bonus);
        }
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .conditions = {SourceHpRatioBelowCondition{.percent = 生命門檻百分比}},
            .actions = std::move(actions)}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("生命低於{}%時，{}{:+}{}", 生命門檻百分比,
            IncludeDefence ? "攻擊與防禦各" : "攻擊", 加成, Percent ? "%" : "");
    }
};

struct ReceivedDamagePercent : EffectFields
{
    static constexpr std::string_view Name = "承傷百分比修正";
    int 百分比 = magnitude({"百分比", -1000000, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                               .channel = DamageChannel::All,
                               .amount = EffectNumber{.flat = 百分比},
                               .operation = DamageModifierOperation::PercentAdd}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("承受傷害{:+}%", 百分比);
    }
};

struct MinimumCriticalDamage : EffectFields
{
    static constexpr std::string_view Name = "暴擊傷害下限";
    int 百分比 = field({"百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyAttributeAction{.attribute = BattleAttribute::CriticalDamage,
                               .amount = EffectNumber{.flat = 百分比},
                               .operation = AttributeOperation::AtLeast}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("暴擊傷害至少為{}%", 百分比);
    }
};

struct MaxHitDamageCap : EffectFields
{
    static constexpr std::string_view Name = "單次承傷上限";
    int 生命百分比 = field({"生命百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                               .stage = DamageModifierStage::Final,
                               .channel = DamageChannel::All,
                               .amount = EffectNumber{.flat = 生命百分比},
                               .operation = DamageModifierOperation::CapSingleHitAtMaxHpPercent}}}};
    }
    std::string describe(EffectDescriptionContext) const
    {
        return std::format("單次承受傷害不超過自身最大生命的{}%", 生命百分比);
    }
};

struct MissingHealthBonus
{
    std::string_view name;
    GameplayEffectParameter parameter;
    DamageModifierOperation operation;
    std::string_view unit;
};

constexpr MissingHealthBonus flatReduction{"失血固定承傷修正", points.parameter, DamageModifierOperation::FlatAdd, "點"};
constexpr MissingHealthBonus percentReduction{"失血百分比承傷修正", percentage.parameter, DamageModifierOperation::PercentAdd, "%"};

template<const MissingHealthBonus& Bonus>
struct MissingHealthReduction : EffectFields
{
    static constexpr auto Name = Bonus.name;
    int 修正 = field(Bonus.parameter);

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::HitBeforeDamage,
            .observation = EffectObservationScope::EventTarget,
            .actions = {ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                .amount = {.base = EffectNumberBase::SourceMissingHpRatio, .percent = 修正 * 100},
                .operation = Bonus.operation}}}};
    }

    std::string describe(EffectDescriptionContext) const
    {
        return std::format("依失血比例{}受到的打擊傷害，最多{}{}", 修正 < 0 ? "減少" : "增加", std::abs(修正), Bonus.unit);
    }
};

}    // namespace

void appendAttributeEffects(std::vector<GameplayEffectRegistration>& entries)
{
    for (const auto& bonus : attributeBonuses)
    {
        entries.push_back({bonus.name, {bonus.value.parameter}, [&bonus](std::span<const int> values)
        {
            return std::make_shared<AttributeBonusEffect>(bonus, values.front());
        }});
    }
    entries.push_back(registration<CastTemporaryAttribute<false>>());
    entries.push_back(registration<CastTemporaryAttribute<true>>());
    entries.push_back(registration<CastStackAttribute>());
    entries.push_back(registration<HitDefencePenalty>());
    entries.push_back(registration<SwordAlliesSureHit>());
    entries.push_back(registration<TemporaryDamageReduction<EffectEvent::AttackCommitted>>());
    entries.push_back(registration<TemporaryDamageReduction<EffectEvent::ProjectileIntercepted>>());
    entries.push_back(registration<CastTeamBonus<teamAttack>>());
    entries.push_back(registration<CastTeamBonus<teamDefence>>());
    entries.push_back(registration<BurningArea>());
    entries.push_back(registration<FlatDamageReduction>());
    entries.push_back(registration<HitStackDamage>());
    entries.push_back(registration<ComboPointBonus<comboAttack>>());
    entries.push_back(registration<ComboPointBonus<comboMaxHp>>());
    entries.push_back(registration<CriticalAfterDodge>());
    entries.push_back(registration<LowHealthAttack<false>>());
    entries.push_back(registration<LowHealthAttack<true>>());
    entries.push_back(registration<LowHealthAttack<false, true>>());
    entries.push_back(registration<LowHealthAttack<true, true>>());
    entries.push_back(registration<ReceivedDamagePercent>());
    entries.push_back(registration<MinimumCriticalDamage>());
    entries.push_back(registration<MaxHitDamageCap>());
    entries.push_back(registration<MissingHealthReduction<flatReduction>>());
    entries.push_back(registration<MissingHealthReduction<percentReduction>>());
}

}    // namespace KysChess::GameplayEffects
