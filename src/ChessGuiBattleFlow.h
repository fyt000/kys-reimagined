#ifndef KYS_SRC_CHESS_GUI_BATTLE_FLOW_H
#define KYS_SRC_CHESS_GUI_BATTLE_FLOW_H

#include "BattleSceneRenderMath.h"
#include "ChessBattlePlanner.h"
#include "ChessRoleDefinition.h"
#include "ChessGameContent.h"
#include "ChessSessionTypes.h"
#include "Point.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <utility>
#include <vector>

namespace KysChess
{

enum class BattleOverviewAction { Start, Map };

inline std::string chessBattleReportContext(const PreparedChessBattle& battle, int fight)
{
    if (battle.layout == PreparedChessBattleLayout::PvpArena) return "演武";
    if (battle.kind == PreparedChessBattleKind::Challenge) return std::format("挑戰 · {}", battle.stableBattleId);
    if (battle.kind == PreparedChessBattleKind::Standalone) return "獨立戰鬥";
    return std::format("第 {} 關", fight + 1);
}

// Each row stays at its deployment slot, even when the map editor changes its occupant.
template <typename Unit>
void applyBattleOverviewSwaps(std::vector<const Unit*>& rows,
    const std::vector<std::pair<int, int>>& swaps, std::size_t& applied)
{
    while (applied < swaps.size())
    {
        const auto [first, second] = swaps[applied++];
        std::iter_swap(std::ranges::find(rows, first, &Unit::unitId),
            std::ranges::find(rows, second, &Unit::unitId));
    }
}

inline constexpr std::size_t battleOverviewGoal(BattleOverviewAction action,
    std::size_t formation, std::size_t combat)
{
    return action == BattleOverviewAction::Start ? combat : formation;
}

struct ChessGuiInitialBattleCameraCenter
{
    Point grid;
    Pointf world;
};

template <typename Units, typename GridToWorld>
ChessGuiInitialBattleCameraCenter chessGuiInitialBattleCameraCenter(
    const Units& units,
    GridToWorld&& gridToWorld)
{
    Point total;
    int allyCount{};
    for (const auto& unit : units)
    {
        if (unit.team == 0)
        {
            total += unit.grid;
            ++allyCount;
        }
    }
    assert(allyCount > 0);
    const Point grid{total.x / allyCount, total.y / allyCount};
    return {
        grid,
        std::forward<GridToWorld>(gridToWorld)(grid.x, grid.y),
    };
}

inline bool captureChessGuiBattleCompletion(
    std::optional<ChessActionResult>& destination,
    std::optional<ChessActionResult>& source,
    Battle::BattleOutcome outcome,
    int& presentationResult)
{
    if (!source)
    {
        return false;
    }

    assert(!destination);
    assert(outcome != Battle::BattleOutcome::InProgress);
    const int canonicalResult = outcome == Battle::BattleOutcome::PlayerVictory ? 0 : 1;
    assert(presentationResult == -1 || presentationResult == canonicalResult);

    destination.emplace(std::move(*source));
    source.reset();
    presentationResult = canonicalResult;
    return true;
}

inline bool chessGuiBattleReadyForPostBattle(
    bool completedSceneRun,
    const std::optional<ChessActionResult>& completedAction)
{
    if (!completedSceneRun)
    {
        return false;
    }
    assert(completedAction);
    return completedAction.has_value();
}

inline std::vector<int> battleFightIdleFrameIndices(const BattleFightLayout& layout)
{
    std::vector<int> indices;
    indices.reserve(4);
    for (int facing = 0; facing < 4; ++facing)
    {
        const int pic = BattleSceneRenderMath::calRenderUnitPic(
            layout,
            BattleSceneRenderMath::realTowardsFromFaceTowards(facing),
            -1,
            0);
        if (pic >= 0 && !std::ranges::contains(indices, pic))
        {
            indices.push_back(pic);
        }
    }
    return indices;
}

inline constexpr std::size_t kMaxManagementPrefetchFighters = 8;

// The session's content is immutable. Shop actions and formation edits normally
// leave the next enemy lineup unchanged, so avoid repeating the synergy search.
class CampaignEnemyPrefetch
{
public:
    void appendFighters(std::vector<int>& fighters, const ChessSessionState& state,
        const ChessGameContent& content, const ChessRunRandom& random)
    {
        if (state.phase != ChessSessionPhase::Management || state.campaignComplete) return;
        const auto deployed = content.balance().enemyTable.empty()
            ? std::ranges::count_if(state.roster, [](const auto& entry) { return entry.second.deployed; }) : 0;
        const Key key{state.fight, deployed, random.streamState(ChessRngStream::EnemyLineup)};
        if (key_ != key)
        {
            roles_ = ChessBattlePlanner::previewCampaignEnemyRoles(state, content, random);
            key_ = key;
        }
        for (const int id : roles_)
        {
            const int fighter = content.role(id)->FighterID;
            if (fighter >= 0 && !std::ranges::contains(fighters, fighter)) fighters.push_back(fighter);
        }
    }

private:
    struct Key
    {
        int fight;
        std::ptrdiff_t deployed;
        ChessRngStreamState lineup;
        bool operator==(const Key&) const = default;
    };
    std::optional<Key> key_;
    std::vector<int> roles_;
};

inline std::vector<int> chessBattleManagementPrefetchFighterIds(
    const ChessSessionState& state,
    const ChessGameContent& content,
    std::size_t maxCount = kMaxManagementPrefetchFighters)
{
    std::vector<int> fighterIds;
    if (state.phase != ChessSessionPhase::Management || maxCount == 0)
    {
        return fighterIds;
    }
    fighterIds.reserve(std::min(maxCount, state.roster.size()));
    const auto addPiece = [&](const ChessSessionPiece& piece)
    {
        if (!piece.deployed || fighterIds.size() >= maxCount) return;
        const auto* role = content.role(piece.roleId);
        if (!role || role->FighterID < 0) return;
        if (!std::ranges::contains(fighterIds, role->FighterID))
        {
            fighterIds.push_back(role->FighterID);
        }
    };
    for (const int instanceId : state.formationSlots)
    {
        if (instanceId < 0) continue;
        if (const auto found = state.roster.find(instanceId); found != state.roster.end())
        {
            addPiece(found->second);
        }
    }
    for (const auto& [instanceId, piece] : state.roster)
    {
        addPiece(piece);
    }
    return fighterIds;
}

}

#endif // KYS_SRC_CHESS_GUI_BATTLE_FLOW_H
