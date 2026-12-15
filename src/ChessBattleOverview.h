#ifndef KYS_SRC_CHESS_BATTLE_OVERVIEW_H
#define KYS_SRC_CHESS_BATTLE_OVERVIEW_H

#include "ScenePreloader.h"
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
    explicit BattleAssetPreparation(const ChessGameSession& session);
    void prepare(const ChessGameSession& session, const ChessPreparedBattleAnalysis& analysis);

    enum class Stage { Formation, Combat, Ready, Failed };
    Stage stage() const
    {
        if (!loads_.failedAsset().empty()) return Stage::Failed;
        if (loads_.complete()) return Stage::Ready;
        return loads_.reached(formation_) ? Stage::Combat : Stage::Formation;
    }

    const std::string& failedAsset() const { return loads_.failedAsset(); }
    const std::string& activeLabel() const { return loads_.currentLabel(); }
    double overviewFraction(bool allowSwap) const { return loads_.fraction(0, allowSwap ? formation_ : loads_.end()); }
    double combatFraction() const { return loads_.fraction(formation_, loads_.end()); }
    int battleMusicId() const { return battleMusicId_; }

    [[nodiscard]] UiTask<void> run(UiFlow& ui, const ChessGameSession& session, BattleSceneHades& battle);
    [[nodiscard]] UiTask<void> waitForOverview(bool allowSwap) { return loads_.waitFor(allowSwap ? formation_ : loads_.end()); }
    [[nodiscard]] UiTask<void> waitForFailure();
    [[nodiscard]] UiTask<void> finishCombatLoading(UiFlow& ui);

private:
    std::optional<ScenePreloader::AssetPrefetch> prefetch_;
    ScenePreloader::LoadQueue loads_;
    UiSignal failure_;
    ScenePreloader::LoadQueue::Milestone formation_{};
    int battleMusicId_ = -1;
};

}

#endif // KYS_SRC_CHESS_BATTLE_OVERVIEW_H
