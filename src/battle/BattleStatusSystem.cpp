#include "BattleStatusSystem.h"

#include "../ChessBattleEffectSemantics.h"
#include "../ChessBattleEffectTypes.h"
#include "BattleEffectSystem.h"
#include "BattleLimits.h"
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
    status.stackLimit = request.status == BattleStatusKind::InternalInjury
        ? kInternalInjuryStackLimit : request.stackLimit;
    status.remainingFrames = frames;
    status.maximumFrames = frames;
    status.stacks = std::min(quantity, status.stackLimit.value_or(quantity));
    status.synergyTier = request.synergyTier;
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

int debuffStrength(BattleStatusKind kind, const std::shared_ptr<const StatusBehaviorDefinition>& behavior)
{
    switch (kind)
    {
    case BattleStatusKind::LifeDeathSeal:
        return std::get<ConsumeThisStatusAction>(behavior->rules.front().actions.front()).whenDepleted->durationFrames;
    case BattleStatusKind::NeutralizeForce:
        return passiveEffectAmount(std::get<ChangeResourceAction>(behavior->rules.front().actions.front()).amount, 1);
    default: return 0;
    }
}

bool spendFrames(int& protection, int& duration)
{
    const int spent = std::min(protection, duration);
    protection -= spent;
    duration -= spent;
    return duration == 0;
}

}  // namespace

namespace
{
struct PoisonTickSchedule
{
    const BattleStatusContribution* status{};
    int ticks{};
    int percent{};
    int firstTick{};
};

struct BleedTickSchedule
{
    const BattleStatusContribution* status{};
    int ticks{};
    int perTick{};
    int firstTick{};
    int interval{};
};

PoisonTickSchedule poisonTickSchedule(const BattleRuntimeUnitRecord& target)
{
    const auto* poison = target.status.find(BattleStatusKind::Poison);
    if (!poison || target.vitals.hp <= 0) return {};

    const int firstTick = poison->behaviorRuntime.front().intervalFramesRemaining;
    if (firstTick > poison->remainingFrames) return {};
    constexpr int interval = CanonicalPoisonIntervalFrames;
    assert(firstTick > 0 && firstTick <= interval);
    return {
        .status = poison,
        .ticks = std::min(poison->stacks, 1 + (poison->remainingFrames - firstTick) / interval),
        .percent = poisonDamagePercent(poison->behavior),
        .firstTick = firstTick,
    };
}

BleedTickSchedule bleedTickSchedule(const BattleRuntimeUnitRecord& target, int horizonFrames)
{
    const auto* bleed = target.status.find(BattleStatusKind::Bleed);
    if (!bleed || bleed->stacks <= 0 || target.vitals.hp <= 0 || horizonFrames <= 0) return {};

    assert(bleed->behavior && !bleed->behavior->rules.empty() && !bleed->behaviorRuntime.empty());
    const auto& tick = bleed->behavior->rules.front();
    const int interval = tick.intervalFrames;
    assert(interval > 0);
    const int window = bleed->remainingFrames > 0
        ? std::min(horizonFrames, bleed->remainingFrames)
        : horizonFrames;
    const int firstTick = bleed->behaviorRuntime.front().intervalFramesRemaining;
    if (firstTick > window) return {};
    const auto& deal = std::get<DealDamageAction>(tick.actions.front());
    return {
        .status = bleed,
        .ticks = 1 + (window - firstTick) / interval,
        .perTick = scaleEffectAmount(deal.amount, target.vitals.maxHp, 1, bleed->stacks),
        .firstTick = firstTick,
        .interval = interval,
    };
}
}  // namespace

int poisonDamagePercent(
    const std::shared_ptr<const StatusBehaviorDefinition>& behavior)
{
    assert(behavior);
    const auto& tick = behavior->rules.front();
    return std::get<DealDamageAction>(tick.actions.front()).amount.percent;
}

int remainingPoisonDamage(const BattleRuntimeUnitRecord& target)
{
    // A holder has one poison clock. Project only ticks still due, recalculating
    // the percentage on the HP left after each tick.
    const auto schedule = poisonTickSchedule(target);
    if (schedule.ticks <= 0) return 0;
    std::int64_t hp = target.vitals.hp;
    for (int i = 0; i < schedule.ticks && hp > 0; ++i)
    {
        const auto damage = hp * schedule.percent / 100;
        if (damage <= 1)
        {
            hp -= std::min<std::int64_t>(hp, schedule.ticks - i);
            break;
        }
        hp -= std::min(hp, damage);
    }
    return target.vitals.hp - static_cast<int>(hp);
}

int previewBleedDamage(const BattleRuntimeUnitRecord& target, int horizonFrames)
{
    const auto schedule = bleedTickSchedule(target, horizonFrames);
    if (schedule.ticks <= 0) return 0;
    const auto total = battleSaturatedMultiply64(schedule.perTick, schedule.ticks);
    return static_cast<int>(std::min<std::int64_t>(std::numeric_limits<int>::max(), total));
}

