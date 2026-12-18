#ifndef KYS_SRC_CHESS_EXPEDITION_SUMMARY_H
#define KYS_SRC_CHESS_EXPEDITION_SUMMARY_H

#include "UiFlow.h"

namespace KysChess
{
class ChessGameSession;
struct ChessRewardLineupContext;

// True opens the challenge list for a rematch. Back returns to preparation.
[[nodiscard]] UiTask<bool> showChessExpeditionSummary(UiFlow& ui, const ChessGameSession& session,
    const ChessRewardLineupContext& lineup, UiAction inspectLineup);
}

#endif // KYS_SRC_CHESS_EXPEDITION_SUMMARY_H
