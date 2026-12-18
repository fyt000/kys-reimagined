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

    [[nodiscard]] auto record()
    {
        content_ = {};
        return UIRenderer::getInstance()->record(content_);
    }
    void draw() override { UIRenderer::getInstance()->draw(content_); }
    bool drawPreview() const override;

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

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color);
std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, int x, int y);
void drawChessGlossaryPreview(ChessGlossaryTopic topic, UiRect anchor);
void drawChessInfoPreview(const ChessInfoCardContent& content, UiRect anchor);
UiAction chessInfoPopoverAction(UiRect anchor, ChessInfoCardContent content);
UiAction chessGlossaryAction(UiRect anchor, ChessGlossaryTopic topic);
}

#endif // KYS_SRC_CHESS_GLOSSARY_UI_H
