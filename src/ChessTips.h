#ifndef KYS_SRC_CHESS_TIPS_H
#define KYS_SRC_CHESS_TIPS_H

#include "BattlePostBattleSummary.h"
#include "ChessGameContent.h"
#include "ChessSessionTypes.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace KysChess
{

struct ChessTip
{
    std::string id;
    std::string title;
    std::string text;
};

struct ChessPostBattleTipContext
{
    int playerLevel{};
    bool campaignComplete{};
    int enemyRerollsThisFight{};

    static ChessPostBattleTipContext fromState(const ChessSessionState& state)
    {
        return {state.level, state.campaignComplete, state.enemyRerollsThisFight};
    }
};

// Context-ordered gameplay tips for the preparation screen, derived strictly from live rules and state.
std::vector<ChessTip> buildChessPreparationTips(
    const ChessSessionState& state,
    const ChessGameContent& content);

// Concise single-line tip tailored to the outcome, battle kind, and current progression state.
std::string buildChessPostBattleTip(
    const BattlePostBattleSummary& summary,
    const ChessGameContent& content,
    const PreparedChessBattle& prepared,
    const ChessPostBattleTipContext& context,
    std::size_t variantSeed);

// Rule-agnostic tips suitable for loading prompts before a session's balance config is active.
std::span<const std::string_view> chessLoadingTips();

} // namespace KysChess

#endif // KYS_SRC_CHESS_TIPS_H
