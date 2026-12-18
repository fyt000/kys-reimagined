#include "BattleDamageSystem.h"

#include "../ChessBattleEffectTypes.h"
#include "BattleEffectSystem.h"
#include "BattleLimits.h"
#include "BattleMath.h"
#include "BattleResourceRules.h"
#include "BattleRuntimeState.h"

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
        const auto actions = contribution.behavior->passiveActions();
        for (std::uint32_t i = 0; i < actions.size(); ++i)
        {
            const auto& action = actions[i];
            const bool blocks = std::holds_alternative<BlockPositiveDamageAction>(action);
            int cap{};
            if (!blocks)
            {
                const auto* damage = std::get_if<ModifyDamageAction>(&action);
                if (!damage || damage->operation != DamageModifierOperation::CapSingleHitAtValue) continue;
                cap = passiveEffectAmount(damage->amount);
                assert(cap > 0);
            }
            StatusDamageInterceptor candidate{
                .blocks = blocks,
                .cap = cap,
                .kind = contribution.kind,
                .appliedSequence = contribution.appliedSequence,
                .order = statusBehaviorExecutionOrderKey(contribution, 0, i),
            };
            if (!selected || priority(candidate) < priority(*selected)) selected = candidate;
        }
    }
    return selected;
}

int remainingAfterReduction(int remaining, int percent)
{
    constexpr int minimum = (100 - FinalDamageReductionCapPct) * 100;
    assert(remaining >= minimum && remaining <= 10'000 && percent >= 0);
    return std::max(minimum, remaining * (100 - std::min(percent, 100)) / 100);
}

}  // namespace

bool BattleDamageAmount::capAtMaxHpPercent(int maxHp, int percent)
{
    if (percent <= 0) return false;
    const int maximum = std::max(1, battleSaturatedInt(std::int64_t{maxHp} * percent / 100));
    if (value <= maximum) return false;
    value = maximum;
    return true;
}

void BattleDamageAmount::reduce(int percent)
{
    if (percent <= 0 || value <= BattleFixed{}) return;
    const int remaining = remainingAfterReduction(remainingBasisPoints, percent);
    // Divide first and retain the remainder to avoid overflowing large fixed-point hits.
    value = BattleFixed::fromRaw(value.raw() / remainingBasisPoints * remaining
        + value.raw() % remainingBasisPoints * remaining / remainingBasisPoints);
    remainingBasisPoints = remaining;
}

void BattleDamageAmount::addPercent(std::int64_t percent)
{
    if (percent < 0)
        reduce(static_cast<int>(-std::max<std::int64_t>(percent, -100)));
    else if (percent > 0)
        value = value.scaledPercentSaturated(std::int64_t{100} + battleSaturatedInt(percent));
}

void BattleDamageAmount::multiply(BattleDamageMultiplier multiplier)
{
    assert(multiplier.percent >= 0 && multiplier.stacks >= 0);
    for (int stack = 0; stack < multiplier.stacks; ++stack)
        addPercent(std::int64_t{multiplier.percent} - 100);
}

