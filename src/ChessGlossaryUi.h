#ifndef KYS_SRC_CHESS_GLOSSARY_UI_H
#define KYS_SRC_CHESS_GLOSSARY_UI_H

#include "ChessUiCommon.h"
#include "UiControls.h"
#include "UiScrollArea.h"
#include "UiScreen.h"

namespace KysChess
{
inline constexpr auto chessValueColor = ChessUiStyle::context;

inline constexpr Color chessTermColor(ChessTermCategory category)
{
    using namespace ChessUiStyle;
    switch (category)
    {
    case ChessTermCategory::Mechanic: return gold;
    case ChessTermCategory::Damage: return exclusive;
    case ChessTermCategory::Benefit: return positive;
    case ChessTermCategory::Debuff: return negative;
    }
    std::unreachable();
}

inline Color chessTopicColor(ChessGlossaryTopic topic)
{
    if (const auto* term = std::get_if<ChessTerm>(&topic))
        return chessTermColor(chessTermDefinition(*term).category);
    return chessValueColor;
}

enum class ChessValueStyle { Standard, StatChange };

inline Color chessValueTint(std::string_view value, ChessValueStyle style, PanelTextTone tone = PanelTextTone::Body)
{
    if (style == ChessValueStyle::StatChange)
    {
        if (tone != PanelTextTone::Body) return panelTextColor(tone);
        if (value.starts_with('-') || value.starts_with("−")) return ChessUiStyle::negative;
        if (value.starts_with('+')) return ChessUiStyle::positive;
    }
    return chessValueColor;
}

inline std::optional<DisplayTextRange> nextChessValue(std::string_view text, ChessValueStyle style = ChessValueStyle::Standard)
{
    constexpr std::string_view digits = "0123456789";
    auto start = text.find_first_of(digits);
    if (start == std::string_view::npos) return {};
    auto end = text.find_first_not_of(digits, start);
    constexpr std::string_view minus = "−";
    if (start && (text[start - 1] == '+' || text[start - 1] == '-')) --start;
    else if (style == ChessValueStyle::StatChange && text.substr(0, start).ends_with(minus)) start -= minus.size();
    if (end < text.size() && text[end] == '.' && end + 1 < text.size() && digits.contains(text[end + 1]))
        end = text.find_first_not_of(digits, end + 1);
    if (end < text.size() && text[end] == '%') ++end;
    return DisplayTextRange{start, std::min(end, text.size())};
}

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
    ChessValueStyle valueStyle = ChessValueStyle::Standard;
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

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color,
    ChessValueStyle style = ChessValueStyle::Standard);
std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, int x, int y,
    ChessValueStyle style = ChessValueStyle::Standard);
void drawChessGlossaryPreview(ChessGlossaryTopic topic, UiRect anchor);
void drawChessInfoPreview(const ChessInfoCardContent& content, UiRect anchor);
UiAction chessInfoPopoverAction(UiRect anchor, ChessInfoCardContent content);
// The source stays tappable alongside the card so a second tap opens details.
class ChessPreviewOverlay : public UiScreen<bool>
{
public:
    explicit ChessPreviewOverlay(UiRect anchor, bool canOpen = true);
    UiFocusGroup* card;

protected:
    void draw() override;
    UiRect anchor_;
};

UiAction chessPreviewAction(UiRect anchor, ChessInfoCardContent content, std::string label = {}, UiAction open = {},
    std::optional<UiRect> related = {});
UiAction chessGlossaryAction(UiRect anchor, ChessGlossaryTopic topic);
}

#endif // KYS_SRC_CHESS_GLOSSARY_UI_H
