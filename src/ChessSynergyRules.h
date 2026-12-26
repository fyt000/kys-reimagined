#pragma once

#include "ChessBattleTerms.h"

namespace KysChess::SynergyRules
{
// Keep the tier values used in combat, descriptions and live counters together.
struct Frost
{
    int layers;
    int iceFrames;
    int damagePerThousand;
    int damageCap;
    int spreadRadiusUnits;
    int cooldownFrames;
};

constexpr Frost frost(int tier)
{
    return tier == 5 ? Frost{2, 60, 100, 350, 108, 180} : Frost{3, 45, 75, 150, 0, 240};
}

struct NineYin
{
    int reductionPct;
    int injuryPct;
    int minimumDamage;
    int combinedFrames;
    bool share;
};

constexpr NineYin nineYin(int tier)
{
    return tier == 4 ? NineYin{35, 12, 40, 180, true} : NineYin{25, 6, 20, 90, false};
}

constexpr int protectorBlockPct(int tier) { return tier == 4 ? 24 : tier == 2 ? 14 : 0; }
inline constexpr int feudDamagePct = 5;
inline constexpr int feudHealPct = 3;
inline constexpr int feudFourMp = 5;
inline constexpr int fortuneFrames = 3 * BattleTerms::battleTicksPerSecond;
inline constexpr int fortuneDamagePct = 15;
constexpr int windChancePct(int tier) { return tier == 6 ? 55 : 35; }
inline constexpr int windDamagePct = 40;
inline constexpr int windExtensionUnits = 144;
inline constexpr int windHalfWidthUnits = 90;
constexpr int ensembleMp(int tier) { return tier == 2 ? 9 : 16; }
inline constexpr int ensembleInterval = 4;
inline constexpr int rescueInvincibleFrames = 10;
inline constexpr int pullStunFrames = 50;
}
