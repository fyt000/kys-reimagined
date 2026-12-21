#ifndef KYS_SRC_GAME_SAVE_H
#define KYS_SRC_GAME_SAVE_H

#include "UiTask.h"

#include <cstdint>

class UiFlow;
namespace ScenePreloader { class LoadQueue; }
namespace KysChess
{
enum class Difficulty : std::uint8_t;
struct ChessContentRoots;
struct ChessSaveSlotData;
}

void enqueueGameRules(ScenePreloader::LoadQueue& loads, const KysChess::ChessContentRoots& roots,
    KysChess::Difficulty difficulty);

[[nodiscard]] UiTask<bool> loadGame(UiFlow& ui, int slot, bool includeRecovery = false);
KysChess::ChessSaveSlotData captureGame(UiFlow& ui);
bool saveGame(UiFlow& ui, int slot);

#endif // KYS_SRC_GAME_SAVE_H
