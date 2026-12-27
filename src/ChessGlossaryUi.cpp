#include "ChessGlossaryUi.h"

#include "Button.h"
#include "ChessPresentationHelpers.h"
#include "GameUtil.h"
#include "UiFlow.h"
#include "UiGeometry.h"

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

ChessInfoCardContent topicInfo(ChessGlossaryTopic topic)
{
    if (const auto* term = std::get_if<ChessTerm>(&topic))
    {
        const auto& definition = chessTermDefinition(*term);
        return {std::string(definition.label), std::string(definition.description), chessTopicColor(topic)};
    }
    const int frames = std::get<ChessDurationLink>(topic).frames;
    return {BattleTerms::formatBattleSeconds(frames),
        std::format("{}（每秒 {} 幀）", BattleTerms::formatBattleFrames(frames), BattleTerms::battleTicksPerSecond),
        chessTopicColor(topic)};
}

std::vector<PanelTextSourceRow> cardRows(const ChessInfoCardContent& content,
    std::span<const ChessGlossaryTopic> visited = {})
{
    auto rows = content.rows;
    if (!content.description.empty())
        rows.insert(rows.begin(), {.text = content.description, .spacingAfter = 5,
            .wrapping = DisplayTextWrapping::Prose});
    for (auto& row : rows)
    {
        row.highlightValues = true;
        if (row.terms.empty() && row.glossary.text.empty()) row.terms = chessEffectTerms(row.text);
        std::erase_if(row.terms, [&](const auto& term) { return std::ranges::contains(visited, term.topic); });
    }
    return rows;
}

struct DefinitionCard
{
    UiRect frame;
    std::vector<ChessTermMark> marks;
    UIRenderer::Drawing drawing;

    DefinitionCard(const ChessInfoCardContent& content, UiRect anchor,
        std::span<const ChessGlossaryTopic> visited = {}, bool closable = false, bool hasBack = false)
    {
        constexpr int width = 360;
        const auto rows = cardRows(content, visited);
        const auto body = layoutPanelText(rows, width - 2 * Spacing::gutter, Type::body, true);
        const int bodyOffset = body.lines.empty() ? 0 : Spacing::gap + body.height;
        frame = UiGeometry::placeNear(anchor,
            {width, 2 * Spacing::gutter + Type::sectionTitle + bodyOffset},
            {Spacing::gutter, Spacing::gutter, 1280 - 2 * Spacing::gutter, 720 - 2 * Spacing::gutter});

        auto recording = UIRenderer::getInstance()->record(drawing);
        popupSurface(frame);
        const int x = frame.x + Spacing::gutter;
        const int y = frame.y + Spacing::gutter;
        const int leftInset = hasBack ? 36 : 0;
        const int rightReserve = closable ? 48 : Spacing::gutter;
        label(content.title, Type::sectionTitle, x + leftInset, y, content.titleColor,
            width - Spacing::gutter - leftInset - rightReserve);
        marks = drawChessTermLines(body.lines, x, y + Type::sectionTitle + Spacing::gap);
    }

    void draw() const { UIRenderer::getInstance()->draw(drawing); }
};

struct CardButton final : UiRegion
{
    CardButton(UiRect frame, Icon icon) : UiRegion(frame), icon(icon) {}
    Icon icon;
    void draw() override
    {
        auto state = interaction();
        state.quiet = true;
        controlButton(bounds(), {}, Type::body, state, icon, ink, 18, muted);
    }
};

