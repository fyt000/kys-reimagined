#include "BattleDamageSystem.h"

#include "../ChessBattleEffectTypes.h"
#include "BattleEffectSystem.h"
#include "BattleHealSystem.h"
#include "BattleLimits.h"
#include "BattleMath.h"
#include "BattleResourceRules.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <limits>
#include <tuple>
#include <utility>

namespace KysChess::Battle
{

namespace
{

struct StatusDamageInterceptor
{
    bool blocks{};
    int cap{};
    BattleStatusKind kind{};
    std::uint64_t appliedSequence{};
    EffectExecutionOrderKey order;
};

std::optional<StatusDamageInterceptor> selectDamageInterceptor(
    const BattleStatusEffectState& effects)
{
    std::optional<StatusDamageInterceptor> selected;
    // Blocks have cap zero and go first in rule order. Equal positive caps consume the oldest first.
    const auto priority = [](const StatusDamageInterceptor& entry)
    {
        return std::tuple{entry.cap, entry.blocks ? 0 : entry.appliedSequence, entry.order};
    };
    for (const auto& contribution : effects.statuses)
    {
        if (!contribution.behavior || contribution.stacks <= 0) continue;
        for (std::uint32_t ruleOrder = 0;
             ruleOrder < contribution.behavior->rules.size();
             ++ruleOrder)
        {
            const auto& rule = contribution.behavior->rules[ruleOrder];
            if (rule.event != EffectEvent::StatusPersistent) continue;
            for (std::uint32_t actionOrder = 0;
                 actionOrder < rule.actions.size();
                 ++actionOrder)
            {
                const auto& action = rule.actions[actionOrder];
                const bool blocks = std::holds_alternative<BlockPositiveDamageAction>(
                    action.value);
                int cap{};
                if (const auto* modifier = std::get_if<ModifyDamageAction>(
                        &action.value);
                    modifier
                    && modifier->operation
                        == DamageModifierOperation::CapSingleHitAtValue)
                {
                    const auto value = effectiveConstantEffectNumberValue(
                        modifier->amount);
                    assert(value && *value > 0);
                    cap = *value;
                }
                if (!blocks && cap == 0) continue;
                assert(contribution.origin);
                assert(contribution.producer);
                StatusDamageInterceptor candidate{
                    .blocks = blocks,
                    .cap = cap,
                    .kind = contribution.kind,
                    .appliedSequence = contribution.appliedSequence,
                    .order = statusBehaviorExecutionOrderKey(
                        contribution.origin->binding,
                        contribution.origin->ruleOrder,
                        contribution.producer->actionOrder,
                        ruleOrder,
                        -1,
                        contribution.appliedSequence,
                        actionOrder),
                };
                if (!selected || priority(candidate) < priority(*selected))
                    selected = candidate;
            }
        }
    }
    return selected;
}

}  // namespace

bool applyBattleMaxHitCap(BattleFixed& damage, int maxHp, int capPct)
{
    if (capPct <= 0) return false;
    const int maximum = static_cast<int>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(maxHp) * capPct / 100, 1, std::numeric_limits<int>::max()));
    if (damage <= BattleFixed::fromInteger(maximum)) return false;
    damage = BattleFixed::fromInteger(maximum);
    return true;
}

