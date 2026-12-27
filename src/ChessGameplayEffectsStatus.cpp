#include "ChessGameplayEffectsStatus.h"

#include "ChessGameplayEffectInternal.h"

namespace KysChess::GameplayEffects
{
namespace
{

struct TransmitPower : EffectFields
{
    static constexpr std::string_view Name = "北冥傳功";
    int 每星傳功上限 = field({"每星傳功上限", 1, 100});

    std::vector<EffectRule> buildRules() const
    {
        const ApplyStatusAction charge{.status = BattleStatusKind::TransmittedPower,
            .stack = EffectStackPolicy::AddStack, .stackLimitPerStar = 每星傳功上限};
        auto inheritance = charge;
        inheritance.stacks = 0;
        inheritance.stacksPerStar = 每星傳功上限;
        return {
            {.id = {1}, .event = EffectEvent::UltimateCommitted,
                .selector = {.kind = EffectSelectorKind::Allies, .count = 1,
                    .tieBreak = EffectTieBreak::BattleRandom, .excludeOwner = true},
                .scheduledMpBarReleaseOnly = true, .actions = {charge}},
            {.id = {2}, .statusProducerFamilyRuleId = EffectRuleId{1}, .event = EffectEvent::UnitDied,
                .selector = {.kind = EffectSelectorKind::HighestCurrentHpAllies, .count = 1, .excludeOwner = true},
                .actions = {inheritance}},
            {.id = {3}, .statusProducerFamilyRuleId = EffectRuleId{1}, .event = EffectEvent::UltimateCommitted,
                .conditions = {EffectCheck::LastLivingAlly},
                .scheduledMpBarReleaseOnly = true, .actions = {charge}},
        };
    }

    std::string describe(EffectDescriptionContext context) const
    {
        if (context == EffectDescriptionStyle::Compact)
            return std::format("滿內出招隨機傳功給一名隊友，獨存時傳給自己，下次普攻改為免費絕招，陣亡時為生命值最高的隊友補滿傳功，每星上限{}次",
                每星傳功上限);
        return std::format("滿內施放絕招時，隨機給予一名存活隊友1次傳功。若我方僅剩自己，則觸發北冥歸元，改為給予自己1次傳功。"
            "每人儲存上限為施術者星級×{}次。"
            "施術者陣亡時，為當前生命值最高的存活隊友補滿傳功。每次傳功使下次普攻改為施放自身絕招，"
            "保留內力。滿內時優先正常施放絕招", 每星傳功上限);
    }
};

struct YinYangReversal : EffectFields
{
    static constexpr std::string_view Name = "陰陽逆轉";
    int 友軍數 = field({"友軍數", 1, 100});
    int 生死符機率百分比 = field({"生死符機率百分比", 0, 100});
    LifeDeathSealAction seal{
        .sealFrames = field({"生死符幀數", 1, 1000000}),
        .stunFrames = {field({"一星眩暈幀數", 1, 1000000}), field({"二星眩暈幀數", 1, 1000000}),
            field({"三星眩暈幀數", 1, 1000000})},
    };

    std::vector<EffectRule> buildRules() const
    {
        return {
            // Resolve the cleanse before any seal reacts to the ultimate, independent of bind order.
            {.event = EffectEvent::AttackCommitted, .actions = {TransferDebuffsAction{友軍數}}},
            {.event = EffectEvent::MainHitBeforeDamage,
                .selector = {EffectSelectorKind::HitTarget},
                .chancePct = 生死符機率百分比,
                .activationLimit = EffectActivationLimit{EffectActivationScope::PerCastPerTarget, 1},
                .actions = {seal}},
        };
    }

    std::string describe(EffectDescriptionContext style) const
    {
        const auto& frames = seal.stunFrames;
        const auto stun = std::format("{}/{}/{}", style.duration(frames[0]), style.duration(frames[1]),
            style.duration(frames[2]));
        if (style == EffectDescriptionStyle::Compact)
            return std::format("陰陽逆轉將全場最多{}名友軍各1項負面效果轉給最近敵人，"
                "掌圈命中時有{}種下生死符{}，使目標下次施放絕招後眩暈{}",
                友軍數, style.hitChance(生死符機率百分比), style.duration(seal.sealFrames), stun);
        return std::format("陽掌解符，從自身起由近至遠為全場最多{}名友軍各移除1項剩餘時間最長的負面效果，"
            "保留剩餘時間與層數，轉給該友軍最近的敵人。陰掌命中時有{}種下生死符，機率隨掌圈威力衰減，"
            "每招每人限一次，持續{}，重複施加只刷新。目標下次施放絕招後消耗生死符，眩暈{}",
            友軍數, style.hitChance(生死符機率百分比), style.duration(seal.sealFrames), stun);
    }
};

struct ExposeOnHit : EffectFields
{
    static constexpr std::string_view Name = "命中施加破綻";
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::MainHitBeforeDamage,
            .selector = {.kind = EffectSelectorKind::UnitsInRadius, .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Enemy, .requiredTarget = EffectRequiredTarget::HitTarget},
            .activationLimit = EffectActivationLimit{EffectActivationScope::PerCastPerTarget, 1},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Exposed,
                .durationFrames = 持續幀數, .stacks = 0, .stacksPerStar = 1}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：目標與命中點周圍{}單位內的敵人露出破綻{}，我方後續每招首擊必暴，每人次數等於星級",
                半徑單位, style.duration(持續幀數));
        return std::format("主擊使目標與命中點周圍{}單位內的敵人露出破綻，持續{}。我方後續每招首次命中該敵人必定暴擊。每名敵人分別計次，次數等於施術者星級。重複施加重置次數與時間",
            半徑單位, style.duration(持續幀數));
    }
};

