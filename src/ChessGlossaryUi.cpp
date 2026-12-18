#include "ChessGlossaryUi.h"

#include "ChessPresentationHelpers.h"
#include "UiControls.h"
#include "UiFlow.h"
#include "UiGeometry.h"

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

Color termColor(ChessTerm term)
{
    using enum ChessTerm;
    switch (term)
    {
    case PhysicalDamage:
    case SkillDamage: return gold;
    case DamageOverTime:
    case PoisonDamage:
    case BleedDamage:
    case Stun: return negative;
    case EffectDamage:
    case PureDamage:
    case ExecuteDamage:
    case Afterimage: return exclusive;
    case Block:
    case Dodge:
    case MeleeGuard:
    case Shield:
    case StatusShield:
    case StaggerShield:
    case Lifesteal: return positive;
    default: return context;
    }
}

Color topicColor(ChessGlossaryTopic topic)
{
    const auto* term = std::get_if<ChessTerm>(&topic);
    return term ? termColor(*term) : context;
}

ChessInfoCardContent topicInfo(ChessGlossaryTopic topic)
{
    if (const auto* term = std::get_if<ChessTerm>(&topic))
    {
        const auto& definition = chessTermDefinition(*term);
        return {std::string(definition.label), std::string(definition.description), termColor(*term)};
    }
    const int frames = std::get<ChessDurationLink>(topic).frames;
    return {BattleTerms::formatBattleSeconds(frames),
        std::format("{}（每秒 {} 幀）", BattleTerms::formatBattleFrames(frames), BattleTerms::battleTicksPerSecond)};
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
        auto rows = content.rows;
        if (!content.description.empty())
            rows.insert(rows.begin(), {.text = content.description, .spacingAfter = 5,
                .wrapping = DisplayTextWrapping::Prose});
        for (auto& row : rows)
        {
            if (row.terms.empty()) row.terms = chessEffectTerms(row.text);
            std::erase_if(row.terms, [&](const auto& term) { return std::ranges::contains(visited, term.topic); });
        }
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
        links_.clear();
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
            auto* link = controls_->addChild<UiRegion>(mark.frame);
            links_.push_back({mark.topic, link});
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
    void drawTopmostOverlay() override
    {
        drawChessTermPreview(links_, hoverTarget());
    }

    ChessInfoCardContent root_;
    UiRect anchor_;
    std::vector<ChessGlossaryTopic> path_;
    std::size_t start_;
    UiFocusGroup* controls_{};
    std::optional<DefinitionCard> card_;
    std::vector<ChessTermTarget> links_;
};
}

std::vector<ChessTermMark> drawChessTermLine(const PanelTextPhysicalLine& line, int x, int y, Color color)
{
    auto* font = Font::getInstance();
    if (line.terms.empty() && line.pieces.empty())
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
    auto piece = line.pieces.begin();
    const auto drawUntil = [&](std::size_t end)
    {
        while (piece != line.pieces.end() && piece->start < end)
        {
            assert(cursor <= piece->start && piece->end <= end);
            drawRun(text.substr(cursor, piece->start - cursor), color);
            drawRun(text.substr(piece->start, piece->end - piece->start), chessPieceTierColor(piece->tier));
            cursor = piece->end;
            ++piece;
        }
        drawRun(text.substr(cursor, end - cursor), color);
    };
    for (const auto& term : line.terms)
    {
        drawUntil(term.start);
        const int start = left;
        const auto accent = topicColor(term.topic);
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

std::vector<ChessTermMark> drawChessTermLines(std::span<const PanelTextPhysicalLine> lines, const UiScrollArea& body)
{
    const auto clip = body.clipContent();
    const auto viewport = body.viewport();
    const int top = int(body.offset().y);
    while (!lines.empty() && lines.front().y + lines.front().fontSize <= top) lines = lines.subspan(1);
    while (!lines.empty() && lines.back().y >= top + viewport.h) lines = lines.first(lines.size() - 1);
    return drawChessTermLines(lines, viewport.x, viewport.y - top);
}

bool drawChessTermPreview(std::span<const ChessTermTarget> targets, const Widget* target)
{
    const auto found = std::ranges::find(targets, target, &ChessTermTarget::control);
    if (found == targets.end()) return false;
    const auto frame = found->control->bounds();
    if (target->hasKeyboardFocus())
        UIRenderer::getInstance()->drawRoundedRect(ChessUiStyle::focusLine, frame.x - 1, frame.y - 1, frame.w + 2, frame.h + 2, 3);
    drawChessGlossaryPreview(found->topic, frame);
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
