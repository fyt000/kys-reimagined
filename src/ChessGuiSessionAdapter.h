#ifndef KYS_SRC_CHESS_GUI_SESSION_ADAPTER_H
#define KYS_SRC_CHESS_GUI_SESSION_ADAPTER_H

#include "UiFlow.h"

#include "ChessGameSession.h"
#include "ChessGuiBattleFlow.h"
#include "ChessPreparationScreen.h"
#include "ChessSelectionScreen.h"
#include "ScenePreloader.h"

namespace KysChess
{

class ChessPreparationScreen;

class ChessGuiSessionAdapter
{
    friend class ChessPreparationScreen;

  public:
    explicit ChessGuiSessionAdapter(ChessGameSession& session,
                                    std::array<std::optional<ChessTalentId>, 2> teamTalents = {})
        : session_(session), teamTalents_(teamTalents)
    {
    }

    ChessActionResult submitAction(const ChessAction& action)
    {
        return session_.beginAction(action);
    }

    [[nodiscard]] UiTask<void> runPreparedBattle(UiFlow& ui);
    [[nodiscard]] UiTask<void> showContextMenu(UiFlow& ui);

private:
    [[nodiscard]] UiTask<> enterBattle(UiFlow& ui);
    [[nodiscard]] UiTask<> showManagement(UiFlow& ui);
    [[nodiscard]] UiTask<> openExpeditionSummary(UiFlow& ui);
    [[nodiscard]] UiTask<> saveProgress(UiFlow& ui);
    [[nodiscard]] UiTask<bool> loadProgress(UiFlow& ui);
    ChessActionResult submitGuiAction(UiFlow& ui, const ChessAction& action);
    [[nodiscard]] UiTask<void> showBanManagement(UiFlow& ui);
    [[nodiscard]] UiTask<void> showEquipmentInventory(UiFlow& ui);
    [[nodiscard]] UiTask<void> chooseLegendary(UiFlow& ui);
    [[nodiscard]] UiTask<void> showOverviewMenu(UiFlow& ui);
    [[nodiscard]] UiTask<void> showOfflineBattle(UiFlow& ui);
    [[nodiscard]] UiTask<bool> runSystemMenu(UiFlow& ui);
    [[nodiscard]] UiTask<void> showEnemyReroll(UiFlow& ui);
    [[nodiscard]] UiTask<void> showGameGuide(UiFlow& ui);
    [[nodiscard]] UiTask<void> chooseChallenge(UiFlow& ui);
    [[nodiscard]] UiTask<bool> showExpeditionSummary(UiFlow& ui);
    [[nodiscard]] UiTask<void> chooseReward(UiFlow& ui);
    [[nodiscard]] UiTask<std::string> chooseProtagonistLesson(UiFlow& ui, int focusTeacherInstanceId);
    [[nodiscard]] UiTask<void> chooseMap(UiFlow& ui, const ChessLegalActionDescriptor& descriptor);
    [[nodiscard]] UiTask<void> drainRewards(UiFlow& ui, bool stopBeforeForcedBan = false);
    void syncManagementFighterPrefetch();
    void clearManagementFighterPrefetch();

    ChessGameSession& session_;
    std::array<std::optional<ChessTalentId>, 2> teamTalents_;
    std::unique_ptr<ChessPreparationScreen> preparation_;
    ChessSelectionPosition synergyPosition_;
    std::optional<ScenePreloader::AssetPrefetch> managementPrefetch_;
    CampaignEnemyPrefetch enemyPrefetch_;
    std::vector<int> managementPrefetchedFighterIds_;
    UiSignal encounterStarted_;
    bool legendaryShopVisited_{};
    bool battleEncounterActive_{};
    bool resumeReplay_{};
};

}    //namespace KysChess

#endif // KYS_SRC_CHESS_GUI_SESSION_ADAPTER_H