struct HitArmorBreakMarks : EffectFields
{
    static constexpr std::string_view Name = "命中穿甲印記";
    int 印記數 = field({"印記數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {catalogStatus(ApplyStatusAction{.status = BattleStatusKind::SevenStarMark,
                .durationFrames = 持續幀數,
                .stacks = 印記數})}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "主擊施加{}枚穿甲印記，持續{}。我方每次命中忽略50%"
                "防禦並消耗1枚，耗盡時眩暈{}。新印記取代舊印記",
                印記數,
                style.duration(持續幀數),
                style.duration(30));
        }
        return std::format(
            "主擊命中：穿甲印記{}枚，{}；我方攻擊命中：忽略50%防禦、消耗1枚；耗盡：眩暈{}",
            印記數,
            style.duration(持續幀數),
            style.duration(30));
    }
};

struct ProtectLowestHealth : EffectFields
{
    static constexpr std::string_view Name = "保護低血友軍";
    int 友軍數 = field({"友軍數", 1, 1000000});
    int 承傷上限百分比 = field({"承傷上限百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        const ModifyDamageAction cap{
            .perspective = DamageModifierPerspective::Incoming,
            .stage = DamageModifierStage::Final,
            .channel = DamageChannel::All,
            .amount = {.base = EffectNumberBase::ApplicationTargetMaxHp, .percent = 承傷上限百分比, .minimum = 1},
            .operation = DamageModifierOperation::CapSingleHitAtValue,
        };
        return {{.event = EffectEvent::AttackCommitted,
            .selector = {.kind = EffectSelectorKind::LowestHpAllies, .count = 友軍數},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::SingleHitCapLayer,
                .stackLimit = 1, .behavior = passiveStatus({cap})}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時，生命比例最低的{}名友軍下次承傷不超過各自最大生命的{}%；每人抵擋一次傷害，傷害上限最低為1點",
                友軍數,
                承傷上限百分比);
        }
        return std::format("出招：血比最低{}名友軍，下次承傷≤血上限{}%", 友軍數, 承傷上限百分比);
    }
};

struct SwordAlliesGuard : EffectFields
{
    static constexpr std::string_view Name = "御劍護身";
    int 減傷百分比 = field({"減傷百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto guard = statusBehavior({{
            .event = EffectEvent::HitBeforeDamage,
            .observation = EffectObservationScope::StatusHolderEventTarget,
            .selector = {EffectSelectorKind::StatusHolder},
            .actions = {
                ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                    .stage = DamageModifierStage::Final, .channel = DamageChannel::All,
                    .amount = {.flat = -減傷百分比}, .operation = DamageModifierOperation::PercentAdd},
                ConsumeThisStatusAction{},
            },
        }});
        return {{.event = EffectEvent::AttackCommitted,
            .selector = {.kind = EffectSelectorKind::AlliesUsingMartialCategory,
                .requiredMartialCategory = EffectMartialCategory::Sword},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::SwordGuard,
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh,
                .stackLimit = 1, .behavior = std::move(guard)}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招時，{}獲得一層劍意護身，持續{}。下次遭直接攻擊命中時消耗，使該擊傷害降低{}%。中毒與流血不會觸發。重複施加只刷新時間",
                style.allies("友方御劍角色"), style.duration(持續幀數),
                減傷百分比);
        }
        return std::format(
            "出招：{}下次直接承傷-{}%，{}", style.allies("御劍友軍"), 減傷百分比, style.duration(持續幀數));
    }
};

struct HitSilence : EffectFields
{
    static constexpr std::string_view Name = "命中封內";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::MpBlocked,
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "主擊命中封內{}，期間無法回復內力，重複命中取較長時間",
                style.duration(持續幀數));
        }
        return std::format("主擊命中：封內{}", style.duration(持續幀數));
    }
};

template <BattleStatusKind Kind>
struct HitControl : EffectFields
{
    static constexpr std::string_view Name = Kind == BattleStatusKind::Stun ? "命中眩暈" :
        Kind == BattleStatusKind::Ice ? "命中冰封" : "命中單體破綻";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {ApplyStatusAction{.status = Kind, .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if constexpr (Kind == BattleStatusKind::Exposed)
            return std::format("主擊使目標露出破綻{}，下一招首次命中必定暴擊", style.duration(持續幀數));
        auto text = std::format("主擊命中：{}{}", Kind == BattleStatusKind::Ice ? "冰封" : "眩暈", style.duration(持續幀數));
        if (style == EffectDescriptionStyle::Full)
            text += "，重複施加時保留較長時間";
        return text;
    }
};

struct CastStunEnemies : EffectFields
{
    static constexpr std::string_view Name = "出招全體眩暈";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Enemies},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Stun,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招使所有敵人眩暈{}；再次施加保留較長持續時間", style.duration(持續幀數));
        }
        return std::format("出招：全敵眩暈{}", style.duration(持續幀數));
    }
};