BattleDotPreview previewDamageOverTimeHpLoss(const BattleRuntimeUnitRecord& target, int horizonFrames)
{
    const auto poison = poisonTickSchedule(target);
    const auto bleed = bleedTickSchedule(target, horizonFrames);
    if (poison.ticks <= 0 && bleed.ticks <= 0) return {};

    const bool poisonBeforeBleed = poison.status && bleed.status
        && statusBehaviorExecutionOrderKey(*poison.status, 0, 0, target.id)
            < statusBehaviorExecutionOrderKey(*bleed.status, 0, 0, target.id);

    std::int64_t hp = target.vitals.hp;
    std::int64_t shield = std::max(0, target.shield);
    std::int64_t poisonLoss = 0;
    std::int64_t bleedLoss = 0;

    int poisonRemaining = poison.ticks;
    int bleedRemaining = bleed.ticks;
    int nextPoisonFrame = poisonRemaining > 0 ? poison.firstTick : std::numeric_limits<int>::max();
    int nextBleedFrame = bleedRemaining > 0 ? bleed.firstTick : std::numeric_limits<int>::max();

    const auto absorbAndApply = [&](std::int64_t damage, std::int64_t& bucket)
    {
        const std::int64_t absorbed = std::min(shield, damage);
        shield -= absorbed;
        const std::int64_t hpHit = std::min(hp, damage - absorbed);
        hp -= hpHit;
        bucket += hpHit;
    };

    while (hp > 0 && (poisonRemaining > 0 || bleedRemaining > 0))
    {
        const int nextFrame = std::min(nextPoisonFrame, nextBleedFrame);
        const bool firePoison = poisonRemaining > 0 && nextPoisonFrame == nextFrame;
        const bool fireBleed = bleedRemaining > 0 && nextBleedFrame == nextFrame;
        // Evaluate both tick amounts from the start-of-frame HP before applying damage,
        // then apply shield absorption in runtime execution order.
        const std::int64_t poisonDamage = firePoison ? std::max<std::int64_t>(1, hp * poison.percent / 100) : 0;
        const std::int64_t bleedDamage = fireBleed ? bleed.perTick : 0;

        if (firePoison && fireBleed)
        {
            if (poisonBeforeBleed)
            {
                absorbAndApply(poisonDamage, poisonLoss);
                absorbAndApply(bleedDamage, bleedLoss);
            }
            else
            {
                absorbAndApply(bleedDamage, bleedLoss);
                absorbAndApply(poisonDamage, poisonLoss);
            }
        }
        else if (fireBleed)
        {
            absorbAndApply(bleedDamage, bleedLoss);
        }
        else
        {
            absorbAndApply(poisonDamage, poisonLoss);
        }

        if (fireBleed)
        {
            --bleedRemaining;
            nextBleedFrame = bleedRemaining > 0
                ? nextBleedFrame + bleed.interval
                : std::numeric_limits<int>::max();
        }
        if (firePoison)
        {
            --poisonRemaining;
            nextPoisonFrame = poisonRemaining > 0
                ? nextPoisonFrame + CanonicalPoisonIntervalFrames
                : std::numeric_limits<int>::max();
        }
    }

    return {static_cast<int>(poisonLoss), static_cast<int>(bleedLoss)};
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
        if (target.damage.controlImmune || std::int64_t{vitals.hp} * 4 < vitals.maxHp)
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
        if (active && request.stack == EffectStackPolicy::KeepStrongest)
        {
            if (poison)
            {
                const int strength = poisonDamagePercent(active->behavior);
                if (poisonDamagePercent(request.behavior) <= strength)
                    return accept(*active, Outcome::KeptStronger, strength, false);
            }
            else
            {
                // Transfer one whole instance. Never trade away time, charges or potency
                // for a better value in a different dimension, or steal credit on a tie.
                const auto lifetime = [](int duration) { return duration ? duration : std::numeric_limits<int>::max(); };
                const auto previous = lifetime(active->remainingFrames);
                const auto incoming = lifetime(frames);
                const int strength = debuffStrength(request.status, active->behavior);
                const int replacement = debuffStrength(request.status, request.behavior);
                if (incoming < previous || request.stacks < active->stacks || replacement < strength
                    || (incoming == previous && request.stacks == active->stacks && replacement == strength))
                    return accept(*active, Outcome::KeptStronger, active->stacks, false);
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
        const bool bleed = request.status == BattleStatusKind::Bleed;
        assert(!bleed || (request.stackLimit && request.behavior));
        auto* active = effects.find(request.status);
        if (!active) return add(Outcome::Applied);
        if (bleed)
            active->stackLimit = std::max(*active->stackLimit, *request.stackLimit);
        const int after = std::min(*active->stackLimit, battleSaturatedAdd(active->stacks, request.stacks));
        const bool changed = after > active->stacks;
        if (changed)
        {
            // Preserve any tick schedule. Only accepted layers change credit and cleanse order.
            active->stacks = after;
            active->source = source;
            active->synergyTier = request.synergyTier;
            active->behavior = request.behavior;
            active->negativeEffectSequence = effects.nextNegativeEffectSequence++;
        }
        return accept(*active, Outcome::StackChanged, after, changed);
    }

    if (catalog.storage == StatusStorageModel::SharedDurationDebuff || catalog.storage == StatusStorageModel::SharedDurationBuff)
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
