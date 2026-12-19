#ifndef KYS_SRC_CHESS_CHARACTER_UI_H
#define KYS_SRC_CHESS_CHARACTER_UI_H

#include "ChessCharacterPresentation.h"
#include "ChessGlossaryUi.h"
#include "ChessUiStyle.h"
#include "UiControls.h"
#include "UiPages.h"

namespace KysChess
{
inline void drawChessCharacterSynergyIcon(const ChessCharacterEntry& entry, UiRect frame)
{
    using namespace ChessUiStyle;
    const int iconSize = std::min(28, frame.h - 8);
    asset(entry.imageGroup, entry.imageId,
        { frame.x + 2, frame.y + (frame.h - iconSize) / 2, iconSize, iconSize }, false, entry.active ? gold : muted);
    label(entry.value, 16, frame.x + 34, frame.y + (frame.h - 16) / 2,
        entry.active ? positive : muted, frame.w - 34);
}

// Each host inserts these buttons in its own focus order.
struct ChessPanelButtonOptions
{
    bool primary{};
    std::optional<ChessUiStyle::Icon> icon;
    bool selected{}, action{};
    std::string tooltip;
    std::optional<int> equipmentSlot;
    bool enabled = true;
};

using ChessPanelPlacement = std::function<ChessPanelControl&(
    std::string, UiRect, std::optional<std::string>, UiAction, ChessPanelButtonOptions)>;
using ChessPanelRefresh = std::function<void(std::string)>;

std::string chessPageKey(const std::string& key, int step);
void drawChessPager(UiRect frame, UiPages& pages, const std::string& key, const ChessPanelPlacement& place,
    const ChessPanelRefresh& refresh, const std::string& caption = {});
void bindChessTerms(std::span<const ChessTermMark> marks, const std::string& key, const ChessPanelPlacement& place);

class ChessPanelControls : public UiKeyedControls<ChessPanelControl>
{
public:
    using UiKeyedControls::UiKeyedControls;
    ChessPanelControl& button(std::string key, UiRect frame, std::optional<std::string> label,
        UiAction activate, ChessPanelButtonOptions options = {});
    ChessPanelPlacement panelButtons() { return std::bind_front(&ChessPanelControls::button, this); }
};

struct ChessInspectorActions
{
    ChessPanelPlacement place;
    std::function<UiAction(int)> combo;
    std::function<void(int)> equip;
    std::function<UiAction(int)> unequip;
    ChessPanelRefresh refresh;
    std::function<void()> favoriteChanged;
};

class ChessCharacterInspector
{
public:
    bool expanded() const { return section_ != Summary; }
    void reset(bool expanded = false) { show(expanded ? Stats : Summary); }
    void showEquipment(int slot) { show(Equipment, slot); }
    std::string pageButton(int step) const { return chessPageKey(key_ + ":page", step); }
    bool navigate(UiNavigation navigation);
    bool wheel(const PointerEvent& event);
    void layout(const ChessCharacterPresentation& character, UiRect frame, const std::string& key,
        const ChessInspectorActions& actions,
        std::optional<UiRect> navigationFrame = std::nullopt);

private:
    enum Section { Summary = -1, Stats, Abilities, Equipment, Synergies };
    struct Layout;
    void show(Section section, int entry = 0);
    Section section_ = Summary;
    int entry_{};
    UiPages pages_;
    UiRect frame_{};
    std::string key_;
};

UiTask<> showChessCharacterDialog(UiFlow ui, ChessCharacterPresentation character,
    ChessComboBrowseData source, std::optional<int> equipmentSlot = std::nullopt);

} // namespace KysChess

#endif // KYS_SRC_CHESS_CHARACTER_UI_H
