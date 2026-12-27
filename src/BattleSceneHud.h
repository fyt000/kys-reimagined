#ifndef KYS_SRC_BATTLE_SCENE_HUD_H
#define KYS_SRC_BATTLE_SCENE_HUD_H

#include "Engine.h"
#include "UiTypes.h"

#include <memory_resource>
#include <span>
#include <vector>

namespace KysChess::Battle
{
class BattleRuntimeSession;
}

struct BattleSceneHudControlState
{
    bool isFormationPreview = false;
    int playbackSpeed = 0;
    bool paperView = false;
    bool canPaperView = false;
    bool cameraAutoCenter = false;
    bool followingUnit{};
    bool paused = false;
    bool canPause = false;
    bool battleEnded = false;
    bool replay{};
};

class BattleSceneUnitStore;
struct BattleScenePieceHitTarget;
namespace BattleSceneRenderMath { struct RoleBarAnchor; }

namespace BattleSceneHud
{
void collectRoleStatusBars(
    std::span<BattleSceneRenderMath::RoleBarAnchor> anchors,
    const BattleSceneUnitStore& units,
    const KysChess::Battle::BattleRuntimeSession* session,
    int inspectedUnitId, Rect sceneSource, UiSize canvas,
    std::vector<BattleScenePieceHitTarget>& hits,
    std::vector<Engine::SquareTextureDraw>& draws, std::pmr::memory_resource* frameMemory);

void drawBattleClockPanel(int battleFrame, double presentedFps);
void drawBattleControls(const BattleSceneHudControlState& state);
}

#endif // KYS_SRC_BATTLE_SCENE_HUD_H
