#ifndef KYS_SRC_CHESS_SELECTION_SCREEN_H
#define KYS_SRC_CHESS_SELECTION_SCREEN_H

#include "UIRenderer.h"
#include "UiScreen.h"

#include "ChessSelectionData.h"
#include "UiChoiceList.h"
#include "ChessCharacterUi.h"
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
    int optionKey = -1;
    bool preview{};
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
    void drawTopmostOverlay() override { drawHoverPreview(); }
    bool onNavigate(UiNavigation navigation) override;
    PointerResult onPointerEvent(const PointerEvent& event) override;

    UIRenderer::Drawing drawing_;
    void compose();

    ChessSelection data_;
    std::vector<ChessSelectionItem*> visible_;
    std::vector<std::string> categories_;
    ChessTextArea* details_;
    UiGrid* cards_;
    ChessInspectorBody* inspectorBody_;
    UiRect inspectorFrame_{};
    ChessPanelControls controls_;
    bool detailsUsed_{ };
    std::optional<ChessSelectionPosition> restore_;
    std::string category_;
    int selected_{ };
    std::optional<int> revealCard_;
    std::optional<int> revealHistory_;
    std::optional<float> hiddenTierScroll_;
    struct Inspection
    {
        std::string key;
        ChessCharacterPresentation character;
        int column = -1;
        std::unique_ptr<ChessSessionState> projected;
    };
    std::optional<Inspection> inspection_;
    const ChessSelectionItem& current() const { return *visible_[selected_]; }
    const std::string& detailKey() const { return inspection_ ? inspection_->key : current().key; }
    ChessCharacterInspector inspector_;
    bool expandedCard_{};
    bool expanded() const { return expandedCard_ || inspector_.expanded(); }

    ChessSelectionGrid grid_ = chessSelectionGrid(data_.layout, data_.browseOnly, int(data_.cards.size()));
    UiPages neigongPages_;

    void filter();
    void select(int index);
    void expand(bool value);
    void confirmSelection();
    UiTask<> dismissSelection(UiFlow ui);
    UiAction comboAction(int comboId, bool lineup = false);
    void reloadFavorites();
    void drawItemDetails(UiRect frame);
    void drawInspectedCharacter(UiRect content, UiRect footer, const char* back, int gap);
    void drawListInspection(int top, const char* back);
    void resetDetails();
    void layoutDetails(UiRect viewport, int contentHeight);
    void drawCards(UiRect viewport, auto drawItem, const UiPages* pages = nullptr);
    void drawNeigongCard(const ChessSelectionItem& item, UiRect frame, int index);
    void closeInspection();
    void characterInspector(const ChessCharacterPresentation& character, UiRect frame,
        std::optional<UiRect> navigationFrame = std::nullopt);
    void drawChoice();
    void drawTalent();
    void drawOverview();
    void drawTabbed();
    void drawOverviewBody(UiRect frame, int fontSize);
    void drawLineupStrip();
    void drawOptions();
    void previewOption();
    void confirmationButton(UiRect frame, int index);
};
}    // namespace KysChess

#endif // KYS_SRC_CHESS_SELECTION_SCREEN_H
