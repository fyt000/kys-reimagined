#include "BattleEffectSystem.h"
#include "BattleVariantUtil.h"

#include "../ChessBattleEffectSemantics.h"
#include "BattleEffectCommandSystem.h"
#include "BattleMath.h"
#include "BattleRuntimeState.h"
#include "BattleStatusSystem.h"
#include "BattleUnitValues.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <format>
#include <iterator>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace KysChess::Battle
{
const BattleCastProvenance* triggeringCast(const EffectTrigger& trigger)
{
    if (const auto* attack = std::get_if<BattleAttackProvenance>(&trigger)) return &attack->cast;
    return std::get_if<BattleCastProvenance>(&trigger);
}

const BattleAttackProvenance* effectDamageAttackProvenance(const EffectDamageOrigin& origin)
{
    if (const auto* rule = std::get_if<EffectRuleDamageOrigin>(&origin))
        return std::get_if<BattleAttackProvenance>(&rule->trigger);
    return std::get_if<BattleAttackProvenance>(&origin);
}

const BattleCastProvenance* effectDamageCastProvenance(const EffectDamageOrigin& origin)
{
    if (const auto* rule = std::get_if<EffectRuleDamageOrigin>(&origin)) return triggeringCast(rule->trigger);
    if (const auto* attack = std::get_if<BattleAttackProvenance>(&origin)) return &attack->cast;
    return nullptr;
}

BattleStatusSource EffectCommandMetadata::statusSource() const
{
    BattleStatusSource source{binding, ruleId, ruleOrder, actionOrder};
    source.familyRuleId = statusProducerFamilyRuleId.value_or(ruleId);
    if (statusContribution)
    {
        source.actionOrder = statusContribution->producerActionOrder;
        source.behaviorRuleOrder = statusContribution->behaviorRuleOrder;
        source.behaviorActionOrder = actionOrder;
    }
    return source;
}

EffectExecutionOrderKey statusBehaviorExecutionOrderKey(
    const BattleStatusContribution& status, std::uint32_t ruleOrder,
    std::uint32_t actionOrder, int holderUnitId)
{
    return {
        .sourceKind = status.source.binding.kind,
        .producerRuleOrder = status.source.ruleOrder,
        .statusBehavior = true,
        .producerActionOrder = status.source.actionOrder,
        .behaviorRuleOrder = ruleOrder,
        .holderUnitId = holderUnitId,
        .contributionSequence = status.appliedSequence,
        .actionOrder = actionOrder,
    };
}

namespace
{

bool ruleActivationAvailable(const EffectRule& rule, const EffectRuleRuntimeState& runtime, int frame)
{
    return (rule.maxActivations <= 0 || runtime.activationCount < rule.maxActivations)
        && (rule.sharedCooldownFrames <= 0 || frame >= runtime.sharedCooldownUntilFrame);
}

int& activationEvaluation(
    EffectRuleRuntimeState& runtime,
    BattleCastId castId,
    int targetUnitId)
{
    const auto found = std::ranges::find_if(
        runtime.activationEvaluations,
        [&](const auto& entry)
        {
            return entry.castId == castId.value()
                && entry.targetUnitId == targetUnitId;
        });
    if (found != runtime.activationEvaluations.end()) return found->count;
    runtime.activationEvaluations.push_back({
        .castId = castId.value(),
        .targetUnitId = targetUnitId,
    });
    return runtime.activationEvaluations.back().count;
}

const DamageEventData* resolvedDamage(const EffectEventContext& context)
{
    if (context.event != EffectEvent::DamageResolved) return nullptr;
    return &std::get<DamageEventData>(context.payload);
}

const EffectUnitSnapshot* transactionTargetSnapshot(const EffectEventContext& context)
{
    return std::visit(Overloaded{
        [&context](const AttackEventData& data) -> const EffectUnitSnapshot*
        {
            if (data.targetUnitId < 0) return nullptr;
            const auto* target = context.header.battle.findUnit(data.targetUnitId);
            assert(target);
            return target;
        },
        [](const DamageEventData& data) { return &data.defenderBefore; },
        [](const auto&) -> const EffectUnitSnapshot* { return nullptr; },
    }, context.payload);
}

const EffectUnitSnapshot* sourceSnapshot(const EffectEventContext& context)
{
    if (context.event == EffectEvent::ShieldBroken) return context.scope.owner;
    if (const auto* damage = std::get_if<DamageEventData>(&context.payload))
        return damage->attackerBefore ? &*damage->attackerBefore : nullptr;
    if (const auto* attack = effectEventAttackProvenance(context.payload))
    {
        const auto* source = context.header.battle.findUnit(attack->cast.sourceUnitId);
        assert(source);
        return source;
    }
    return context.scope.owner;
}

const EffectUnitSnapshot* snapshotForTarget(const EffectEventContext& context, int unitId)
{
    if (const auto* transaction = transactionTargetSnapshot(context);
        transaction && transaction->id == unitId)
    {
        return transaction;
    }
    if (const auto* source = sourceSnapshot(context); source && source->id == unitId)
    {
        return source;
    }
    if (context.scope.owner->id == unitId)
    {
        return context.scope.owner;
    }
    return context.header.battle.findUnit(unitId);
}

std::optional<int> sourceUnitId(const EffectEventContext& context)
{
    if (const auto* source = sourceSnapshot(context))
    {
        return source->id;
    }
    if (const auto* cast = effectCastProvenance(context))
    {
        return cast->sourceUnitId;
    }
    return std::nullopt;
}

std::optional<int> originalTargetUnitId(const EffectEventContext& context)
{
    return std::visit(Overloaded{
        [](const CastEventData& data) -> std::optional<int> { return data.targetUnitId; },
        [](const AttackEventData& data) -> std::optional<int> { return data.originalTargetUnitId; },
        [](const CastAggregateEventData& data) -> std::optional<int> { return data.originalTargetUnitId; },
        [](const auto&) -> std::optional<int> { return std::nullopt; },
    }, context.payload);
}

Pointf selectorCenter(const EffectEventContext& context)
{
    return std::visit(Overloaded{
        [](const AttackEventData& data) { return data.position; },
        [&context](const CastEventData& data)
        {
            if (const auto* target = context.header.battle.findUnit(data.targetUnitId))
            {
                return target->position;
            }
            return context.scope.owner->position;
        },
        [&context](const auto&) { return context.scope.owner->position; },
    }, context.payload);
}

double distanceSquared(Pointf lhs, Pointf rhs)
{
    const double dx = static_cast<double>(lhs.x) - rhs.x;
    const double dy = static_cast<double>(lhs.y) - rhs.y;
    return dx * dx + dy * dy;
}

bool matchesTeamFilter(const EffectUnitSnapshot& unit,
                       const EffectEventContext& context,
                       EffectTeamFilter filter)
{
    switch (filter)
    {
    case EffectTeamFilter::Any: return true;
    case EffectTeamFilter::Ally: return unit.team == context.scope.owner->team;
    case EffectTeamFilter::Enemy: return unit.team != context.scope.owner->team;
    }
    assert(false);
    return false;
}

bool matchesSelectorRequirements(const EffectUnitSnapshot& unit,
                                 const EffectSelector& selector,
                                 const EffectEventContext& context)
{
    if (selector.excludeOwner && unit.id == context.scope.owner->id)
    {
        return false;
    }
    if (!matchesTeamFilter(unit, context, selector.team))
    {
        return false;
    }
    if (selector.requiredBoundMagic
        && !unit.usesMagic(context.scope.binding.sourceId))
    {
        return false;
    }
    if (selector.requiredComboId && !unit.hasCombo(*selector.requiredComboId))
    {
        return false;
    }
    return selector.requiredMartialCategory == EffectMartialCategory::None
        || unit.martialCategory == selector.requiredMartialCategory;
}

bool matchesSelectorMembership(const EffectUnitSnapshot& unit,
                               const EffectSelector& selector,
                               const EffectEventContext& context)
{
    switch (selector.kind)
    {
    case EffectSelectorKind::ComboMembers:
        return unit.hasCombo(context.scope.binding.sourceId);
    case EffectSelectorKind::Allies:
    case EffectSelectorKind::LowestHpAllies:
    case EffectSelectorKind::HighestCurrentHpAllies:
    case EffectSelectorKind::LowestMpAllies:
        return unit.team == context.scope.owner->team;
    case EffectSelectorKind::Enemies:
    case EffectSelectorKind::HighestMpEnemy:
    case EffectSelectorKind::StrongestEnemies:
    case EffectSelectorKind::NearestEnemies:
    case EffectSelectorKind::FarthestEnemy:
        return unit.team != context.scope.owner->team;
    case EffectSelectorKind::AlliesUsingMartialCategory:
        return unit.team == context.scope.owner->team
            && unit.martialCategory == selector.requiredMartialCategory;
    case EffectSelectorKind::Self:
    case EffectSelectorKind::SourceUnit:
    case EffectSelectorKind::HitTarget:
    case EffectSelectorKind::OriginalAttackTarget:
    case EffectSelectorKind::AllLivingUnits:
    case EffectSelectorKind::UnitsInRadius:
        return true;
    case EffectSelectorKind::StatusHolder:
        break;
    }
    assert(false);
    return false;
}

std::pair<std::int64_t, int> strengthScore(const EffectUnitSnapshot& unit)
{
    std::int64_t score = unit.cost > 0 ? 1 : 0;
    for (int i = 0; i < unit.star; ++i)
        score = battleSaturatedMultiply64(score, unit.cost);
    return { score, unit.maxHp };
}

// The same rank comparison defines both deterministic ordering and random tie groups.
std::partial_ordering compareTargets(EffectSelectorKind kind, Pointf center,
    const EffectUnitSnapshot& lhs, const EffectUnitSnapshot& rhs)
{
    using enum EffectSelectorKind;
    switch (kind)
    {
    case LowestHpAllies:
        assert(lhs.maxHp > 0 && rhs.maxHp > 0);
        return std::int64_t{ lhs.hp } * rhs.maxHp <=> std::int64_t{ rhs.hp } * lhs.maxHp;
    case HighestCurrentHpAllies: return rhs.hp <=> lhs.hp;
    case LowestMpAllies: return lhs.mp <=> rhs.mp;
    case HighestMpEnemy: return rhs.mp <=> lhs.mp;
    case StrongestEnemies: return strengthScore(rhs) <=> strengthScore(lhs);
    case NearestEnemies: return distanceSquared(lhs.position, center) <=> distanceSquared(rhs.position, center);
    case FarthestEnemy: return distanceSquared(rhs.position, center) <=> distanceSquared(lhs.position, center);
    default: return std::partial_ordering::equivalent;
    }
}

bool checkEffect(EffectCheck check, const EffectEventContext& context, const EffectUnitSnapshot& target)
{
    using enum EffectCheck;
    const auto& owner = *context.scope.owner;
    const auto& binding = context.scope.binding;
    const auto* damage = resolvedDamage(context);
    switch (check)
    {
    case MainHit:
    case RootAttack:
    {
        const auto* attack = effectAttackProvenance(context);
        if (!attack) return false;
        if (check == MainHit) return attack->mainHit;
        return attack->rootAttack;
    }
    case LastLivingAlly:
    case LastLivingComboMember:
    {
        const bool comboOnly = check == LastLivingComboMember;
        if (!owner.alive) return false;
        if (comboOnly && (binding.kind != EffectSourceKind::Combo || !owner.hasCombo(binding.sourceId))) return false;
        return std::ranges::count_if(context.header.battle.units, [&](const auto& unit)
        {
            return unit.alive && unit.team == owner.team && (!comboOnly || unit.hasCombo(binding.sourceId));
        }) == 1;
    }
    case TargetNotInvincible: return !target.invincible;
    case FirstHitOnEnemy:
    {
        const auto* hit = std::get_if<AttackEventData>(&context.payload);
        return hit && hit->firstHitOnEnemy;
    }
    case TargetPoisoned: return target.poisoned;
    case TargetIsStatusHolder:
        return context.scope.statusContribution && target.id == context.scope.statusContribution->holderUnitId;
    case EnemyHadNegativeStatus:
        return damage && damage->defenderBefore.team != owner.team && damage->defenderBefore.hasNegativeStatus;
    case EventTargetInCombo:
    {
        const auto* hit = transactionTargetSnapshot(context);
        return binding.kind == EffectSourceKind::Combo && hit && hit->hasCombo(binding.sourceId);
    }
    case OwnerDealtDamage:
        return damage && damage->attackerBefore && damage->attackerBefore->id == owner.id;
    case OwnerReceivedDamage: return damage && damage->defenderBefore.id == owner.id;
    case KilledTarget: return damage && damage->killed;
    case AttackDamage:
    {
        // Death observers also carry a damage origin.
        const auto* hit = std::get_if<DamageEventData>(&context.payload);
        return hit && std::holds_alternative<BattleAttackProvenance>(hit->origin);
    }
    case CriticalHit:
        return damage && damage->critical && !damage->blocked
            && std::holds_alternative<BattleAttackProvenance>(damage->origin);
    case AcceptedHit:
    case PositiveHit:
        return damage && !damage->blocked && std::holds_alternative<BattleAttackProvenance>(damage->origin)
            && (check == AcceptedHit || damage->finalHpDamage > 0);
    case PoisonTick:
    {
        if (!damage || damage->damageKind != BattleDamageKind::Poison) return false;
        const auto* origin = std::get_if<EffectRuleDamageOrigin>(&damage->origin);
        return origin && origin->statusContribution && origin->statusContribution->kind == BattleStatusKind::Poison;
    }
    }
    std::unreachable();
}

bool conditionsSatisfied(std::span<const EffectCondition> conditions,
                         const EffectEventContext& context,
                         const EffectUnitSnapshot& target)
{
    const auto satisfies = Overloaded{
        [&](EffectCheck check) { return checkEffect(check, context, target); },
        [&](IsUltimateCondition value)
        {
            const auto* cast = effectCastProvenance(context);
            return cast && cast->ultimate == value.expected;
        },
        [&](SourceHpRatioBelowCondition value)
        {
            const auto& owner = *context.scope.owner;
            return owner.maxHp > 0 && std::int64_t{owner.hp} * 100 < std::int64_t{owner.maxHp} * value.percent;
        },
        [&](TargetHpRatioAtMostCondition value)
        {
            return target.maxHp > 0 && std::int64_t{target.hp} * 100 <= std::int64_t{target.maxHp} * value.percent;
        },
        [&](CastDistinctTargetCountAtLeastCondition value)
        {
            const auto* aggregate = std::get_if<CastAggregateEventData>(&context.payload);
            return aggregate && aggregate->distinctTargetCount >= value.count;
        },
        [&](AttackOrdinalEqualsCondition value)
        {
            const auto* attack = effectAttackProvenance(context);
            return attack && attack->attackOrdinal == value.ordinal;
        },
    };
    return std::ranges::all_of(conditions, [&](const auto& condition) { return std::visit(satisfies, condition); });
}

std::optional<CastPropagationPolicy> propagationPolicy(const EffectEventContext& context)
{
    if (const auto* attack = effectAttackProvenance(context))
    {
        return attack->propagation;
    }
    if (const auto* cast = effectCastProvenance(context))
    {
        return cast->propagation;
    }
    return std::nullopt;
}

struct BoundEffectRuleView
{
    const EffectSourceBinding& binding;
    const EffectRule& definition;
    const EffectRule& rule() const { return definition; }
    std::uint32_t order{};
    std::optional<BattleCastId> castScope;

    BoundEffectRuleView(const BoundEffectRule& bound)
        : binding(bound.binding), definition(bound.rule()), order(bound.order)
        , castScope(bound.castScope) {}
    BoundEffectRuleView(const EffectSourceBinding& binding, const EffectRule& rule,
                       std::uint32_t order)
        : binding(binding), definition(rule), order(order) {}
};

bool isOwnerObservation(const BoundEffectRuleView& bound,
                        const EffectEventContext& context)
{
    if (context.event == EffectEvent::AllyDied) return true;
    const auto* target = transactionTargetSnapshot(context);
    return target && target->id == bound.binding.ownerUnitId;
}

bool ruleObservesEvent(const BoundEffectRuleView& bound,
                       const EffectEventContext& context)
{
    switch (bound.rule().observation)
    {
    case EffectObservationScope::Owner:
        return bound.binding.ownerUnitId < 0
            || bound.binding.ownerUnitId == context.scope.owner->id;
    case EffectObservationScope::OwnerTeamEventSource:
    case EffectObservationScope::SourceOwnerTeamEventSource:
    {
        const auto* source = sourceSnapshot(context);
        return source && source->team == bound.binding.sourceTeam;
    }
    case EffectObservationScope::ComboMemberEventSource:
    {
        const auto* source = sourceSnapshot(context);
        const auto* owner = context.header.battle.findUnit(bound.binding.ownerUnitId);
        assert(bound.binding.kind == EffectSourceKind::Combo);
        assert(owner && source);
        return owner->alive && source->alive
            && source->team == bound.binding.sourceTeam
            && source->hasCombo(bound.binding.sourceId);
    }
    case EffectObservationScope::EventTarget:
    {
        const auto* target = transactionTargetSnapshot(context);
        return target && target->id == bound.binding.ownerUnitId;
    }
    case EffectObservationScope::StatusHolderEventSource:
        return context.scope.statusContribution
            && (context.event == EffectEvent::FrameAdvanced
                || sourceUnitId(context)
                    == context.scope.statusContribution->holderUnitId);
    case EffectObservationScope::StatusHolderEventTarget:
    {
        const auto* target = transactionTargetSnapshot(context);
        // Damage resolution dispatches separate attacker and defender events; holder on-hit behaviors run only on the defender dispatch.
        return context.scope.statusContribution
            && target
            && (context.event != EffectEvent::DamageResolved
                || context.header.owner->id == target->id)
            && target->id == context.scope.statusContribution->holderUnitId;
    }
    case EffectObservationScope::StatusSourceEventSource:
        return context.scope.statusContribution
            && sourceUnitId(context) == context.scope.statusContribution->sourceUnitId;
    }
    assert(false);
    return false;
}

bool isHitRuleEvent(EffectEvent event)
{
    switch (event)
    {
    case EffectEvent::MainHitBeforeDamage:
    case EffectEvent::HitBeforeDamage:
    case EffectEvent::DamageResolved:
    case EffectEvent::ShieldBroken:
    case EffectEvent::UnitDied:
        return true;
    default:
        return false;
    }
}

bool ruleAllowedByPropagation(const BoundEffectRuleView& bound,
                              const EffectEventContext& context)
{
    const auto policy = propagationPolicy(context);
    if (!policy)
    {
        return true;
    }
    if (*policy == CastPropagationPolicy::SourceHitRulesOnly
        && !isHitRuleEvent(context.event))
    {
        return false;
    }
    if (isOwnerObservation(bound, context))
    {
        return true;
    }
    if (bound.rule().observation != EffectObservationScope::Owner)
    {
        return *policy != CastPropagationPolicy::NoEffectRules;
    }
    switch (*policy)
    {
    case CastPropagationPolicy::SourceRules:
        return true;
    case CastPropagationPolicy::SourceHitRulesOnly:
        return true;
    case CastPropagationPolicy::SuppressUltimateRules:
        return bound.binding.kind != EffectSourceKind::Magic;
    case CastPropagationPolicy::BorrowedUltimateRules:
        return true;
    case CastPropagationPolicy::NoEffectRules:
        return false;
    }
    assert(false);
    return false;
}

// An owner's death passive belongs to the unit, independent of the killing shot
// or any ultimate it happens to be borrowing when it dies.
bool isOwnerDeathRule(const EffectRule& rule)
{
    return rule.event == EffectEvent::UnitDied && rule.observation == EffectObservationScope::Owner;
}

bool ruleMatchesMagicCast(const BoundEffectRuleView& bound,
                          const EffectEventContext& context)
{
    if (bound.binding.kind != EffectSourceKind::Magic || isOwnerDeathRule(bound.rule()))
    {
        return true;
    }
    const auto* cast = effectCastProvenance(context);
    if (!cast)
    {
        return true;
    }
    if (cast->origin == CastOriginKind::Reflection)
    {
        // Reflected child casts have no skill identity; the incoming skill remains only in the attack payload
        // as presentation and potency metadata, and no skill-bound rule may observe this synthetic cast.
        return false;
    }
    if (bound.rule().observation != EffectObservationScope::Owner)
    {
        return true;
    }
    if (isOwnerObservation(bound, context))
    {
        // Defender/death observation rules subscribe to the bound owner, not
        // to the incoming attacker's selected magic.
        return true;
    }
    if (cast->propagation == CastPropagationPolicy::BorrowedUltimateRules)
    {
        return true;
    }
    return cast->ultimate && cast->magicId == bound.binding.sourceId;
}

// Check eligibility against the original event before rebinding the observer.
// Commands retain the real trigger even when the rule sees a borrowed skill.
bool observeRule(const BoundEffectRuleView& bound, EffectEventContext& context)
{
    if (!ruleObservesEvent(bound, context)) return false;
    auto& scope = context.scope;
    if (bound.castScope)
    {
        const auto* cast = effectCastProvenance(context);
        if (cast && cast->castId == *bound.castScope)
        {
            BattleCastProvenance* borrowed;
            if (const auto* attack = effectAttackProvenance(context))
            {
                auto& copy = scope.borrowed.emplace<BattleAttackProvenance>(*attack);
                copy.propagation = CastPropagationPolicy::BorrowedUltimateRules;
                borrowed = &copy.cast;
            }
            else
                borrowed = &scope.borrowed.emplace<BattleCastProvenance>(*cast);
            borrowed->magicId = bound.binding.sourceId;
            borrowed->origin = CastOriginKind::BorrowedEffect;
            borrowed->propagation = CastPropagationPolicy::BorrowedUltimateRules;
        }
        else if (cast && !isOwnerObservation(bound, context))
            return false;
    }

    scope.binding = bound.binding;
    if (bound.rule().observation != EffectObservationScope::Owner)
    {
        scope.owner = context.header.battle.findUnit(bound.binding.ownerUnitId);
        if (!scope.owner)
            throw std::logic_error(std::format("觀察規則的效果擁有者 {} 不存在", bound.binding.ownerUnitId));
    }
    return ruleAllowedByPropagation(bound, context) && ruleMatchesMagicCast(bound, context);
}

bool transfersRules(const EffectAction& action)
{
    return std::holds_alternative<BorrowEffectRulesAction>(action)
        || std::holds_alternative<CopyAttackDefinitionAction>(action);
}

// Borrow combat effects only. Setup, revival and status-internal actions stay
// with their owner, and a borrowed rule cannot start another copy or borrow.
bool canBorrow(const EffectAction& action)
{
    return std::visit([]<class T>(const T&)
    {
        return std::is_same_v<T, ModifyAttributeAction> || std::is_same_v<T, ModifyDamageAction>
            || std::is_same_v<T, ChangeResourceAction>
            || std::is_same_v<T, StarSiphonAction>
            || std::is_same_v<T, TransferDebuffsAction> || std::is_same_v<T, LifeDeathSealAction>
            || std::is_same_v<T, ApplyStatusAction>
            || std::is_same_v<T, RemoveStatusAction> || std::is_same_v<T, SpreadPoisonAction>
            || std::is_same_v<T, DealDamageAction> || std::is_same_v<T, ModifyAttackAction>
            || std::is_same_v<T, ForceMoveAction> || std::is_same_v<T, CreateAreaAction>
            || std::is_same_v<T, CastDeliveryAction> || std::is_same_v<T, SetCastMpCostAction>
            || std::is_same_v<T, FreeRepeatAction> || std::is_same_v<T, AutoUltimateCastRequest>
            || std::is_same_v<T, AddStunLayersAction> || std::is_same_v<T, GrowingStunAction>
            || std::is_same_v<T, ChargeCastFromDamageAction> || std::is_same_v<T, RecordMaximumDamageAction>
            || std::is_same_v<T, ApplyRecordedMaximumAction> || std::is_same_v<T, StartDamageAbsorptionAction>
            || std::is_same_v<T, TransferRescueAction> || std::is_same_v<T, SettleRemainingStatusDamageAction>;
    }, action);
}

bool canCopyAttack(std::span<const BoundEffectRule> rules, const EffectUnitSnapshot& unit)
{
    return unit.ultimateMagicId >= 0 && std::ranges::none_of(rules, [&](const auto& bound)
    {
        return !bound.castScope && bound.binding.kind == EffectSourceKind::Magic
            && bound.binding.ownerUnitId == unit.id && bound.binding.sourceId == unit.ultimateMagicId
            && std::ranges::any_of(bound.rule().actions, transfersRules);
    });
}

bool isCastTrait(const EffectRule& rule)
{
    return std::ranges::any_of(rule.actions, [](const EffectAction& action)
    {
        if (const auto* attack = std::get_if<ModifyAttackAction>(&action))
        {
            return !std::holds_alternative<std::monostate>(attack->runtimeBehavior)
                && !std::holds_alternative<ExpandingSpiralAttackBehavior>(
                    attack->runtimeBehavior);
        }
        if (const auto* movement = std::get_if<ForceMoveAction>(&action))
        {
            return movement->resolveOnAttackHit;
        }
        return std::holds_alternative<CastDeliveryAction>(action);
    });
}

bool isMainHitCondition(const EffectCondition& condition)
{
    const auto* check = std::get_if<EffectCheck>(&condition);
    return check && *check == EffectCheck::MainHit;
}

bool isExecute(const EffectAction& action)
{
    if (const auto* damage = std::get_if<DealDamageAction>(&action))
    {
        return damage->kind == BattleDamageKind::Execute;
    }
    if (const auto* modifier = std::get_if<ModifyDamageAction>(&action))
    {
        return modifier->operation == DamageModifierOperation::ExecuteBelowMaxHpPercent;
    }
    return false;
}

EffectExecutionInputs executionInputs(const EffectEventContext& context)
{
    EffectExecutionInputs inputs{
        .frame = context.header.executionFrame.value_or(context.header.frame),
    };
    if (const auto* attack = effectEventAttackProvenance(context.payload)) inputs.trigger = *attack;
    else if (const auto* cast = effectEventCastProvenance(context.payload)) inputs.trigger = *cast;
    if (const auto* hit = std::get_if<AttackEventData>(&context.payload))
        inputs.acceptedTargetId = hit->targetUnitId;
    inputs.retainCastUntilDamageDescendants = context.header.retainCastUntilDamageDescendants
        && context.event != EffectEvent::CastSettled;
    return inputs;
}

int areaTeamDomain(const EffectEventContext& context)
{
    return std::visit(Overloaded{
        [&](const AttackEventData& attack) {
            const int id = attack.targetUnitId >= 0 ? attack.targetUnitId : attack.provenance.cast.sourceUnitId;
            return context.header.battle.findUnit(id)->team;
        },
        [&](const DamageEventData& hit) {
            return context.event == EffectEvent::DamageResolved ? context.header.owner->team : hit.defenderBefore.team;
        },
        [&](const auto&) { return context.header.owner->team; },
    }, context.payload);
}

struct CommandEmitter
{
    EffectCounterMap& counters;
    std::span<const BoundEffectRule> rules;
    const BoundEffectRuleView& bound;
    const EffectEventContext& context;
    BattleRuntimeRandom& random;
    std::vector<EffectCommand>& commands;

    void append(const EffectCommandMetadata& metadata, EffectCommandValue value)
    {
        commands.push_back({ metadata, std::move(value), executionInputs(context) });
    }

    void appendDamage(const EffectCommandMetadata& metadata, std::int64_t amount,
        BattleDamageKind kind, std::vector<int> targets)
    {
        if (amount <= 0 || targets.empty()) return;
        assert(amount <= std::numeric_limits<int>::max());
        DealDamageEffectCommand damage;
        damage.amount = static_cast<int>(amount);
        damage.kind = kind;
        damage.delivery.statusTickPresentation = false;
        damage.delivery.targetUnitIds = std::move(targets);
        append(metadata, std::move(damage));
    }

    int evaluate(const EffectNumber& number, const EffectUnitSnapshot& target) const
    {
        return BattleEffectSystem::evaluateNumber(number, context, target);
    }

    int& castMaximumHit() const
    {
        const auto* cast = effectCastProvenance(context);
        assert(cast);
        return counters[{bound.binding, cast->castId}].maximumHit;
    }

    ApplyStatusAction prepareApplication(ApplyStatusAction application, const EffectUnitSnapshot& target) const
    {
        if (application.stacksPerStar)
        {
            application.stacks = battleSaturatedAdd(application.stacks,
                battleSaturatedMultiply(application.stacksPerStar, context.scope.owner->star));
            application.stacksPerStar = 0;
        }
        if (application.stackLimitPerStar)
        {
            assert(!application.stackLimit);
            application.stackLimit = battleSaturatedMultiply(application.stackLimitPerStar, context.scope.owner->star);
            application.stackLimitPerStar = 0;
        }
        // Most applications can share the immutable definition. Copy only when
        // an amount captures the producer or the recipient's initial maximum HP.
        if (!application.behavior) return application;
        std::shared_ptr<StatusBehaviorDefinition> captured;
        const auto& behaviorRules = application.behavior->rules;
        for (std::size_t i = 0; i < behaviorRules.size(); ++i)
        {
            const auto& actions = behaviorRules[i].actions;
            for (std::size_t j = 0; j < actions.size(); ++j)
            {
                std::visit([&]<class T>(const T& action)
                {
                    if constexpr (requires { action.amount; })
                    {
                        int value{};
                        switch (action.amount.base)
                        {
                        case EffectNumberBase::SourceStar: value = context.scope.owner->star; break;
                        case EffectNumberBase::SourceFightsWon: value = context.scope.owner->fightsWon; break;
                        case EffectNumberBase::ApplicationTargetMaxHp: value = target.maxHp; break;
                        default: return;
                        }
                        if (!captured) captured = std::make_shared<StatusBehaviorDefinition>(*application.behavior);
                        auto& amount = std::get<T>(captured->rules[i].actions[j]).amount;
                        amount.base = EffectNumberBase::Captured;
                        amount.capturedValue = value;
                    }
                }, actions[j]);
            }
        }
        if (captured) application.behavior = std::move(captured);
        return application;
    }

    void emit(const EffectAction& effectAction, const EffectUnitSnapshot& target, std::uint32_t actionOrder)
    {
        if (transfersRules(effectAction))
        {
            const auto policy = propagationPolicy(context);
            if (bound.castScope || policy == CastPropagationPolicy::BorrowedUltimateRules
                || policy == CastPropagationPolicy::SuppressUltimateRules)
                return;
        }
        auto metadata = EffectCommandMetadata{
            .binding = bound.binding,
            .ruleId = bound.rule().id,
            .statusProducerFamilyRuleId = bound.rule().statusProducerFamilyRuleId,
            .event = context.event,
            .ruleOrder = bound.order,
            .actionOrder = actionOrder,
            .targetUnitId = target.id,
            .eventSourceUnitId = sourceUnitId(context).value_or(-1),
        };
        if (context.scope.statusContribution)
        {
            metadata.ruleId = context.scope.statusContribution->producerRuleId;
            metadata.ruleOrder = context.scope.statusContribution->producerRuleOrder;
            metadata.statusContribution = context.scope.statusContribution;
        }

        std::visit(Overloaded{
            [&](const ModifyAttributeAction& action) { append(metadata, action.resolved(evaluate(action.amount, target))); },
            [&](const ModifyDamageAction& action) { append(metadata, action.resolved(evaluate(action.amount, target))); },
            [&](const ChangeResourceAction& action)
            {
                int destinationId = -1;
                if (action.transferDestination)
                {
                    const auto targets = BattleEffectSystem::selectTargets(*action.transferDestination, context, random);
                    assert(targets.size() == 1);
                    destinationId = targets.front();
                }
                auto primary = action.amount;
                if (action.distinctHitLimit > 0)
                {
                    const int hits = std::get<CastAggregateEventData>(context.payload).distinctTargetCount;
                    // Multiply before rounding so one cast produces one heal.
                    primary.percent *= std::min(action.distinctHitLimit, hits);
                }
                ResourceEffectAmount amount = context.event == EffectEvent::BattleInitialized
                    ? ResourceEffectAmount{ InitializationResourceAmount{ action.amount, action.additionalAmount } }
                    : ResourceEffectAmount{ battleSaturatedAdd(evaluate(primary, target),
                        action.additionalAmount ? evaluate(*action.additionalAmount, target) : 0) };
                append(metadata, prepareChangeResource(action,
                    std::move(amount), destinationId));
            },
            [](const HealingReceivedAction&) { assert(false); }, // Passive modifiers never dispatch.
            [&](const ApplyStatusAction& action)
            {
                append(metadata, prepareApplication(action, target));
            },
            [&](const LifeDeathSealAction& action)
            {
                const int rank = std::min(context.scope.owner->star, 3) - 1;
                const ApplyStatusAction stun{.status = BattleStatusKind::Stun,
                    .durationFrames = action.stunFrames[rank], .stack = EffectStackPolicy::Refresh};
                append(metadata, ApplyStatusAction{.status = BattleStatusKind::LifeDeathSeal,
                    .durationFrames = action.sealFrames,
                    .behavior = statusBehavior({{.event = EffectEvent::UltimateCommitted,
                        .observation = EffectObservationScope::StatusHolderEventSource,
                        .selector = {EffectSelectorKind::StatusHolder},
                        .actions = {ConsumeThisStatusAction{.whenDepleted = stun}}}})});
            },
            [&](const ConsumeThisStatusAction& action)
            {
                assert(context.scope.statusContribution);
                append(metadata, action);
            },
            [](PreventContactAction) { assert(false); }, // Checked before hit effects.
            [](const BlockPositiveDamageAction&) { assert(false); },
            [&](const DealDamageAction& action)
            {
                append(metadata, prepareDealDamage(action, evaluate(action.amount, target)));
            },
            [&](const ModifyAttackAction& action)
            {
                ModifyAttackEffectCommand attack{action};
                if (action.source)
                {
                    const auto sourceUnitIds = BattleEffectSystem::selectTargets(
                        *action.source,
                        context,
                        random);
                    if (sourceUnitIds.empty())
                    {
                        if (action.soloStrengthPct)
                        {
                            attack.strengthPct = *action.soloStrengthPct;
                            attack.mainHit = false;
                            append(metadata, std::move(attack));
                        }
                        return;
                    }
                    assert(sourceUnitIds.size() == 1);
                    const auto* selected = snapshotForTarget(context, sourceUnitIds.front());
                    assert(selected);
                    attack.source = ResolvedEffectAttackSource{
                        .unitId = selected->id,
                        .position = selected->position,
                        .attack = selected->attack,
                    };
                }
                if (action.damageOverride) attack.damageOverride = evaluate(*action.damageOverride, target);
                append(metadata, std::move(attack));
            },
            [&](const ForceMoveAction& action)
            {
                append(metadata, action);
            },
            [&](const CreateAreaAction& action)
            {
                const int start = context.header.executionFrame.value_or(context.header.frame);
                BattleAreaEffect request{
                    .source = metadata.binding,
                    .ruleId = metadata.ruleId,
                    .targetTeamDomain = areaTeamDomain(context),
                    .radiusUnits = evaluate(action.radiusUnits, target),
                    .createdFrame = start,
                    .expiresFrameExclusive = start + evaluate(action.durationFrames, target),
                    .sourceDeath = action.sourceDeath,
                    .merge = action.merge,
                    .modifiers = action.modifiers,
                };
                if (action.anchor == AreaAnchor::HitPosition)
                    request.fixedPosition = std::get<AttackEventData>(context.payload).position;
                for (auto& modifier : request.modifiers)
                {
                    if (modifier.kind == AreaModifierKind::Attribute
                        || modifier.kind == AreaModifierKind::PeriodicDamage)
                    {
                        modifier.amount = {.flat = evaluate(modifier.amount, target)};
                    }
                    if (modifier.kind == AreaModifierKind::PeriodicDamage)
                    {
                        modifier.targetMaxHpPercent = {.flat = evaluate(modifier.targetMaxHpPercent, target)};
                    }
                }
                append(metadata, std::move(request));
            },
            [](const CastDeliveryAction&) { assert(false); }, // Read by the caster, never dispatched.
            [&](const AddStunLayersAction& action)
            {
                auto& layers = counters[{bound.binding}].stunLayers;
                layers = std::min(layers + action.layers, action.limit);
            },
            [&](const GrowingStunAction& action)
            {
                const std::int64_t layers = counters[{bound.binding}].stunLayers;
                const auto frames = action.baseFrames + layers * action.framesPerLayer;
                append(metadata, ApplyStatusAction{
                    .status = BattleStatusKind::Stun,
                    .durationFrames = static_cast<int>(std::min<std::int64_t>(frames, action.maximumFrames)),
                    .stack = EffectStackPolicy::Refresh,
                });
            },
            [&](const ChargeCastFromDamageAction&)
            {
                castMaximumHit() = std::get<CastEventData>(context.payload).highestReceivedHit;
            },
            [&](const RecordMaximumDamageAction&)
            {
                const auto& damage = std::get<DamageEventData>(context.payload);
                if (!matchesDamageChannel(DamageChannel::Strike, battleDamageChannel(damage.damageKind))) return;
                auto& maximum = castMaximumHit();
                maximum = std::max(maximum, damage.finalHpDamage);
            },
            [&](const ApplyRecordedMaximumAction& action)
            {
                const int maximum = context.event == EffectEvent::AttackCommitted
                    ? std::get<CastEventData>(context.payload).highestReceivedHit
                    : castMaximumHit();
                const auto amount = std::int64_t{maximum} * action.percentAtStar(context.scope.owner->star) / 100;
                if (amount <= 0) return;
                assert(amount <= std::numeric_limits<int>::max());
                if (action.asShield)
                {
                    append(metadata, ChangeResourceEffectCommand{
                        .resource = BattleResource::Shield,
                        .amount = static_cast<int>(amount),
                        .kind = ResourceChangeKind::Grant,
                    });
                }
                else appendDamage(metadata, amount, BattleDamageKind::Pure, { target.id });
            },
            [&](const BorrowEffectRulesAction& value)
            {
                auto sources = BattleEffectSystem::selectTargets(value.sourceUnits, context, random);
                // One source for each pair of stars, rounding up, with at most two sources.
                const int desired = std::clamp((context.scope.owner->star + 1) / 2, 1, 2);
                if (static_cast<int>(sources.size()) > desired)
                    sources.resize(static_cast<std::size_t>(desired));
                append(metadata, BorrowEffectRulesCommand{std::move(sources)});
            },
            [&](const CopyAttackDefinitionAction& value)
            {
                auto sources = BattleEffectSystem::selectTargets(value.sourceUnits, context, random,
                    [&](const EffectUnitSnapshot& candidate) { return canCopyAttack(rules, candidate); });
                if (static_cast<int>(sources.size()) > value.copyCount)
                    sources.resize(static_cast<std::size_t>(value.copyCount));
                append(metadata, CopyAttackDefinitionCommand{std::move(sources)});
            },
            [&](const StarSiphonAction& action)
            {
                const int rank = context.scope.owner->star - 1;
                append(metadata, StarSiphonCommand{effectCastProvenance(context)->castId,
                    action.drain[rank], action.restoreLimit[rank], action.hpPerMp[rank],
                    action.attackPerMp[rank], action.attackLimit[rank]});
            },
            [&](const HealAttackerByMissingMpAction& value)
            {
                const auto* attacker = sourceSnapshot(context);
                const auto* victim = transactionTargetSnapshot(context);
                assert(attacker && victim);
                auto healMetadata = metadata;
                healMetadata.targetUnitId = attacker->id;
                ChangeResourceAction heal;
                heal.healSourcePolicy = EffectHealSourcePolicy::AllowDead;
                const int amount = battleSaturatedInt(static_cast<std::int64_t>(
                    std::max(0, value.mpCeiling - victim->mp)) * attacker->star / 2);
                append(healMetadata, prepareChangeResource(heal, amount));
            },
            [&](const auto& value) { append(metadata, value); },
        }, effectAction);
    }
};

}  // namespace

const EffectUnitSnapshot* BattleEffectReadView::findUnit(int unitId) const
{
    if (static_cast<std::size_t>(unitId) < units.size() && units[unitId].id == unitId)
        return &units[unitId];
    const auto it = std::ranges::find(units, unitId, &EffectUnitSnapshot::id);
    return it == units.end() ? nullptr : &*it;
}

std::size_t BattleEffectRuleStore::append(EffectSourceBinding binding, const EffectRule& rule)
{
    return bind(binding, std::make_shared<const EffectRule>(rule));
}

std::size_t BattleEffectRuleStore::bind(EffectSourceBinding binding,
    std::shared_ptr<const EffectRule> definition, std::optional<BattleCastId> cast)
{
    const auto& rule = *definition;
    if (rule.observation == EffectObservationScope::ComboMemberEventSource
        && binding.kind != EffectSourceKind::Combo)
    {
        throw std::invalid_argument("同門出招觀察只支援羈絆效果來源");
    }
    assert(nextRuleOrder_ < std::numeric_limits<std::uint32_t>::max());
    const auto index = rules_.size();
    assert(std::ranges::none_of(rules_, [&](const auto& existing)
    {
        return existing.binding == binding && existing.rule().id == rule.id;
    }));
    rules_.push_back({
        .binding = binding,
        .definition = std::move(definition),
        .order = nextRuleOrder_++,
        .castScope = cast,
        .runtime = { .intervalFramesRemaining = rule.initialIntervalFrames > 0 ? rule.initialIntervalFrames : rule.intervalFrames },
    });
    indexRule(index);
    return index;
}

void BattleEffectRuleStore::append(EffectSourceBinding binding,
                                   std::span<const EffectRule> rules)
{
    for (const auto& rule : rules)
    {
        append(binding, rule);
    }
}

void BattleEffectRuleStore::inheritRules(int sourceId, int targetId, int team, std::optional<int> comboId)
{
    const auto count = rules_.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& bound = rules_[i];
        auto binding = bound.binding;
        if (binding.ownerUnitId != sourceId || bound.castScope || bound.rule().event == EffectEvent::BattleInitialized)
            continue;
        if (comboId && (binding.kind != EffectSourceKind::Combo || binding.sourceId != *comboId))
            continue;
        binding.ownerUnitId = targetId;
        binding.sourceTeam = team;
        binding.runtimeInstanceId = 0;
        const auto index = bind(binding, bound.definition);
        if (!comboId && rules_[i].rule().observation == EffectObservationScope::ComboMemberEventSource)
            rules_[index].runtime.eligibleEventCount = rules_[i].runtime.eligibleEventCount;
    }
}

