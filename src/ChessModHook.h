#ifndef KYS_SRC_CHESS_MOD_HOOK_H
#define KYS_SRC_CHESS_MOD_HOOK_H

#include "UiFlow.h"

#include "ChessBalance.h"

#include <string>
#include <memory>

class Save;

namespace KysChess
{
inline constexpr int kIntroPortraitHeadId = 115;

class ChessGameSession;
class ChessGuiSessionAdapter;
struct ChessSessionCheckpoint;

class ChessMod
{
public:
    explicit ChessMod(ChessGameSession& session);
    ~ChessMod();

    [[nodiscard]] UiTask<bool> onSubSceneEntrance(UiFlow& ui, int submapId);
    [[nodiscard]] UiTask<void> showContextMenu(UiFlow& ui);

private:
    ChessGameSession& session_;
    std::unique_ptr<ChessGuiSessionAdapter> gui_;
};

class ChessModHook
{
public:
    static void startNewGame(Difficulty difficulty, ChessTalentId talent);
    static bool canSaveCheckpoint();
    static ChessSessionCheckpoint exportCheckpoint();
    static bool isCheckpointReadable(
        const ChessSessionCheckpoint& checkpoint,
        std::string& error);
    static bool importCheckpoint(const ChessSessionCheckpoint& checkpoint, ::Save& save, std::string& detail);
    static bool resumeVerifiedReplay(const ChessSessionCheckpoint& checkpoint, ::Save& save, std::string& detail);
private:
    static bool restoreCheckpoint(const ChessSessionCheckpoint& checkpoint, ::Save& save, std::string& detail);
};

}    // namespace KysChess

#endif // KYS_SRC_CHESS_MOD_HOOK_H
