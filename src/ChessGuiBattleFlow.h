#ifndef KYS_SRC_CHESS_GUI_BATTLE_FLOW_H
#define KYS_SRC_CHESS_GUI_BATTLE_FLOW_H

#include "BattleSceneRenderMath.h"
#include "ChessGameContent.h"
#include "ChessSessionTypes.h"
#include "Point.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace KysChess
{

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

inline std::vector<int> battleFightIdleFrameIndices(
    const std::array<int, BattleSceneRenderMath::FightStyleCount>& fightFrames)
{
    std::vector<int> indices;
    indices.reserve(4);
    for (int facing = 0; facing < 4; ++facing)
    {
        const int pic = BattleSceneRenderMath::calRenderUnitPic(
            fightFrames,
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

inline bool chessBattleOverviewReadyToProceed(
    bool positionSwapEnabled,
    bool formationReady,
    bool combatReady)
{
    return positionSwapEnabled ? formationReady : (formationReady && combatReady);
}

inline double chessBattleOverviewDisplayFraction(
    bool positionSwapEnabled,
    double formationFraction,
    bool formationReady,
    double combatFraction,
    bool combatReady)
{
    const double clampedFormation = std::clamp(formationFraction, 0.0, 1.0);
    if (positionSwapEnabled)
    {
        return formationReady ? 1.0 : std::min(0.99, clampedFormation);
    }
    if (formationReady && combatReady)
    {
        return 1.0;
    }
    constexpr double FormationWeight = 0.35;
    const double clampedCombat = std::clamp(combatFraction, 0.0, 1.0);
    return std::min(0.99, FormationWeight * clampedFormation + (1.0 - FormationWeight) * clampedCombat);
}

inline constexpr std::size_t kMaxManagementPrefetchFighters = 8;

inline std::vector<int> chessBattleManagementPrefetchHeadIds(
    const ChessSessionState& state,
    const ChessGameContent& content,
    std::size_t maxCount = kMaxManagementPrefetchFighters)
{
    std::vector<int> headIds;
    if (state.phase != ChessSessionPhase::Management || maxCount == 0)
    {
        return headIds;
    }
    headIds.reserve(std::min(maxCount, state.roster.size()));
    const auto addPiece = [&](const ChessSessionPiece& piece)
    {
        if (!piece.deployed || headIds.size() >= maxCount) return;
        const auto* role = content.role(piece.roleId);
        if (!role || role->HeadID < 0) return;
        if (!std::ranges::contains(headIds, role->HeadID))
        {
            headIds.push_back(role->HeadID);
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
    return headIds;
}

}

#endif // KYS_SRC_CHESS_GUI_BATTLE_FLOW_H
