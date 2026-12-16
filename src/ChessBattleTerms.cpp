#include "ChessBattleTerms.h"

#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>

namespace KysChess::BattleTerms
{
std::string formatBattleSecondsValue(int ticks, bool fixed2)
{
    const bool negative = ticks < 0;
    const std::int64_t magnitude = std::abs(static_cast<std::int64_t>(ticks));
    const std::int64_t centiseconds = (magnitude * 100 + battleTicksPerSecond / 2) / battleTicksPerSecond;
    const std::int64_t whole = centiseconds / 100;
    const std::int64_t frac = centiseconds % 100;
    const char* sign = negative && centiseconds > 0 ? "-" : "";
    if (fixed2)
    {
        std::string text;
        std::format_to(std::back_inserter(text), "{}{}.{:02}", sign, whole, frac);
        return text;
    }
    if (frac == 0)
    {
        return std::format("{}{}", sign, whole);
    }
    if (frac % 10 == 0)
    {
        return std::format("{}{}.{}", sign, whole, frac / 10);
    }
    return std::format("{}{}.{:02}", sign, whole, frac);
}

std::string formatBattleSeconds(int ticks)
{
    return formatBattleSecondsValue(ticks) + "秒";
}

std::string formatSignedBattleSeconds(int ticks)
{
    if (ticks > 0)
    {
        return "+" + formatBattleSeconds(ticks);
    }
    return formatBattleSeconds(ticks);
}

std::string formatBattleSecondsFixed2(int ticks)
{
    return formatBattleSecondsValue(ticks, true) + "秒";
}

std::string formatBattleFrames(int frames)
{
    return std::to_string(frames) + "幀";
}
}