struct StackDeathPoisonExplosion : EffectFields
{
    static constexpr std::string_view Name = "蓄積死亡毒爆";
    int 每次層數 = field({"每次層數", 1, 1000});
    int 層數上限 = field({"層數上限", 1, 1000});
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 每星每層傷害 = field({"每星每層傷害", 1, 1000000});
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 中毒生命百分比 = field({"中毒生命百分比", 1, 1000000});

    std::string_view parameterError() const
    {
        if (每星每層傷害 > std::numeric_limits<int>::max() / 層數上限 / 3) return "每星每層傷害乘以星級與層數上限後會溢位";
        return {};
    }

    std::vector<EffectRule> buildRules() const
    {
        auto explosion = statusBehavior({{
            .event = EffectEvent::UnitDied,
            .observation = EffectObservationScope::StatusHolderEventTarget,
            .selector = {.kind = EffectSelectorKind::UnitsInRadius, .radiusUnits = 半徑單位,
                .team = EffectTeamFilter::Enemy},
            .actions = {
                DealDamageAction{.amount = {.base = EffectNumberBase::SourceStar, .percent = 每星每層傷害 * 100,
                    .statusScale = StatusNumberScale::PerContributionLayer}, .kind = BattleDamageKind::Pure},
                poisonApplication(中毒次數, 中毒生命百分比, EffectStackPolicy::Replace),
            },
        }});
        return {{.event = EffectEvent::AttackCommitted,
            .actions = {stackingStatus(BattleStatusKind::PoisonExplosion, 每次層數, 層數上限, std::move(explosion))}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "每次出招累積{}層，最多{}層；死亡時逐層引爆，對{}單位內敵人每層造成每星{}純粹傷害並施毒；中毒持續{}，共{}"
                "次，每{}造成目標當前生命{}%的中毒傷害",
                每次層數,
                層數上限,
                半徑單位,
                每星每層傷害,
                style.duration(中毒次數 * CanonicalPoisonIntervalFrames),
                中毒次數,
                style.duration(CanonicalPoisonIntervalFrames),
                中毒生命百分比);
        }
        return std::format("出招：疊{}層，上限{}層；陣亡：逐層引爆{}單位，每層每星{}純粹傷害並施毒",
                           每次層數,
                           層數上限,
                           半徑單位,
                           每星每層傷害);
    }
};

ApplyStatusAction damageBlockCharges(int count, int limit)
{
    return stackingStatus(BattleStatusKind::DamageBlockLayer, count, limit,
        passiveStatus({BlockPositiveDamageAction{}}));
}

struct CastStackDamageBlocks : EffectFields
{
    static constexpr std::string_view Name = "出招累積傷害抵擋";
    int 每次抵擋數 = field({"每次抵擋數", 1, 1000000});
    int 抵擋上限 = field({"抵擋上限", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {
            EffectRule{.event = EffectEvent::AttackCommitted, .actions = {damageBlockCharges(每次抵擋數, 抵擋上限)}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("出招增加{}次傷害抵擋，最多{}次；每次抵擋一次大於零的非處決傷害，此來源獨立累積",
                               每次抵擋數,
                               抵擋上限);
        }
        return std::format("出招：抵擋+{}次，上限{}次", 每次抵擋數, 抵擋上限);
    }
};

struct CastAfterimages : EffectFields
{
    static constexpr std::string_view Name = "出招殘影攻擊";
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 敵人數 = field({"敵人數", 1, 1000});
    int 殘影數 = field({"殘影數", 1, 1000000});
    int 殘影傷害百分比 = field({"殘影傷害百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        const ModifyAttackAction echo{{
            .pattern = {.kind = AttackPatternKind::EchoNearestOthers, .projectileCount = 殘影數},
            .strengthPct = 殘影傷害百分比,
            .mainHit = false,
            .targets = AttackTargetPolicy::SelectedTargets,
            .propagation = CastPropagationPolicy::NoEffectRules,
            .addToBaseAttack = true,
        }};
        auto behavior = statusBehavior({{
            .event = EffectEvent::AttackSpawned,
            .observation = EffectObservationScope::StatusHolderEventSource,
            .selector = {.kind = EffectSelectorKind::NearestEnemies, .count = 敵人數},
            .conditions = {EffectCheck::RootAttack},
            .actions = {echo},
        }});
        return {{.event = EffectEvent::AttackCommitted,
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Shadowless, .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Refresh, .stackLimit = 1, .behavior = std::move(behavior)}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
        {
            return std::format("出招：{}內，每次出手向最近{}敵中的其他目標發出最多{}道殘影，每道{}%威力",
                style.duration(持續幀數), 敵人數, 殘影數, 殘影傷害百分比);
        }
        return std::format("出招後{}內，每次出手從最近{}名敵人中略過原目標，向其餘敵人各發1道殘影，最多{}道，每道{}%威力。再次施放刷新時間",
            style.duration(持續幀數), 敵人數, 殘影數, 殘影傷害百分比);
    }
};

template <BattleStatusKind Kind, bool Critical = false>
struct HitTimedDebuff : EffectFields
{
    static constexpr std::string_view Name = Critical ? "暴擊禁療減速" :
        Kind == BattleStatusKind::ColdPoison ? "命中禁療減速" : "命中易傷減療";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto effect = catalogStatus(ApplyStatusAction{.status = Kind, .durationFrames = 持續幀數});
        if constexpr (Critical)
        {
            effect.stack = EffectStackPolicy::KeepStrongest;
            return {EffectRule{.event = EffectEvent::DamageResolved, .selector = {EffectSelectorKind::HitTarget},
                .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::CriticalHit}, .actions = {effect}}};
        }
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {effect}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        const auto& status = statusCatalogEntry(Kind);
        return std::format("{}後，目標{}、{}，持續{}", Critical ? "暴擊" : "主擊命中", status.label, status.detail, style.duration(持續幀數));
    }
};

