#include "ChessBattleEffectSemantics.h"
#include "ChessBattleTerms.h"
#include "battle/BattleMath.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <type_traits>

namespace KysChess
{
std::string_view battleStatusLabel(BattleStatusKind status)
{
    return statusCatalogEntry(status).label;
}

int scaleEffectAmount(const EffectNumber& number, std::int64_t value, int divisor, int layers)
{
    assert(divisor > 0 && layers > 0);
    const auto denominator = std::int64_t{divisor} * 100;
    auto amount = Battle::battleSaturatedMultiply64(value, number.percent);
    if (number.statusScale == StatusNumberScale::PerContributionLayer)
    {
        // Round only once after combining layers, including fractional bleed damage.
        amount = Battle::battleSaturatedAdd64(amount, Battle::battleSaturatedMultiply64(number.flat, denominator));
        amount = Battle::battleSaturatedMultiply64(amount, layers) / denominator;
    }
    else
        amount = amount / denominator + number.flat;

    return static_cast<int>(std::clamp<std::int64_t>(amount,
        number.minimum.value_or(std::numeric_limits<int>::min()), std::numeric_limits<int>::max()));
}

int passiveEffectAmount(const EffectNumber& number, int layers)
{
    assert(number.base == EffectNumberBase::Constant || number.base == EffectNumberBase::Captured);
    return scaleEffectAmount(number, number.capturedValue, 1, layers);
}

std::shared_ptr<const StatusBehaviorDefinition> statusBehavior(std::vector<EffectRule> rules)
{
    for (std::size_t i = 0; i < rules.size(); ++i)
        rules[i].id = EffectRuleId{i + 1};
    return std::make_shared<StatusBehaviorDefinition>(std::move(rules));
}

std::shared_ptr<const StatusBehaviorDefinition> passiveStatus(std::vector<EffectAction> actions)
{
    return statusBehavior({{
        .event = EffectEvent::StatusPersistent,
        .observation = EffectObservationScope::StatusHolderEventSource,
        .selector = {EffectSelectorKind::StatusHolder},
        .actions = std::move(actions),
    }});
}

std::shared_ptr<const StatusBehaviorDefinition> incomingHitGuard(int restoreMp)
{
    return statusBehavior({{
        .event = EffectEvent::HitBeforeDamage,
        .observation = EffectObservationScope::StatusHolderEventTarget,
        .selector = {EffectSelectorKind::StatusHolder},
        .actions = {PreventContactAction{ContactGuardKind::IncomingHit, restoreMp}},
    }});
}

std::shared_ptr<const StatusBehaviorDefinition> catalogStatusBehavior(
    BattleStatusKind status, EffectNumber neutralizeRecovery)
{
    using enum BattleStatusKind;
    using enum EffectObservationScope;
    switch (status)
    {
    case Bleed:
        return statusBehavior({{
            .event = EffectEvent::FrameAdvanced,
            .observation = StatusHolderEventSource,
            .selector = {EffectSelectorKind::StatusHolder},
            .intervalFrames = 10,
            .actions = {DealDamageAction{
                .amount = {.base = EffectNumberBase::TargetMaxHp, .percent = 1, .minimum = 1,
                    .statusScale = StatusNumberScale::PerContributionLayer},
                .kind = BattleDamageKind::Bleed}},
        }});
    case HealingBlocked:
        return passiveStatus({HealingReceivedAction{0}});
    case ColdPoison:
        return passiveStatus({
            HealingReceivedAction{0},
            ModifyAttributeAction{.attribute = BattleAttribute::Speed,
                .amount = {.flat = -25}, .operation = AttributeOperation::PercentAdd},
        });
    case WitheredBone:
        return passiveStatus({
            ModifyDamageAction{.perspective = DamageModifierPerspective::Incoming,
                .stage = DamageModifierStage::Final, .channel = DamageChannel::All,
                .amount = {.flat = 25}, .operation = DamageModifierOperation::PercentAdd},
            HealingReceivedAction{25},
        });
    case SevenStarMark:
        return statusBehavior({{
            .event = EffectEvent::HitBeforeDamage,
            .observation = SourceOwnerTeamEventSource,
            .selector = {EffectSelectorKind::HitTarget},
            .conditions = {EffectCheck::TargetIsStatusHolder},
            .actions = {
                ModifyDamageAction{.stage = DamageModifierStage::BeforeDefense, .channel = DamageChannel::Strike,
                    .amount = {.flat = 50}, .operation = DamageModifierOperation::IgnoreDefensePercent},
                ConsumeThisStatusAction{.whenDepleted = ApplyStatusAction{
                    .status = Stun, .durationFrames = 30, .stack = EffectStackPolicy::Refresh}},
            },
        }});
    case NeutralizeForce:
        return statusBehavior({{
            .event = EffectEvent::HitBeforeDamage,
            .observation = StatusHolderEventSource,
            .selector = {EffectSelectorKind::HitTarget},
            .actions = {ChangeResourceAction{.resource = BattleResource::Mp, .amount = neutralizeRecovery},
                ConsumeThisStatusAction{}},
        }});
    case NextAttackMiss:
        return incomingHitGuard(0);
    case Blinded:
        return statusBehavior({{
            .event = EffectEvent::HitBeforeDamage,
            .observation = StatusHolderEventSource,
            .selector = {EffectSelectorKind::StatusHolder},
            .actions = {PreventContactAction{ContactGuardKind::OutgoingCast}},
        }});
    default:
        assert(false && "Status has no catalog behavior");
        std::unreachable();
    }
}

BattleAttributeInfo battleAttributeInfo(BattleAttribute attribute)
{
    using enum BattleAttribute;
    switch (attribute)
    {
    case MaxHp: return {"最大生命"};
    case Attack: return {"攻擊"};
    case Defence: return {"防禦"};
    case Speed: return {"輕功"};
    case GuaranteedHit: return {"必中"};
    case CriticalChance: return {"暴擊率", true};
    case CriticalDamage: return {"暴擊傷害", true};
    case DodgeChance: return {"閃避率", true};
    case MissChance: return {"落空率", true};
    case BlockChance: return {"格擋率", true};
    case DamageReduction: return {"減傷", true};
    case SkillDamage: return {"武功傷害", true};
    case AttackSpeed: return {"攻速", true};
    case MpRecoveryBonus: return {"回內加成", true};
    case ControlResistance: return {"控制抗性", true};
    case ProjectileReflectChance: return {BattleTerms::projectileCounterChance, true};
    case SkillReflectPercent: return {BattleTerms::skillDamageReturnRatio, true};
    case CounterUltimateBlockChance: return {"格擋反擊機率", true};
    case CriticalAfterDodge: return {"閃避後暴擊率", true};
    case DodgeCounterPower: return {"探海斬蛟威力", true};
    case DashChance: return {"突進率", true};
    }
    std::unreachable();
}

std::shared_ptr<const StatusBehaviorDefinition> poisonStatusBehavior(int damagePercent)
{
    return statusBehavior({{
        .event = EffectEvent::FrameAdvanced,
        .observation = EffectObservationScope::StatusHolderEventSource,
        .selector = { .kind = EffectSelectorKind::StatusHolder },
        .intervalFrames = CanonicalPoisonIntervalFrames,
        .actions = {
            DealDamageAction{
                .amount = { .base = EffectNumberBase::TargetCurrentHp, .percent = damagePercent, .minimum = 1 },
                .kind = BattleDamageKind::Poison },
            ConsumeThisStatusAction{},
        },
    }});
}

ApplyStatusAction poisonApplication(int ticks, int damagePercent, EffectStackPolicy policy)
{
    return {
        .status = BattleStatusKind::Poison,
        .durationFrames = ticks * CanonicalPoisonIntervalFrames,
        .stacks = ticks,
        .stack = policy,
        .behavior = poisonStatusBehavior(damagePercent),
    };
}

EffectRule hitPoisonRule(int ticks, int damagePct, std::optional<int> chancePct)
{
    return EffectRule{.event = EffectEvent::HitBeforeDamage,
        .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
        .chancePct = chancePct,
        .actions = {poisonApplication(ticks, damagePct)}};
}

EffectRule hitBleedRule(int stacks, int limit, std::optional<int> chancePct, int durationFrames)
{
    return EffectRule{.event = EffectEvent::DamageResolved,
        .selector = EffectSelector{.kind = EffectSelectorKind::HitTarget},
        .conditions = {EffectCheck::OwnerDealtDamage,
            EffectCheck::AttackDamage,
            EffectCheck::PositiveHit,
            EffectCheck::TargetNotInvincible},
        .chancePct = chancePct,
        .actions = {ApplyStatusAction{.status = BattleStatusKind::Bleed, .durationFrames = durationFrames,
            .stacks = stacks, .stack = EffectStackPolicy::AddStack, .stackLimit = limit,
            .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}}};
}

}  // namespace KysChess
