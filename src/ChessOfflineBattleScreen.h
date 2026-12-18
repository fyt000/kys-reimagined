#ifndef KYS_SRC_CHESS_OFFLINE_BATTLE_SCREEN_H
#define KYS_SRC_CHESS_OFFLINE_BATTLE_SCREEN_H

#include "BattleSceneControls.h"
#include "ChessPreparedBattleAnalysis.h"
#include "ChessPvp.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "ScenePreloader.h"
#include "UiGeometry.h"
#include "UiScreen.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Button;
class UiFlow;
class UiRegion;

namespace KysChess
{
class ChessGameSession;

namespace ChessOfflineBattleLayout
{
inline constexpr int synergiesPerPage = 7;
inline constexpr int slotWidth = 180;
inline constexpr int slotHeight = 58;
inline constexpr int boardPadding = 8;

inline constexpr UiRect header{ 16, 16, 1248, 52 };
inline constexpr UiRect backButton{ 1080, 20, 168, 44 };
inline constexpr UiRect vsBadge{ 620, 292, 40, 44 };
inline constexpr UiRect seedBar{ 16, 584, 1248, 56 };
inline constexpr UiRect footer{ 16, 652, 1248, 60 };

inline constexpr UiRect teamPanel(int side)
{
    return { 16 + side * 644, 80, 604, 492 };
}

inline constexpr UiRect board(int side)
{
    const auto frame = teamPanel(side);
    return { frame.x + 12, frame.y + 70, 580, 326 };
}

inline constexpr UiRect neigongButton(int side)
{
    const auto frame = teamPanel(side);
    return { frame.x + frame.w - 14 - 118, frame.y + 8, 118, 34 };
}

inline constexpr UiRect emptyImportButton()
{
    const auto area = board(1);
    return { area.x + (area.w - 208) / 2, area.y + 216, 208, 44 };
}

inline constexpr UiRect localInspectButton()
{
    const auto frame = teamPanel(0);
    return { frame.x + frame.w - 14 - 116, frame.y + 452, 116, 30 };
}

inline constexpr UiRect synergyBadge(int side, int index)
{
    const auto frame = teamPanel(side);
    return { frame.x + 14 + index * 76, frame.y + 412, 72, 30 };
}

inline constexpr UiRect synergyPager(int side)
{
    const auto last = synergyBadge(side, synergiesPerPage - 1);
    return { last.x + last.w + 4, last.y, 30, 30 };
}

inline constexpr UiRect slotEquipment(UiRect slotFrame, int slot)
{
    return { slotFrame.x + slotFrame.w - 50 + slot * 24, slotFrame.y + 31, 20, 20 };
}

inline constexpr UiRect seedButton(int index)
{
    constexpr int width = 128;
    constexpr int gap = 10;
    constexpr int startX = seedBar.x + seedBar.w - 16 - (4 * width + 3 * gap);
    return { startX + index * (width + gap), seedBar.y + 9, width, 38 };
}

inline constexpr UiRect footerButton(int index)
{
    constexpr std::array widths{ 148, 156, 168 };
    constexpr int gap = 12;
    int x = footer.x + footer.w - 16;
    for (int i = static_cast<int>(widths.size()) - 1; i > index; --i)
    {
        x -= widths[i] + gap;
    }
    x -= widths[index];
    return { x, footer.y + 8, widths[index], 44 };
}

using SlotFrames = std::array<UiRect, kChessFormationSlotCount>;

SlotFrames formationFrames(const std::array<Point, kChessFormationSlotCount>& positions, int side);
int dropTargetSlot(const SlotFrames& frames, UiPoint point, int sourceSlot);

} // namespace ChessOfflineBattleLayout

struct ChessOfflineBattleCallbacks
{
    std::function<UiTask<>(int from, int to)> swap;
    std::function<UiTask<bool>()> exportSave;
    std::function<UiTask<std::optional<ChessPvpComposition>>()> importOpponent;
};

class ChessOfflineBattleScreen final : public UiScreen<bool>
{
public:
    ChessOfflineBattleScreen(const ChessGameSession& session, UiFlow& ui, ChessOfflineBattleCallbacks callbacks);

    const ChessPvpComposition& local() const { return local_; }
    const std::optional<ChessPvpComposition>& opponent() const { return opponent_; }
    std::uint32_t seed() const { return seed_; }

    void setLocal(ChessPvpComposition local, std::string status = {});
    void resetSelection();

private:
    class LocalSlotRegion;
    struct TeamState
    {
        std::vector<UiRegion*> synergyButtons;
        Button* synergyPager{};
        Button* neigongButton{};
        int firstSynergy{};
    };

    void layout() override;
    void draw() override;
    void drawTopmostOverlay() override;

    void buildControls();
    void rebuildPreview();
    void refreshPrefetch();
    void refreshTeamControls();
    void setOpponent(ChessPvpComposition opponent);
    void setStatus(std::string message, bool negativeTone = false);
    UiTask<> setSeed(std::string value, const char* message);

    const ChessPvpComposition* teamComposition(int side) const;
    std::span<const ChessComboMetadata> synergiesFor(int side) const;
    const ChessPvpPiece* pieceInSlot(const ChessPvpComposition& team, int slot) const;
    const ChessPreparedBattleUnitAnalysis* analyzedUnit(int side, int chessInstanceId) const;
    ChessComboBrowseData comboSource(int side) const;

    void drawHeader() const;
    void drawTeamPanel(int side) const;
    void drawSlotCard(int side, int slot, const ChessPvpComposition& team, UiRect frame,
        const ChessUiStyle::ControlState& state, bool dragSource, bool dragTarget, bool swapCandidate) const;
    void drawEmptyOpponent() const;
    void drawSeedBar() const;
    void drawFooter() const;

    PointerResult handleLocalSlotPointer(const PointerEvent& event, int slot);
    UiTask<> inspectPiece(int side, int slot, std::optional<int> equipmentSlot = std::nullopt);
    UiTask<> showNeigong(int side);

    const ChessGameSession& session_;
    UiFlow& ui_;
    ChessOfflineBattleCallbacks callbacks_;

    ChessPvpComposition local_;
    std::optional<ChessPvpComposition> opponent_;
    std::optional<ChessPreparedBattleAnalysis> analysis_;
    std::vector<ChessComboMetadata> localSynergies_;
    std::optional<ScenePreloader::AssetPrefetch> prefetch_;

    std::uint32_t seed_{};
    std::string status_;
    std::string previewError_;
    bool statusNegative_{};
    bool dragCancelled_{};
    int selected_ = -1;
    std::optional<FormationGesture> drag_;

    const ChessOfflineBattleLayout::SlotFrames home_;
    const ChessOfflineBattleLayout::SlotFrames away_;

    std::array<UiRegion*, kChessFormationSlotCount> localSlots_{};
    std::array<UiRegion*, kChessFormationSlotCount> opponentSlots_{};
    std::array<std::array<UiRegion*, 2>, kChessFormationSlotCount> opponentEquipment_{};
    std::array<TeamState, 2> teams_;

    Button* emptyImport_{};
    Button* localInspect_{};
    Button* importButton_{};
    Button* startButton_{};
    Button* backButton_{};
};

} // namespace KysChess

#endif // KYS_SRC_CHESS_OFFLINE_BATTLE_SCREEN_H