std::span<const BoundEffectRule> BattleEffectRuleStore::rules() const
{
    return rules_;
}

void BattleEffectRuleStore::bindBorrowedUltimateRules(BattleCastId castId,
    int ownerUnitId, int ownerTeam, std::span<const int> sourceUnitIds)
{
    assert(castId.valid() && ownerUnitId >= 0);
    const auto count = rules_.size();
    for (const int sourceId : sourceUnitIds)
    {
        // Each source with eligible rules gets one shared instance for this cast.
        std::uint64_t instance{};
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& source = rules_[i];
            auto binding = source.binding;
            if (source.castScope || binding.kind != EffectSourceKind::Magic || binding.ownerUnitId != sourceId
                || isOwnerDeathRule(source.rule()) || !std::ranges::all_of(source.rule().actions, canBorrow))
                continue;
            if (!instance) instance = nextRuntimeInstanceId_++;
            binding.ownerUnitId = ownerUnitId;
            binding.sourceTeam = ownerTeam;
            binding.runtimeInstanceId = instance;
            bind(binding, source.definition, castId);
        }
    }
}

int& BattleEffectRuleStore::siphonRecovery(const EffectSourceBinding& source, BattleCastId castId)
{
    return counters_[{source, castId}].siphonRecovery;
}

void BattleEffectRuleStore::removeCastScopedRules(BattleCastId castId)
{
    assert(castId.valid());
    std::set<std::uint64_t> removedInstances;
    for (const auto& bound : rules_)
    {
        if (bound.castScope == castId)
        {
            assert(bound.binding.runtimeInstanceId != 0);
            removedInstances.insert(bound.binding.runtimeInstanceId);
        }
    }
    for (auto& bound : rules_)
    {
        if (removedInstances.contains(bound.binding.runtimeInstanceId)) continue;
        std::erase_if(bound.runtime.activationEvaluations, [&](const auto& entry)
        {
            return entry.castId == castId.value();
        });
    }
    std::erase_if(counters_, [&](const auto& entry)
    {
        return entry.first.castId == castId
            || removedInstances.contains(entry.first.source.runtimeInstanceId);
    });
    if (removedInstances.empty())
    {
        return;
    }

    std::erase_if(rules_, [&](const BoundEffectRule& bound)
    {
        return bound.castScope == castId;
    });
    rebuildIndex();
}