class ActionPreview final : public ChessPreviewOverlay
{
public:
    ActionPreview(UiRect anchor, const ChessInfoCardContent& content, const std::string& openLabel, std::optional<UiRect> related)
        : ChessPreviewOverlay(anchor, !openLabel.empty()), related_(related), title_(content.title), titleColor_(content.titleColor)
    {
        constexpr UiRect canvas{16, 16, 1248, 688};
        constexpr int width = 408, padding = 16, footer = 44, gap = 12;
        const int heading = title_.empty() ? 0 : Type::sectionTitle + gap;
        const auto rows = cardRows(content);
        const int room = std::max(anchor.y - canvas.y, canvas.y + canvas.h - anchor.y - anchor.h) - 8;
        const int fixedHeight = 2 * padding + heading + gap + footer;
        const int maxHeight = std::min(room, 400);
        auto text = ChessInspectorBody::measureText({width - 2 * padding, maxHeight - fixedHeight}, rows, Type::body);
        const int height = std::min(maxHeight, fixedHeight + text.scrollHeight());
        frame_ = UiGeometry::placeNear(anchor, {width, height}, canvas,
            UiGeometry::Side::Below, UiGeometry::Alignment::Center);
        auto body = UiGeometry::inset(frame_, padding);
        UiGeometry::takeTop(body, heading);
        const auto actions = UiGeometry::takeBottom(body, footer, gap);

        card->setFrame(frame_); // Absorb taps on the card's padding.
        if (!text.lines.empty())
        {
            body_ = card->addChild<ChessInspectorBody>();
            body_->setText(body, std::move(text));
        }
        auto* close = card->addChild<Button>("關閉", openLabel.empty() ? actions : UiRect{actions.x, actions.y, 112, footer},
            Type::body, false, Icon::Close);
        close->onClick(backAction());
        if (openLabel.empty())
        {
            close->focus();
            return;
        }
        auto* open = card->addChild<Button>(openLabel,
            UiRect{actions.x + 124, actions.y, actions.w - 124, footer}, Type::body, false, Icon::Right);
        open->action = true;
        open->onClick(resultAction(true));
        open->focus();
    }

private:
    void draw() override
    {
        ChessPreviewOverlay::draw();
        if (!card->getVisible()) return;
        if (related_ && *related_ != anchor_) attentionOutline(*related_, titleColor_, 2);
        popupSurface(frame_);
        if (!title_.empty())
            label(title_, Type::sectionTitle, frame_.x + 16, frame_.y + 16, titleColor_, frame_.w - 32);
    }
    void drawTopmostOverlay() override { drawHoverPreview(); }
    bool onNavigate(UiNavigation nav) override
    {
        return nav.isScrollKey() && body_ && body_->routeScrollKey(nav);
    }

    ChessInspectorBody* body_{};
    UiRect frame_;
    std::optional<UiRect> related_;
    std::string title_;
    Color titleColor_;
};

class GlossaryView : public UiScreen<>
{
public:
    GlossaryView(ChessInfoCardContent root, UiRect anchor,
        std::vector<ChessGlossaryTopic> path = {}) : UiScreen(UiLayer::Overlay),
        root_(std::move(root)), anchor_(anchor), path_(std::move(path)), start_(path_.size())
    {
        addChild<UiCanvasRegion>()->onClick(resultAction());
        controls_ = addChild<UiFocusGroup>();
        onBack([this] { back(); });
        rebuild();
    }

private:
    void back()
    {
        if (path_.size() == start_) return complete();
        auto previous = path_.back();
        path_.pop_back();
        rebuild(previous);
    }

    void rebuild(std::optional<ChessGlossaryTopic> restore = {})
    {
        controls_->clearChildren();
        const bool nested = path_.size() > start_;
        card_.emplace(nested ? topicInfo(path_.back()) : root_, anchor_, path_, true, nested);
        const auto [x, y, w, h] = card_->frame;
        if (nested)
            controls_->addChild<CardButton>(UiRect{x + 8, y + 6, 36, 36}, Icon::Left)->onClick(backAction());
        auto* close = controls_->addChild<CardButton>(UiRect{x + w - 48, y + 4, 44, 44}, Icon::Close);
        close->onClick(resultAction());
        close->focus();
        for (const auto& mark : card_->marks)
        {
            auto* link = controls_->addChild<ChessTermRegion>(mark.frame);
            link->topic = mark.topic;
            if (restore == mark.topic)
            {
                link->focus();
                restore.reset();
            }
            link->onClick([this, topic = mark.topic] {
                path_.push_back(topic);
                rebuild();
            });
        }
    }

    void draw() override { card_->draw(); }
    void drawTopmostOverlay() override { drawHoverPreview(); }

