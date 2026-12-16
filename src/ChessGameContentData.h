#pragma once

#include "ChessBalance.h"
#include "ChessBattleMapDefinition.h"
#include "ChessBattleEffectTypes.h"
#include "ChessCombo.h"
#include "ChessEquipment.h"
#include "ChessItemDefinition.h"
#include "ChessMagicDefinition.h"
#include "ChessNeigong.h"
#include "ChessRoleDefinition.h"
#include "battle/BattleAttackForm.h"
#include <map>
#include <vector>

namespace KysChess
{

struct ChessGameContentData
{
    Difficulty difficulty = Difficulty::Easy;
    BalanceConfig balance;
    Battle::BattleAttackTagConfig attackTags;
    std::map<int, ChessRoleDefinition> roles;
    std::map<int, ChessMagicDefinition> magics;
    std::map<int, ChessItemDefinition> items;
    std::vector<int> poolRoleIds;
    std::vector<ComboDef> combos;
    std::vector<EquipmentDef> equipment;
    std::vector<EquipmentSynergyDef> equipmentSynergies;
    NeigongConfig neigongConfig;
    std::vector<NeigongDef> neigong;
    std::vector<ChessMagicEffectDefinition> magicEffects;
    std::map<int, ChessBattleMapDefinition> battleMaps;
    std::map<int, ChessBattlefieldDefinition> battlefields;
};

}
