#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace KysChess::Swarm
{
namespace Balance
{
inline constexpr int FistShieldCost = 50, FistLifeBonus = 40;
inline constexpr int StarsShieldCap = 10;
inline constexpr int FlameSpeed = 410;
inline constexpr int StaffExtraSteps = 100;
inline constexpr int BloodLifeStep = 10, BloodDamageStep = 10, BloodRate = 30;
inline constexpr int BloodCost = 3, BloodLifeFloor = 40, BloodHealCap = 45, BloodShieldCap = 25, BloodRefund = 50;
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
