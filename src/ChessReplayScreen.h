#pragma once

#include "ChessSessionCheckpoint.h"
#include "UiFlow.h"

namespace KysChess
{
// Favorites belong to the slot, not the decision journal. A bare checkpoint
// has no scene of its own, so keep the live game's favorites when available.
inline std::optional<std::set<int>> chessReplayFavorites(
    const std::optional<ChessSaveSceneState>& source, const ChessSaveSceneState* live)
{
    if (source) return source->favoriteRoleIds;
    return live ? live->favoriteRoleIds : std::nullopt;
}

// True only when a verified position was committed to the live game.
UiTask<bool> watchChessReplay(UiFlow& ui, ParsedChessSavePayload source, bool automaticSlot);
}
