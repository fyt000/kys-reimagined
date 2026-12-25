#ifndef KYS_SRC_BATTLE_STATS_VIEW_H
#define KYS_SRC_BATTLE_STATS_VIEW_H

#include "ChessBattleResultModel.h"
#include "ChessTips.h"
#include "UiScreen.h"

class BattleStatsView final : public UiScreen<>
{
public:
    BattleStatsView(BattlePostBattleSummary summary, const BattleReport& report,
        const KysChess::ChessGameContent& content, const KysChess::PreparedChessBattle& prepared,
        const std::array<std::optional<KysChess::ChessTalentId>, 2>& talents, std::string context,
        KysChess::ChessPostBattleTipContext tipContext = {});

private:
    void draw() override;
    void layout() override;

    void drawTeam(int side, UiRect frame);
    void drawTeamSummary(int side, UiRect frame);

    BattlePostBattleSummary summary_;
    const BattleReport& report_;
    const KysChess::ChessGameContent& content_;
    std::array<KysChess::ChessBattleResultTeam, 2> teams_;
    std::string context_;
    std::string tip_;
};

#endif // KYS_SRC_BATTLE_STATS_VIEW_H
