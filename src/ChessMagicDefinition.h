#pragma once

#include "battle/BattleAttackForm.h"
#include <string>

namespace KysChess
{

struct ChessMagicDefinition
{
    int ID = 0;
    std::string Name;
    int MagicType = 0;    // 1-Fist, 2-Sword, 3-Blade, 4-Special
    int HurtType = 0;     // 0-Normal, 1-Drain MP
    int TravelUnits{};
    Battle::BattleMeleeSettings Melee;
    Battle::BattleAttackForm AttackForm = Battle::BattleAttackForm::Melee;
    int BattleProjectileSpeedPct = 100;
    int BattleVisualEffectID = -1;
    int AttackSoundID = -1;
    int HitSoundID = -1;
    int UltimateOpeningMpPct{};
    int IconID{};
};

}
