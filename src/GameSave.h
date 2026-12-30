#ifndef KYS_SRC_GAME_SAVE_H
#define KYS_SRC_GAME_SAVE_H

#include "UiTask.h"

#include <cstdint>
#include <string>

class UiFlow;
namespace ScenePreloader { class LoadQueue; }
namespace KysChess
{
enum class Difficulty : std::uint8_t;
struct ChessContentRoots;
struct ChessSaveSlotData;
}

inline std::string contentLoadError(const std::string& title, const std::string& detail)
{
    return detail.empty() ? title : title + "\n\n" + detail;
}

void enqueueGameRules(ScenePreloader::LoadQueue& loads, const KysChess::ChessContentRoots& roots,
    KysChess::Difficulty difficulty, std::string& detail);

[[nodiscard]] UiTask<bool> loadGame(UiFlow& ui, int slot, bool includeRecovery = false);
KysChess::ChessSaveSlotData captureGame(UiFlow& ui);
bool saveGame(UiFlow& ui, int slot);

#endif // KYS_SRC_GAME_SAVE_H
