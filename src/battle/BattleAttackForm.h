#ifndef KYS_SRC_BATTLE_BATTLE_ATTACK_FORM_H
#define KYS_SRC_BATTLE_BATTLE_ATTACK_FORM_H

#include "BattleOperation.h"

#include <algorithm>
#include <compare>
#include <cstdint>
#include <limits>

namespace KysChess::Battle
{
// Values map to the chess delivery column (棋戰投遞); Fan is applied by cast effects.
enum class BattleAttackForm { Ranged = 0, Fan = 1, Chain = 2, Ring = 3, Melee = 4 };

constexpr bool isCloseSlideForm(BattleAttackForm form)
{
    return form == BattleAttackForm::Melee || form == BattleAttackForm::Ring;
}

inline constexpr BattleOperationType battleSkillOperation(BattleAttackForm form)
{
    return form == BattleAttackForm::Melee ? BattleOperationType::Melee : BattleOperationType::RangedProjectile;
}

// Three visible travel steps per targeted hop at double playback speed.
inline constexpr int BattleChainTravelFrames = 6;

struct BattleMeleeSettings
{
    double pursuitSpeed = 0.5;
    int blinkReachUnits = 108;
};

struct BattleConductionConfig
{
    int bounceCount = 2;
    int bounceRange = 220;
    int damageReductionPerBouncePct = 25;

    auto operator<=>(const BattleConductionConfig&) const = default;
};

struct BattleAttackFollowUpConfig
{
    int count{};
    int strengthPct{};
};

struct BattleAttackTagConfig
{
    struct Melee
    {
        int travelDecayPct = 30;
        int strengthenedInterval = 3;
        int strengthenedStrengthPct = 200;
        int splashRadius = 200;
        int guardFrames = 45;
        int guardReductionPct = 20;

        constexpr bool guardEnabled() const { return guardFrames > 0 && guardReductionPct > 0; }
    } melee;

    struct Ranged
    {
        int travelDecayPct = 30;
        BattleAttackFollowUpConfig ultimateFollowUp{3, 35};
    } ranged;

    struct Fan
    {
        int travelDecayPct = 30;
        double normalExtraTravelUnits = 0.0;
        double ultimateExtraTravelUnits = 144.0;
        float slope = 0.36f;
    } fan;

    struct Ring
    {
        double castReachUnits = 135.0;
        int travelDecayPct = 67;
        double normalRadiusUnits = 240.0;
        double ultimateRadiusUnits = 290.0;
        int ultimatePrimaryStrengthPct = 160;
    } ring;

    struct Chain
    {
        int travelDecayPct = 30;
        int normalBounces = 2;
        int ultimateBounces = 3;
        int bounceRangeUnits = 220;
        int normalFalloffPct = 25;
        int ultimateFalloffPct = 15;
        int ultimateOpeningStrengthPct = 130;

        constexpr int strengthPct(bool ultimate, int totalFalloffPct) const
        {
            return std::max(0, (ultimate ? ultimateOpeningStrengthPct : 100) - totalFalloffPct);
        }
    } chain;

    constexpr int travelDecayPct(BattleAttackForm form) const
    {
        switch (form)
        {
        case BattleAttackForm::Melee: return melee.travelDecayPct;
        case BattleAttackForm::Ranged: return ranged.travelDecayPct;
        case BattleAttackForm::Fan: return fan.travelDecayPct;
        case BattleAttackForm::Ring: return ring.travelDecayPct;
        case BattleAttackForm::Chain: return chain.travelDecayPct;
        }
        assert(false);
        return 0;
    }

    constexpr BattleAttackFollowUpConfig followUp(BattleAttackForm form, bool ultimate) const
    {
        return form == BattleAttackForm::Ranged && ultimate ? ranged.ultimateFollowUp : BattleAttackFollowUpConfig{};
    }
};

inline constexpr bool isBattleWave(BattleAttackForm style)
{
    return style == BattleAttackForm::Fan || style == BattleAttackForm::Ring;
}

inline constexpr double battleAttackExtraTravelUnits(const BattleAttackTagConfig& tags, BattleAttackForm form, bool ultimate)
{
    if (form == BattleAttackForm::Fan) return ultimate ? tags.fan.ultimateExtraTravelUnits : tags.fan.normalExtraTravelUnits;
    return 0.0;
}

inline constexpr std::int64_t battleTravelStrength(std::int64_t strength, int decayPct, int frame, int totalFrames)
{
    assert(totalFrames > 0 && frame >= 0 && decayPct >= 0 && decayPct <= 100);
    assert(totalFrames <= std::numeric_limits<int>::max() / 100);
    const int denominator = totalFrames * 100;
    const int numerator = denominator - std::min(frame, totalFrames) * decayPct;
    // Split into quotient and remainder first to avoid overflow when multiplying fixed-point damage by the full numerator.
    return (strength / denominator) * numerator + (strength % denominator) * numerator / denominator;
}

inline constexpr BattleConductionConfig battleChainDelivery(const BattleAttackTagConfig::Chain& tags, bool ultimate)
{
    return {
        ultimate ? tags.ultimateBounces : tags.normalBounces,
        tags.bounceRangeUnits,
        ultimate ? tags.ultimateFalloffPct : tags.normalFalloffPct,
    };
}
}

#endif // KYS_SRC_BATTLE_BATTLE_ATTACK_FORM_H