void BattleEffectRuleStore::removeEquipment(EffectSourceBinding source)
{
    assert(source.kind == EffectSourceKind::Equipment || source.kind == EffectSourceKind::EquipmentSynergy);
    // Existing status contributions keep their source and tick schedule.
    std::erase_if(counters_, [&](const auto& counter) { return counter.first.source == source; });
    std::erase_if(rules_, [&](const auto& bound) { return bound.binding == source; });
    rebuildIndex();
}

void BattleEffectRuleStore::rebuildIndex()
{
    byEvent_ = {};
    for (std::size_t index = 0; index < rules_.size(); ++index) indexRule(index);
}

std::size_t BattleEffectRuleStore::castScopedRuleCount(BattleCastId castId) const
{
    return static_cast<std::size_t>(std::ranges::count_if(rules_, [&](const auto& bound)
    {
        return bound.castScope == castId;
    }));
}

void BattleEffectRuleStore::indexRule(std::size_t index)
{
    const auto& bound = rules_[index];
    const auto& rule = bound.rule();
    auto& event = byEvent_[static_cast<std::size_t>(rule.event)];
    const bool trait = isCastTrait(rule);
    if (trait)
    {
        assert(rule.observation == EffectObservationScope::Owner && rule.actions.size() == 1);
        assert(rule.selector == EffectSelector{} || rule.selector == EffectSelector{EffectSelectorKind::HitTarget});
        assert(!rule.maxActivations && !rule.sharedCooldownFrames && !rule.activationLimit);
        assert(!rule.chancePct || rule.event == EffectEvent::MainHitBeforeDamage);
        assert(std::ranges::all_of(rule.conditions, [](const auto& condition)
        {
            return std::holds_alternative<IsUltimateCondition>(condition);
        }));
    }
    // Bind order breaks ties within a source. Borrowed rules append in the same order.
    auto& indices = trait ? event.traits : event.triggers;
    const auto position = std::ranges::upper_bound(indices, bound.binding.kind,
        {}, [&](std::size_t i) { return rules_[i].binding.kind; });
    indices.insert(position, index);
}

