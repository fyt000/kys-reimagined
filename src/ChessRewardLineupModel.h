#ifndef KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H
#define KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H

#include "ChessCatalogQueries.h"
#include "ChessRoleDefinition.h"
#include "ChessCombo.h"
#include "ChessGameContent.h"
#include "ChessManagementRules.h"
#include "ChessPreparationModel.h"
#include "ChessSessionTypes.h"

#include <algorithm>
#include <cassert>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{

struct ChessRewardLineupUnit
{
    int instanceId = -1;
    int headId = -1;
    std::string name;
    int cost{};
    int star = 1;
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
    std::vector<int> memberRoleIds;
};

struct ChessRewardLineupContext
{
    int deployedLimit{};
    std::vector<ChessRewardLineupUnit> deployed;
    std::vector<ChessRewardLineupUnit> bench;
    std::vector<ChessRewardLineupSynergy> synergies;
};

inline ChessRewardLineupContext buildChessRewardLineupContext(
    const ChessSessionState& state,
    const ChessGameContent& content)
{
    ChessRewardLineupContext context;
    context.deployedLimit = ChessManagementRules::maximumDeployment(state, content);
    const auto makeUnit = [&](const ChessSessionPiece& piece)
    {
        const auto* role = content.role(piece.roleId);
        assert(role);
        const auto itemId = [&](int instanceId) {
            return instanceId < 0 ? -1 : state.equipmentInventory.at(instanceId).itemId;
        };
        ChessRewardLineupUnit unit{
            .instanceId = piece.instanceId,
            .headId = role->HeadID,
            .name = role->Name,
            .cost = content.effectiveTier(piece.roleId, state.backboneConvertedRoleId),
            .star = piece.star,
            .weaponItemId = itemId(piece.weaponInstanceId),
            .armorItemId = itemId(piece.armorInstanceId),
        };
        unit.weaponName = chessItemDisplayName(content, unit.weaponItemId);
        unit.armorName = chessItemDisplayName(content, unit.armorItemId);
        return unit;
    };

    ChessPreparationRosterOrder order;
    order.reconcile(state);
    for (int id : order.deployed) context.deployed.push_back(makeUnit(state.roster.at(id)));
    for (int id : order.bench) context.bench.push_back(makeUnit(state.roster.at(id)));
    std::ranges::sort(context.bench, [](const auto& left, const auto& right)
    {
        if (left.star != right.star) return left.star > right.star;
        if (left.cost != right.cost) return left.cost > right.cost;
        return left.instanceId < right.instanceId;
    });

    for (const auto& entry : chessPreparationCombos(state, content))
    {
        if (entry.progress.effectiveCount <= 0 && !entry.progress.active) continue;
        context.synergies.push_back({
            .comboId = entry.definition->id,
            .iconId = entry.definition->iconId,
            .name = entry.definition->name,
            .count = chessCompactComboCount(entry.progress),
            .active = entry.progress.active,
            .memberRoleIds = {entry.progress.memberRoleIds.begin(), entry.progress.memberRoleIds.end()},
        });
    }
    return context;
}

} // namespace KysChess

#endif // KYS_SRC_CHESS_REWARD_LINEUP_MODEL_H
