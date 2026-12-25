#ifndef KYS_SRC_BATTLE_BATTLE_INITIALIZATION_H
#define KYS_SRC_BATTLE_BATTLE_INITIALIZATION_H

#include "../BattleStarStats.h"
#include "BattleEffectCommandSystem.h"
#include "BattleEffectSystem.h"
#include "BattleLogEvent.h"
#include "BattleVisualEvent.h"
#include "../ChessBattleEffectTypes.h"
#include "../ChessNonBattleRules.h"
#include "BattleRuntimeUnitRecord.h"
#include "BattleRuntimeRules.h"
#include "BattleRescueRepositionSystem.h"
#include "ChessComboResolver.h"

#include <array>
#include <string>
#include <vector>

namespace KysChess::Battle
{

struct BattleInitializationCloneSpawnCell
{
    int x = 0;
    int y = 0;
    bool walkable = false;
    bool occupied = false;
    int team = -1;
};

struct BattleSetupComboThreshold
{
    int count = 0;
    std::vector<EffectRule> rules;
    FightWinGrowthRule fightWinGrowth;
    bool doubleLowMidTierNeigong = false;
};

struct BattleSetupComboDefinition
{
    int id = -1;
    std::string name;
    std::vector<int> memberRoleIds;
    std::vector<BattleSetupComboThreshold> thresholds;
    bool isAntiCombo = false;
    bool starSynergyBonus = false;
};

struct BattleSetupEquipmentDefinition
{
    int itemId = -1;
    int equipType = 0;
    std::vector<std::string> countsAsComboNames;
    std::vector<EffectRule> rules;
};

struct BattleSetupEquipmentSynergyDefinition
{
    std::vector<int> roleIds;
    int equipmentId = -1;
    std::vector<std::string> countsAsComboNames;
    std::vector<EffectRule> rules;
};

struct BattleSetupNeigongDefinition
{
    int magicId = -1;
    std::vector<EffectRule> rules;
    int tier{ };
    std::vector<EffectRule> doubledRules;
};

struct BattleSetupUnit final : BattleRuntimeUnit
{
    std::array<int, 3> learnedComboIds{-1, -1, -1};
    int hiddenWeapon{};
    bool doubleWinGrowth{};
    int amplifiedGrowthPercent{ };
    int openingMp{ };
    BattleStrengthening openingStrengthening{ };
    std::optional<BattleLethalRecovery> lethalRecovery;
    int openingStatusShield{ };
};

struct BattleSetup
{
    std::vector<BattleSetupUnit> units;
    BattleTerrainGrid terrain;
    std::vector<BattleRescueCellSnapshot> rescueCells;
    BattleRuntimeRulesConfig rules;
    unsigned int randomSeed = 1;
    int battleFrame{};
    BattleStarGrowthConfig starGrowth;
    std::uint32_t talentBattleSeed{};
    std::vector<BattleSetupComboDefinition> comboDefinitions;
    std::vector<BattleSetupEquipmentDefinition> equipmentDefinitions;
    std::vector<BattleSetupEquipmentSynergyDefinition> equipmentSynergies;
    std::vector<BattleSetupNeigongDefinition> neigongDefinitions;
    std::vector<ChessMagicEffectDefinition> magicEffectDefinitions;
    std::array<std::vector<int>, 2> obtainedNeigongMagicIdsByTeam;
    std::array<ChessComboModifiers, 2> comboModifiersByTeam;
    std::vector<BattleInitializationCloneSpawnCell> cloneCells;
};

std::vector<ResolvedChessCombo> resolveBattleSetupCombos(
    const BattleSetup& setup, int team);

struct BattleInitializationRoleDelta
{
    int unitId{ };
    int star{ };
    BattleUnitVitals vitals;
    BattleUnitStats stats;
    int fist{ };
    int sword{ };
    int knife{ };
    int unusual{ };
    int hiddenWeapon{ };
};

struct BattleInitializationResult
{
    std::vector<BattleInitializationRoleDelta> roleDeltas;
    std::vector<BattleLogEvent> logEvents;
    std::vector<BattleVisualEvent> visualEvents;
};

struct BattleRuntimeState;

BattleInitializationResult initializeBattle(BattleRuntimeState& runtime, const BattleSetup& setup);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_INITIALIZATION_H
