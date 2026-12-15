#ifndef KYS_SRC_CHESS_BATTLE_OVERVIEW_H
#define KYS_SRC_CHESS_BATTLE_OVERVIEW_H

#include "ScenePreloader.h"
#include "UiFlow.h"
#include <optional>
#include <string>

namespace KysChess
{
class ChessGameSession;
struct ChessPreparedBattleAnalysis;

class BattleAssetPreparation
{
public:
    explicit BattleAssetPreparation(const ChessGameSession& session);
    void prepare(const ChessGameSession& session, const ChessPreparedBattleAnalysis& analysis);

    bool formationReady() const { return prepared_ && formationLoads_.complete(); }
    bool combatReady() const { return prepared_ && formationLoads_.complete() && combatLoads_.complete(); }
    bool readyForOverviewProceed(bool positionSwapEnabled) const;

    bool formationFailed() const { return !formationLoads_.failedAsset().empty(); }
    bool combatFailed() const { return !combatLoads_.failedAsset().empty(); }
    bool hasFailure() const { return formationFailed() || combatFailed(); }
    const std::string& failedAsset() const;
    const std::string& activeLabel() const;
    double overviewFraction(bool positionSwapEnabled) const;
    double combatFraction() const { return combatLoads_.fraction(); }
    int battleMusicId() const { return battleMusicId_; }

    void requestRetry() { retryRequested_ = true; }
    void pumpFrame();
    [[nodiscard]] UiTask<void> pumpDuringFormation(UiFlow& ui);
    [[nodiscard]] UiTask<void> finishCombatLoading(UiFlow& ui);

private:
    ScenePreloader::LoadQueue& activeQueue();
    const ScenePreloader::LoadQueue& activeQueue() const;

    std::optional<ScenePreloader::AssetPrefetch> prefetch_;
    ScenePreloader::LoadQueue formationLoads_;
    ScenePreloader::LoadQueue combatLoads_;
    bool prepared_{};
    bool retryRequested_{};
    int battleMusicId_ = -1;
};

[[nodiscard]] UiTask<void> showChessBattleOverview(
    UiFlow& ui, const ChessGameSession& session, BattleAssetPreparation& preparation);
}

#endif // KYS_SRC_CHESS_BATTLE_OVERVIEW_H
