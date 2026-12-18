#ifndef KYS_SRC_CHESS_SELECTION_SCREEN_H
#define KYS_SRC_CHESS_SELECTION_SCREEN_H

#include "UIRenderer.h"
#include "UiControls.h"
#include "UiScreen.h"

#include "ChessSelectionData.h"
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

struct ChessSelectionPosition
{
    std::string category, selected, focus;
    float cardScroll{}, detailScroll{};
};

struct ChessSelectionButtonOptions
{
    bool primary{ };
    std::optional<ChessUiStyle::Icon> icon;
    bool selected{ };
    bool action{ };
    bool enabled = true;
};

UiTask<int> runChessSelection(UiFlow& ui, ChessSelection data,
    ChessSelectionPosition* position = nullptr);
ChessSelection chessComboSelection(const ChessComboBrowseData& source, int comboId = -1);
ChessSelection chessMapSelection(const ChessGameContent& content, std::span<const int> mapIds);

class ChessSelectionScreen : public UiScreen<int>
{
public:
    explicit ChessSelectionScreen(ChessSelection data, const ChessSelectionPosition* position = nullptr);
    ChessSelectionPosition position() const;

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
        using Key = std::string;
        explicit Control(Key key) : key(std::move(key)) {}
        const Key key;
        std::string tooltip;
        std::optional<ChessInfoCardContent> infoCard;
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

    ChessSelection data_;
    std::vector<ChessSelectionItem*> visible_;
    std::vector<std::string> categories_;
    UiScrollArea* details_;
    CardScrollArea* cards_;
    UiKeyedControls<Control> controls_;
    UiKeyedControls<Control> detailControls_;
    bool detailsUsed_{ };
    std::optional<ChessSelectionPosition> restore_;
    std::string category_;
    int selected_{ };
    std::optional<int> revealCard_;
    float clickScrollOffset_{};
    struct Inspection
    {
        std::string key;
        ChessCharacterPresentation character;
        int column = -1;
    };
    std::optional<Inspection> inspection_;
    ChessSelectionItem& current() const { return *visible_[selected_]; }
    const std::string& detailKey() const { return inspection_ ? inspection_->key : current().key; }
    ChessCharacterInspectorState characterInspector_;
    std::optional<UiRect> characterFrame_;
    UiClickSequence clicks_;
    std::vector<ChessTermTarget> glossaryTargets_;

    const ChessSelectionGrid grid_ = chessSelectionGrid(data_.layout, data_.browseOnly);

    void filter();
    void select(int index);
    void expand(bool value);
    void confirmSelection();
    UiTask<> dismissSelection(UiFlow ui);
    UiAction comboAction(int comboId, bool lineup = false);
    void reloadFavorites();
    Control& detailControl(std::string key, UiRect frame, UiAction activate);
    Control& button(std::string key, UiRect frame, const std::string& text, UiAction activate, ChessSelectionButtonOptions options = { });
    void drawItemDetails(UiRect frame);
    void drawInspectedCharacter(UiRect content, UiRect footer, const char* back, int gap);
    void drawListInspection(int top, const char* back);
    void addGlossary(std::span<const ChessTermMark> marks, bool inScroll = false, int column = -1, int row = -1);
    void resetDetails();
    void layoutDetails(UiRect viewport, int contentHeight);
    void drawCards(UiRect viewport, auto drawItem);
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