struct DetonateAndPoisonEnemies : EffectFields
{
    static constexpr std::string_view Name = "全體引毒再施毒";
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 生命傷害百分比 = field({"生命傷害百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::Enemies},
            .conditions = {EffectCheck::TargetPoisoned},
            .actions = {SettleRemainingStatusDamageAction{},
                RemoveStatusAction{.statuses = {BattleStatusKind::Poison}},
                poisonApplication(中毒次數, 生命傷害百分比, EffectStackPolicy::Replace)}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招立即結算所有中毒敵人的剩餘中毒傷害，僅對這些敵人再施加持續{}的中毒；新中毒每{}造成目標當前生命{}%"
                "的中毒傷害，最低1點，共{}次；取代原有中毒",
                style.duration(中毒次數 * CanonicalPoisonIntervalFrames),
                style.duration(CanonicalPoisonIntervalFrames),
                生命傷害百分比,
                中毒次數);
        }
        return std::format(
            "出招：結算全敵剩餘中毒傷害，僅對中毒者再施毒{}",
            style.duration(中毒次數 * CanonicalPoisonIntervalFrames));
    }
};

struct HitRestoreVictimMp : EffectFields
{
    static constexpr std::string_view Name = "命中使敵攻擊回內";
    int 觸發次數 = field({"觸發次數", 1, 1000});
    int 固定回內 = field({"固定回內", 0, 1000000});
    int 每星回內 = field({"每星回內", 0, 1000000});

    std::string_view parameterError() const
    {
        if (固定回內 == 0 && 每星回內 == 0) return "固定回內與每星回內不可同時為零";
        return {};
    }

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .actions = {catalogStatus(ApplyStatusAction{.status = BattleStatusKind::NeutralizeForce,
                .stacks = 觸發次數}, EffectNumber{
                .base = EffectNumberBase::SourceStar, .flat = 固定回內, .percent = 每星回內 * 100})}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "主擊命中後，敵人接下來{}次命中會替對手回復內力，每次{}加每星{}點",
                觸發次數,
                固定回內,
                每星回內);
        }
        return std::format("主擊命中：敵人接下來{}次命中會替對手回復內力", 觸發次數);
    }
};

