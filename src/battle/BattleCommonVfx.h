#pragma once

#include <cstdint>

enum class BattleCommonVfx : std::uint8_t
{
    Block,
    Evade,
    DeathBlast,
    PoisonSpread,
    AreaFire,
    AreaSand,
    AreaWard,
    MeleeContact,
    GroundSlam,
    StatusApplied,
    StatusTick,
    StatusRemoved,
    StatusBreak,
    StatusMana,
    StatusGuard,
    CueHeal,
    CuePositive,
    CueCleanse,
    CueSword,
    CueGuardian,
    CueFire,
    DefaultWave,
    Count
};