int cappedBattleDamageRemainingBasisPoints(int remainingDamageBasisPoints, int reductionPct)
{
    assert(remainingDamageBasisPoints >= (100 - FinalDamageReductionCapPct) * 100);
    assert(remainingDamageBasisPoints <= 10'000);
    assert(reductionPct >= 0);
    return std::max(
        (100 - FinalDamageReductionCapPct) * 100,
        remainingDamageBasisPoints * (100 - std::min(reductionPct, 100)) / 100);
}

void applyBattleDamageReduction(
    BattleFixed& damage,
    int reductionPct,
    int& remainingDamageBasisPoints)
{
    if (reductionPct <= 0 || damage <= BattleFixed{})
    {
        return;
    }
    const int cappedRemaining = cappedBattleDamageRemainingBasisPoints(
        remainingDamageBasisPoints, reductionPct);
    // Divide before multiplying while preserving the remainder to avoid overflow when scaling huge damage by basis points.
    damage = BattleFixed::fromRaw(
        damage.raw() / remainingDamageBasisPoints * cappedRemaining
        + damage.raw() % remainingDamageBasisPoints * cappedRemaining
            / remainingDamageBasisPoints);
    remainingDamageBasisPoints = cappedRemaining;
}

void applyBattleDamagePercentDelta(
    BattleFixed& damage,
    std::int64_t pctDelta,
    int& remainingDamageBasisPoints)
{
    if (pctDelta < 0)
    {
        const int reduction = pctDelta <= -100
            ? 100
            : static_cast<int>(-pctDelta);
        applyBattleDamageReduction(damage, reduction, remainingDamageBasisPoints);
    }
    else if (pctDelta > 0)
    {
        damage = damage.scaledPercentSaturated(
            static_cast<std::int64_t>(100) + battleSaturatedInt(pctDelta));
    }
}

void applyBattleDamageMultiplier(
    BattleFixed& damage,
    const BattleDamageMultiplier& multiplier,
    int& remainingDamageBasisPoints)
{
    assert(multiplier.percent >= 0);
    assert(multiplier.stacks >= 0);
    for (int stack = 0; stack < multiplier.stacks; ++stack)
    {
        applyBattleDamagePercentDelta(
            damage,
            static_cast<std::int64_t>(multiplier.percent) - 100,
            remainingDamageBasisPoints);
    }
}

namespace
{

void applyPendingModifiers(
    const BattleDamageTransactionInput& input,
    BattleFixed& damage,
    int& remainingDamageBasisPoints)
{
    if (input.request.modifierPass == DamageModifierPass::None) return;

    const BattleStatusSystem statuses({});
    const auto defenderStatuses = input.defenderStatus.id == input.defender.id
        ? statuses.persistentModifiers(input.defenderStatus.effects)
        : BattleStatusPersistentModifiers{};
    if (input.request.modifierPass == DamageModifierPass::DefenderStatuses)
    {
        assert(input.defenderStatus.id == input.defender.id);
        applyBattleDamageReduction(damage, defenderStatuses.damageReductionPct, remainingDamageBasisPoints);
        applyBattleDamagePercentDelta(damage, defenderStatuses.damageTakenPct, remainingDamageBasisPoints);
        return;
    }

    const auto& attacker = input.attackerModifiers;
    const auto& defender = input.defenderModifiers;
    for (const auto& multiplier : attacker.percentageMultipliers)
        applyBattleDamageMultiplier(damage, multiplier, remainingDamageBasisPoints);
    if (input.request.damageKind == BattleDamageKind::Skill)
    {
        const int bonus = input.attackerStatus.id == input.attacker.id
            ? statuses.persistentModifiers(input.attackerStatus.effects).skillDamagePct : 0;
        applyBattleDamagePercentDelta(damage, battleSaturatedAdd(attacker.skillDamagePct, bonus),
            remainingDamageBasisPoints);
    }

    damage += BattleFixed::fromInteger(attacker.flatDamageIncrease);
    if (input.request.damageKind != BattleDamageKind::Pure)
        damage -= BattleFixed::fromInteger(defender.flatDamageReduction);
    damage = std::max(BattleFixed{}, damage);

    applyBattleDamageReduction(damage,
        battleSaturatedAdd(defender.damageReductionPct, defenderStatuses.damageReductionPct),
        remainingDamageBasisPoints);
    for (const auto& multiplier : defender.percentageMultipliers)
        applyBattleDamageMultiplier(damage, multiplier, remainingDamageBasisPoints);
    applyBattleDamagePercentDelta(damage,
        battleSaturatedAdd(defender.damageTakenIncreasePct, defenderStatuses.damageTakenPct),
        remainingDamageBasisPoints);
    applyBattleMaxHitCap(damage, input.defender.vitals.maxHp, defender.maxHitPctMaxHp);
}

BattleUnitDelta makeBattleUnitDelta(const BattleDamageUnitState& before, const BattleDamageUnitState& after)
{
    BattleUnitDelta delta;
    delta.unitId = after.id;
    delta.hpDelta = after.vitals.hp - before.vitals.hp;
    delta.mpDelta = after.vitals.mp - before.vitals.mp;
    delta.shieldDelta = after.shield - before.shield;
    delta.invincibleDelta = after.invincible - before.invincible;
    delta.attackDelta = after.attack - before.attack;
    delta.aliveChanged = before.alive != after.alive;
    delta.alive = after.alive;
    return delta;
}

void recordBattleDamageEvent(std::vector<BattleDamageEvent>& events,
                             BattleDamageEventType type,
                             int sourceUnitId,
                             int targetUnitId,
                             int value)
{
    events.push_back({ type, BattleDamageStatusType::None, sourceUnitId, targetUnitId, value, 0 });
}

void recordBattleStatusEvent(std::vector<BattleDamageEvent>& events,
                             BattleDamageStatusType statusType,
                             int sourceUnitId,
                             int targetUnitId,
                             int value,
                             int maxValue = 0)
{
    events.push_back({ BattleDamageEventType::StatusApplied, statusType, sourceUnitId, targetUnitId, value, maxValue });
}

BattleHealUnitSnapshot healSnapshot(const BattleDamageUnitState& unit)
{
    return { unit.id, unit.alive, unit.vitals.hp, unit.vitals.maxHp };
}

BattleHealRequest damageHealRequest(
    int unitId,
    BattleHealKind kind,
    BattleHealAmount amount)
{
    BattleHealRequest request;
    request.sourceUnitId = unitId;
    request.targetUnitId = unitId;
    request.source = {
        .kind = EffectSourceKind::Combo,
        .sourceId = -1,
        .ownerUnitId = unitId,
        .sourceTeam = -1,
    };
    request.kind = kind;
    request.amount = amount;
    return request;
}

}  // namespace

BattleDamageRuntimeUnit makeBattleDamageRuntimeUnit(const BattleDamageUnitState& unit)
{
    BattleDamageRuntimeUnit runtime;
    runtime.hurtInvincFrames = unit.hurtInvincFrames;
    runtime.dualWieldBlocksRemaining = unit.dualWieldBlocksRemaining;
    runtime.strengthening = unit.strengthening;
    runtime.deathPrevention = unit.deathPrevention;
    runtime.deathPreventionUsed = unit.deathPreventionUsed;
    runtime.deathPreventionFrames = unit.deathPreventionFrames;
    runtime.feignedDeath = unit.feignedDeath;
    runtime.lethalRecovery = unit.lethalRecovery;
    return runtime;
}

BattleDamageTransactionResult BattleDamageSystem::resolveTransaction(const BattleDamageTransactionInput& input, BattleRuntimeRandom* recoveryRandom) const
{
    assert(input.request.attackerUnitId == input.attacker.id);
    assert(input.request.defenderUnitId == input.defender.id);
    assert(input.request.baseDamage >= 0 && input.request.mpDamage >= 0);
    assert(input.request.finalDamageReductionPct >= 0 && input.request.finalDamageReductionPct <= 100);
    assert(input.request.preResolvedDamageReductionBasisPoints >= 0);
    assert(input.request.preResolvedDamageReductionBasisPoints
        <= FinalDamageReductionCapPct * 100);
    assert(input.request.modifierPass != DamageModifierPass::Full
        || input.request.preResolvedDamageReductionBasisPoints == 0);

    BattleDamageTransactionResult result;
    result.attacker = input.attacker;
    result.defender = input.defender;
    result.defenderStatus = input.defenderStatus;
    result.damageKind = input.request.damageKind;
    bool acceptedHit = input.request.acceptedHit;

    if (input.request.baseDamage > 0)
    {
        BattleFixed resolvedDamage = input.request.baseDamage;
        const bool strengthenedAttack = result.attacker.strengthening.attackCharges > 0
            && result.attacker.id >= 0
            && result.attacker.id != result.defender.id
            && !input.request.redirected
            && !isDamageOverTime(result.damageKind)
            && result.damageKind != BattleDamageKind::Execute;
        if (strengthenedAttack)
        {
            assert(result.attacker.strengthening.damagePercent > 0
                && result.attacker.strengthening.damagePercent <= 100);
            resolvedDamage = resolvedDamage.scaledPercentSaturated(
                100 + result.attacker.strengthening.damagePercent);
        }
        int remainingDamageBasisPoints = 10'000 - input.request.preResolvedDamageReductionBasisPoints;
        applyPendingModifiers(input, resolvedDamage, remainingDamageBasisPoints);
        applyBattleDamagePercentDelta(
            resolvedDamage,
            input.liveOutgoingDamagePctDelta,
            remainingDamageBasisPoints);
        applyBattleDamageReduction(resolvedDamage,
            input.request.finalDamageReductionPct, remainingDamageBasisPoints);
        if (input.meleeGuardReductionPct > 0 && isStrikeDamage(result.damageKind))
            applyBattleDamageReduction(resolvedDamage, input.meleeGuardReductionPct, remainingDamageBasisPoints);
        int resolvedDamageValue = resolvedDamage.toInt();
        result.resolvedDamageBeforeDefense = resolvedDamageValue;
        result.executed = input.request.wouldExecute(result.defender.vitals, resolvedDamageValue);
        if (result.executed)
        {
            result.damageKind = BattleDamageKind::Execute;
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::ExecuteTriggered,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    input.request.executeThresholdPct);
        }

        const auto selectedInterceptor = !result.executed && result.defenderStatus.id == input.defender.id
            ? selectDamageInterceptor(result.defenderStatus.effects) : std::nullopt;
        BattleDamageDefenseInput defenseInput;
        defenseInput.guardReductionPct = input.guardReductionPct;
        defenseInput.damage = resolvedDamageValue;
        defenseInput.executed = result.executed;
        defenseInput.defenderWasInvincible = result.defender.invincible > 0;
        defenseInput.blockByStatusLayer = selectedInterceptor
            && selectedInterceptor->blocks;
        defenseInput.singleHitCap = selectedInterceptor
            ? selectedInterceptor->cap
            : 0;
        defenseInput.remainingDamageBasisPoints = remainingDamageBasisPoints;
        defenseInput.absorptionLayers = input.absorptionLayers;
        auto defense = resolveDefense(result.defender, defenseInput);
        result.guardChargeConsumed = defense.guardChargeConsumed;
        result.guardPreventedDamage = defense.guardPreventedDamage;
        result.shieldAbsorbed = defense.shieldAbsorbed;
        result.absorptionReceipts = std::move(defense.absorptionReceipts);
        result.combinedDamageReductionBasisPoints =
            10'000 - defense.remainingDamageBasisPoints;
        result.blockedByInvincible = defense.blockedByInvincible;
        result.blockedByDualWield = defense.blockedByDualWield;
        result.blockedByDamageLayer = defense.blockedByDamageLayer;
        result.singleHitCapConsumed = defense.singleHitCapConsumed;
        result.singleHitCapped = defense.singleHitCapped;
        if (defense.blockedByDamageLayer || defense.singleHitCapConsumed)
        {
            auto consumed = BattleStatusSystem({}).consume(
                result.defenderStatus,
                {
                    .kind = selectedInterceptor->kind,
                    .filter = {
                        .holderUnitId = result.defenderStatus.id,
                        .appliedSequence = selectedInterceptor->appliedSequence,
                    },
                });
            assert(consumed.consumed);
            result.defenseStatusConsumed = BattleStatusConsumptionReceipt{
                result.defenderStatus.id, std::move(consumed.consumedStatus), consumed.remainingStacks };
        }
        acceptedHit = !defense.blockedByInvincible
            && !defense.blockedByDualWield
            && !defense.blockedByDamageLayer;
        if (strengthenedAttack && acceptedHit
            && (resolvedDamageValue > 0 || result.executed))
        {
            --result.attacker.strengthening.attackCharges;
        }
        resolvedDamageValue = defense.damage;

        if (defense.shieldAbsorbed > 0)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::ShieldAbsorbed,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    defense.shieldAbsorbed);
        }
        if (defense.blockedByInvincible)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::BlockedByInvincible,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    0);
        }
        if (defense.blockedByDualWield)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::BlockedByDualWield,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    0);
        }
        if (defense.blockedByDamageLayer)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::BlockedByDamageLayer,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    0);
        }
        if (defense.singleHitCapped)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::SingleHitCapped,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    defense.singleHitCap);
        }

        int hpBeforeDamage = result.defender.vitals.hp;
        int hpDamage = resolvedDamageValue;
        if (result.executed)
        {
            hpDamage = std::max(hpDamage, result.defender.vitals.hp);
        }

        if (input.redirectHpDamage && !result.executed)
        {
            result.redirectedHpDamage = hpDamage;
            hpDamage = 0;
        }
        if (input.convertPoisonDamage && hpDamage > 0 && result.damageKind == BattleDamageKind::Poison)
        {
            const auto healing = input.convertPoisonDamage(std::min(hpDamage, result.defender.vitals.hp));
            hpDamage = std::min(hpDamage, result.defender.vitals.hp) - healing.appliedAmount;
            result.attacker.vitals.hp = healing.hpAfter;
        }
        auto taken = applyDamageTaken(result.defender, hpDamage, input.request.triggersDefenseEffects, recoveryRandom);
        result.finalHpDamage = std::max(0, hpBeforeDamage - result.defender.vitals.hp);
        result.hurtInvincGranted = taken.hurtInvincGranted;
        result.deathPrevented = taken.deathPrevented;
        result.feignedDeathStarted = taken.feignedDeathStarted;
        result.invincibilityGranted = taken.invincibilityGranted;
        result.killed = taken.died;
        result.recoveryTested = taken.recoveryTested;
        result.recoverySucceeded = taken.recoverySucceeded;

        if (result.finalHpDamage > 0)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::DamageApplied,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    result.finalHpDamage);
        }
        if (taken.deathPrevented)
        {
            recordBattleDamageEvent(result.events, BattleDamageEventType::DeathPrevented,
                input.request.attackerUnitId, input.request.defenderUnitId, taken.invincibilityGranted);
        }
        if (taken.feignedDeathStarted)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::FeignedDeathStarted,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    result.defender.feignedDeathFrames);
        }
        if (taken.died)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::UnitDied,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    0);
        }
    }

    if (input.request.mpDamage > 0)
    {
        int mpBefore = result.defender.vitals.mp;
        int mpDamage = std::min(input.request.mpDamage, std::max(0, result.defender.vitals.mp));
        result.defender.vitals.mp -= mpDamage;
        result.finalMpDamage = mpBefore - result.defender.vitals.mp;
        if (result.finalMpDamage > 0)
        {
            recordBattleDamageEvent(result.events,
                                    BattleDamageEventType::MpDamageApplied,
                                    input.request.attackerUnitId,
                                    input.request.defenderUnitId,
                                    result.finalMpDamage);
        }
    }

    if (acceptedHit)
    {
        const bool canApplyStatusEffects = input.defender.invincible <= 0;
        if (input.request.mpOnHit > 0 || input.request.hpOnHit > 0 || input.request.mpDrain > 0)
        {
            const auto attackerBeforeResources = healSnapshot(result.attacker);
            auto resources = applyOnHitResources(
                result.attacker,
                result.defender,
                {
                    input.request.mpOnHit,
                    input.request.hpOnHit,
                    input.request.mpDrain,
                    input.attackerHealModifiers,
                });
            if (resources.heal)
            {
                auto attackerAfterHeal = attackerBeforeResources;
                attackerAfterHeal.hp = resources.heal->hpAfter;
                result.resolvedHeals.push_back({
                    .result = *resources.heal,
                    .sourceBefore = attackerBeforeResources,
                    .targetBefore = attackerBeforeResources,
                    .targetAfter = attackerAfterHeal,
                });
            }
            if (resources.hpHealed > 0)
            {
                recordBattleDamageEvent(result.events,
                                        BattleDamageEventType::HpRestored,
                                        input.request.attackerUnitId,
                                        input.request.attackerUnitId,
                                        resources.hpHealed);
            }
            if (resources.mpRestored > 0)
            {
                recordBattleDamageEvent(result.events,
                                        BattleDamageEventType::MpRestored,
                                        input.request.attackerUnitId,
                                        input.request.attackerUnitId,
                                        resources.mpRestored);
            }
            if (resources.mpDrained > 0)
            {
                recordBattleDamageEvent(result.events,
                                        BattleDamageEventType::MpDrained,
                                        input.request.attackerUnitId,
                                        input.request.defenderUnitId,
                                        resources.mpDrained);
            }
        }

        if (canApplyStatusEffects && input.request.bleedStacks > 0)
        {
            assert(input.defenderStatus.id == input.request.defenderUnitId);
            assert(input.request.bleedProducer);
            auto bleed = applyBleed(result.defenderStatus,
                                    *input.request.bleedProducer,
                                    input.request.bleedStacks,
                                    input.request.bleedMaxStacks);
            if (bleed.applied)
            {
                recordBattleStatusEvent(result.events,
                                        BattleDamageStatusType::Bleed,
                                        input.request.attackerUnitId,
                                        input.request.defenderUnitId,
                                        bleed.value,
                                        input.request.bleedMaxStacks);
            }
        }

        auto applyControlFrames = [&](BattleDamageStatusType statusType, int requestedFrames)
        {
            if (!canApplyStatusEffects || requestedFrames <= 0)
            {
                return;
            }
            assert(input.defenderStatus.id == input.request.defenderUnitId);
            BattleStatusApplyRequest request;
            request.kind = BattleStatusKind::Stun;
            request.sourceUnitId = input.request.attackerUnitId;
            request.durationFrames = requestedFrames;
            request.stack = EffectStackPolicy::Independent;
            request.targetHasShield = result.defender.shield > 0;
            request.controlLowHpImmunityPct = input.request.frozenLowHpImmunityPct;
            auto applied = BattleStatusSystem({}).apply(result.defenderStatus, request);
            if (applied.applied)
            {
                recordBattleStatusEvent(result.events,
                                        statusType,
                                        input.request.attackerUnitId,
                                        input.request.defenderUnitId,
                                        applied.value);
            }
        };
        applyControlFrames(BattleDamageStatusType::Hitstun, input.request.hitstunFrames);
        applyControlFrames(BattleDamageStatusType::Stun, input.request.stunFrames);

    }

    for (auto& event : result.events)
    {
        event.damageKind = result.damageKind;
    }
    result.attackerDelta = makeBattleUnitDelta(input.attacker, result.attacker);
    result.defenderDelta = makeBattleUnitDelta(input.defender, result.defender);
    return result;
}

