#ifndef KYS_SRC_BATTLE_BATTLE_DAMAGE_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_DAMAGE_SYSTEM_H

#include "../Point.h"
#include "BattleAttackForm.h"
#include "BattleFixed.h"
#include "BattleLethalRecovery.h"
#include "BattleOperation.h"
#include "BattleRuntimeRandom.h"
#include "BattleStatusSystem.h"
#include "BattleStrengthening.h"
#include "BattleUnitValues.h"

#include <cassert>
#include <cstdint>
#include <optional>
#include <vector>

namespace KysChess::Battle
{

inline constexpr int OptionalDamageAttackerUnitId = -1;
inline constexpr int DualWieldBlockMaxStacks = 1;
inline constexpr int FinalDamageReductionCapPct = 80;

struct BattleRuntimeState;
struct BattleRuntimeUnitRecord;

struct BattleFeignedDeath
{
    FeignDeathAction config;
    EffectSourceBinding binding;
    EffectRuleId ruleId;
    bool used = false;

    bool operator==(const BattleFeignedDeath&) const = default;
};

struct BattleDefenses
{
    int highestHitSinceLastUltimate{};
    int hurtInvincFrames = 0;
    // A phase boundary caps actual HP lost after shields, including damage over time.
    int minimumHp{};
    bool controlImmune{};
    int dualWieldBlocksRemaining = 0;
    BattleStrengthening strengthening{ };
    bool deathPrevention = false;
    bool deathPreventionUsed = false;
    int deathPreventionFrames = 0;
    std::optional<BattleFeignedDeath> feignedDeath;
    std::optional<BattleLethalRecovery> lethalRecovery;

    int luckChancePct() const
    {
        return lethalRecovery ? lethalRecovery->chancePercent : 0;
    }

    bool operator==(const BattleDefenses&) const = default;
};

struct BattleDamageMultiplier
{
    int percent{ };
    int stacks = 1;
};

// Every percentage reduction on a hit shares one budget, including bounces and redirects.
struct BattleDamageAmount
{
    BattleFixed value;
    int remainingBasisPoints = 10'000;

    void reduce(int percent);
    void addPercent(std::int64_t percent);
    void multiply(BattleDamageMultiplier multiplier);
    bool capAtMaxHpPercent(int maxHp, int percent);
};

struct BattleAttackPotencySnapshot
{
    int effectiveAttack;
    int magicPower;

    BattleAttackPotencySnapshot(int attack, int power) : effectiveAttack(attack), magicPower(power)
    {
        assert(attack >= 0 && power >= 0);
    }

    int damageAgainst(BattleFixed defence, int variance) const;
    bool operator==(const BattleAttackPotencySnapshot&) const = default;
};

inline int injuryMp(int hpLost, int maxHp)
{
    return static_cast<int>(std::int64_t{hpLost} * 95 / maxHp);
}

struct BattleDamageRequest
{
    int attackerUnitId = OptionalDamageAttackerUnitId;
    int defenderUnitId = -1;
    int baseDamage = 0;
    int mpDamage = 0;
    BattleDamageKind damageKind = BattleDamageKind::Physical;
    bool acceptedHit = false;
    DamageModifierPass modifierPass = DamageModifierPass::Full;
    int preResolvedDamageReductionBasisPoints = 0;
    int finalDamageReductionPct{};
    int executeThresholdPct = 0;

    int mpOnHit = 0;
    int hpOnHit = 0;
    int mpDrain = 0;

    int stunFrames = 0;
    EffectStackPolicy stunStack = EffectStackPolicy::Independent;
    int bleedStacks = 0;
    int bleedMaxStacks = 0;
    std::optional<BattleStatusSource> bleedProducer;
    bool triggersDefenseEffects = true;
    // Redirected damage already applied the original target's reductions and must not be redirected again or re-apply attack bonuses.
    bool redirected = false;
    bool grantsMeleeGuardOnHpDamage{};

    bool wouldExecute(const BattleUnitVitals& defender, int pendingDamage) const;
};

struct BattleDamageModifiers
{
    int flatDamageIncrease{};
    int skillDamagePct{};
    int flatDamageReduction{};
    int damageReductionPct{};
    int damageTakenIncreasePct{};
    int maxHitPctMaxHp{};
    std::vector<BattleDamageMultiplier> outgoingMultipliers;
    std::vector<BattleDamageMultiplier> incomingMultipliers;
    int liveOutgoingDamagePctDelta{};
    int meleeGuardReductionPct{};
    bool directAttack{};
    bool redirectHpDamage{};
};

enum class BattleDamageBlock
{
    None,
    Invincible,
    DualWield,
    Status,
};

struct BattlePoisonHealing
{
    int incomingDamage{};
    int healed{};
};

// Effects, rescue and presentation use this result after the units have been updated.
struct BattleDamageResult
{
    int attackerId{};
    int defenderId{};
    BattleDamageKind damageKind{};
    BattleDamageBlock block{};
    int resolvedDamageBeforeDefense{};
    int remainingDamageBasisPoints = 10'000;
    int shieldAbsorbed{};
    int redirectedHpDamage{};
    int finalHpDamage{};
    int finalMpDamage{};
    std::optional<int> guardPreventedDamage;
    std::optional<BattlePoisonHealing> poisonHealing;
    bool attackStrengthened{};
    bool defenseStrengthened{};
    int cappedAt{};
    bool executed{};
    bool killed{};
    bool recoveryTested{};
    bool recoverySucceeded{};
    int hurtInvincFrames{};
    int deathPreventionFrames{};
    int feignedDeathFrames{};
    int mpRestored{};
    int mpDrained{};
    int bleedStacks{};
    int bleedLimit{};
    int stunFrames{};
    int hpRestored{};
    std::optional<BattleStatusConsumptionReceipt> defenseStatusConsumed;

    bool blocked() const { return block != BattleDamageBlock::None; }
};

class BattleDamageSystem
{
public:
    static BattleDamageResult apply(BattleRuntimeState& state, const BattleDamageRequest& request,
        const BattleDamageModifiers& modifiers = {});
    static BattleStatusApplyResult applyBleed(
        BattleRuntimeUnitRecord& target,
        const BattleStatusSource& provenance,
        int stacks,
        int maxStacks);
};

int combineBattleBlockChancePct(int baseChancePct, int liveAreaChancePct);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_DAMAGE_SYSTEM_H