struct AbsorbAndReturnDamage : EffectFields
{
    static constexpr std::string_view Name = "吸收傷害後返還";
    int 吸收百分比 = field({"吸收百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 敵人數 = field({"敵人數", 1, 1000});
    int 返還百分比 = field({"返還百分比", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {StartDamageAbsorptionAction{.absorbedPct = 吸收百分比,
                .durationFrames = 持續幀數,
                .enemyCount = 敵人數,
                .returnedPct = 返還百分比}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招後{}內吸收受到傷害的{}%，結束時將累積值的{}%以純粹傷害返還給隨機{}"
                "名敵人；來源死亡時立即結算，結算後清空記錄",
                style.duration(持續幀數),
                吸收百分比,
                返還百分比,
                敵人數);
        }
        return std::format("出招：{}內吸收{}%承傷，結束以累積值{}%純粹傷害反擊隨機{}敵",
                           style.duration(持續幀數),
                           吸收百分比,
                           返還百分比,
                           敵人數);
    }
};

struct GrowingStunOnHit : EffectFields
{
    static constexpr std::string_view Name = "出招累積眩暈時間";
    int 每次層數 = field({"每次層數", 1, 1000});
    int 層數上限 = field({"層數上限", 1, 1000});
    int 基礎幀數 = field({"基礎幀數", 1, 1000000});
    int 每層延長幀數 = field({"每層延長幀數", 1, 1000000});
    int 最長幀數 = field({"最長幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
                    .actions = {AddStunLayersAction{每次層數, 層數上限}}},
            EffectRule{.event = EffectEvent::MainHitBeforeDamage,
                .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
                .actions = {GrowingStunAction{基礎幀數, 每層延長幀數, 最長幀數}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "每次出招增加{}層，最多{}層；主擊命中眩暈{}，每層再延長{}，最長{}；再次眩暈保留較長持續時間",
                每次層數,
                層數上限,
                style.duration(基礎幀數),
                style.duration(每層延長幀數),
                style.duration(最長幀數));
        }
        return std::format("出招：疊{}層，上限{}層；主擊命中：眩暈{}，每層+{}，上限{}",
                           每次層數,
                           層數上限,
                           style.duration(基礎幀數),
                           style.duration(每層延長幀數),
                           style.duration(最長幀數));
    }
};

struct ProtectNextAttack : EffectFields
{
    static constexpr std::string_view Name = "低血友軍閃避保護";
    int 友軍數 = field({"友軍數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .selector = EffectSelector{.kind = EffectSelectorKind::LowestHpAllies, .count = 友軍數},
            .actions = {catalogStatus({.status = BattleStatusKind::NextAttackMiss,
                .durationFrames = 持續幀數, .stackLimit = 1})}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format(
                "出招保護生命比例最低的{}名友軍，持續{}，使每人的下一次受擊落空；每名友軍抵擋一次攻擊",
                友軍數,
                style.duration(持續幀數));
        }
        return std::format("出招：血比最低{}名友軍，{}內各免疫下次受擊", 友軍數, style.duration(持續幀數));
    }
};

struct ZhenwuBladeParry : EffectFields
{
    static constexpr std::string_view Name = "截刃護陣";
    int 真武羈絆ID = field({"真武羈絆ID", 0, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 回復內力 = field({"回復內力", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {{.event = EffectEvent::AttackCommitted,
            .selector = {.kind = EffectSelectorKind::Allies, .requiredComboId = 真武羈絆ID},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::BladeParry,
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh,
                .behavior = incomingHitGuard(回復內力)}}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("出招：真武友軍{}內各招架一擊，成功者回內{}", style.duration(持續幀數), 回復內力);
        return std::format("出招時我方「真武七截陣」成員獲得截刃護陣，持續{}。每人可招架一次來襲攻擊，免受該次傷害與命中效果，"
            "並回復{}點內力。重複施放刷新時間，招架次數不疊加", style.duration(持續幀數), 回復內力);
    }
};

struct CastStackDamageAndReduction : EffectFields
{
    static constexpr std::string_view Name = "出招疊加增傷減傷";
    int 每次層數 = field({"每次層數", 1, 1000});
    int 層數上限 = field({"層數上限", 1, 1000});
    int 每層增傷百分比 = field({"每層增傷百分比", 1, 1000000});
    int 每層承傷百分比 = field({"每層承傷百分比", -1000000, -1});

    std::vector<EffectRule> buildRules() const
    {
        auto spirit = passiveStatus({
            ModifyDamageAction{
                .amount = {.flat = 每層增傷百分比, .statusScale = StatusNumberScale::PerContributionLayer},
                .operation = DamageModifierOperation::PercentAdd},
            ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                .channel = DamageChannel::All,
                .amount = {.flat = 每層承傷百分比, .statusScale = StatusNumberScale::PerContributionLayer},
                .operation = DamageModifierOperation::PercentAdd},
        });
        return {{.event = EffectEvent::AttackCommitted,
            .actions = {stackingStatus(BattleStatusKind::BattleSpirit, 每次層數, 層數上限, std::move(spirit))}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            return std::format("每次出招增加{}層，最多{}層；每層武功傷害{:+}%、承受傷害{:+}%；此來源獨立累積層數",
                               每次層數,
                               層數上限,
                               每層增傷百分比,
                               每層承傷百分比);
        }
        return std::format("出招：疊{}層，上限{}層；每層武功傷害{:+}%、承傷{:+}%",
                           每次層數,
                           層數上限,
                           每層增傷百分比,
                           每層承傷百分比);
    }
};

template <bool ChanceBased>
struct HitCancelNextCast : EffectFields
{
    static constexpr std::string_view Name = ChanceBased ? "機率命中使下次出招落空" : "命中使下次出招落空";
    int 機率百分比 = field({"機率百分比", 0, 100}, ChanceBased);
    int 次數 = field({"次數", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::MainHitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .chancePct = ChanceBased ? std::optional{機率百分比} : std::nullopt,
            .actions = {catalogStatus(ApplyStatusAction{
                .status = BattleStatusKind::Blinded, .stacks = 次數})}}};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Full)
        {
            const auto chance = ChanceBased ? "時有" + style.hitChance(機率百分比) : "";
            return std::format("主擊命中{}使目標接下來{}次出招落空，次數不疊加", chance, 次數);
        }
        const auto chance = ChanceBased ? style.hitChance(機率百分比) + "使" : "";
        return std::format("主擊命中：{}目標下{}次出招落空", chance, 次數);
    }
};

struct StunAttackerOnHit : EffectFields
{
    static constexpr std::string_view Name = "受擊眩暈攻擊者";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::SourceUnit},
            .conditions = {EffectCheck::OwnerReceivedDamage,
                EffectCheck::AcceptedHit,
                EffectCheck::TargetNotInvincible},
            .chancePct = 機率百分比,
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Stun,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Independent}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("受擊時有{}%機率使攻擊者眩暈{}", 機率百分比, context.duration(持續幀數));
    }
};

template <BattleResource Resource>
struct InitialShield : EffectFields
{
    static constexpr std::string_view Name = Resource == BattleResource::StatusShield ? "開場狀態護盾" : "開場控制護盾";
    int 護盾點數 = field({"護盾點數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {ChangeResourceAction{.resource = Resource,
                               .amount = EffectNumber{.flat = 護盾點數},
                               .kind = ResourceChangeKind::RefreshToAtLeast}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        const auto label = Resource == BattleResource::StatusShield ? "狀態護盾" : "控制護盾";
        return std::format("開場時{}至少為{}", label, context.duration(護盾點數));
    }
};