int BattleDamageSystem::resolveMagicBaseDamage(const BattleMagicBaseDamageInput& input) const
{
    const BattleFixed attack = BattleFixed::fromInteger(input.attackerAttack)
        + BattleFixed::fromRatio(input.magicPower, 3);
    const BattleFixed combined = attack + input.defenderDefense;
    if (combined <= BattleFixed{})
    {
        return 1;
    }

    // For a=q*S+r, floor(a*a/S)=q*(a+r)+floor(r*r/S).
    // Retaining the remainder preserves the integer damage without a raw square.
    const auto magnitude = static_cast<std::uint64_t>(std::abs(attack.raw()));
    // floor(a*a/S) fits uint64 through effective attack 4,294,967.295999.
    static_assert(BattleFixed::Scale == 1'000'000);
    assert(magnitude <= 4'294'967'295'999ULL);
    const auto whole = magnitude / BattleFixed::Scale;
    const auto remainder = magnitude % BattleFixed::Scale;
    const auto square = whole * (magnitude + remainder)
        + remainder * remainder / BattleFixed::Scale;
    const auto curve = square / static_cast<std::uint64_t>(combined.raw());
    const auto maximumDamage = std::numeric_limits<int>::max();
    const auto baseDamage = static_cast<int>(std::min(curve / 4, static_cast<std::uint64_t>(maximumDamage)));
    return static_cast<int>(std::clamp<std::int64_t>(
        static_cast<std::int64_t>(baseDamage) + input.randomVariance, 1, maximumDamage));
}

