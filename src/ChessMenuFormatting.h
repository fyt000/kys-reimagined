#ifndef KYS_SRC_CHESS_MENU_FORMATTING_H
#define KYS_SRC_CHESS_MENU_FORMATTING_H

#include "ChessCatalogQueries.h"
#include "ChessCombo.h"
#include "ChessEquipment.h"
#include "ChessRoleDefinition.h"
#include "ChessGameContent.h"
#include "ChessManagementRules.h"
#include "ChessRewardRules.h"
#include "Color.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace KysChess
{

inline const char* chessLessonTiming(int star, bool ultimate)
{
    if (star >= (ultimate ? 3 : 2)) return "立即計入";
    return ultimate ? "小蝦米三星起計入" : "小蝦米二星起計入";
}

inline std::string chessGoldShortfall(int price, int money)
{
    return price > money ? std::format("還差 {} 金", price - money) : "";
}

inline std::string chessStarUpgradeRewardTitle(
    const ChessSessionState& state,
    const ChessPendingReward& pending)
{
    assert(pending.kind == ChessRewardKind::StarUpgrade);
    assert(!pending.options.empty());
    const auto firstPiece = state.roster.find(pending.options.front().value);
    assert(firstPiece != state.roster.end());
    const int sourceStar = firstPiece->second.star;
    const int targetStar = pending.options.front().value2;
    assert(std::ranges::all_of(pending.options, [&](const ChessRewardOption& option)
        {
            const auto piece = state.roster.find(option.value);
            return piece != state.roster.end()
                && piece->second.star == sourceStar
                && option.value2 == targetStar;
        }));
    return std::format("選擇升星 {}★→{}★", sourceStar, targetStar);
}

struct ChessMenuOutlineStyle
{
    Color color{ };
    bool animated = false;
    int thickness = 1;
};

enum class ChessShopRowEmphasis
{
    None,
    Owned,
    Merge,
};

inline ChessShopRowEmphasis chessShopRowEmphasis(const ChessSessionState& state, int roleId)
{
    if (ChessManagementRules::wouldGrantPieceMerge(state, roleId))
    {
        return ChessShopRowEmphasis::Merge;
    }

    bool hasUnfinishedCopy = false;
    for (const auto& entry : state.roster)
    {
        const auto& piece = entry.second;
        if (piece.roleId == roleId && piece.star < 3)
        {
            hasUnfinishedCopy = true;
            break;
        }
    }
    return hasUnfinishedCopy ? ChessShopRowEmphasis::Owned : ChessShopRowEmphasis::None;
}

inline ChessMenuOutlineStyle chessShopRowOutlineStyle(ChessShopRowEmphasis emphasis)
{
    switch (emphasis)
    {
    case ChessShopRowEmphasis::None:
        return { };
    case ChessShopRowEmphasis::Owned:
        return { { 100, 200, 255, 220 }, true, 1 };
    case ChessShopRowEmphasis::Merge:
        return { { 255, 215, 0, 255 }, true, 3 };
    }
    std::unreachable();
}

struct ChessBuyExpDeploymentPreview
{
    int current{ };
    std::optional<int> next;
};

inline ChessBuyExpDeploymentPreview buildChessBuyExpDeploymentPreview(
    const ChessSessionState& state,
    const ChessGameContent& content)
{
    assert(state.level < content.balance().maxLevel);
    ChessBuyExpDeploymentPreview preview;
    preview.current = ChessManagementRules::maximumDeployment(state, content);
    auto nextState = state;
    ++nextState.level;
    const int next = ChessManagementRules::maximumDeployment(nextState, content);
    if (next > preview.current)
    {
        preview.next = next;
    }
    return preview;
}

// Returns the next 1-based display level whose base deployment capacity exceeds `level`, if reachable.
inline std::optional<int> chessNextDeploymentCapLevel(const ChessGameContent& content, int level)
{
    const int currentBase = ChessManagementRules::maximumDeploymentAtLevel(content, level);
    for (int candidate = level + 1; candidate <= content.balance().maxLevel; ++candidate)
    {
        if (ChessManagementRules::maximumDeploymentAtLevel(content, candidate) > currentBase)
        {
            return candidate + 1;
        }
    }
    return std::nullopt;
}

inline std::vector<int> buildChessPoolBrowseOrder(const ChessGameContent& content)
{
    std::vector<int> roleIds = content.poolRoleIds();
    std::ranges::stable_sort(roleIds, {}, [&](int id) { return content.role(id)->Cost; });
    return roleIds;
}

inline std::vector<int> chessBanManagementRoleIds(const ChessSessionState& state, const ChessGameContent& content)
{
    auto roles = state.seenRoleIds;
    roles.insert(state.bannedRoleIds.begin(), state.bannedRoleIds.end());
    // Expedition rewards can complete a role before it appears in the shop.
    for (const auto& [id, piece] : state.roster)
        if (piece.star >= 3 && std::ranges::contains(content.poolRoleIds(), piece.roleId))
            roles.insert(piece.roleId);
    std::vector<int> ids(roles.begin(), roles.end());
    std::ranges::stable_sort(ids, {}, [&](int id) { return content.effectiveTier(id, state.backboneConvertedRoleId); });
    return ids;
}

struct ChessEquipmentRow
{
    const EquipmentDef* definition;
    const ChessEquipmentInstance* instance{};
    int instanceId() const { return instance ? instance->instanceId : -1; }
};

// The catalogue includes unowned definitions. A slot picker lists only owned gear, bag first.
inline std::vector<ChessEquipmentRow> chessEquipmentRows(const ChessSessionState& state,
    const ChessGameContent& content, std::optional<int> slot = {})
{
    std::vector<ChessEquipmentRow> rows;
    for (const auto& definition : content.equipment())
    {
        if (slot && definition.equipType != *slot) continue;
        const auto start = rows.size();
        for (const auto& [id, instance] : state.equipmentInventory)
            if (instance.itemId == definition.itemId) rows.push_back({&definition, &instance});
        if (!slot && rows.size() == start) rows.push_back({&definition});
    }
    std::ranges::stable_sort(rows, {}, [slot](const ChessEquipmentRow& row) {
        const bool last = slot ? row.instance->assignedChessInstanceId >= 0 : !row.instance;
        return std::tuple{last, row.definition->tier, row.definition->itemId};
    });
    return rows;
}

inline std::string chessStars(int star)
{
    std::string result;
    for (int index = 0; index < star; ++index)
    {
        result += "★";
    }
    return result;
}

inline std::string chessVictoryComboBonusText(
    const ChessGameContent& content,
    const ChessSemanticEvent& goldEvent,
    int bonus)
{
    assert(goldEvent.type == ChessSemanticEventType::GoldAwarded);
    assert(bonus > 0);
    const ComboDef* source = nullptr;
    for (const auto& combo : content.combos())
    {
        if (goldEvent.stableId == std::format("combo:{}", combo.id))
        {
            source = &combo;
            break;
        }
    }
    return std::format("({}+${})", source ? source->name : "羈絆", bonus);
}

struct ChessExpeditionProgress
{
    int completed{};
    int total{};

    bool allComplete() const { return total > 0 && completed == total; }
};

inline ChessExpeditionProgress chessExpeditionProgress(const ChessSessionState& state, const ChessGameContent& content)
{
    const auto& challenges = content.balance().challenges;
    const auto completed = std::ranges::count_if(challenges, [&](const auto& challenge) {
        return state.completedChallengeNames.contains(challenge.name);
    });
    return {static_cast<int>(completed), static_cast<int>(challenges.size())};
}

}    // namespace KysChess

#endif // KYS_SRC_CHESS_MENU_FORMATTING_H