int BattleEffectRuleStore::activationCount(const EffectSourceBinding& binding, EffectRuleId ruleId) const
{
    const auto found = std::ranges::find_if(rules_, [&](const auto& bound)
    {
        return bound.binding == binding && bound.rule().id == ruleId;
    });
    return found == rules_.end() ? 0 : found->runtime.activationCount;
}

void BattleEffectRuleStore::resetOwnerBattleActivationCounts(int ownerUnitId)
{
    assert(ownerUnitId >= 0);
    for (auto& bound : rules_)
    {
        if (bound.binding.ownerUnitId == ownerUnitId
            && !bound.castScope
            && bound.rule().event != EffectEvent::BattleInitialized
            && bound.rule().maxActivations > 0)
        {
            bound.runtime.activationCount = {};
        }
    }
}

bool BattleEffectSystem::eventPayloadMatches(const EffectEventContext& context)
{
    switch (context.event)
    {
    case EffectEvent::BattleInitialized:
        return std::holds_alternative<std::monostate>(context.payload);
    case EffectEvent::FrameAdvanced:
        return std::holds_alternative<FrameTickEventData>(context.payload);
    case EffectEvent::CastPlanned:
    case EffectEvent::AttackCommitted:
        return std::holds_alternative<CastEventData>(context.payload);
    case EffectEvent::UltimateCommitted:
    {
        const auto* data = std::get_if<CastEventData>(&context.payload);
        return data && data->provenance.ultimate;
    }
    case EffectEvent::AttackSpawned:
    case EffectEvent::ProjectileIntercepted:
    case EffectEvent::MainHitBeforeDamage:
    case EffectEvent::HitBeforeDamage:
    {
        const auto* data = std::get_if<AttackEventData>(&context.payload);
        if (!data) return false;
        if (context.event == EffectEvent::AttackSpawned || context.event == EffectEvent::ProjectileIntercepted)
            return data->targetUnitId < 0;
        return data->targetUnitId >= 0
            && (context.event != EffectEvent::MainHitBeforeDamage || data->provenance.mainHit);
    }
    case EffectEvent::CastContinuation:
    case EffectEvent::CastSettled:
        return std::holds_alternative<CastAggregateEventData>(context.payload);
    case EffectEvent::DamageResolved:
    case EffectEvent::ShieldBroken:
    case EffectEvent::UnitDied:
    case EffectEvent::AllyDied:
        return std::holds_alternative<DamageEventData>(context.payload);
    case EffectEvent::StatusPersistent:
        // Persistent rules are evaluated from status state without an event payload.
        return false;
    }
    return false;
}

