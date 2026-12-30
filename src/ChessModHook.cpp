#include "UiFlow.h"
#include "ChessModHook.h"
#include "ChessApplicationSessionHost.h"
#include "ChessGuiSavePolicy.h"
#include "ChessGuiSessionAdapter.h"
#include "ChessPresentationHelpers.h"
#include "ChessSubSceneCatalog.h"
#include "GameUtil.h"
#include "Talk.h"
#include "Save.h"
#include "ChessSessionCheckpoint.h"
#include <algorithm>
#include <chrono>
#include <exception>
#include <format>

namespace KysChess
{

static bool needIntro_ = false;

static std::string phaseDescription(ChessSessionPhase phase)
{
    switch (phase)
    {
    case ChessSessionPhase::Management: return "整備";
    case ChessSessionPhase::BattlePreparation: return "戰鬥準備";
    case ChessSessionPhase::BattleResolution: return "戰鬥結算";
    case ChessSessionPhase::RewardChoice: return "獎勵選擇";
    case ChessSessionPhase::Complete: return "已完成";
    }
    std::unreachable();
}

static bool isGuiSaveCheckpointReadable(
    const ChessSessionCheckpoint& checkpoint,
    std::string& error)
{
    error.clear();
    if (!chessCheckpointVersionCompatible(checkpoint, GameUtil::VERSION()))
    {
        error = std::format(
            "遊戲版本不相容：存檔 {}，目前 {}",
            checkpoint.gameVersion(),
            GameUtil::VERSION());
        return false;
    }
    if (!isChessGuiStateContinuable(checkpoint.state))
    {
        error = std::format(
            "{}階段不能作為圖形介面續玩存檔",
            phaseDescription(checkpoint.state.phase));
        return false;
    }
    return true;
}

std::uint64_t nextGuiSaveRevision()
{
    static std::uint64_t previous{};
    const auto now = static_cast<std::uint64_t>(
        std::chrono::system_clock::now().time_since_epoch().count());
    previous = std::max(previous + 1, now);
    return previous;
}

ChessMod::ChessMod(ChessGameSession& session)
    : session_(session), gui_(std::make_unique<ChessGuiSessionAdapter>(session))
{
}

ChessMod::~ChessMod() = default;

void ChessModHook::startNewGame(Difficulty difficulty, ChessTalentId talent)
{
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysSaves.forget(); });
#endif
    resetApplicationChessSession(difficulty, talent);
    needIntro_ = true;
}

UiTask<bool> ChessMod::onSubSceneEntrance(UiFlow& ui, int submap_id)
{
    if (submap_id == initialChessHubState().inSubMap && needIntro_)
    {
        needIntro_ = false;
        Talk talk(
            "少俠，你來了。此處乃擂鼓山，天下英雄匯聚之地。"
            "老夫蘇星河，奉師命在此守護珍瓏棋局。"
            "這珍瓏棋局，非尋常棋局。棋盤之上，江湖群俠化為棋子，各展所長，自行廝殺。"
            "弈者不執棋，而在於選將、佈陣、運籌帷幄。"
            "你若有意一試，便來與老夫說話罷。",
            kIntroPortraitHeadId);
        co_await ui.run(talk);

        // Difficulty was already chosen at the title screen; show explanation if non-Easy.
        auto difficulty = session_.content().difficulty();
        if (difficulty != Difficulty::Easy)
        {
            const auto& cfg = session_.content().balance();
            Talk advancedModeTalk(
                std::format("此局乃{}棋式，江湖譜牒更廣，棋池尤深。"
                            "為免少俠在茫茫人海中錯失機緣，老夫命商肆多開一席，每回合可見{}路人選。"
                            "但旁門雜流既多，若不先行剪除，便難聚攏心中武學。"
                            "故自開局起，你可先封禁{}名棋子；往後每升一重境界，便再添{}道禁令。"
                            "境界愈高，可斷去的岔路愈多，方能在大江湖中收束成局。此局共{}關，且看少俠能走到哪一步。",
                            chessDifficultyDisplayName(difficulty), cfg.shopSlotCount, cfg.banBaseCount,
                            cfg.banCountPerLevel, cfg.totalFights),
                kIntroPortraitHeadId);
            co_await ui.run(advancedModeTalk);
        }
        co_return true;
    }
    co_return false;
}

UiTask<void> ChessMod::showContextMenu(UiFlow& ui)
{
    co_await gui_->showContextMenu(ui);
}

bool ChessModHook::canSaveCheckpoint()
{
    return canPersistChessGuiState(applicationChessSession());
}

ChessSessionCheckpoint ChessModHook::exportCheckpoint()
{
    return ChessSessionCheckpoint::capture(
        applicationChessSession(),
        nextGuiSaveRevision(),
        "圖形介面存檔");
}

bool ChessModHook::isCheckpointReadable(
    const ChessSessionCheckpoint& checkpoint,
    std::string& error)
{
    return isGuiSaveCheckpointReadable(checkpoint, error);
}

bool ChessModHook::importCheckpoint(
    const ChessSessionCheckpoint& checkpoint,
    ::Save& save, std::string& detail)
{
    std::string validationError;
    if (!isGuiSaveCheckpointReadable(checkpoint, validationError))
    {
        LOG("[存檔讀取] 驗證自走棋檢查點失敗：{}\n", validationError);
        return false;
    }

    return restoreCheckpoint(checkpoint, save, detail);
}

bool ChessModHook::resumeVerifiedReplay(const ChessSessionCheckpoint& checkpoint, ::Save& save, std::string& detail)
{
    assert(checkpoint.state.phase != ChessSessionPhase::BattleResolution && checkpoint.state.phase != ChessSessionPhase::Complete);
    return restoreCheckpoint(checkpoint, save, detail);
}

bool ChessModHook::restoreCheckpoint(const ChessSessionCheckpoint& checkpoint, ::Save& save, std::string& detail)
{
    ChessCheckpointError error;
    std::unique_ptr<ChessGameSession> replacement;
    try
    {
        auto& host = ChessApplicationSessionHost::instance();
        error = host.prepareRestore(checkpoint, replacement);
        if (error != ChessCheckpointError::None)
        {
            LOG(
                "[存檔讀取] 準備還原工作階段失敗：{}\n",
                chessCheckpointErrorDescription(error));
            return false;
        }
        if (!save.prepareChessMode(detail)) return false;
        host.commitRestore(std::move(replacement));
        needIntro_ = false;
    }
    catch (const std::exception& exception)
    {
        detail = exception.what();
        LOG("讀取自走棋存檔失敗：{}\n", exception.what());
        return false;
    }
    return true;
}

}    // namespace KysChess
