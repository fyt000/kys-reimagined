#include "BattleSetupFactory.h"
#include "ChessNeigong.h"
#include "ChessCombo.h"
#include "ChessEquipment.h"
#include "ChessBattleMapDefinition.h"
#include "ChessMagicDefinition.h"
#include "ChessRoleDefinition.h"
#include "battle/BattleRuntimeSession.h"
#include "BiomeKit.h"
#include "ChessGameplayEffect.h"
#include "ChessPvp.h"
#include "battle/BattleFacing.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>

namespace KysChess
{
namespace
{

int actProperty(const ChessRoleDefinition& role, int magicType)
{
    switch (magicType)
    {
    case 0: return role.Medicine;
    case 1: return role.Fist;
    case 2: return role.Sword;
    case 3: return role.Knife;
    default: return role.Unusual;
    }
}

Battle::BattleCastSkillState skillSeed(
    const ChessRoleDefinition& role,
    const ChessMagicDefinition* magic,
    int power)
{
    Battle::BattleCastSkillState result;
    if (!magic)
    {
        return result;
    }
    result.id = magic->ID;
    result.name = magic->Name;
    result.soundId = magic->AttackSoundID;
    result.hurtType = magic->HurtType;
    result.magicType = magic->MagicType;
    result.visualEffectId = magic->BattleVisualEffectID;
    result.travelUnits = magic->TravelUnits;
    result.melee = magic->Melee;
    result.actProperty = actProperty(role, magic->MagicType);
    result.magicPower = power;
    result.form = magic->AttackForm;
    result.projectileSpeedMultiplierPct = magic->BattleProjectileSpeedPct;
    return result;
}

int faceTowardsNearestOpponent(
    const PreparedChessBattleUnit& source,
    const std::vector<PreparedChessBattleUnit>& formation)
{
    int faceTowards = source.team == 0 ? Towards_RightDown : Towards_LeftUp;
    int nearestDistance = std::numeric_limits<int>::max();
    for (const auto& candidate : formation)
    {
        if (candidate.team == source.team)
        {
            continue;
        }
        const int distance = std::abs(source.x - candidate.x) + std::abs(source.y - candidate.y);
        if (distance < nearestDistance)
        {
            nearestDistance = distance;
            faceTowards = Battle::faceTowardsFromGridDelta(
                candidate.x - source.x,
                candidate.y - source.y,
                faceTowards);
        }
    }
    return faceTowards;
}

void assignFormation(
    std::vector<PreparedChessBattleUnit>& units,
    const ChessBattleMapDefinition* map,
    PreparedChessBattleLayout layout)
{
    int allyIndex = 0;
    int enemyIndex = 0;
    for (auto& unit : units)
    {
        auto& index = unit.team == 0 ? allyIndex : enemyIndex;
        const int positionIndex = unit.formationSlot >= 0 ? unit.formationSlot : index;
        if (layout == PreparedChessBattleLayout::PvpArena)
        {
            assert(positionIndex >= 0 && positionIndex < kChessFormationSlotCount);
            const auto& positions = unit.team == 0
                ? ChessPvpMapLayout::localFormation()
                : ChessPvpMapLayout::opponentFormation();
            unit.x = positions[positionIndex].x;
            unit.y = positions[positionIndex].y;
        }
        else if (map)
        {
            const auto& positions = unit.team == 0 ? map->teammatePositions : map->enemyPositions;
            assert(positionIndex < static_cast<int>(positions.size()));
            unit.x = positions[positionIndex].x;
            unit.y = positions[positionIndex].y;
        }
        else
        {
            unit.x = unit.team == 0 ? 20 + positionIndex : 40 - positionIndex;
            unit.y = 30 + positionIndex;
        }
        ++index;
    }
}

const ChessBattleMapDefinition* battleMapDefinition(
    const PreparedChessBattle& prepared,
    const ChessGameContent& content)
{
    assert(prepared.chosenMapId >= 0
        || (prepared.kind == PreparedChessBattleKind::Standalone && prepared.mapCandidates.empty()));
    return prepared.chosenMapId < 0 ? nullptr : &content.battleMaps().at(prepared.chosenMapId);
}

void appendDefinitions(
    Battle::BattleSetup& setup,
    const ChessGameContent& content)
{
    for (const auto& combo : content.combos())
    {
        Battle::BattleSetupComboDefinition definition;
        definition.id = combo.id;
        definition.name = combo.name;
        definition.memberRoleIds = combo.memberRoleIds;
        definition.isAntiCombo = combo.isAntiCombo;
        definition.starSynergyBonus = combo.starSynergyBonus;
        for (const auto& threshold : combo.thresholds)
        {
            definition.thresholds.push_back({
                threshold.count,
                threshold.rules,
                sumFightWinGrowth(threshold.managementRules),
                doublesLowMidTierNeigong(threshold.managementRules),
            });
        }
        setup.comboDefinitions.push_back(std::move(definition));
    }
    for (const auto& equipment : content.equipment())
    {
        setup.equipmentDefinitions.push_back({
            equipment.itemId,
            equipment.equipType,
            countsAsComboNames(equipment.managementRules),
            equipment.rules,
        });
    }
    for (const auto& synergy : content.equipmentSynergies())
    {
        setup.equipmentSynergies.push_back({
            synergy.roleIds,
            synergy.equipmentId,
            countsAsComboNames(synergy.managementRules),
            synergy.rules,
        });
    }
    for (const auto& neigong : content.neigong())
    {
        setup.neigongDefinitions.push_back({
            neigong.magicId,
            neigong.rules,
            neigong.tier,
            isLowMidTierNeigong(neigong.tier)
                ? doubledGameplayEffectRules(neigong.effects, neigong.rules) : std::vector<EffectRule>{},
        });
    }
    setup.magicEffectDefinitions = content.magicEffects();
}

}

bool BattleSetupFactory::mapCanFit(const ChessGameContent& content, int mapId,
    int allyRequiredSlots, int enemyRequiredSlots)
{
    const auto found = content.battleMaps().find(mapId);
    if (found == content.battleMaps().end()) return false;
    const auto& map = found->second;
    const auto field = content.battlefields().find(map.battlefieldId);
    if (field == content.battlefields().end() || !hasBiomeKitBattlefield(field->second)) return false;
    return allyRequiredSlots <= static_cast<int>(map.teammatePositions.size())
        && enemyRequiredSlots <= static_cast<int>(map.enemyPositions.size());
}

int BattleSetupFactory::requiredFormationSlots(
    const PreparedChessBattle& prepared,
    int team)
{
    assert(team == 0 || team == 1);
    int sequentialIndex{};
    int requiredSlots{};
    for (const auto& unit : prepared.units)
    {
        if (unit.team != team)
        {
            continue;
        }
        const int positionIndex = unit.formationSlot >= 0
            ? unit.formationSlot
            : sequentialIndex;
        requiredSlots = std::max(requiredSlots, positionIndex + 1);
        ++sequentialIndex;
    }
    return requiredSlots;
}

void BattleSetupFactory::populateBaseFormation(
    PreparedChessBattle& prepared,
    const ChessGameContent& content)
{
    assignFormation(
        prepared.units,
        battleMapDefinition(prepared, content),
        prepared.layout);
}

std::vector<PreparedChessBattleUnit> BattleSetupFactory::resolvePreparedFormation(
    const PreparedChessBattle& prepared,
    const ChessGameContent& content)
{
    auto formation = prepared.units;
    assignFormation(
        formation,
        battleMapDefinition(prepared, content),
        prepared.layout);
    for (const auto& [firstId, secondId] : prepared.formationSwaps)
    {
        auto first = std::ranges::find(formation, firstId, &PreparedChessBattleUnit::unitId);
        auto second = std::ranges::find(formation, secondId, &PreparedChessBattleUnit::unitId);
        assert(first != formation.end() && second != formation.end());
        std::swap(first->x, second->x);
        std::swap(first->y, second->y);
    }
    return formation;
}

Battle::BattleSetup BattleSetupFactory::build(
    const PreparedChessBattle& prepared,
    const ChessGameContent& content,
    int maximumFrames)
{
    const auto* map = battleMapDefinition(prepared, content);
    // Mapless roster inspections use open terrain before the player chooses a battlefield.
    const auto* battlefield = map ? &content.battlefields().at(
        prepared.layout == PreparedChessBattleLayout::PvpArena ? ChessPvpMapLayout::BattlefieldId : map->battlefieldId) : nullptr;
    assert(!battlefield || hasBiomeKitBattlefield(*battlefield));
    BattlefieldData terrain(battlefield);

    const auto formation = resolvePreparedFormation(prepared, content);

    Battle::BattleSetup input;
    input.randomSeed = prepared.battleSeed;
    input.rules = Battle::makeHadesBattleRuntimeRules(
        BattlefieldData::TileWidth,
        BattlefieldData::CoordinateCount,
        content.attackTags());
    input.rules.maximumFrames = maximumFrames;
    input.terrain.resize(BattlefieldData::CoordinateCount, false);
    const auto& balance = content.balance();
    input.talentBattleSeed = prepared.talentBattleSeed;
    input.comboModifiersByTeam = prepared.comboModifiersByTeam;
    input.starGrowth = {
        balance.starHPMult,
        balance.starAtkMult,
        balance.starDefMult,
        balance.starMartialMult,
        balance.starSpdMult,
        balance.starFlatHP,
        balance.starFlatAtk,
        balance.starFlatDef,
        balance.fightWinGrowthHP,
        balance.fightWinGrowthAtk,
        balance.fightWinGrowthDef,
        balance.fightWinGrowthWeapon,
        balance.fightWinGrowthSpeed,
    };
    appendDefinitions(input, content);
    for (int team = 0; team < 2; ++team)
    {
        input.obtainedNeigongMagicIdsByTeam[team].assign(
            prepared.obtainedNeigongIdsByTeam[team].begin(),
            prepared.obtainedNeigongIdsByTeam[team].end());
    }

    for (const auto& preparedUnit : formation)
    {
        const auto* role = content.role(preparedUnit.roleId);
        assert(role);
        const auto base = content.roleCombatBase(*role, preparedUnit.tier);
        auto& unit = input.units.emplace_back();
        unit.id = preparedUnit.unitId;
        unit.realRoleId = preparedUnit.roleId;
        unit.name = role->Name;
        unit.headId = role->HeadID;
        unit.fighterId = role->FighterID;
        unit.team = preparedUnit.team;
        unit.grid = {preparedUnit.x, preparedUnit.y};
        unit.motion.position = terrain.worldPosition(preparedUnit.x, preparedUnit.y);
        unit.motion.acceleration = {0, 0, -4};
        unit.motion.facing = Battle::realTowardsFromFaceTowards(faceTowardsNearestOpponent(preparedUnit, formation));
        unit.vitals = {base.hp, base.hp, 0, role->MaxMP};
        unit.stats = {base.attack, base.defence, base.speed};
        unit.star = preparedUnit.star;
        unit.cost = preparedUnit.tier;
        unit.weaponId = preparedUnit.weaponItemId;
        unit.armorId = preparedUnit.armorItemId;
        unit.chessInstanceId = preparedUnit.chessInstanceId;
        unit.fightsWon = preparedUnit.fightsWon;
        unit.doubleWinGrowth = preparedUnit.protagonist.has_value();
        unit.learnedComboIds = chessLearnedCombos(preparedUnit);
        unit.hiddenWeapon = role->HiddenWeapon;
        unit.amplifiedGrowthPercent = preparedUnit.amplifiedGrowthPercent;
        unit.openingMp = preparedUnit.openingMp;
        unit.openingStrengthening = preparedUnit.openingStrengthening;
        unit.lethalRecovery = preparedUnit.lethalRecovery;
        unit.openingStatusShield = preparedUnit.openingStatusShield;
        unit.physicalPower = 90;
        unit.actPropertiesByMagicType = {
            role->Medicine,
            role->Fist,
            role->Sword,
            role->Knife,
            role->Unusual,
        };
        unit.actionPlan.emplace();
        if (const auto slots = content.roleCastSlots(*role, preparedUnit.star, preparedUnit.tier,
            preparedUnit.protagonist ? &*preparedUnit.protagonist : nullptr))
        {
            const auto& [normal, ultimate, hasTwoAuthoredSkills] = *slots;
            unit.skillNames = normal.first->Name;
            if (hasTwoAuthoredSkills) unit.skillNames += " " + ultimate.first->Name;
            unit.actionPlan->hasEquippedSkill = true;
            unit.actionPlan->normalSkill = skillSeed(*role, normal.first, normal.second);
            unit.actionPlan->ultimateSkill = skillSeed(*role, ultimate.first, ultimate.second);
            unit.vitals.mp = unit.vitals.maxMp * ultimate.first->UltimateOpeningMpPct / 100;
        }
    }

    const auto appendCloneCells = [&](const auto& positions, int team) {
        for (const auto& position : positions)
        {
            const bool occupied = std::ranges::any_of(input.units, [&](const auto& unit) {
                return unit.alive
                    && unit.grid.x == position.x
                    && unit.grid.y == position.y;
            });
            if (occupied) continue;
            input.cloneCells.push_back({
                position.x,
                position.y,
                true,
                false,
                team,
            });
        }
    };
    if (prepared.layout == PreparedChessBattleLayout::PvpArena)
    {
        appendCloneCells(ChessPvpMapLayout::localAdditionalSpawns(), 0);
        appendCloneCells(ChessPvpMapLayout::opponentAdditionalSpawns(), 1);
    }
    else if (map)
    {
        appendCloneCells(map->allyClonePositions, 0);
        // Unfilled enemy ranks are preferred over supplemental clone slots.
        appendCloneCells(map->enemyPositions, 1);
        appendCloneCells(map->enemyClonePositions, 1);
    }

    for (int x = 0; x < BattlefieldData::CoordinateCount; ++x)
    {
        for (int y = 0; y < BattlefieldData::CoordinateCount; ++y)
        {
            const auto position = terrain.worldPosition(x, y);
            const bool walkable = terrain.canWalk(x, y);
            input.terrain.setCell(x, y, position, walkable);
            input.rescueCells.push_back({x, y, walkable, false, -1, position});
        }
    }
    return input;
}

}