int BattleEffectSystem::evaluateNumber(const EffectNumber& number,
                                       const EffectEventContext& context,
                                       const EffectUnitSnapshot& target)
{
    using enum EffectNumberBase;
    const auto& scope = context.scope;
    const auto& owner = *scope.owner;
    int layers = 1;
    if (number.statusScale == StatusNumberScale::PerContributionLayer)
        layers = scope.statusContribution->quantity;
    const auto scaled = [&](std::int64_t value, int divisor = 1)
    {
        return scaleEffectAmount(number, value, divisor, layers);
    };
    switch (number.base)
    {
    case Constant:
    case Captured: return passiveEffectAmount(number, layers);
    case SourceStar: return scaled(owner.star);
    case SourceFightsWon: return scaled(owner.fightsWon);
    case SourceComboPoints:
        assert(scope.binding.kind == EffectSourceKind::Combo && scope.binding.comboPoints > 0);
        return scaled(scope.binding.comboPoints);
    case SourceMaxHp: return scaled(owner.maxHp);
    case AttackByMissingHp:
    case SourceMissingHpRatio:
    {
        std::int64_t missing = std::clamp(owner.maxHp - owner.hp, 0, owner.maxHp);
        if (number.base == AttackByMissingHp) missing *= owner.attack;
        return scaled(missing, owner.maxHp);
    }
    case SourceCurrentMpRatio: return scaled(std::clamp(owner.mp, 0, owner.maxMp), owner.maxMp);
    case ApplicationTargetMaxHp:
    case TargetMaxHp: return scaled(target.maxHp);
    case TargetCurrentHp: return scaled(target.hp);
    case TargetMaxMp: return scaled(target.maxMp);
    case TargetCurrentCooldown: return scaled(target.activeCooldown);
    case FinalHpDamage: return scaled(std::get<DamageEventData>(context.payload).finalHpDamage);
    }
    std::unreachable();
}