BattleAttackPotencySnapshot BattleDamageSystem::snapshotAttackPotency(
    int effectiveAttack,
    int magicPower) const
{
    assert(effectiveAttack >= 0);
    assert(magicPower >= 0);
    return { effectiveAttack, magicPower };
}

int BattleDamageSystem::resolveAttackPotencyAgainstDefender(
    const BattleAttackPotencySnapshot& potency,
    BattleFixed defenderDefense,
    int randomVariance) const
{
    return resolveMagicBaseDamage({
        potency.effectiveAttack,
        potency.magicPower,
        defenderDefense,
        randomVariance,
    });
}

BattleHitShapeResult BattleDamageSystem::shapeHitDamage(const BattleHitShapeInput& input) const
{
    assert(input.baseDamage >= BattleFixed{});
    assert(input.totalFrame > 0);
    assert(input.frame >= 0);
    assert(input.strengthPct >= 0);

    BattleFixed damage = input.baseDamage;
    damage = damage.scaled(input.strengthPct, 100);
    damage = BattleFixed::fromRaw(battleTravelStrength(damage.raw(), input.travelDecayPct, input.frame, input.totalFrame));

    const auto facingArc = classifyBattleFacing(
        input.impactPosition - input.defenderPosition,
        input.defenderFacing);
    if (facingArc == BattleFacingArc::Side)
    {
        damage = damage.scaled(120, 100);
    }
    else if (facingArc == BattleFacingArc::Back)
    {
        damage = damage.scaled(150, 100);
    }

    damage = damage.scaled(battleOperationDamagePct(input.operationType), 100);
    BattleHitShapeResult result;
    if (input.operationType == BattleOperationType::Dash)
    {
        damage = damage.scaled(2, 3);
        result.frozenFrames = 5;
    }

    if (input.usingSkill)
    {
        const int actDiff = std::clamp(
            input.attackerActProperty - input.defenderActProperty,
            -60,
            60);
        damage = damage.scaled(400 + actDiff, 400);
    }

    result.damage = damage;
    result.knockbackStrength = input.operationType == BattleOperationType::RangedProjectile ? 0.5 : 2.0;
    result.knockbackVelocityCap = input.operationType == BattleOperationType::RangedProjectile ? 1.5 : 3.0;
    return result;
}

