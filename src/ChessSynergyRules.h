#pragma once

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
    static constexpr int cooldownFrames = 240;
};

constexpr Frost frost(int tier)
{
    return tier == 5 ? Frost{2, 60, 100, 200, 108} : Frost{3, 45, 75, 150, 0};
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
    return tier == 4 ? NineYin{35, 9, 30, 120, true} : NineYin{30, 6, 20, 90, false};
}

constexpr int protectorBlockPct(int tier) { return tier == 4 ? 25 : tier == 2 ? 15 : 0; }
constexpr int windInterval(int tier) { return tier == 6 ? 2 : 3; }
inline constexpr int windExtensionUnits = 108;
inline constexpr int windHalfWidthUnits = 36;
constexpr int ensembleMp(int tier) { return tier == 2 ? 9 : 16; }
inline constexpr int ensembleInterval = 4;
inline constexpr int rescueInvincibleFrames = 10;
inline constexpr int pullStunFrames = 50;
}