namespace
{

std::pmr::vector<const EffectUnitSnapshot*> selectTargetsWithResource(const EffectSelector& selector,
    const EffectEventContext& context,
    BattleRuntimeRandom& random,
    const std::function<bool(const EffectUnitSnapshot&)>& candidateFilter,
    std::pmr::memory_resource* memoryResource)
{
    std::pmr::vector<const EffectUnitSnapshot*> candidates(memoryResource);
    const Pointf center = selector.kind == EffectSelectorKind::NearestEnemies ||
                                  selector.kind == EffectSelectorKind::FarthestEnemy
        ? context.scope.owner->position
        : selectorCenter(context);
    const EffectUnitSnapshot* requiredTarget = nullptr;
    if (selector.requiredTarget == EffectRequiredTarget::HitTarget) requiredTarget = transactionTargetSnapshot(context);
    if (selector.requiredTarget == EffectRequiredTarget::Self) requiredTarget = context.scope.owner;
    if (selector.requiredTarget
        && (!requiredTarget
            || !requiredTarget->alive
            || (candidateFilter && !candidateFilter(*requiredTarget))
            || !matchesSelectorRequirements(*requiredTarget, selector, context)
            || !matchesSelectorMembership(*requiredTarget, selector, context)))
    {
        return {};
    }

    auto addDirect = [&](const EffectUnitSnapshot* unit)
    {
        if (unit
            && (!candidateFilter || candidateFilter(*unit))
            && matchesSelectorRequirements(*unit, selector, context))
        {
            candidates.reserve(1);
            candidates.push_back(unit);
        }
    };

    switch (selector.kind)
    {
    case EffectSelectorKind::Self:
        addDirect(context.scope.owner);
        break;
    case EffectSelectorKind::StatusHolder:
        assert(context.scope.statusContribution);
        addDirect(context.header.battle.findUnit(
            context.scope.statusContribution->holderUnitId));
        break;
    case EffectSelectorKind::SourceUnit:
        addDirect(sourceSnapshot(context));
        break;
    case EffectSelectorKind::HitTarget:
        addDirect(transactionTargetSnapshot(context));
        break;
    case EffectSelectorKind::OriginalAttackTarget:
        if (const auto unitId = originalTargetUnitId(context))
        {
            addDirect(snapshotForTarget(context, *unitId));
        }
        break;
    default:
        candidates.reserve(context.header.battle.units.size());
        for (const auto& unit : context.header.battle.units)
        {
            if (!unit.alive
                || (candidateFilter && !candidateFilter(unit))
                || !matchesSelectorRequirements(unit, selector, context)
                || !matchesSelectorMembership(unit, selector, context))
            {
                continue;
            }

            if (selector.kind == EffectSelectorKind::UnitsInRadius
                && !battleWithinRadius(unit.position, center, selector.radiusUnits)) continue;
            candidates.push_back(&unit);
        }
        break;
    }

    if (requiredTarget)
    {
        std::erase_if(candidates, [requiredTarget](const EffectUnitSnapshot* candidate)
        {
            return candidate->id == requiredTarget->id;
        });
    }

    const auto rank = [&](const auto* lhs, const auto* rhs)
    {
        return compareTargets(selector.kind, center, *lhs, *rhs);
    };
    std::ranges::sort(candidates, [&](const auto* lhs, const auto* rhs)
    {
        const auto order = rank(lhs, rhs);
        return order == 0 ? lhs->id < rhs->id : order < 0;
    });
    if (selector.tieBreak == EffectTieBreak::BattleRandom)
    {
        for (std::size_t begin = 0; begin < candidates.size();)
        {
            std::size_t end = begin + 1;
            while (end < candidates.size() && rank(candidates[begin], candidates[end]) == 0) ++end;
            for (auto index = end; index > begin + 1; --index)
            {
                const auto offset = random.nextInt(static_cast<int>(index - begin));
                std::swap(candidates[index - 1], candidates[begin + offset]);
            }
            begin = end;
        }
    }
    const int targetCount = selector.kind == EffectSelectorKind::HighestMpEnemy ||
            selector.kind == EffectSelectorKind::FarthestEnemy
        ? 1
        : selector.count;
    if (targetCount > 0)
    {
        const auto slots = static_cast<std::size_t>(targetCount) - (requiredTarget != nullptr);
        if (candidates.size() > slots) candidates.resize(slots);
    }
    if (requiredTarget) candidates.insert(candidates.begin(), requiredTarget);
    return candidates;
}

std::pmr::vector<const EffectUnitSnapshot*> eligibleTargets(const EffectRule& rule,
    const EffectEventContext& context, BattleRuntimeRandom& random, std::pmr::memory_resource* memory)
{
    auto targets = selectTargetsWithResource(rule.selector, context, random, {}, memory);
    // Selection uses the board. Conditions and amounts see the event's before-state for its participants.
    for (auto& target : targets)
    {
        target = snapshotForTarget(context, target->id);
        assert(target);
    }
    std::erase_if(targets, [&](const auto* target)
    {
        return !conditionsSatisfied(rule.conditions, context, *target);
    });
    return targets;
}

}  // namespace

std::vector<int> BattleEffectSystem::selectTargets(const EffectSelector& selector,
    const EffectEventContext& context,
    BattleRuntimeRandom& random,
    const std::function<bool(const EffectUnitSnapshot&)>& candidateFilter)
{
    std::array<std::byte, 4096> buffer;
    std::pmr::monotonic_buffer_resource memory(buffer.data(), buffer.size());
    const auto targets = selectTargetsWithResource(selector, context, random, candidateFilter, &memory);
    std::vector<int> ids;
    ids.reserve(targets.size());
    for (const auto* target : targets) ids.push_back(target->id);
    return ids;
}

