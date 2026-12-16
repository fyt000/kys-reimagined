#pragma once

#include <cassert>

namespace KysChess
{
enum class BattleDamageKind
{
    Physical,
    Skill,
    Pure,
    Poison,
    Bleed,
    Effect,
    Execute,
};

enum class DamageChannel
{
    Strike,
    Dot,
    Effect,
    All,
};

inline constexpr DamageChannel battleDamageChannel(BattleDamageKind kind)
{
    switch (kind)
    {
    case BattleDamageKind::Physical:
    case BattleDamageKind::Skill:
        return DamageChannel::Strike;
    case BattleDamageKind::Poison:
    case BattleDamageKind::Bleed:
        return DamageChannel::Dot;
    case BattleDamageKind::Pure:
    case BattleDamageKind::Effect:
    case BattleDamageKind::Execute:
        return DamageChannel::Effect;
    }
    assert(false);
    return DamageChannel::All;
}

inline constexpr bool matchesDamageChannel(DamageChannel filter, DamageChannel channel)
{
    return filter == DamageChannel::All || filter == channel;
}

inline constexpr bool isStrikeDamage(BattleDamageKind kind)
{
    return battleDamageChannel(kind) == DamageChannel::Strike;
}

inline constexpr bool isDamageOverTime(BattleDamageKind kind)
{
    return battleDamageChannel(kind) == DamageChannel::Dot;
}
}