    ChessInfoCardContent root_;
    UiRect anchor_;
    std::vector<ChessGlossaryTopic> path_;
    std::size_t start_;
    UiFocusGroup* controls_{};
    std::optional<DefinitionCard> card_;
};
}

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color)
{
    auto* font = Font::getInstance();
    if (line.terms.empty() && line.pieces.empty() && !line.highlightValues)
    {
        font->draw(line.text, line.fontSize, x, y, color);
        return {};
    }
    std::vector<ChessTermMark> marks;
    auto* renderer = UIRenderer::getInstance();
    const std::string_view text = line.text;
    std::size_t cursor{};
    int left = x;
    const auto drawRun = [&](std::string_view run, Color tone)
    {
        if (!run.empty())
        {
            renderer->drawText(std::string(run), line.fontSize, left, y, tone, 255, true);
            left += displayTextAdvance(run, line.fontSize);
        }
    };
    // Links and piece names already have a color and must remain single runs.
    const auto drawPlain = [&](std::string_view run)
    {
        if (line.highlightValues)
        {
            while (const auto value = nextChessValue(run))
            {
                drawRun(run.substr(0, value->start), color);
                drawRun(run.substr(value->start, value->end - value->start), chessValueColor);
                run.remove_prefix(value->end);
            }
        }
        drawRun(run, color);
    };
    auto piece = line.pieces.begin();
    const auto drawUntil = [&](std::size_t end)
    {
        while (piece != line.pieces.end() && piece->start < end)
        {
            assert(cursor <= piece->start && piece->end <= end);
            drawPlain(text.substr(cursor, piece->start - cursor));
            drawRun(text.substr(piece->start, piece->end - piece->start), chessPieceTierColor(piece->tier));
            cursor = piece->end;
            ++piece;
        }
        drawPlain(text.substr(cursor, end - cursor));
    };
    for (const auto& term : line.terms)
    {
        drawUntil(term.start);
        const int start = left;
        const auto accent = chessTopicColor(term.topic);
        drawRun(text.substr(term.start, term.end - term.start), accent);
        const int bottom = y + line.fontSize;
        drawClickableUnderline(start, bottom, left - start, accent);
        marks.push_back({term.topic, {start, y, left - start, line.fontSize + 1},
            static_cast<int>(line.sourceRow), static_cast<int>(line.sourceOffset + term.start)});
        cursor = term.end;
    }
    drawUntil(text.size());
    return marks;
}

std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, int x, int y)
{
    std::vector<ChessTermMark> links;
    for (const auto& line : lines)
        links.append_range(drawChessTermLine(line, x + line.indentPixels, y + line.y, panelTextColor(line.tone)));
    return links;
}

ChessPanelControl& ChessTextArea::link(std::string key, UiRect frame, UiAction activate)
{
    const auto hit = UiGeometry::intersection(frame, viewport());
    auto& target = links.place(std::move(key), hit.value_or(UiRect{}), std::move(activate), true);
    target.setVisible(hit.has_value());
    target.deferTapToParent();
    return target;
}

void ChessTextArea::addTerms(std::span<const ChessTermMark> marks, std::string_view scope)
{
    for (const auto& mark : marks)
    {
        const auto hit = UiGeometry::intersection(mark.frame, viewport());
        if (!hit) continue;
        auto& term = links.place(std::format("term:{}:{}:{}", scope, mark.sourceRow, mark.sourceOffset),
            *hit, chessGlossaryAction(*hit, mark.topic), true);
        term.deferTapToParent();
        term.topic = mark.topic;
    }
}

void ChessTextArea::drawText(std::span<const PanelTextPhysicalLine> lines, std::string_view scope)
{
    const auto clip = clipContent();
    const auto view = viewport();
    const int top = int(offset().y);
    while (!lines.empty() && lines.front().y + lines.front().fontSize <= top) lines = lines.subspan(1);
    while (!lines.empty() && lines.back().y >= top + view.h) lines = lines.first(lines.size() - 1);
    addTerms(drawChessTermLines(lines, view.x, view.y - top), scope);
}

void ChessInspectorBody::setContent(UiRect frame, int height, std::function<void(ChessTextArea&)> paint)
{
    if (height > frame.h) frame.w -= gutter;
    UiScrollArea::layout(frame, {frame.w, height});
    paint_ = std::move(paint);
    setVisible(true);
}

PanelTextLayout ChessInspectorBody::measureText(UiSize available, std::span<const PanelTextSourceRow> rows, int size, bool glossary)
{
    auto text = layoutPanelText(rows, available.w, size, glossary);
    if (text.scrollHeight() > available.h) return layoutPanelText(rows, available.w - gutter, size, glossary);
    return text;
}

void ChessInspectorBody::setText(UiRect frame, std::span<const PanelTextSourceRow> rows, int size)
{
    setText(frame, measureText({frame.w, frame.h}, rows, size));
}

void ChessInspectorBody::setText(UiRect frame, PanelTextLayout text)
{
    const int height = text.scrollHeight();
    setContent(frame, height, [lines = std::move(text.lines)](ChessTextArea& area) { area.drawText(lines); });
}

void ChessInspectorBody::layout()
{
    links.beginLayout();
    drawing_ = {};
    auto recording = UIRenderer::getInstance()->record(drawing_);
    paint_(*this);
    links.endLayout();
}

ChessInfoCardContent ChessPanelControl::touchContent() const
{
    if (infoCard) return *infoCard;
    return {.description = tooltip};
}

