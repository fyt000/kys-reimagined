#ifndef KYS_SRC_CHESS_SELECTION_SCREEN_H
#define KYS_SRC_CHESS_SELECTION_SCREEN_H

#include "UIRenderer.h"
#include "UiControls.h"
#include "UiScreen.h"

#include "ChessCharacterPresentation.h"
#include "ChessRewardLineupModel.h"
#include "ChessSelectionLayout.h"
#include "ChessUiStyle.h"
#include "UiGestures.h"
#include "UiChoiceList.h"
#include "ChessGlossaryUi.h"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace KysChess
{

struct ChessSelectionImage
{
    std::string group;
    int id = -1;
};

inline ChessSelectionImage chessSelectionIcon(ChessUiStyle::Icon icon)
{
    return { "chess-preparation", ChessUiStyle::iconId(icon) };
}

struct ChessOverviewCells
{
    ChessSelectionImage image;
    std::string value;
    Color valueColor = ChessUiStyle::muted;
    int comboId = -1;
};

struct ChessOverviewRow
{
    std::string text;
    Color color = ChessUiStyle::ink;
    bool heading{ };
    std::function<ChessCharacterPresentation()> inspect;
    std::function<std::vector<ChessCharacterEntry>()> synergies;
    PanelTextSourceRow detail;
    std::optional<ChessOverviewCells> cells;
};

struct ChessOverviewColumn
{
    int width{ };
    std::vector<ChessOverviewRow> rows;
};

class ChessGameContent;
struct ChessSessionState;

struct ChessSelectionItem
{
    std::string title;
    std::string subtitle;
    std::string badge;
    ChessSelectionImage image;
    Color accent = ChessUiStyle::gold;
    std::string category;
    std::vector<std::pair<std::string, std::string>> facts;
    std::string summary;
    std::string relatedTitle;
    std::vector<ChessSelectionImage> related;
    std::optional<ChessCharacterPresentation> character;
    std::optional<ChessTalentPresentation> talent;
    std::vector<ChessOverviewColumn> overview;
    std::function<ChessComboBrowseData()> comboSource;
    std::vector<PanelTextSourceRow> effectRows;
    bool expandEffectRows{};
    int comboId = -1;
    bool actionEnabled = true;
    std::string actionLabel;
    std::string key;
    bool allowFavorite{};
    std::optional<ChessUiStyle::Icon> badgeIcon;
};

ChessSelectionItem chessNeigongCard(const NeigongDef& neigong, bool obtained);

struct ChessSelectionControlKey
{
    enum Kind
    {
        Item, Tab, Category, Back, ExpandDetails, CollapseDetails,
        Confirm, CloseInspector, Inspector, InspectRow, Synergy, GlossaryTerm,
        LineupUnit, LineupSynergy, LineupDrawer, HeaderTab
    };

    Kind kind{ };
    std::string name;
    std::array<int, 7> detail{ };

    bool operator==(const ChessSelectionControlKey&) const = default;
};

struct ChessSelectionFocus
{
    std::optional<ChessSelectionControlKey> control;
    bool details{ };
    bool cards{};
};

struct ChessSelectionPosition
{
    std::string category;
    std::string selected;
    float detailScroll{ };
    ChessSelectionFocus focus;
    float cardScroll{};
};

struct ChessSelectionButtonOptions
{
    bool primary{ };
    std::optional<ChessUiStyle::Icon> icon;
    bool selected{ };
    bool action{ };
    bool enabled = true;
};

struct ChessSelectionLineupPanel
{
    ChessRewardLineupContext context;
    int defaultDrawerTab{};
    std::function<ChessCharacterPresentation(int instanceId)> inspectUnit;
    std::function<UiTask<void>(UiFlow, const ChessRewardLineupContext&, int)> openDrawer;
    std::function<ChessComboBrowseData()> comboSource;
};

struct ChessSelectionHeaderTab
{
    std::string label;
    std::function<void()> choose;
    bool selected{};
    std::optional<ChessUiStyle::Icon> icon;
};

struct ChessSelection
{
    std::vector<ChessSelectionItem> cards;
    ChessSelectionLayout layout = ChessSelectionLayout::Catalogue;
    std::string actionLabel = "選擇";
    std::string headerNote;
    int initialItem{};
    bool browseOnly{}, shopMode{}, doubleClickConfirms{};
    std::string backLabel = "返回";
    std::optional<ChessConfirmation> backConfirmation;
    std::vector<ChessSelectionHeaderTab> headerTabs;
    std::unique_ptr<ChessSessionState> favoriteLineup;
    std::vector<ChessComboBadge> headerSynergies;
    std::optional<ChessSelectionLineupPanel> lineup;
    std::function<void(int, UiRect)> detailRenderer;
    std::optional<int> equipmentSlot;
};

UiTask<int> runChessSelection(UiFlow& ui, std::string title, ChessSelection data,
    ChessSelectionPosition* position = nullptr);
ChessSelection chessComboSelection(const ChessComboBrowseData& source, int comboId = -1);

class ChessSelectionScreen : public UiScreen<int>
{
public:
    ChessSelectionScreen(std::string title, ChessSelection data);
    ChessSelectionPosition position() const;
    void restorePosition(const ChessSelectionPosition& position);

private:
    void layout() override;
    void draw() override;
    void drawTopmostOverlay() override;
    bool onNavigate(UiNavigation navigation) override;
    PointerResult onPointerEvent(const PointerEvent& event) override;

    UIRenderer::Drawing drawing_;
    void compose();

    struct Control : UiRegion
    {
        using Key = ChessSelectionControlKey;
        Control(Key key, ChessSelectionScreen& screen) : key(std::move(key)), screen(screen) { }

        PointerResult onPointerEvent(const PointerEvent& event) override;
        const Key key;
        ChessSelectionScreen& screen;
        std::string tooltip;
        std::optional<ChessInfoCardContent> infoCard;
        int itemIndex = -1;
    };

    class CardScrollArea final : public UiGrid
    {
    public:
        explicit CardScrollArea(ChessSelectionScreen& screen);

    private:
        bool onNavigate(UiNavigation) override { return false; }
        bool onTap(UiPoint start, UiPoint end, const PointerEvent& event) override;
        ChessSelectionScreen& screen_;
    };

    using ControlKey = ChessSelectionControlKey;
    std::string title_;
    ChessSelection data_;
    std::vector<int> visible_;
    std::vector<std::string> categories_;
    UiScrollArea* details_;
    CardScrollArea* cards_;
    UiKeyedControls<Control> controls_;
    UiKeyedControls<Control> detailControls_;
    bool detailsUsed_{ };
    std::optional<float> restoredDetailScroll_;
    std::optional<ChessSelectionFocus> restoredFocus_;
    std::string category_;
    int selected_{ };
    std::optional<int> revealCard_;
    std::optional<float> restoredCardScroll_;
    float clickScrollOffset_{};
    std::optional<std::pair<int, int>> inspectedRow_;
    std::optional<ChessCharacterPresentation> inspection_;
    int inspectedLineupInstanceId_ = -1;
    ChessCharacterInspectorState characterInspector_;
    std::optional<UiRect> characterFrame_;
    UiClickSequence clicks_;
    std::vector<ChessTermTarget> glossaryTargets_;

    int columns() const { return chessSelectionColumns(data_.layout); }
    bool hasScrollableCards() const { return chessSelectionHasScrollableCards(data_.layout); }

    void filter();
    void select(int index);
    void expand(bool value);
    bool doubleClick(int index, const PointerEvent& event, float scroll = 0);
    void confirmSelection();
    UiTask<> dismissSelection(UiFlow ui);
    UiAction comboAction(int comboId, bool lineup = false);
    void reloadFavorites();
    ChessSelectionFocus selectionFocus() const;
    void restoreSelectionFocus(const ChessSelectionFocus& focus);
    Control& detailControl(ControlKey key, UiRect frame, UiAction activate);
    Control& itemControl(UiRect frame, int index);
    Control& button(ControlKey key, UiRect frame, const std::string& text, UiAction activate, ChessSelectionButtonOptions options = { });
    void drawItemDetails(UiRect frame);
    void drawInspectedCharacter(UiRect content, UiRect footer, const char* back, int gap);
    void drawListInspection(int top, const char* back);
    void addGlossary(std::span<const ChessTermMark> marks, bool inScroll = false);
    void resetDetails();
    void layoutDetails(UiRect viewport, int contentHeight);
    int selectedPosition() const;
    void drawCards(UiRect viewport, int rowStep, UiSize gap, auto drawItem);
    void closeInspection();
    void characterInspector(const ChessCharacterPresentation& character, UiRect frame,
        std::optional<UiRect> navigationFrame = std::nullopt);
    void drawChoice();
    void drawTalent();
    void drawOverview();
    void drawTabbed();
    void drawOverviewBody(UiRect frame, int fontSize);
    void drawLineupStrip();
    void confirmationButton(UiRect frame, int index);
};
}    // namespace KysChess

#endif // KYS_SRC_CHESS_SELECTION_SCREEN_H