struct CastInvincibility : EffectFields
{
    static constexpr std::string_view Name = "出招無敵";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::AttackCommitted,
            .actions = {ChangeResourceAction{.resource = BattleResource::InvincibilityFrames,
                .amount = EffectNumber{.flat = 持續幀數},
                .kind = ResourceChangeKind::RefreshToAtLeast}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("出招時獲得{}無敵", context.duration(持續幀數));
    }
};

enum class PoisonTrigger { Hit, Wound, SkillCritical };

template <PoisonTrigger Trigger>
struct HitPoison : EffectFields
{
    static constexpr std::string_view Name = Trigger == PoisonTrigger::Hit ? "命中施毒" :
        Trigger == PoisonTrigger::Wound ? "命中造成傷害施毒" : "絕招暴擊施毒";
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 生命傷害百分比 = field({"生命傷害百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto rule = hitPoisonRule(中毒次數, 生命傷害百分比);
        if constexpr (Trigger != PoisonTrigger::Hit)
        {
            rule.event = EffectEvent::DamageResolved;
            rule.conditions = {EffectCheck::OwnerDealtDamage};
            if constexpr (Trigger == PoisonTrigger::Wound)
                rule.conditions.emplace_back(EffectCheck::PositiveHit);
            else
            {
                rule.conditions.emplace_back(EffectCheck::CriticalHit);
                rule.conditions.emplace_back(IsUltimateCondition{});
            }
        }
        return {std::move(rule)};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        const auto trigger = Trigger == PoisonTrigger::Hit ? "命中" :
            Trigger == PoisonTrigger::Wound ? "直接命中造成生命傷害時" : "絕招暴擊時";
        return std::format("{}使目標中毒，每{}造成其當前生命{}%的中毒傷害，共{}次",
            trigger, context.duration(CanonicalPoisonIntervalFrames), 生命傷害百分比, 中毒次數);
    }
};

struct ChanceHitPoison : EffectFields
{
    static constexpr std::string_view Name = "機率命中施毒";
    int 機率百分比 = field({"機率百分比", 100, 100});
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 生命傷害百分比 = field({"生命傷害百分比", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {hitPoisonRule(中毒次數, 生命傷害百分比, 機率百分比)};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("命中有{}施毒，每{}造成目標當前生命{}%的中毒傷害，共{}次",
            context.hitChance(機率百分比), context.duration(CanonicalPoisonIntervalFrames), 生命傷害百分比, 中毒次數);
    }
};

struct HitSpreadPoison : EffectFields
{
    static constexpr std::string_view Name = "命中傳毒";
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 生命傷害百分比 = field({"生命傷害百分比", 1, 1000000});
    int 半徑單位 = field({"半徑單位", 1, 1000000});
    int 敵人數 = field({"敵人數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        std::vector rules{hitPoisonRule(中毒次數, 生命傷害百分比)};
        rules.push_back(EffectRule{.event = EffectEvent::HitBeforeDamage,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .activationLimit = EffectActivationLimit{EffectActivationScope::PerCast, 1},
            .actions = {SpreadPoisonAction{半徑單位, 敵人數}}});
        return rules;
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("命中：中毒傷害為當前生命{}%×{}次，每招傳至{}單位內最近{}名敵人，已有中毒取較強者，不連鎖",
                生命傷害百分比, 中毒次數, 半徑單位, 敵人數);
        return std::format("命中施毒{}%×{}次；每次出招首次命中，將目標中毒傳至{}單位內最近{}名其他敵人，沿用中毒傷害比例、剩餘次數及下次發作時間；已有中毒取較強，不連鎖",
            生命傷害百分比, 中毒次數, 半徑單位, 敵人數);
    }
};

struct HitHuagong : EffectFields
{
    static constexpr std::string_view Name = "命中化功";
    int 中毒次數 = field({"中毒次數", 1, 1000});
    int 生命傷害百分比 = field({"生命傷害百分比", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});
    int 每次扣內 = field({"每次扣內", 0, 1000000});
    int 治療內力基準 = field({"治療內力基準", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        auto behavior = statusBehavior({
            {.event = EffectEvent::DamageResolved,
                .observation = EffectObservationScope::StatusHolderEventTarget,
                .selector = {EffectSelectorKind::StatusHolder},
                .conditions = {EffectCheck::PoisonTick},
                .actions = {ChangeResourceAction{.resource = BattleResource::Mp,
                    .amount = {.flat = 每次扣內}, .kind = ResourceChangeKind::Remove}}},
            {.event = EffectEvent::DamageResolved,
                .observation = EffectObservationScope::StatusHolderEventTarget,
                .selector = {EffectSelectorKind::SourceUnit},
                .conditions = {EffectCheck::AcceptedHit},
                .actions = {HealAttackerByMissingMpAction{治療內力基準}}},
        });
        auto poison = hitPoisonRule(中毒次數, 生命傷害百分比);
        poison.conditions = {EffectCheck::MainHit};
        return {std::move(poison), EffectRule{
            .event = EffectEvent::HitBeforeDamage,
            .selector = {EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::MainHit},
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Huagong,
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh, .behavior = std::move(behavior)}},
        }};
    }
    std::string describe(EffectDescriptionContext style) const
    {
        if (style == EffectDescriptionStyle::Compact)
            return std::format("主擊命中：中毒傷害為當前生命{}%×{}次，化功{}，毒發時扣{}內力，攻擊者回血（{}－目標內力）×自身星級÷2",
                生命傷害百分比, 中毒次數, style.duration(持續幀數), 每次扣內, 治療內力基準);
        return std::format("主擊命中施毒，中毒傷害為目標當前生命{}%×{}次，並施加化功{}。期間毒發時另扣{}內力。任何角色直接命中化功目標，回復（{}－目標內力）×攻擊者星級÷2的生命，向下取整，最低0點。化功可淨化，重複施加刷新時間",
            生命傷害百分比, 中毒次數, style.duration(持續幀數), 每次扣內, 治療內力基準);
    }
};

struct KillInvincibility : EffectFields
{
    static constexpr std::string_view Name = "擊殺無敵";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::KilledTarget},
            .actions = {ChangeResourceAction{.resource = BattleResource::InvincibilityFrames,
                .amount = EffectNumber{.flat = 持續幀數},
                .kind = ResourceChangeKind::RefreshToAtLeast}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("擊殺敵人時獲得{}無敵", context.duration(持續幀數));
    }
};

struct ChanceHitSilence : EffectFields
{
    static constexpr std::string_view Name = "機率命中封內";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AcceptedHit, EffectCheck::TargetNotInvincible},
            .chancePct = 機率百分比,
            .actions = {ApplyStatusAction{.status = BattleStatusKind::MpBlocked,
                .durationFrames = 持續幀數, .stack = EffectStackPolicy::Refresh}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("命中時有{}使目標封內，{}內無法回復內力", context.hitChance(機率百分比), context.duration(持續幀數));
    }
};

