#ifndef KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H
#define KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H

#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessGameContent.h"
#include "ChessManagementRules.h"
#include "ChessPreparationModel.h"
#include "ChessSessionTypes.h"

#include <algorithm>
#include <cassert>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{

struct ChessRewardLineupUnit
{
    int instanceId = -1;
    int roleId = -1;
    int headId = -1;
    std::string name;
    int cost{};
    int star = 1;
    bool deployed = false;
    int weaponItemId = -1;
    int armorItemId = -1;
    std::string weaponName;
    std::string armorName;

    std::string equipmentNames() const
    {
        if (weaponName.empty()) return armorName;
        if (armorName.empty()) return weaponName;
        return weaponName + " · " + armorName;
    }
};

struct ChessRewardLineupSynergy
{
    int comboId = -1;
    int iconId = -1;
    std::string name;
    std::string count;
    bool active = false;
    std::string members;
};

struct ChessRewardLineupContext
{
    int deployedCount{};
    int deployedLimit{};
    std::vector<ChessRewardLineupUnit> deployed;
    std::vector<ChessRewardLineupUnit> bench;
    std::vector<ChessRewardLineupSynergy> synergies;
    int obtainedNeigongCount{};
    int unequippedEquipmentCount{};
    int defaultDrawerTab{};
};

inline ChessRewardLineupContext buildChessRewardLineupContext(
    const ChessSessionState& state,
    const ChessGameContent& content)
{
    ChessRewardLineupContext context;
    context.deployedLimit = ChessManagementRules::maximumDeployment(state, content);
    context.obtainedNeigongCount = static_cast<int>(state.obtainedNeigongIds.size());
    for (const auto& [id, equipment] : state.equipmentInventory)
    {
        if (equipment.assignedChessInstanceId < 0) ++context.unequippedEquipmentCount;
    }

    const auto makeUnit = [&](const ChessSessionPiece& piece)
    {
        const auto* role = content.role(piece.roleId);
        assert(role);
        const auto itemId = [&](int instanceId) {
            return instanceId < 0 ? -1 : state.equipmentInventory.at(instanceId).itemId;
        };
        ChessRewardLineupUnit unit{
            .instanceId = piece.instanceId,
            .roleId = piece.roleId,
            .headId = role->HeadID,
            .name = role->Name,
            .cost = content.effectiveTier(piece.roleId, state.backboneConvertedRoleId),
            .star = piece.star,
            .deployed = piece.deployed,
            .weaponItemId = itemId(piece.weaponInstanceId),
            .armorItemId = itemId(piece.armorInstanceId),
        };
        unit.weaponName = chessItemDisplayName(content, unit.weaponItemId);
        unit.armorName = chessItemDisplayName(content, unit.armorItemId);
        return unit;
    };

    std::set<int> addedDeployed;
    for (const int instanceId : state.formationSlots)
    {
        if (instanceId < 0) continue;
        const auto found = state.roster.find(instanceId);
        if (found == state.roster.end() || !found->second.deployed) continue;
        if (addedDeployed.insert(instanceId).second)
            context.deployed.push_back(makeUnit(found->second));
    }
    for (const auto& [instanceId, piece] : state.roster)
    {
        if (piece.deployed)
        {
            if (addedDeployed.insert(instanceId).second)
                context.deployed.push_back(makeUnit(piece));
        }
        else
        {
            context.bench.push_back(makeUnit(piece));
        }
    }
    std::ranges::sort(context.bench, [](const auto& left, const auto& right)
    {
        if (left.star != right.star) return left.star > right.star;
        if (left.cost != right.cost) return left.cost > right.cost;
        return left.instanceId < right.instanceId;
    });
    context.deployedCount = static_cast<int>(context.deployed.size());

    for (const auto& entry : chessPreparationCombos(state, content))
    {
        if (entry.progress.effectiveCount <= 0 && !entry.progress.active) continue;
        std::string members;
        for (const int roleId : entry.progress.memberRoleIds)
        {
            if (!members.empty()) members += "、";
            members += content.role(roleId)->Name;
        }
        context.synergies.push_back({
            .comboId = entry.definition->id,
            .iconId = entry.definition->iconId,
            .name = entry.definition->name,
            .count = chessCompactComboCount(entry.progress),
            .active = entry.progress.active,
            .members = std::move(members),
        });
    }
    return context;
}

} // namespace KysChess

#endif // KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H
