#ifndef KYS_SRC_CHESS_BATTLE_TERMS_H
#define KYS_SRC_CHESS_BATTLE_TERMS_H

#include <string>

namespace KysChess::BattleTerms
{
inline constexpr char projectileCounter[] = "彈道回擊";
inline constexpr char projectileCounterChance[] = "彈道回擊機率";
inline constexpr char skillDamageReturn[] = "武功傷害返還";
inline constexpr char skillDamageReturnRatio[] = "武功傷害返還比例";
inline constexpr int battleTicksPerSecond = 60;

std::string formatBattleSecondsValue(int ticks, bool fixed2 = false);
std::string formatBattleSeconds(int ticks);
std::string formatSignedBattleSeconds(int ticks);
std::string formatBattleSecondsFixed2(int ticks);
std::string formatBattleFrames(int frames);
}

#endif // KYS_SRC_CHESS_BATTLE_TERMS_H
