#ifndef KYS_SRC_CHESS_BATTLE_PLANNER_H
#define KYS_SRC_CHESS_BATTLE_PLANNER_H

#include "ChessSessionTypes.h"
#include "PreparedChessBattle.h"

namespace KysChess
{

class ChessGameContent;

class ChessBattlePlanner
{
public:
    static bool chosenMapFits(const PreparedChessBattle& battle, const ChessGameContent& content);
    static bool preparedRosterIsReady(const ChessSessionState& state, const ChessGameContent& content);
    static PreparedChessBattle prepareRosterPreview(
        const ChessSessionState& state, const ChessGameContent& content);
    static std::vector<int> previewCampaignEnemyRoles(
        const ChessSessionState& state, const ChessGameContent& content, ChessRunRandom random);
    static void applyPlayerTalents(PreparedChessBattle& battle,
        const ChessSessionState& state, const ChessGameContent& content);
    static PreparedChessBattle prepareCampaign(
        const ChessSessionState& state,
        const ChessGameContent& content,
        ChessRunRandom& random);
    static PreparedChessBattle prepareChallenge(
        const ChessSessionState& state,
        const ChessGameContent& content,
        ChessRunRandom& random,
        const BalanceConfig::ChallengeDef& challenge);
};

}    //namespace KysChess

#endif // KYS_SRC_CHESS_BATTLE_PLANNER_H