struct ChanceStunOnHit : EffectFields
{
    static constexpr std::string_view Name = "機率命中眩暈";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::OwnerDealtDamage,
                EffectCheck::AttackDamage,
                EffectCheck::MainHit,
                EffectCheck::AcceptedHit,
                EffectCheck::TargetNotInvincible},
            .chancePct = 機率百分比,
            .actions = {ApplyStatusAction{.status = BattleStatusKind::Stun,
                .durationFrames = 持續幀數,
                .stack = EffectStackPolicy::Independent}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("主擊命中時有{}使目標眩暈{}", context.hitChance(機率百分比), context.duration(持續幀數));
    }
};

struct TimedHitBleed : EffectFields
{
    static constexpr std::string_view Name = "命中限時流血";
    int 持續幀數 = field({"持續幀數", 10, 1000000});
    int 層數 = field({"層數", 1, 1000});
    int 目標層數上限 = field({"目標層數上限", 1, 1000});

    std::string_view parameterError() const
    {
        return 層數 > 目標層數上限 ? "單次層數不得超過目標上限" : "";
    }
    std::vector<EffectRule> buildRules() const
    {
        return {hitBleedRule(層數, 目標層數上限, {}, 持續幀數)};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("擊傷時造成{}層流血，最多{}層，共用{}。每層每{}扣除最大生命的1%",
            層數, 目標層數上限, context.duration(持續幀數), context.duration(10));
    }
};

struct ChanceHitBleed : EffectFields
{
    static constexpr std::string_view Name = "機率命中流血";
    int 機率百分比 = field({"機率百分比", 0, 100});
    int 層數 = field({"層數", 1, 1000});
    int 目標層數上限 = field({"目標層數上限", 1, 1000});

    std::vector<EffectRule> buildRules() const
    {
        return {hitBleedRule(層數, 目標層數上限, 機率百分比)};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("攻擊使目標損失生命時，有{}施加{}層流血，上限{}層。每層每{}造成目標最大生命1%的流血傷害",
            context.hitChance(機率百分比), 層數, 目標層數上限, context.duration(10));
    }
};

struct DamageInvincibility : EffectFields
{
    static constexpr std::string_view Name = "受傷短暫無敵";
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::DamageResolved,
            .conditions = {EffectCheck::OwnerReceivedDamage,
                EffectCheck::PositiveHit},
            .actions = {ChangeResourceAction{.resource = BattleResource::InvincibilityFrames,
                .amount = EffectNumber{.flat = 持續幀數},
                .kind = ResourceChangeKind::Grant}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("受擊損失生命時，無敵時間增加{}", context.duration(持續幀數));
    }
};

