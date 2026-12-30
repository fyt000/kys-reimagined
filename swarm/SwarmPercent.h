#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace KysChess::Swarm
{
namespace Balance
{
inline constexpr int FistReach = 40, FistWidth = 50, FistDamage = 30, FistLifeBonus = 40;
inline constexpr int SwordPenalty = 10;
inline constexpr int BladeReach = 30, BladeEcho = 60;
inline constexpr int VenomRadius = 40, VenomDamage = 50;
inline constexpr int BellDamage = 50;
inline constexpr int FrostRate = 30, FrostRadiusPenalty = 10;
inline constexpr int DragonStrongDamage = 50, DragonWidth = 60;
inline constexpr int StarsDamage = 60;
inline constexpr int FlameSpeed = 410, SlowFlameSpeed = 300, FlamePenalty = 10;
inline constexpr double FlameSlow = (FlameSpeed - SlowFlameSpeed) * 100.0 / FlameSpeed;
inline constexpr int ThunderRadius = 40, ThunderRadiusPenalty = 20;
inline constexpr int TaijiRadius = 40, TaijiDamage = 50;
inline constexpr int BloodReach = 40, BloodExecute = 30, BloodLifeStep = 10, BloodDamageStep = 10, BloodRate = 30;
inline constexpr int PillThreshold = 30, LowLife = 50, SnowRecovery = 50;
inline constexpr int SwordmaidenLife = 50, ParryCooldown = 50, RetreatReward = 50;
}

constexpr float multiplier(int bonus) { return (100 + bonus) / 100.f; }
constexpr int percentOf(int value, int percent) { return value * percent / 100; }
constexpr bool belowPercent(int hp, int maximum, int percent) { return hp * 100 < maximum * percent; }

// Keep descriptions usable in the constexpr content tables as null-terminated strings.
template<std::size_t N>
struct Description
{
    char text[N];
    constexpr Description(const char (&source)[N])
    {
        for (std::size_t i = 0; i < N; ++i) text[i] = source[i];
    }
};

struct DisplayPercent
{
    int tenths;
    constexpr DisplayPercent(double value) : tenths(int(value * 10 + 0.5)) {}
};

template<Description Pattern, DisplayPercent... Values>
inline constexpr auto percentageText = [] {
    static_assert(std::ranges::count(Pattern.text, '#') == sizeof...(Values));
    static_assert(((Values.tenths >= 0 && Values.tenths <= 1000) && ...));
    constexpr std::array values{Values.tenths...};
    std::array<char, sizeof(Pattern.text) + 3 * sizeof...(Values)> result{};
    std::size_t out = 0, index = 0;
    for (char c : Pattern.text)
    {
        if (c == '#')
        {
            const int tenths = values.at(index++);
            const int value = tenths / 10;
            if (value == 100) result[out++] = '1';
            if (value >= 10) result[out++] = char('0' + value / 10 % 10);
            result[out++] = char('0' + value % 10);
            if (tenths % 10)
            {
                result[out++] = '.';
                result[out++] = char('0' + tenths % 10);
            }
            continue;
        }
        result[out++] = c;
    }
    return result;
}();
}
