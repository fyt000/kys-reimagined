#ifndef KYS_SRC_CHESS_BATTLE_OVERVIEW_H
#define KYS_SRC_CHESS_BATTLE_OVERVIEW_H

#include "ScenePreloader.h"
#include "ChessGuiBattleFlow.h"
#include "UiFlow.h"
#include <optional>
#include <string>

class BattleSceneHades;

namespace KysChess
{
class ChessGameSession;
struct ChessPreparedBattleAnalysis;

class BattleAssetPreparation
{
public:
    explicit BattleAssetPreparation(const ChessGameSession& session, bool autoStart = false);
    const std::string& activeLabel() const { return loads_.currentLabel(); }
    bool loading() const { return loads_.running(); }
    double fraction() const { return loads_.fraction(); }
    bool ready(BattleOverviewAction choice) const { return loads_.reached(goal(choice)); }
    UiTask<void> waitFor(BattleOverviewAction choice) { return loads_.waitFor(goal(choice)); }
    int battleMusicId() const { return battleMusicId_; }

    [[nodiscard]] static UiTask<void> warmSharedAssets(UiFlow& ui);
    [[nodiscard]] UiTask<void> duringMapSelection(UiFlow& ui, UiTask<void> choose);
    [[nodiscard]] UiTask<void> run(UiFlow& ui, const ChessGameSession& session, BattleSceneHades& battle);

private:
    void prepare(const ChessGameSession& session, const ChessPreparedBattleAnalysis& analysis, BattleSceneHades& battle);
    ScenePreloader::LoadQueue::Milestone goal(BattleOverviewAction choice) const
    {
        return battleOverviewGoal(choice, formation_, loads_.end());
    }

    std::optional<ScenePreloader::AssetPrefetch> prefetch_;
    std::set<std::string> fighters_;
    ScenePreloader::LoadQueue loads_;
    ScenePreloader::LoadQueue::Milestone formation_{};
    int battleMusicId_ = -1;
    bool autoStart_;
};

}

#endif // KYS_SRC_CHESS_BATTLE_OVERVIEW_H