ChangeResourceEffectCommand prepareChangeResource(
    const ChangeResourceAction& action, ResourceEffectAmount amount,
    int transferDestinationId)
{
    return {
        .resource = action.resource,
        .amount = std::move(amount),
        .kind = action.kind,
        .healSourcePolicy = action.healSourcePolicy,
        .healRequiresFullMp = action.healRequiresFullMp,
        .transferDestinationId = transferDestinationId,
        .sourceShieldMaxHpPct = action.sourceShieldMaxHpPct,
        .activationLog = action.activationLog,
    };
}

DealDamageEffectCommand prepareDealDamage(
    const DealDamageAction& action, int amount)
{
    EffectDamageDelivery delivery{
        .areaProjectiles = action.areaProjectiles,
    };
    if (action.areaProjectiles && action.amount.base == EffectNumberBase::SourceMaxHp
        && action.amount.flat == 0 && action.amount.percent > 0)
        delivery.displayedSourceMaxHpPercent = action.amount.percent;
    return {
        .amount = amount,
        .kind = action.kind,
        .modifierPass = action.appliesDamageModifiers ? DamageModifierPass::Full : DamageModifierPass::None,
        .triggersHurtInvincibility = action.triggersHurtInvincibility,
        .delivery = std::move(delivery),
    };
}

const BattleCastProvenance* effectEventCastProvenance(const EffectEventPayload& payload)
{
    return std::visit(Overloaded{
        [](const CastEventData& data) { return &data.provenance; },
        [](const AttackEventData& data) { return &data.provenance.cast; },
        [](const CastAggregateEventData& data) { return &data.provenance; },
        [&](const DamageEventData& data) {
            return effectDamageCastProvenance(data.origin);
        },
        [](const auto&) -> const BattleCastProvenance* { return nullptr; },
    }, payload);
}

const BattleCastProvenance* effectCastProvenance(const EffectEventContext& context)
{
    if (const auto* cast = triggeringCast(context.scope.borrowed)) return cast;
    return effectEventCastProvenance(context.payload);
}

const BattleAttackProvenance* effectEventAttackProvenance(const EffectEventPayload& payload)
{
    return std::visit(Overloaded{
        [](const AttackEventData& data) { return &data.provenance; },
        [&](const DamageEventData& data) {
            return effectDamageAttackProvenance(data.origin);
        },
        [](const auto&) -> const BattleAttackProvenance* { return nullptr; },
    }, payload);
}

const BattleAttackProvenance* effectAttackProvenance(const EffectEventContext& context)
{
    if (const auto* attack = std::get_if<BattleAttackProvenance>(&context.scope.borrowed)) return attack;
    return effectEventAttackProvenance(context.payload);
}

bool BattleEffectRuleStore::traitApplies(const BoundEffectRule& bound, const EffectEventContext& event)
{
    auto context = event;
    return observeRule(bound, context)
        && conditionsSatisfied(bound.rule().conditions, context, *context.scope.owner);
}

BattleExecuteContact BattleEffectSystem::executeContactForAttack(
    const BattleEffectRuleStore& store,
    const EffectEventContext& context) const
{
    // Contact detection runs before hit rules; only identify execute rules observable by the current cast here,
    // tracking primary and secondary hit eligibility separately; target conditions, activation limits, and chance are evaluated on hit.
    BattleExecuteContact contact;
    for (const auto& bound : store.rules_)
    {
        const auto& rule = bound.rule();
        if (rule.event != EffectEvent::MainHitBeforeDamage
            && rule.event != EffectEvent::HitBeforeDamage)
        {
            continue;
        }
        if (!std::ranges::any_of(rule.actions, isExecute)) continue;
        const bool mainHit = !contact.mainHit;
        const bool secondaryHit = !contact.secondaryHit
            && rule.event == EffectEvent::HitBeforeDamage
            && !std::ranges::any_of(rule.conditions, isMainHitCondition);
        if (!mainHit && !secondaryHit) continue;
        auto observer = context;
        if (!observeRule(bound, observer)) continue;
        contact.mainHit |= mainHit;
        contact.secondaryHit |= secondaryHit;
        if (contact.mainHit && contact.secondaryHit) break;
    }
    return contact;
}

namespace
{
double effectActivationChancePct(const EffectRule& rule, const EffectEventContext& context)
{
    if (!rule.chancePct) return 100.0;
    if (const auto* hit = std::get_if<AttackEventData>(&context.payload);
        hit && hit->targetUnitId >= 0 && hit->provenance.cast.sourceUnitId == context.scope.owner->id)
    {
        return hit->provenance.hitProcChancePct(rule.chancePct);
    }
    if (const auto* damage = resolvedDamage(context);
        damage && damage->attackerBefore && damage->attackerBefore->id == context.scope.owner->id)
    {
        if (const auto* attack = std::get_if<BattleAttackProvenance>(&damage->origin))
            return attack->hitProcChancePct(rule.chancePct);
    }
    return *rule.chancePct;
}

void evaluateOrdinaryRule(
    EffectCounterMap& counters,
    std::span<const BoundEffectRule> rules,
    const BoundEffectRuleView& bound,
    EffectRuleRuntimeState& runtime,
    EffectEventContext& context,
    BattleRuntimeRandom& random,
    EffectCommands& result)
{
    const auto& rule = bound.rule();
    assert(rule.event == context.event);
    if (!observeRule(bound, context) || !ruleActivationAvailable(rule, runtime, context.header.frame)) return;
    if (rule.intervalFrames > 0)
    {
        assert(context.event == EffectEvent::FrameAdvanced);
        const auto& tick = std::get<FrameTickEventData>(context.payload);
        assert(tick.deltaFrames > 0);
        assert(runtime.intervalFramesRemaining > 0);
        runtime.intervalFramesRemaining -= tick.deltaFrames;
        if (runtime.intervalFramesRemaining > 0)
        {
            return;
        }
        runtime.intervalFramesRemaining = rule.intervalFrames;
    }

    if (rule.naturalCastsOnly)
    {
        const auto* cast = effectCastProvenance(context);
        if (!cast || !cast->natural())
            return;
    }
    if (rule.scheduledMpBarReleaseOnly)
    {
        const auto* commit = std::get_if<CastEventData>(&context.payload);
        if (!commit || !commit->scheduledMpBarRelease)
            return;
    }
    // Ineligible casts must not draw a random recipient.
    std::array<std::byte, 4096> buffer;
    std::pmr::monotonic_buffer_resource memory(buffer.data(), buffer.size());
    auto targets = eligibleTargets(rule, context, random, &memory);
    if (targets.empty()) return;
    if (rule.everyNthEvent > 0)
    {
        ++runtime.eligibleEventCount;
        if ((runtime.eligibleEventCount + rule.eventOrdinalOffset) % rule.everyNthEvent != 0)
        {
            return;
        }
    }

    const int luckChancePct = bound.binding.ownerUnitId >= 0 ? context.scope.owner->luckChancePct : 0;
    const double chancePct = effectActivationChancePct(rule, context);
    if (const auto& limit = rule.activationLimit)
    {
        const auto* cast = effectCastProvenance(context);
        assert(cast);
        std::erase_if(targets, [&](const auto* target)
        {
            const int targetId = limit->scope == EffectActivationScope::PerCast ? -1 : target->id;
            auto& evaluations = activationEvaluation(runtime, cast->castId, targetId);
            if (evaluations >= limit->maxEvaluations) return true;
            ++evaluations; // An initial roll and its luck retry share one evaluation.
            return !random.combatChance(chancePct, luckChancePct);
        });
        if (targets.empty()) return;
    }
    else if (!random.combatChance(chancePct, luckChancePct)) return;

    ++runtime.activationCount;
    if (rule.sharedCooldownFrames > 0)
    {
        runtime.sharedCooldownUntilFrame =
            static_cast<std::int64_t>(context.header.frame)
            + rule.sharedCooldownFrames;
    }
    CommandEmitter emitter{
        .counters = counters,
        .rules = rules,
        .bound = bound,
        .context = context,
        .random = random,
        .commands = result,
    };
    const auto& actions = rule.actions;
    for (std::uint32_t action = 0; action < actions.size(); ++action)
    {
        for (const auto* target : targets)
            emitter.emit(actions[action], *target, action);
    }
}

struct PendingRule
{
    EffectExecutionOrderKey order;
    std::size_t index{};
    BattleStatusContribution* status{};
    std::size_t insertionOrder{};

    BoundEffectRuleView bound(std::span<const BoundEffectRule> rules) const
    {
        if (!status) return rules[index];
        return { status->source.binding, status->behavior->rules[order.behaviorRuleOrder], order.producerRuleOrder };
    }

    EffectRuleRuntimeState& runtime(std::span<BoundEffectRule> rules) const
    {
        return status ? status->behaviorRuntime[order.behaviorRuleOrder] : rules[index].runtime;
    }