bool ChessPanelControl::activateTap(const PointerEvent& event)
{
    if (touchOpenLabel.empty() || (event.source != PointerSource::Touch && !GameUtil::isMobileDevice()))
        return activate();
    return activate(chessPreviewAction(bounds(), touchContent(), touchOpenLabel, clickAction(), {}, deferTouchPreview));
}

ChessPreviewOverlay::ChessPreviewOverlay(UiRect anchor, bool canOpen)
    : UiScreen(UiLayer::Overlay), anchor_(anchor)
{
    onBack(resultAction(false));
    addChild<UiCanvasRegion>()->onClick(backAction());
    if (canOpen)
    {
        shortcut_ = addChild<UiRegion>(anchor);
        shortcut_->onClick(resultAction(true));
    }
    card = addChild<UiFocusGroup>();
}

UiTask<> ChessPreviewOverlay::reveal(UiFlow ui)
{
    assert(shortcut_);
    card->setVisible(false);
    const auto until = Engine::getTicks() + 250;
    while (Engine::getTicks() < until || shortcut_->hasPointerCapture()) co_await ui.nextDisplayFrame();
    card->setVisible(true);
}

void ChessPreviewOverlay::draw()
{
    auto* renderer = UIRenderer::getInstance();
    renderer->drawRoundedRect(gold, anchor_.x - 1, anchor_.y - 1, anchor_.w + 2, anchor_.h + 2, Spacing::controlCorner);
    renderer->fillColor(gold, anchor_.x + 4, anchor_.y + anchor_.h - 3, anchor_.w - 8, 3);
}

UiAction chessPreviewAction(UiRect anchor, ChessInfoCardContent content, std::string label, UiAction open,
    std::optional<UiRect> related, bool defer)
{
    assert(label.empty() == !open);
    return [anchor, related, defer, content = std::move(content), label = std::move(label), open = std::move(open)](UiFlow ui) -> UiTask<> {
        ActionPreview preview(anchor, content, label, related);
        if (co_await ui.run(preview, defer ? preview.reveal(ui) : UiTask<>(boost::cobalt::noop{}))) co_await open(ui);
    };
}

bool ChessPanelControl::drawPreview() const
{
    if (topic) return ChessTermRegion::drawPreview();
    if (GameUtil::isMobileDevice()) return false;
    if (infoCard)
    {
        drawChessInfoPreview(*infoCard, bounds());
        return true;
    }
    if (tooltip.empty()) return false;
    const auto frame = bounds();
    const int width = 360, size = 18;
    const PanelTextSourceRow row{.text = tooltip, .spacingAfter = 4,
        .wrapping = DisplayTextWrapping::Prose, .terms = chessEffectTerms(tooltip), .highlightValues = true};
    const auto layout = layoutPanelText(std::span(&row, 1), width - 24, size, true);
    const int height = layout.height + 24;
    const auto box = UiGeometry::placeNear(frame, { width, height }, { 12, 12, 1256, 696 });
    popupSurface(box);
    for (const auto& line : layout.lines)
        drawChessTermLine(line, box.x + 12, box.y + 12 + line.y, ink);
    return true;
}

bool ChessTermRegion::drawPreview() const
{
    if (!topic) return false;
    const auto frame = bounds();
    if (hasKeyboardFocus())
        UIRenderer::getInstance()->drawRoundedRect(ChessUiStyle::focusLine, frame.x - 1, frame.y - 1, frame.w + 2, frame.h + 2, 3);
    drawChessGlossaryPreview(*topic, frame);
    return true;
}

void drawChessGlossaryPreview(ChessGlossaryTopic topic, UiRect anchor)
{
    DefinitionCard(topicInfo(topic), anchor, std::span(&topic, 1)).draw();
}

void drawChessInfoPreview(const ChessInfoCardContent& content, UiRect anchor)
{
    DefinitionCard(content, anchor).draw();
}

UiAction chessInfoPopoverAction(UiRect anchor, ChessInfoCardContent content)
{
    return [anchor, content = std::move(content)](UiFlow ui) -> UiTask<void>
    {
        // Preserve the underlying inspector's page, scroll offset, and focus; the overlay only captures input.
        GlossaryView view(content, anchor);
        co_await ui.run(view);
    };
}

UiAction chessGlossaryAction(UiRect anchor, ChessGlossaryTopic topic)
{
    return [anchor, topic](UiFlow ui) -> UiTask<void>
    {
        GlossaryView view(topicInfo(topic), anchor, {topic});
        co_await ui.run(view);
    };
}

} // namespace KysChess
