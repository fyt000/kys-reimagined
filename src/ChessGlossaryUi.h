#ifndef KYS_SRC_CHESS_GLOSSARY_UI_H
#define KYS_SRC_CHESS_GLOSSARY_UI_H

#include "ChessUiCommon.h"
#include "UiControls.h"
#include "UiScrollArea.h"

namespace KysChess
{
struct ChessTermMark
{
    ChessGlossaryTopic topic;
    UiRect frame;
    int sourceRow{};
    int sourceOffset{};
};

struct ChessTermRegion : UiRegion
{
    using UiRegion::UiRegion;
    std::optional<ChessGlossaryTopic> topic;
    bool drawPreview() const override;
};

struct ChessInfoCardContent
{
    std::string title;
    std::string description;
    Color titleColor = ChessUiStyle::context;
    std::vector<PanelTextSourceRow> rows;
};

struct ChessPanelControl : ChessTermRegion
{
    using Key = std::string;
    explicit ChessPanelControl(Key key) : key(std::move(key)) {}
    const Key key;
    std::string tooltip;
    std::optional<ChessInfoCardContent> infoCard;
    // Opt in only when the preview and the destination convey different information.
    std::string touchOpenLabel;

    [[nodiscard]] auto record()
    {
        content_ = {};
        return UIRenderer::getInstance()->record(content_);
    }
    void draw() override { UIRenderer::getInstance()->draw(content_); }
    bool drawPreview() const override;
    bool activateTap(const PointerEvent& event) override;

protected:
    virtual ChessInfoCardContent touchContent() const;

private:
    UIRenderer::Drawing content_;
};

class ChessTextArea : public UiScrollArea
{
public:
    using UiScrollArea::UiScrollArea;
    UiKeyedControls<ChessPanelControl> links{*this};
    ChessPanelControl& link(std::string key, UiRect frame, UiAction activate);
    void addTerms(std::span<const ChessTermMark> marks, std::string_view scope);
    void drawText(std::span<const PanelTextPhysicalLine> lines, std::string_view scope = {});
};

// Preparation rebuilds its surrounding controls only on actions. This body keeps the
// drawing and the clipped links in sync with the live scroll position every frame.
class ChessInspectorBody : public ChessTextArea
{
public:
    ChessInspectorBody() : ChessTextArea(Keys::Vertical) { setVisible(false); }
    void setContent(UiRect frame, int height, std::function<void(ChessTextArea&)> paint);
    static PanelTextLayout measureText(UiSize available, std::span<const PanelTextSourceRow> rows, int size, bool glossary = true);
    void setText(UiRect frame, PanelTextLayout text);
    void setText(UiRect frame, std::span<const PanelTextSourceRow> rows, int size);

private:
    void layout() override;
    void draw() override { UIRenderer::getInstance()->draw(drawing_); }
    std::function<void(ChessTextArea&)> paint_;
    UIRenderer::Drawing drawing_;
};

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color);
std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, int x, int y);
void drawChessGlossaryPreview(ChessGlossaryTopic topic, UiRect anchor);
void drawChessInfoPreview(const ChessInfoCardContent& content, UiRect anchor);
UiAction chessInfoPopoverAction(UiRect anchor, ChessInfoCardContent content);
UiAction chessPreviewAction(UiRect anchor, ChessInfoCardContent content, std::string label = {}, UiAction open = {},
    std::optional<UiRect> related = {});
UiAction chessGlossaryAction(UiRect anchor, ChessGlossaryTopic topic);
}

#endif // KYS_SRC_CHESS_GLOSSARY_UI_H
