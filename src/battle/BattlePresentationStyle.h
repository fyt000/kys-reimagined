#pragma once

#include <cstdint>
#include <string>

namespace KysChess::Battle
{

struct BattlePresentationColor
{
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;
};

enum class BattleLogTextTone
{
    Default,
    AllyName,
    EnemyName,
    SkillName,
    DamageValue,
    HealValue,
    ShieldValue,
    ResourceValue,
    DurationValue,
    FrameValue,
    FormulaValue,
    SystemAccent,
    Positive,
    Negative,
};

struct BattleLogTextSegment
{
    std::string text;
    BattleLogTextTone tone = BattleLogTextTone::Default;
    int durationFrames{};
};

}