    EffectEventContext observation(const EffectEventContext& event, const BoundEffectRuleView& rule) const
    {
        auto context = event;
        if (status)
        {
            context.scope.statusContribution = EffectStatusContributionContext{
                .holderUnitId = order.holderUnitId,
                .sourceUnitId = status->source.binding.ownerUnitId,
                .kind = status->kind,
                .quantity = status->stacks,
                .appliedSequence = status->appliedSequence,
                .producerRuleId = *status->source.ruleId,
                .producerRuleOrder = order.producerRuleOrder,
                .producerActionOrder = order.producerActionOrder,
                .behaviorRuleOrder = order.behaviorRuleOrder,
            };
        }
        else if (event.event == EffectEvent::FrameAdvanced)
            context.scope.owner = event.header.battle.findUnit(rule.binding.ownerUnitId);
        return context;
    }
};

bool changesStatus(const EffectCommand& command)
{
    const auto& value = command.value;
    if (const auto* resource = std::get_if<ChangeResourceEffectCommand>(&value))
        return resource->resource == BattleResource::StatusShield || resource->resource == BattleResource::ControlShield;
    if (const auto* damage = std::get_if<ModifyDamageEffectCommand>(&value))
        return damage->persistent();
    // Timed modifiers can consume shields and take a slot in a limited cleanse.
    return std::holds_alternative<ModifyAttributeEffectCommand>(value)
        || std::holds_alternative<ApplyStatusAction>(value)
        || std::holds_alternative<ConsumeThisStatusAction>(value)
        || std::holds_alternative<RemoveStatusAction>(value)
        || std::holds_alternative<TransferDebuffsAction>(value)
        || std::holds_alternative<SpreadPoisonAction>(value);
}

void predictStatusChanges(const BattleRuntimeState& state, std::unique_ptr<BattleRuntimeState>& prediction,
    std::span<const EffectCommand> commands, BattleEffectReadView battle)
{
    // Poison spends a charge only after damage. That deferred consume cannot
    // affect another observer of this event and needs no prediction snapshot.
    if (commands.size() == 2 && std::holds_alternative<DealDamageEffectCommand>(commands.front().value)
        && std::holds_alternative<ConsumeThisStatusAction>(commands.back().value)
        && commands.front().metadata.actionOrder < commands.back().metadata.actionOrder) return;
    if (std::ranges::none_of(commands, changesStatus)) return;
    if (!prediction)
    {
        // Only actual commands can invalidate a later status. The reducer needs
        // the roster and modifiers, never the live casts, rules or attack world.
        prediction = std::make_unique<BattleRuntimeState>();
        if (battle.participantsOnly)
            for (const auto& unit : battle.units) prediction->units.append(state.units.require(unit.id));
        else
            prediction->units = state.units;
        prediction->gridTransform = state.gridTransform;
        prediction->movement.frame = state.movement.frame;
        prediction->effectCommands = state.effectCommands;
    }
    // A damage action defers the rest of its rule until damage has been resolved.
    while (!commands.empty())
    {
        const auto action = commands.front().metadata.actionOrder;
        bool delayed = false;
        do
        {
            delayed |= CoreDetail::reduceEffectCommand(*prediction, commands.front());
            commands = commands.subspan(1);
        } while (!commands.empty() && commands.front().metadata.actionOrder == action);
        if (delayed) break;
    }
}

bool isHitPoison(const EffectRule& rule)
{
    if (rule.event != EffectEvent::HitBeforeDamage || rule.actions.size() != 1) return false;
    const auto* status = std::get_if<ApplyStatusAction>(&rule.actions.front());
    return status && status->status == BattleStatusKind::Poison
        && status->stack == EffectStackPolicy::KeepStrongest;
}

// All on-hit poison belongs to this attacker and contact. Keep the first
// producer's credit, the longest clock, and the sum of the damage percentages.
void mergeHitPoison(EffectCommand& first, const EffectCommand& next)
{
    assert(first.metadata.binding.ownerUnitId == next.metadata.binding.ownerUnitId);
    assert(first.metadata.targetUnitId == next.metadata.targetUnitId);
    auto& poison = std::get<ApplyStatusAction>(first.value);
    const auto& added = std::get<ApplyStatusAction>(next.value);
    poison.durationFrames = std::max(poison.durationFrames, added.durationFrames);
    poison.stacks = std::max(poison.stacks, added.stacks);
    poison.behavior = poisonStatusBehavior(battleSaturatedAdd(
        poisonDamagePercent(poison.behavior), poisonDamagePercent(added.behavior)));
}

}  // namespace

EffectCommands BattleEffectSystem::dispatch(BattleRuntimeState& state, const EffectEventContext& context,
    BattleRuntimeRandom& random) const
{
    assert(eventPayloadMatches(context));
    auto& store = state.effectRules;
    const auto& indices = store.byEvent_[static_cast<std::size_t>(context.event)].triggers;
    std::array<std::byte, 8192> buffer;
    std::pmr::monotonic_buffer_resource memory(buffer.data(), buffer.size());
    std::pmr::vector<PendingRule> pending(&memory);
    const auto addRule = [&](std::size_t index)
    {
        const auto& bound = store.rules_[index];
        if (bound.emitterOnly && bound.binding != store.contactEmitter_) return;
        if (context.event == EffectEvent::FrameAdvanced)
        {
            const auto* owner = context.header.battle.findUnit(bound.binding.ownerUnitId);
            if (!owner || !owner->alive) return;
        }
        pending.push_back({
            .order = { bound.binding.kind, bound.order },
            .index = index,
            .insertionOrder = pending.size(),
        });
    };
    pending.reserve(indices.size());
    for (auto index : indices) addRule(index);
    const auto triggerCount = pending.size();
    const auto addStatuses = [&](BattleRuntimeUnitRecord& holder)
    {
        if (context.event == EffectEvent::FrameAdvanced && !holder.alive) return;
        for (auto& status : holder.status.statuses)
        {
            if (!status.behavior || status.stacks <= 0) continue;
            if (context.event == EffectEvent::HitBeforeDamage && status.behavior->contactGuard()) continue;
            assert(status.source.ruleId);
            const auto& rules = status.behavior->rules;
            assert(status.behaviorRuntime.size() == rules.size());
            for (std::uint32_t i = 0; i < rules.size(); ++i)
            {
                if (rules[i].event != context.event) continue;
                pending.push_back({
                    .order = statusBehaviorExecutionOrderKey(status, i, 0, holder.id),
                    .status = &status,
                    .insertionOrder = pending.size(),
                });
            }
        }
    };
    if (context.header.battle.participantsOnly)
    {
        for (const auto& unit : context.header.battle.units) addStatuses(state.units.require(unit.id));
    }
    else
        for (auto& holder : state.units.all()) addStatuses(holder);
    const auto sortPending = [&](std::size_t first)
    {
        std::sort(pending.begin() + first, pending.end(), [](const auto& lhs, const auto& rhs)
        {
            return std::tie(lhs.order, lhs.insertionOrder) < std::tie(rhs.order, rhs.insertionOrder);
        });
    };
    auto remainingStatuses = pending.size() - triggerCount;
    if (remainingStatuses) sortPending(0);
    std::unique_ptr<BattleRuntimeState> prediction;

    // Roll poison first, including chance scaled by hit potency. A shield
    // absorbs one combined application before later status rules are evaluated.
    EffectCommands poison;
    std::optional<std::size_t> firstPoison;
    if (context.event == EffectEvent::HitBeforeDamage)
    {
        for (const auto& item : pending)
        {
            if (item.status) continue;
            auto& bound = store.rules_[item.index];
            if (!isHitPoison(bound.rule())) continue;
            auto observation = context;
            evaluateOrdinaryRule(store.counters_, store.rules_, bound, bound.runtime, observation, random, poison);
            if (poison.empty()) continue;
            if (!firstPoison) firstPoison = item.index;
            if (poison.size() == 2)
            {
                mergeHitPoison(poison.front(), poison.back());
                poison.pop_back();
            }
        }
    }

    EffectCommands result;
    for (std::size_t index = 0; index < pending.size(); ++index)
    {
        const auto& item = pending[index];
        const auto firstCommand = result.size();
        const auto bound = item.bound(store.rules_);
        auto observation = item.observation(context, bound);
        auto& runtime = item.runtime(store.rules_);
        if (item.status)
        {
            --remainingStatuses;
            if (prediction)
            {
                const auto& status = prediction->units.require(item.order.holderUnitId).status;
                const auto remaining = BattleEffectCommandSystem::contributionQuantity(
                    status, item.status->appliedSequence, item.status->kind);
                if (!remaining) continue;
                if (statusCatalogEntry(item.status->kind).storage != StatusStorageModel::SharedLayerDebuff)
                    observation.scope.statusContribution->quantity = *remaining;
            }
            evaluateOrdinaryRule(store.counters_, {}, bound, runtime, observation, random, result);
            if (context.event == EffectEvent::CastSettled)
            {
                const auto castId = effectCastProvenance(context)->castId.value();
                std::erase_if(runtime.activationEvaluations, [=](const auto& entry) { return entry.castId == castId; });
            }
        }
        else if (isHitPoison(bound.rule()))
        {
            if (firstPoison != item.index) continue;
            result.push_back(std::move(poison.front()));
        }
        else
            evaluateOrdinaryRule(store.counters_, store.rules_, bound, runtime, observation, random, result);

        const auto commands = std::span(result).subspan(firstCommand);
        if (commands.empty()) continue;
        if (remainingStatuses) predictStatusChanges(state, prediction, commands, context.header.battle);
        const auto sizeBefore = pending.size();
        for (const auto& command : commands)
        {
            const auto* borrow = std::get_if<BorrowEffectRulesCommand>(&command.value);
            if (!borrow) continue;
            const auto* cast = effectCastProvenance(context);
            assert(cast);
            const auto& owner = *context.scope.owner;
            const auto first = indices.size();
            store.bindBorrowedUltimateRules(cast->castId, owner.id, owner.team, borrow->sourceUnitIds);
            // Borrowing adds only magic rules, the final source in the precedence order.
            for (auto added = first; added < indices.size(); ++added) addRule(indices[added]);
        }
        if (pending.size() != sizeBefore) sortPending(index + 1);
    }
    if (context.event == EffectEvent::CastSettled)
        store.removeCastScopedRules(effectCastProvenance(context)->castId);
    return result;
}

}  // namespace KysChess::Battle
