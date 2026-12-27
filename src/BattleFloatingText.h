#pragma once

#include "Color.h"
#include "Point.h"

#include <cstdint>
#include <deque>
#include <string>

inline constexpr int BattleTextLifetimeFrames = 30;
inline constexpr int BattleDamageMergeFrames = 10;

struct BattleTextEffect
{
    Pointf Pos;
    std::string Text;
    int Size = 15;
    int Frame = 0;
    int FollowUnitId = -1;
    Color color;
    int Type = 0;
    int DamageAmount{};
    int CriticalMultiplier{};
};

enum class BattleDamageTextStyle { Detailed, Compact };

struct BattleDamageNumber
{
    int targetUnitId{};
    Pointf position;
    int maxHp{};
    int amount{};
    int criticalMultiplier{};
    int textSize{};
    Color color;
};

int battleDamageTextSize(int baseSize, int damage, int maxHp);
void addBattleDamageNumber(std::deque<BattleTextEffect>& texts, const BattleDamageNumber& hit,
    BattleDamageTextStyle style = BattleDamageTextStyle::Detailed);
void advanceBattleFloatingText(std::deque<BattleTextEffect>& texts);
std::uint8_t battleTextRenderAlpha(const BattleTextEffect& effect);