struct InitialDamageBlocks : EffectFields
{
    static constexpr std::string_view Name = "開場傷害抵擋";
    int 抵擋次數 = field({"抵擋次數", 1, 1000});
    int 恢復間隔幀數 = field({"恢復間隔幀數", 0, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        std::vector<EffectRule> rules{
            EffectRule{.id = EffectRuleId{1}, .actions = {damageBlockCharges(抵擋次數, 抵擋次數)}}};
        if (恢復間隔幀數 > 0)
        {
            rules.push_back(EffectRule{.id = EffectRuleId{2},
                .statusProducerFamilyRuleId = EffectRuleId{1},
                .event = EffectEvent::FrameAdvanced,
                .intervalFrames = 恢復間隔幀數,
                .actions = {damageBlockCharges(1, 抵擋次數)}});
        }
        return rules;
    }
    std::string describe(EffectDescriptionContext context) const
    {
        auto text = std::format("開場可抵擋{}次非處決傷害", 抵擋次數);
        if (恢復間隔幀數 > 0)
            text += std::format("，每{}恢復1次，最多{}次", context.duration(恢復間隔幀數), 抵擋次數);
        return text;
    }
};

struct PeriodicInvincibility : EffectFields
{
    static constexpr std::string_view Name = "定時無敵";
    int 間隔幀數 = field({"間隔幀數", 1, 1000000});
    int 持續幀數 = field({"持續幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.event = EffectEvent::FrameAdvanced,
            .intervalFrames = 間隔幀數,
            .actions = {ChangeResourceAction{.resource = BattleResource::InvincibilityFrames,
                .amount = EffectNumber{.flat = 持續幀數},
                .kind = ResourceChangeKind::RefreshToAtLeast}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每{}獲得{}無敵", context.duration(間隔幀數), context.duration(持續幀數));
    }
};

struct PreventLethalDamage : EffectFields
{
    static constexpr std::string_view Name = "首次致命傷害保命";
    int 無敵幀數 = field({"無敵幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    { return {EffectRule{.actions = {PreventDeathAction{.invincibilityFrames = 無敵幀數}}}}; }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每戰首次受到致命傷害時，保留1點生命並獲得{}無敵", context.duration(無敵幀數));
    }
};

struct FeignedDeathRecovery : EffectFields
{
    static constexpr std::string_view Name = "假死復甦";
    int 假死幀數 = field({"假死幀數", 1, 1000000});
    int 復甦生命百分比 = field({"復甦生命百分比", 1, 100});
    int 眩暈半徑單位 = field({"眩暈半徑單位", 1, 1000000});
    int 眩暈幀數 = field({"眩暈幀數", 1, 1000000});

    std::vector<EffectRule> buildRules() const
    {
        return {EffectRule{.actions = {FeignDeathAction{.delayFrames = 假死幀數,
                               .hpPercent = 復甦生命百分比,
                               .stunRadiusUnits = 眩暈半徑單位,
                               .stunFrames = 眩暈幀數}}}};
    }
    std::string describe(EffectDescriptionContext context) const
    {
        return std::format("每戰首次受到致命傷害時假死{0}，隨後以{1}%生命及全滿內力復甦，使半徑{2}單位內的敵人眩暈{3}",
            context.duration(假死幀數),
            復甦生命百分比,
            眩暈半徑單位,
            context.duration(眩暈幀數));
    }
};

}    // namespace

void appendStatusEffects(std::vector<GameplayEffectRegistration>& entries)
{
    entries.push_back(registration<TransmitPower>());
    entries.push_back(registration<YinYangReversal>());
    entries.push_back(registration<ExposeOnHit>());
    entries.push_back(registration<HitArmorBreakMarks>());
    entries.push_back(registration<ProtectLowestHealth>());
    entries.push_back(registration<SwordAlliesGuard>());
    entries.push_back(registration<HitSilence>());
    entries.push_back(registration<HitControl<BattleStatusKind::Stun>>());
    entries.push_back(registration<HitControl<BattleStatusKind::Ice>>());
    entries.push_back(registration<HitControl<BattleStatusKind::Exposed>>());
    entries.push_back(registration<CastStunEnemies>());
    entries.push_back(registration<StackDeathPoisonExplosion>());
    entries.push_back(registration<CastStackDamageBlocks>());
    entries.push_back(registration<CastAfterimages>());
    entries.push_back(registration<HitTimedDebuff<BattleStatusKind::ColdPoison>>());
    entries.push_back(registration<HitTimedDebuff<BattleStatusKind::ColdPoison, true>>());
    entries.push_back(registration<DetonateAndPoisonEnemies>());
    entries.push_back(registration<HitRestoreVictimMp>());
    entries.push_back(registration<AbsorbAndReturnDamage>());
    entries.push_back(registration<GrowingStunOnHit>());
    entries.push_back(registration<ProtectNextAttack>());
    entries.push_back(registration<ZhenwuBladeParry>());
    entries.push_back(registration<CastStackDamageAndReduction>());
    entries.push_back(registration<HitTimedDebuff<BattleStatusKind::WitheredBone>>());
    entries.push_back(registration<HitCancelNextCast<false>>());
    entries.push_back(registration<HitCancelNextCast<true>>());
    entries.push_back(registration<StunAttackerOnHit>());
    entries.push_back(registration<InitialShield<BattleResource::StatusShield>>());
    entries.push_back(registration<InitialShield<BattleResource::ControlShield>>());
    entries.push_back(registration<CastInvincibility>());
    entries.push_back(registration<HitPoison<PoisonTrigger::Hit>>());
    entries.push_back(registration<HitPoison<PoisonTrigger::Wound>>());
    entries.push_back(registration<HitPoison<PoisonTrigger::SkillCritical>>());
    entries.push_back(registration<ChanceHitPoison>());
    entries.push_back(registration<HitSpreadPoison>());
    entries.push_back(registration<HitHuagong>());
    entries.push_back(registration<KillInvincibility>());
    entries.push_back(registration<ChanceHitSilence>());
    entries.push_back(registration<ChanceStunOnHit>());
    entries.push_back(registration<ChanceHitBleed>());
    entries.push_back(registration<TimedHitBleed>());
    entries.push_back(registration<DamageInvincibility>());
    entries.push_back(registration<InitialDamageBlocks>());
    entries.push_back(registration<PeriodicInvincibility>());
    entries.push_back(registration<PreventLethalDamage>());
    entries.push_back(registration<FeignedDeathRecovery>());
}

}    // namespace KysChess::GameplayEffects