namespace
{

void applyPendingModifiers(
    const BattleDamageRequest& request,
    const BattleDamageModifiers& modifiers,
    const BattleRuntimeUnitRecord* source,
    const BattleRuntimeUnitRecord& target,
    BattleDamageAmount& damage)
{
    if (request.modifierPass == DamageModifierPass::None) return;

    const auto defenderStatuses = BattleStatusSystem::persistentModifiers(target.status);
    if (request.modifierPass == DamageModifierPass::DefenderStatuses)
    {
        damage.reduce(defenderStatuses.damageReductionPct);
        damage.addPercent(defenderStatuses.damageTakenPct);
        return;
    }

    for (const auto& multiplier : modifiers.outgoingMultipliers) damage.multiply(multiplier);
    if (request.damageKind == BattleDamageKind::Skill)
    {
        const int bonus = source ? BattleStatusSystem::persistentModifiers(source->status).skillDamagePct : 0;
        damage.addPercent(battleSaturatedAdd(modifiers.skillDamagePct, bonus));
    }
    damage.value += modifiers.flatDamageIncrease;
    if (request.damageKind != BattleDamageKind::Pure)
        damage.value -= modifiers.flatDamageReduction;
    damage.value = std::max(BattleFixed{}, damage.value);

    damage.reduce(battleSaturatedAdd(modifiers.damageReductionPct, defenderStatuses.damageReductionPct));
    for (const auto& multiplier : modifiers.incomingMultipliers) damage.multiply(multiplier);
    damage.addPercent(battleSaturatedAdd(modifiers.damageTakenIncreasePct, defenderStatuses.damageTakenPct));
    damage.capAtMaxHpPercent(target.vitals.maxHp, modifiers.maxHitPctMaxHp);
}

int damageBeforeDefense(
    const BattleDamageRequest& request,
    const BattleDamageModifiers& modifiers,
    const BattleRuntimeUnitRecord* attacker,
    const BattleRuntimeUnitRecord& defender,
    BattleDamageResult& result)
{
    BattleDamageAmount damage{request.baseDamage, 10'000 - request.preResolvedDamageReductionBasisPoints};
    if (attacker && attacker != &defender && attacker->damage.strengthening.attackCharges > 0
        && !request.redirected && !isDamageOverTime(request.damageKind)
        && request.damageKind != BattleDamageKind::Execute)
    {
        const int percent = attacker->damage.strengthening.damagePercent;
        assert(percent > 0 && percent <= 100);
        damage.addPercent(percent);
        result.attackStrengthened = true;
    }

    applyPendingModifiers(request, modifiers, attacker, defender, damage);
    damage.addPercent(modifiers.liveOutgoingDamagePctDelta);
    damage.reduce(request.finalDamageReductionPct);
    if (isStrikeDamage(request.damageKind)) damage.reduce(modifiers.meleeGuardReductionPct);
    result.remainingDamageBasisPoints = damage.remainingBasisPoints;
    return damage.value.toInt();
}

int applyProtection(BattleRuntimeState& state, BattleRuntimeUnitRecord& target,
    const BattleDamageModifiers& modifiers, BattleDamageResult& result)
{
    int damage = result.resolvedDamageBeforeDefense;
    auto& remaining = result.remainingDamageBasisPoints;
    auto& defenses = target.damage;
    if (!result.executed)
    {
        if (target.invincible > 0)
        {
            result.block = BattleDamageBlock::Invincible;
            return 0;
        }
        if (damage > 0 && defenses.dualWieldBlocksRemaining > 0)
        {
            --defenses.dualWieldBlocksRemaining;
            result.block = BattleDamageBlock::DualWield;
            return 0;
        }

        const auto interceptor = selectDamageInterceptor(target.status);
        const auto consume = [&]
        {
            result.defenseStatusConsumed = BattleStatusSystem::consume(target, interceptor->kind, interceptor->appliedSequence);
            assert(result.defenseStatusConsumed);
        };
        if (damage > 0 && interceptor && interceptor->blocks)
        {
            consume();
            result.block = BattleDamageBlock::Status;
            return 0;
        }

        const auto reduce = [&](int percent)
        {
            // Protection rounds down after each charge. Absorption below rounds the absorbed share instead.
            const int capped = remainingAfterReduction(remaining, percent);
            damage = static_cast<int>(std::int64_t{damage} * capped / remaining);
            remaining = capped;
        };
        if (damage > 0 && defenses.strengthening.defenseCharges > 0)
        {
            reduce(defenses.strengthening.damagePercent);
            --defenses.strengthening.defenseCharges;
            result.defenseStrengthened = true;
        }
        auto& guard = target.guardCharges;
        if (damage > 0 && modifiers.directAttack && !isDamageOverTime(result.damageKind)
            && guard && guard->charges > 0 && guard->config.reductionPct > 0)
        {
            const int before = damage;
            reduce(guard->config.reductionPct);
            --guard->charges;
            result.guardPreventedDamage = before - damage;
        }
        if (damage > 0 && interceptor && interceptor->cap > 0)
        {
            consume();
            if (damage > interceptor->cap)
            {
                damage = interceptor->cap;
                result.cappedAt = damage;
            }
        }

        // Absorption shares the remaining reduction budget and precedes shields.
        for (auto& layer : state.effectCommands.damageAbsorptions)
        {
            if (damage <= 0) break;
            if (layer.targetUnitId != target.id || layer.appliedFrame > state.movement.frame
                || state.movement.frame >= layer.expiresFrameExclusive)
                continue;
            const int capped = remainingAfterReduction(remaining, layer.absorbedPct);
            const int absorbed = static_cast<int>(std::int64_t{damage} * (remaining - capped) / remaining);
            damage -= absorbed;
            remaining = capped;
            layer.accumulatedDamage += absorbed;
        }
    }

    if (target.shield > 0 && damage > 0)
    {
        result.shieldAbsorbed = std::min(target.shield, damage);
        target.setShield(target.shield - result.shieldAbsorbed);
        damage -= result.shieldAbsorbed;
    }
    return damage;
}

void loseHp(BattleRuntimeUnitRecord& target, int damage, bool triggerDefense,
    BattleRuntimeRandom& random, BattleDamageResult& result)
{
    auto& defense = target.damage;
    auto& hp = target.vitals.hp;
    hp -= damage;
    if (hp > 0)
    {
        if (triggerDefense && defense.hurtInvincFrames > 0)
        {
            target.invincible += defense.hurtInvincFrames;
            result.hurtInvincFrames = defense.hurtInvincFrames;
        }
        return;
    }

    if (defense.deathPrevention && !defense.deathPreventionUsed)
    {
        assert(defense.deathPreventionFrames > 0);
        defense.deathPreventionUsed = true;
        hp = 1;
        target.invincible += defense.deathPreventionFrames;
        result.deathPreventionFrames = defense.deathPreventionFrames;
        return;
    }
    if (auto& recovery = defense.lethalRecovery; recovery && !recovery->used)
    {
        recovery->used = true;
        result.recoveryTested = true;
        result.recoverySucceeded = random.nextInt(100) < recovery->chancePercent;
        if (result.recoverySucceeded)
        {
            hp = std::min(recovery->survivalHp, target.vitals.maxHp);
            target.invincible += recovery->invincibleFrames;
            return;
        }
    }

    hp = 0;
    target.alive = false;
    if (auto& feign = defense.feignedDeath; feign && !feign->used)
    {
        feign->used = true;
        target.feignedDeathFrames = feign->config.delayFrames;
        target.invincible = 0;
        result.feignedDeathFrames = target.feignedDeathFrames;
    }
    else
        result.killed = true;
}

void applyHitStatuses(BattleRuntimeUnitRecord& target, const BattleDamageRequest& request, BattleDamageResult& result)
{
    // Immunity uses HP at contact, but shield resistance sees the shield left by protection.
    if (target.invincible > 0) return;
    if (request.bleedStacks > 0)
    {
        assert(request.bleedProducer);
        const auto bleed = BattleDamageSystem::applyBleed(
            target, *request.bleedProducer, request.bleedStacks, request.bleedMaxStacks);
        if (bleed.applied)
        {
            result.bleedStacks = bleed.value;
            result.bleedLimit = *target.status.find(BattleStatusKind::Bleed)->stackLimit;
        }
    }
    const auto control = [&](int frames, EffectStackPolicy stack)
    {
        if (frames <= 0) return 0;
        const auto applied = BattleStatusSystem::apply(target,
            {.status = BattleStatusKind::Stun, .durationFrames = frames, .stack = stack},
            {.binding = {.ownerUnitId = request.attackerUnitId}});
        return applied.applied ? applied.value : 0;
    };
    result.hitstunFrames = control(request.hitstunFrames, request.hitstunStack);
    result.stunFrames = control(request.stunFrames, EffectStackPolicy::Independent);
}

int convertPoisonDamage(BattleRuntimeState& state, BattleRuntimeUnitRecord& owner, int damage)
{
    auto& [config, binding, history] = *owner.poisonConversion;
    const int frame = state.movement.frame;
    std::erase_if(history, [&](const auto& receipt)
    {
        return std::int64_t{frame} - receipt.first >= config.healingWindowFrames;
    });
    auto allowance = std::int64_t{owner.vitals.maxHp} * config.healingMaxHpPct / 100;
    for (const auto& [time, restored] : history) allowance -= restored;
    const int converted = static_cast<int>(std::int64_t{damage} * config.conversionPct / 100);
    const int healed = restoreBattleHp(state, owner, converted, battleSaturatedInt(std::max<std::int64_t>(0, allowance)));
    if (healed > 0) history.emplace_back(frame, healed);
    return healed;
}

void applyHitResources(BattleRuntimeState& state, BattleRuntimeUnitRecord& attacker,
    BattleRuntimeUnitRecord& defender, const BattleDamageRequest& request, BattleDamageResult& result)
{
    if (!attacker.alive) return;
    if (request.hpOnHit > 0)
    {
        result.hpRestored = restoreBattleHp(state, attacker, request.hpOnHit);
    }
    if (request.mpDrain > 0 && defender.alive)
    {
        auto& mp = defender.vitals.mp;
        result.mpDrained = std::min(request.mpDrain, std::max(0, mp));
        mp -= result.mpDrained;
    }
    result.mpRestored = changeBattleMp(state, attacker, battleSaturatedAdd(request.mpOnHit, result.mpDrained));
}

}  // namespace

BattleDamageResult BattleDamageSystem::apply(
    BattleRuntimeState& state, const BattleDamageRequest& request, const BattleDamageModifiers& modifiers)
{
    assert(request.baseDamage >= 0 && request.mpDamage >= 0);
    assert(request.finalDamageReductionPct >= 0 && request.finalDamageReductionPct <= 100);
    assert(request.preResolvedDamageReductionBasisPoints >= 0
        && request.preResolvedDamageReductionBasisPoints <= FinalDamageReductionCapPct * 100);
    assert(request.modifierPass != DamageModifierPass::Full || !request.preResolvedDamageReductionBasisPoints);

    auto& defender = state.units.require(request.defenderUnitId);
    auto* attacker = request.attackerUnitId == OptionalDamageAttackerUnitId
        ? nullptr : &state.units.require(request.attackerUnitId);
    auto& vitals = defender.vitals;
    BattleDamageResult result{ request.attackerUnitId, request.defenderUnitId, request.damageKind };
    bool accepted = request.acceptedHit;
    int hpDamage{};
    if (request.baseDamage > 0)
    {
        result.resolvedDamageBeforeDefense = damageBeforeDefense(request, modifiers, attacker, defender, result);
        result.executed = request.wouldExecute(vitals, result.resolvedDamageBeforeDefense);
        if (result.executed) result.damageKind = BattleDamageKind::Execute;
        hpDamage = applyProtection(state, defender, modifiers, result);
        accepted = !result.blocked();
        if (result.attackStrengthened)
        {
            result.attackStrengthened = accepted && (result.resolvedDamageBeforeDefense > 0 || result.executed);
            if (result.attackStrengthened) --attacker->damage.strengthening.attackCharges;
        }
        if (result.executed) hpDamage = std::max(hpDamage, vitals.hp);
        else if (modifiers.redirectHpDamage) result.redirectedHpDamage = std::exchange(hpDamage, 0);
        if (hpDamage > 0 && result.damageKind == BattleDamageKind::Poison
            && attacker && attacker->alive && attacker->poisonConversion)
        {
            hpDamage = std::min(hpDamage, vitals.hp);
            const int healed = convertPoisonDamage(state, *attacker, hpDamage);
            if (healed > 0) result.poisonHealing = BattlePoisonHealing{hpDamage, healed};
            hpDamage -= healed;
        }
    }

    if (accepted) applyHitStatuses(defender, request, result);
    if (hpDamage > 0)
    {
        const int before = vitals.hp;
        loseHp(defender, hpDamage, request.triggersDefenseEffects, state.talentRandom, result);
        result.finalHpDamage = std::max(0, before - vitals.hp);
        if (modifiers.directAttack && attacker != &defender && isStrikeDamage(result.damageKind))
        {
            auto& highest = defender.damage.highestHitSinceLastUltimate;
            highest = std::max(highest, result.finalHpDamage);
        }
    }
    result.finalMpDamage = std::min(request.mpDamage, std::max(0, vitals.mp));
    vitals.mp -= result.finalMpDamage;
    if (accepted && (request.hpOnHit > 0 || request.mpOnHit > 0 || request.mpDrain > 0))
    {
        assert(attacker && attacker != &defender);
        applyHitResources(state, *attacker, defender, request, result);
    }
    if (result.finalHpDamage > 0 && vitals.maxHp > 0)
    {
        constexpr int MpPerMaxHpLost = 95;
        const int gain = static_cast<int>(static_cast<std::int64_t>(result.finalHpDamage) * MpPerMaxHpLost / vitals.maxHp);
        changeBattleMp(state, defender, gain);
    }
    return result;
}

int BattleAttackPotencySnapshot::damageAgainst(BattleFixed defence, int variance) const
{
    const BattleFixed attack = BattleFixed{effectiveAttack}
        + BattleFixed::fromRatio(magicPower, 3);
    const BattleFixed combined = attack + defence;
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
        static_cast<std::int64_t>(baseDamage) + variance, 1, maximumDamage));
}

bool BattleDamageRequest::wouldExecute(const BattleUnitVitals& defender, int pendingDamage) const
{
    const auto projectedHp = static_cast<std::int64_t>(defender.hp) - pendingDamage;
    return executeThresholdPct > 0 && pendingDamage > 0 && defender.maxHp > 0
        && projectedHp * 100 < static_cast<std::int64_t>(defender.maxHp) * executeThresholdPct;
}

BattleStatusApplyResult BattleDamageSystem::applyBleed(
    BattleRuntimeUnitRecord& target,
    const BattleStatusSource& provenance,
    int stacks,
    int maxStacks)
{
    return BattleStatusSystem::apply(target, {
        .status = BattleStatusKind::Bleed, .stacks = stacks, .stack = EffectStackPolicy::AddStack,
        .stackLimit = maxStacks, .behavior = catalogStatusBehavior(BattleStatusKind::Bleed)}, provenance);
}

int combineBattleBlockChancePct(int baseChancePct, int liveAreaChancePct)
{
    return std::clamp(battleSaturatedAdd(baseChancePct, liveAreaChancePct), 0, kBattleBlockChanceCapPct);
}

}  // namespace KysChess::Battle