BattleDamageDefenseResult BattleDamageSystem::resolveDefense(
    BattleDamageUnitState& defender,
    const BattleDamageDefenseInput& input) const
{
    BattleDamageDefenseResult result;
    result.damage = input.damage;
    result.remainingDamageBasisPoints = input.remainingDamageBasisPoints;
    assert(result.remainingDamageBasisPoints >= (100 - FinalDamageReductionCapPct) * 100);
    assert(result.remainingDamageBasisPoints <= 10'000);

    if (!input.executed && input.defenderWasInvincible)
    {
        result.damage = 0;
        result.blockedByInvincible = true;
        return result;
    }

    if (!input.executed
        && result.damage > 0
        && defender.dualWieldBlocksRemaining > 0)
    {
        result.damage = 0;
        defender.dualWieldBlocksRemaining--;
        result.blockedByDualWield = true;
        return result;
    }

    if (!input.executed && result.damage > 0 && input.blockByStatusLayer)
    {
        result.damage = 0;
        result.blockedByDamageLayer = true;
        return result;
    }

    if (!input.executed && result.damage > 0 && defender.strengthening.defenseCharges > 0)
    {
        assert(defender.strengthening.damagePercent > 0
            && defender.strengthening.damagePercent <= 100);
        BattleFixed damage = result.damage;
        applyBattleDamageReduction(damage, defender.strengthening.damagePercent,
            result.remainingDamageBasisPoints);
        result.damage = damage.toInt();
        --defender.strengthening.defenseCharges;
    }

    if (!input.executed && result.damage > 0 && input.guardReductionPct > 0)
    {
        BattleFixed damage = result.damage;
        applyBattleDamageReduction(damage, input.guardReductionPct, result.remainingDamageBasisPoints);
        result.guardPreventedDamage = result.damage - damage.toInt();
        result.damage = damage.toInt();
        result.guardChargeConsumed = true;
    }

    if (!input.executed && result.damage > 0 && input.singleHitCap > 0)
    {
        result.singleHitCapConsumed = true;
        result.singleHitCap = input.singleHitCap;
        if (result.damage > input.singleHitCap)
        {
            result.damage = input.singleHitCap;
            result.singleHitCapped = true;
        }
    }

    std::uint64_t previousAbsorptionSequence{};
    for (const auto& layer : input.absorptionLayers)
    {
        assert(layer.sequence > previousAbsorptionSequence);
        assert(layer.absorbedPct >= 0 && layer.absorbedPct <= 100);
        previousAbsorptionSequence = layer.sequence;

        int absorbed{};
        if (!input.executed && result.damage > 0)
        {
            const int cappedRemaining = cappedBattleDamageRemainingBasisPoints(
                result.remainingDamageBasisPoints, layer.absorbedPct);
            absorbed = static_cast<int>(
                static_cast<std::int64_t>(result.damage)
                * (result.remainingDamageBasisPoints - cappedRemaining)
                / result.remainingDamageBasisPoints);
            result.damage -= absorbed;
            result.remainingDamageBasisPoints = cappedRemaining;
        }
        result.absorptionReceipts.push_back({ layer.sequence, absorbed });
    }

    if (defender.shield > 0 && result.damage > 0)
    {
        int shieldBefore = defender.shield;
        int absorbed = std::min(defender.shield, result.damage);
        defender.shield -= absorbed;
        result.damage -= absorbed;
        result.shieldAbsorbed = absorbed;
        result.shieldBroken = shieldBefore > 0 && defender.shield == 0;
    }

    return result;
}

BattleDamageTakenResult BattleDamageSystem::applyDamageTaken(
    BattleDamageUnitState& defender,
    int damage,
    bool triggersDefenseEffects,
    BattleRuntimeRandom* recoveryRandom) const
{
    BattleDamageTakenResult result;
    if (damage <= 0 || !defender.alive)
    {
        return result;
    }

    defender.vitals.hp -= damage;
    if (triggersDefenseEffects && defender.vitals.hp > 0 && defender.hurtInvincFrames > 0)
    {
        defender.invincible += defender.hurtInvincFrames;
        result.hurtInvincGranted = true;
        result.invincibilityGranted = defender.hurtInvincFrames;
    }

    if (defender.vitals.hp <= 0)
    {
        if (defender.deathPrevention && !defender.deathPreventionUsed)
        {
            defender.deathPreventionUsed = true;
            defender.vitals.hp = 1;
            const int frames = defender.deathPreventionFrames;
            assert(frames > 0);
            defender.invincible += frames;
            result.deathPrevented = true;
            result.invincibilityGranted = frames;
            return result;
        }

        auto& recovery = defender.lethalRecovery;
        if (recovery && !recovery->used)
        {
            assert(recoveryRandom);
            recovery->used = true;
            result.recoveryTested = true;
            result.recoverySucceeded = recoveryRandom->nextInt(100) < recovery->chancePercent;
            if (result.recoverySucceeded)
            {
                defender.vitals.hp = std::min(recovery->survivalHp, defender.vitals.maxHp);
                defender.invincible += recovery->invincibleFrames;
                result.invincibilityGranted = recovery->invincibleFrames;
                return result;
            }
        }

        if (defender.feignedDeath && !defender.feignedDeath->used)
        {
            defender.feignedDeath->used = true;
            defender.vitals.hp = 0;
            defender.alive = false;
            defender.feignedDeathFrames = defender.feignedDeath->config.delayFrames;
            defender.invincible = 0;
            result.feignedDeathStarted = true;
        }
        else
        {
            defender.vitals.hp = 0;
            defender.alive = false;
            result.died = true;
        }
    }

    return result;
}

bool BattleDamageRequest::wouldExecute(const BattleUnitVitals& defender, int pendingDamage) const
{
    const auto projectedHp = static_cast<std::int64_t>(defender.hp) - pendingDamage;
    return executeThresholdPct > 0 && pendingDamage > 0 && defender.maxHp > 0
        && projectedHp * 100 < static_cast<std::int64_t>(defender.maxHp) * executeThresholdPct;
}

BattleOnHitResourceResult BattleDamageSystem::applyOnHitResources(
    BattleDamageUnitState& attacker,
    BattleDamageUnitState& target,
    const BattleOnHitResourceInput& input) const
{
    assert(attacker.id >= 0);
    assert(target.id >= 0);
    assert(attacker.vitals.maxHp >= 0);
    assert(attacker.vitals.maxMp >= 0);
    assert(target.vitals.maxHp >= 0);
    assert(target.vitals.maxMp >= 0);
    assert(input.mpOnHit >= 0);
    assert(input.hpOnHit >= 0);
    assert(input.mpDrain >= 0);
    assert(attacker.mpRecoveryBonusPct >= 0);

    BattleOnHitResourceResult result;
    if (!attacker.alive)
    {
        return result;
    }

    if (input.hpOnHit > 0)
    {
        const auto request = damageHealRequest(
            attacker.id,
            BattleHealKind::OnHit,
            fixedHealAmount(input.hpOnHit));
        const auto snapshot = healSnapshot(attacker);
        const auto heal = resolveHeal(request, snapshot, snapshot, input.healModifiers);
        result.heal = heal;
        attacker.vitals.hp = heal.hpAfter;
        result.hpHealed = heal.appliedAmount;
    }

    if (input.mpDrain > 0 && target.alive)
    {
        int drained = std::min(input.mpDrain, std::max(0, target.vitals.mp));
        target.vitals.mp -= drained;
        result.mpDrained = drained;
    }

    int mpGain = adjustedMpRestore(attacker.mpBlocked,
                                   attacker.mpRecoveryBonusPct,
                                   input.mpOnHit + result.mpDrained);
    if (mpGain > 0)
    {
        int before = attacker.vitals.mp;
        attacker.vitals.mp = std::min(attacker.vitals.maxMp, attacker.vitals.mp + mpGain);
        result.mpRestored = attacker.vitals.mp - before;
    }

    return result;
}

BattleStatusApplyResult BattleDamageSystem::applyBleed(
    BattleStatusUnitState& target,
    const BattleStatusProducerProvenance& provenance,
    int stacks,
    int maxStacks) const
{
    assert(target.id >= 0);
    assert(stacks > 0);
    assert(maxStacks > 0);

    BattleStatusApplyRequest request;
    request.kind = BattleStatusKind::Bleed;
    request.producer = provenance.producer;
    request.producerFamily = provenance.producerFamily;
    request.behavior = makeRuntimeBleedStatusBehavior();
    request.sourceUnitId = provenance.sourceUnitId;
    request.stacks = stacks;
    request.stack = EffectStackPolicy::AddStack;
    request.targetTotalLimit = maxStacks;
    request.origin = provenance.origin;
    return BattleStatusSystem({}).apply(target, request);
}

int combineBattleBlockChancePct(int baseChancePct, int liveAreaChancePct)
{
    return std::clamp(battleSaturatedAdd(baseChancePct, liveAreaChancePct), 0, kBattleBlockChanceCapPct);
}

}  // namespace KysChess::Battle
