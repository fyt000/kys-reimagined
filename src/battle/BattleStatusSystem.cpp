#include "BattleStatusSystem.h"

#include "../ChessBattleEffectSemantics.h"
#include "../ChessBattleEffectTypes.h"
#include "BattleEffectSystem.h"
#include "BattleMath.h"
#include "BattleRuntimeUnits.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace KysChess::Battle
{

bool isNegativeBattleStatus(BattleStatusKind kind)
{
    return statusCatalogEntry(kind).negative();
}

bool isControlBattleStatus(BattleStatusKind kind)
{
    return statusCatalogEntry(kind).control();
}

bool BattleStatusEffectState::has(BattleStatusKind kind) const
{
    return find(kind) != nullptr;
}

int BattleStatusEffectState::remainingFrames(BattleStatusKind kind) const
{
    int remaining{};
    for (const auto& status : statuses)
    {
        if (status.kind == kind)
            remaining = std::max(remaining, status.remainingFrames);
    }
    return remaining;
}

void BattleStatusEffectState::clear(BattleStatusKind kind)
{
    std::erase_if(statuses, [kind](const auto& status) { return status.kind == kind; });
}

namespace
{

BattleStatusContribution& appendStatus(BattleStatusEffectState& effects,
    const ApplyStatusAction& request, const BattleStatusSource& source, int frames, int quantity)
{
    assert(statusCatalogEntry(request.status).storage == StatusStorageModel::ProducerOwnedContributions
        || !effects.has(request.status));
    auto& status = effects.statuses.emplace_back();
    status.kind = request.status;
    status.source = source;
    status.behavior = request.behavior;
    status.stackLimit = request.stackLimit;
    status.remainingFrames = frames;
    status.maximumFrames = frames;
    status.stacks = std::min(quantity, request.stackLimit.value_or(quantity));
    if (status.behavior)
    {
        status.behaviorRuntime.reserve(status.behavior->rules.size());
        for (const auto& rule : status.behavior->rules)
            status.behaviorRuntime.push_back({ .intervalFramesRemaining = rule.intervalFrames });
    }
    status.appliedSequence = effects.nextStatusSequence++;
    if (isNegativeBattleStatus(status.kind))
        status.negativeEffectSequence = effects.nextNegativeEffectSequence++;
    return status;
}

bool spendFrames(int& protection, int& duration)
{
    const int spent = std::min(protection, duration);
    protection -= spent;
    duration -= spent;
    return duration == 0;
}

}  // namespace

int poisonDamagePercent(
    const std::shared_ptr<const StatusBehaviorDefinition>& behavior)
{
    assert(behavior);
    const auto& tick = behavior->rules.front();
    return std::get<DealDamageAction>(tick.actions.front()).amount.percent;
}

bool BattleStatusSystem::blockWithStatusShield(BattleStatusEffectState& status, int& durationFrames)
{
    if (durationFrames > 0) return spendFrames(status.statusShield, durationFrames);
    int cost = DurationlessNegativeStatusShieldCost;
    return spendFrames(status.statusShield, cost);
}

void BattleStatusSystem::tick(BattleRuntimeUnits& records)
{
    for (auto& record : records.live())
    {
        if (record.invincible > 0) --record.invincible;

        // Both control timers expire before movement and cooldown checks, even without terrain.
        auto& statuses = record.status.statuses;
        for (auto it = statuses.begin(); it != statuses.end();)
        {
            if (it->remainingFrames > 0 && --it->remainingFrames == 0)
                it = statuses.erase(it);
            else
                ++it;
        }
    }
}

BattleStatusApplyResult BattleStatusSystem::apply(
    BattleRuntimeUnitRecord& target, const ApplyStatusAction& request, const BattleStatusSource& source)
{
    using Outcome = BattleStatusApplyOutcome;
    assert(request.durationFrames >= 0 && request.stacks > 0);
    assert(!request.stackLimit || *request.stackLimit > 0);
    assert(!request.behavior || source.ruleId);
    if (!target.alive) return {.outcome = Outcome::TargetDead};

    auto& effects = target.status;
    const auto& catalog = statusCatalogEntry(request.status);
    int frames = request.durationFrames;
    if (catalog.control())
    {
        assert(frames > 0);
        const auto& vitals = target.vitals;
        if (std::int64_t{vitals.hp} * 4 < vitals.maxHp)
            return {.outcome = Outcome::BlockedByControlImmunity};
        const int resistance = std::clamp(effects.controlResistancePct, 0, 100);
        frames = static_cast<int>(std::int64_t{frames} * (100 - resistance) / 100);
        if (frames == 0)
            return {.outcome = Outcome::BlockedByControlImmunity};
    }
    if (catalog.negative() && blockWithStatusShield(effects, frames))
        return {.outcome = Outcome::BlockedByStatusShield};
    if (catalog.control() && spendFrames(effects.controlShield, frames))
        return {.outcome = Outcome::BlockedByControlShield};

    BattleStatusApplyResult result{.appliedDurationFrames = frames};
    const auto accept = [&](const BattleStatusContribution& status, Outcome outcome, int value, bool applied = true)
    {
        result.contributionStacks = status.stacks;
        result.outcome = outcome;
        result.applied = applied;
        result.value = value;
        return result;
    };
    const auto add = [&](Outcome outcome)
    {
        auto& status = appendStatus(effects, request, source, frames, request.stacks);
        return accept(status, outcome, status.stacks);
    };

    if (catalog.storage == StatusStorageModel::SelectedDebuffInstance)
    {
        const auto* active = effects.find(request.status);
        const bool poison = request.status == BattleStatusKind::Poison;
        if (poison && active && request.stack == EffectStackPolicy::KeepStrongest)
        {
            const int strength = poisonDamagePercent(active->behavior);
            if (poisonDamagePercent(request.behavior) <= strength)
            {
                result.outcome = Outcome::KeptStronger;
                result.value = strength;
                return result;
            }
        }
        auto outcome = Outcome::Applied;
        if (active)
        {
            outcome = catalog.quantity == StatusQuantityModel::None ? Outcome::Refreshed : Outcome::Replaced;
            effects.clear(request.status);
        }
        auto& status = appendStatus(effects, request, source, frames, request.stacks);
        return accept(status, outcome, poison ? poisonDamagePercent(status.behavior) : status.stacks);
    }

    if (catalog.storage == StatusStorageModel::SharedLayerDebuff)
    {
        assert(request.status == BattleStatusKind::Bleed && request.stackLimit && request.behavior);
        auto* bleed = effects.find(request.status);
        if (!bleed)
        {
            auto& status = appendStatus(effects, request, source, 0, request.stacks);
            return accept(status, Outcome::Applied, status.stacks);
        }
        auto& limit = *bleed->stackLimit;
        limit = std::max(limit, *request.stackLimit);
        const int after = std::min(limit, battleSaturatedAdd(bleed->stacks, request.stacks));
        const bool changed = after > bleed->stacks;
        if (changed)
        {
            // Keep the original tick schedule. Only accepted layers change credit and cleanse order.
            bleed->stacks = after;
            bleed->source = source;
            bleed->behavior = request.behavior;
            bleed->negativeEffectSequence = effects.nextNegativeEffectSequence++;
        }
        return accept(*bleed, Outcome::StackChanged, after, changed);
    }

    if (catalog.storage == StatusStorageModel::SharedDurationDebuff)
    {
        auto* clock = effects.find(request.status);
        const int before = clock ? clock->remainingFrames : 0;
        const bool replace = request.stack == EffectStackPolicy::Replace;
        int after = replace ? frames : std::max(before, frames);
        if (catalog.control() && request.stack == EffectStackPolicy::Independent)
            after = battleSaturatedAdd(before, frames);

        // Only the application which takes over the clock owns its attribution.
        if (!clock || replace || after > before)
        {
            const int previousMaximum = clock && catalog.control() ? clock->maximumFrames : 0;
            if (clock) effects.clear(request.status);
            clock = &appendStatus(effects, request, source, after, request.stacks);
            clock->maximumFrames = std::max(previousMaximum, after);
        }
        auto outcome = before > 0 ? Outcome::Refreshed : Outcome::Applied;
        // A refresh only contributes the time it adds to the shared control timer.
        if (catalog.control()) result.appliedDurationFrames = std::max(0, after - before);
        if (catalog.control() && request.stack == EffectStackPolicy::AddStack) outcome = Outcome::StackChanged;
        return accept(*clock, outcome, after - before, after > before);
    }

    // Each producer family shares a cap across borrowed copies. A different
    // value or producer keeps its own behavior and timer within that budget.
    assert(catalog.storage == StatusStorageModel::ProducerOwnedContributions);
    const auto sameFamily = [&](const BattleStatusContribution& status)
    {
        if (!status.source.ruleId && !source.ruleId)
            return status.kind == request.status && status.stackLimit == request.stackLimit;
        if (!status.source.ruleId || !source.ruleId || status.source.family() != source.family()) return false;
        if (status.kind != request.status || status.stackLimit != request.stackLimit)
            throw std::invalid_argument("同一狀態生產者家族不可使用不同的狀態種類或容量上限");
        return true;
    };

    if (request.stack == EffectStackPolicy::Independent) return add(Outcome::Applied);
    if (request.stack == EffectStackPolicy::Replace)
    {
        const auto removed = std::erase_if(effects.statuses, sameFamily);
        return add(removed ? Outcome::Replaced : Outcome::Applied);
    }

    int used{};
    BattleStatusContribution* compatible{};
    for (auto& status : effects.statuses)
    {
        if (!sameFamily(status)) continue;
        used = battleSaturatedAdd(used, status.stacks);
        if (request.stack == EffectStackPolicy::Refresh && request.stackLimit == 1)
        {
            // Refresh duration only, even when a borrowed copy has a different binding.
            compatible = &status;
            break;
        }
        if (!compatible && status.source == source
            && statusBehaviorsEquivalent(status.behavior, request.behavior))
            compatible = &status;
    }
    const auto refresh = [&]
    {
        compatible->remainingFrames = frames;
        compatible->maximumFrames = std::max(compatible->maximumFrames, frames);
    };
    if (request.stack == EffectStackPolicy::Refresh)
    {
        if (!compatible) return add(Outcome::Applied);
        refresh();
        return accept(*compatible, Outcome::Refreshed, compatible->stacks);
    }

    assert(request.stack == EffectStackPolicy::AddStack && request.stackLimit);
    const int allocated = std::min(request.stacks, *request.stackLimit - used);
    if (allocated <= 0)
    {
        result.value = used;
        result.outcome = Outcome::StackChanged;
        return result;
    }
    if (!compatible) compatible = &appendStatus(effects, request, source, frames, allocated);
    else
    {
        compatible->stacks += allocated;
        if (frames > 0) refresh();
    }
    return accept(*compatible, Outcome::StackChanged, used + allocated);
}

std::optional<BattleStatusConsumptionReceipt> BattleStatusSystem::consume(BattleRuntimeUnitRecord& target,
    BattleStatusKind kind, std::uint64_t appliedSequence, int quantity)
{
    assert(quantity > 0);
    auto& statuses = target.status.statuses;
    std::optional<BattleStatusConsumptionReceipt> receipt;
    for (auto it = statuses.begin(); it != statuses.end();)
    {
        if (it->kind != kind || (appliedSequence && it->appliedSequence != appliedSequence))
        {
            ++it;
            continue;
        }
        assert(it->stacks > 0);
        if (!receipt)
            receipt.emplace(target.id, kind, it->source.binding, it->source.ruleId.has_value());

        const int spent = std::min(it->stacks, quantity);
        it->stacks -= spent;
        quantity -= spent;
        receipt->stacks += spent;
        receipt->remainingStacks = battleSaturatedAdd(receipt->remainingStacks, it->stacks);
        if (it->stacks == 0) it = statuses.erase(it);
        else ++it;
        if (appliedSequence) break;
    }
    return receipt;
}

BattleStatusPersistentModifiers BattleStatusSystem::persistentModifiers(
    const BattleStatusEffectState& effects)
{
    BattleStatusPersistentModifiers result;

    // Each passive stat has one sign, so independent producers add in any order.
    // Cold poison blocks healing even when withered bone is present.
    for (const auto& status : effects.statuses)
    {
        if (!status.behavior) continue;
        for (const auto& action : status.behavior->passiveActions())
        {
            if (const auto* healing = std::get_if<HealingReceivedAction>(&action))
            {
                result.healingReceivedPct = std::min(result.healingReceivedPct, healing->percent);
            }
            else if (const auto* speed = std::get_if<ModifyAttributeAction>(&action))
            {
                assert(speed->attribute == BattleAttribute::Speed && speed->operation == AttributeOperation::PercentAdd);
                result.speedPctDelta = battleSaturatedAdd(result.speedPctDelta, speed->amount.flat);
            }
            else if (const auto* damage = std::get_if<ModifyDamageAction>(&action))
            {
                if (damage->operation == DamageModifierOperation::CapSingleHitAtValue) continue;
                assert(damage->operation == DamageModifierOperation::PercentAdd);
                const int amount = passiveEffectAmount(damage->amount, status.stacks);
                if (damage->perspective == DamageModifierPerspective::Outgoing)
                    result.skillDamagePct = battleSaturatedAdd(result.skillDamagePct, amount);
                else if (damage->stage == DamageModifierStage::BeforeDefense)
                    result.damageReductionPct = battleSaturatedAdd(result.damageReductionPct,
                        battleSaturatedInt(-std::int64_t{amount}));
                else
                    result.damageTakenPct = battleSaturatedAdd(result.damageTakenPct, amount);
            }
        }
    }
    return result;
}

void rewriteBattleStatusSourceUnitId(
    BattleStatusEffectState& status,
    int sourceUnitId,
    int replacementUnitId)
{
    for (auto& contribution : status.statuses)
    {
        auto& owner = contribution.source.binding.ownerUnitId;
        if (owner == sourceUnitId) owner = replacementUnitId;
    }
}

}  // namespace KysChess::Battle
