#include "ChessSelectionScreen.h"
#include "BattlefieldData.h"
#include "ChessBattleMapDefinition.h"
#include "ChessCharacterUi.h"
#include "ChessUiCommon.h"
#include "Save.h"
#include "UiGeometry.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <format>
#include <ranges>
#include <unordered_set>
#include <utility>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;

void image(const ChessSelectionImage& image, UiRect frame)
{
    asset(image.group, image.id, frame);
}

void drawItemReward(const ChessSelectionItem& item, UiRect frame, bool singleRow)
{
    const auto body = UiGeometry::inset(frame, 12);
    const int side = std::min(frame.w - 16, frame.h - (singleRow ? 90 : 72));
    const int top = frame.y + (frame.h - side - 60) / 2;
    image(item.image, {frame.x + (frame.w - side) / 2, top, side, side});
    const int titleY = top + side + (singleRow ? 18 : 8);
    label(item.title, 19, body.x, titleY, ink, body.w - 38);
    label(item.badge, 15, body.x + body.w - 32, titleY + 2, item.accent, 32);
    const int priceY = body.y + body.h - 18;
    label(item.subtitle, 15, body.x, priceY, item.subtitleColor, body.w);
}

void drawMapPreview(const ChessGameContent& content, int id, UiRect frame)
{
    const auto& map = content.battleMaps().at(id);
    const auto field = content.battlefields().find(map.battlefieldId);
    const BattlefieldData terrain(field == content.battlefields().end() ? nullptr : &field->second);
    const auto& allies = map.teammatePositions;
    const auto& enemies = map.enemyPositions;
    PanelTextCursor cursor{Font::getInstance(), frame.x + 12, frame.y + 10};
    cursor.line(chessBattleMapDisplayName(content, id), 25, gold);
    cursor.line(std::format("我方上限{}　敵軍上限{}", allies.size(), enemies.size()), 18, ink, 6);

    // Fit both deployments and three surrounding tiles in the same isometric projection.
    const std::array sides{std::span(allies), std::span(enemies)};
    const auto limits = [&](auto axis) {
        const auto [lo, hi] = std::ranges::minmax(sides | std::views::join | std::views::transform(axis));
        return std::pair{std::max(0, lo - 3), std::min(BattlefieldData::CoordinateCount - 1, hi + 3)};
    };
    const auto [left, right] = limits(&ChessBattleMapPosition::x);
    const auto [top, bottom] = limits(&ChessBattleMapPosition::y);
    const int extent = right - left + bottom - top + 2;
    const int height = frame.y + frame.h - cursor.y - 10;
    const int halfW = std::max(2, std::min(frame.w - 24, height * 2) / (extent + 2));
    const int halfH = halfW / 2;
    const int originX = frame.x + frame.w / 2;
    const int originY = cursor.y + halfH + std::max(0, (height - extent * halfH) / 2);
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
        {
            const ChessBattleMapPosition tile{x, y};
            const Color color = std::ranges::contains(allies, tile) ? Color{90, 190, 235, 255}
                : std::ranges::contains(enemies, tile) ? Color{220, 90, 90, 255}
                : terrain.canWalk(x, y) ? Color{90, 120, 80, 255} : Color{75, 68, 58, 255};
            const int cx = originX + ((x - left) - (y - top)) * halfW;
            const int cy = originY + ((x - left) + (y - top)) * halfH;
            for (int dy = -halfH; dy <= halfH; ++dy)
            {
                const float scale = 1.f - float(std::abs(dy)) / (halfH + 1);
                const int span = std::max(1, int(std::round(halfW * scale)));
                UIRenderer::getInstance()->fillColor(color, cx - span, cy + dy, 2 * span + 1, 1);
            }
        }
}

UiGeometry::TableColumns<4> overviewCells(int width)
{
    return {{ 10, 202, width - 98, width - 36 }};
}

constexpr int tierPadding = 12, tierHeadingHeight = 28;

void drawOverviewTier(const ChessOverviewRow& row, UiRect area, const PanelTextLayout& text,
    ChessTextArea& details, const std::string& key, bool expanded)
{
    using Kind = ChessOverviewTier::Kind;
    const auto& tier = *row.tier;
    const bool history = tier.kind == Kind::History;
    const bool current = tier.kind == Kind::Current;
    auto* renderer = UIRenderer::getInstance();
    if (current)
    {
        renderer->fillRoundedRect({positive.r, positive.g, positive.b, 32},
            area.x, area.y, area.w, area.h, Spacing::controlCorner);
        renderer->fillColor(positive, area.x, area.y + 2, 3, area.h - 4);
    }
    else if (!history)
        renderer->fillColor(line, area.x, area.y, area.w, 1);

    auto body = UiGeometry::inset(area, tierPadding);
    const int titleSize = history ? Type::body : 20;
    const int center = history ? area.y + area.h / 2 : body.y + titleSize / 2;
    if (history)
    {
        asset("chess-preparation", iconId(expanded ? Icon::Down : Icon::Right),
            {body.x, center - 8, 16, 16}, false, muted);
        body.x += 24;
        body.w -= 24;
    }
    const auto titleColor = current ? positive : history || tier.kind == Kind::Replaced ? muted : gold;
    const auto statusColor = current ? positive : tier.kind == Kind::Next ? gold : muted;
    const int statusWidth = displayTextAdvance(tier.status, Type::body);
    label(row.text, titleSize, body.x, center - titleSize / 2, titleColor, body.w - statusWidth - Spacing::gap);
    label(tier.status, Type::body, body.x + body.w - statusWidth, center - Type::body / 2, statusColor);
    details.addTerms(drawChessTermLines(text.lines, body.x, body.y + tierHeadingHeight), key);
}

void drawOverviewCells(const ChessOverviewRow& row, UiRect area, const PanelTextLayout& detailText)
{
    const auto& cells = *row.cells;
    const auto columns = overviewCells(area.w);
    const auto name = columns.cell(area, 0);
    const auto detail = columns.cell(area, 1);
    const auto value = columns.cell(area, 2);
    const int center = area.y + area.h / 2;
    const int size = row.heading ? Type::metadata : Type::body;
    if (row.heading)
    {
        label(row.text, Type::sectionTitle, name.x, center - Type::sectionTitle / 2, row.color, name.w);
        UIRenderer::getInstance()->fillColor(line, area.x, area.y + area.h - 1, area.w, 1);
    }
    else
    {
        const bool combo = cells.comboId >= 0;
        if (!combo && !row.inspect)
            UIRenderer::getInstance()->fillRoundedRect(quietFill, area.x, area.y, area.w, area.h, Spacing::controlCorner);
        asset(cells.image.group, cells.image.id, {name.x, center - 18, 36, 36}, false,
            combo ? std::optional{row.color} : std::nullopt);
        label(row.text, Type::body, name.x + 46, center - Type::body / 2, row.color, name.w - 54);
        if (combo || row.inspect)
            asset("chess-preparation", iconId(Icon::Right), {area.x + area.w - 24, center - 8, 16, 16}, false, muted);
    }
    const int top = center - detailText.height / 2;
    for (const auto& line : detailText.lines)
        drawChessTermLine(line, detail.x, top + line.y, row.heading ? muted : ink);
    const int valueWidth = Font::getTextDrawSize(cells.value) * size / 2;
    label(cells.value, size, value.x + value.w - valueWidth, center - size / 2, cells.valueColor, value.w);
}

}

ChessSelection chessMapSelection(const ChessGameContent& content, std::span<const int> mapIds)
{
    ChessSelection data{.title = "選擇戰場", .actionLabel = "前往戰場", .backLabel = {}};
    for (int id : mapIds)
    {
        const auto& map = content.battleMaps().at(id);
        data.cards.push_back({.title = chessBattleMapDisplayName(content, id), .image = chessSelectionIcon(Icon::Mountain),
            .facts = {{"我方上限", std::to_string(map.teammatePositions.size())},
                {"敵方上限", std::to_string(map.enemyPositions.size())}},
            .drawDetails = [&content, id](UiRect frame) { drawMapPreview(content, id, frame); }, .choiceId = id});
    }
    return data;
}

UiTask<int> runChessSelection(UiFlow& ui, ChessSelection data, ChessSelectionPosition* position)
{
    if (data.cards.empty() && !data.browseOnly) co_return -1;
    ChessSelectionScreen menu(std::move(data), position);
    int result = co_await ui.run(menu);
    if (position) *position = menu.position();
    co_return result;
}

ChessSelectionScreen::ChessSelectionScreen(ChessSelection data, const ChessSelectionPosition* position)
    : data_(std::move(data)),
      details_(addChild<ChessTextArea>(UiScrollArea::Keys::Pages)),
      cards_(addChild<UiGrid>([this](int index) { select(index); })),
      inspectorBody_(addChild<ChessInspectorBody>()),
      controls_(*this, 3)
{
    assert(!data_.cards.empty() || data_.browseOnly);
    if (data_.layout == ChessSelectionLayout::Tabbed)
        data_.browseOnly = true;
    std::unordered_set<std::string_view> keys;
    for (int i = 0; i < static_cast<int>(data_.cards.size()); ++i)
    {
        auto& item = data_.cards[i];
        if (item.key.empty()) item.key = std::format("#{}", i);
        if (item.choiceId < 0) item.choiceId = i;
        const bool unique = keys.insert(item.key).second;
        assert(unique);
        if (!item.category.empty() && std::ranges::find(categories_, item.category) == categories_.end())
            categories_.push_back(item.category);
    }
    if (position && std::ranges::contains(categories_, position->category)) category_ = position->category;
    filter();
    if (position && !position->selected.empty())
    {
        const auto saved = std::ranges::find(visible_, position->selected, &ChessSelectionItem::key);
        if (saved != visible_.end())
        {
            selected_ = int(saved - visible_.begin());
            auto& item = **saved;
            const auto option = std::ranges::find(item.options, position->optionKey, &ChessSelectionOption::key);
            if (option != item.options.end()) item.choiceId = option->choiceId;
            if (position->preview) previewOption();
        }
        restore_ = saved == visible_.end() ? ChessSelectionPosition{.focus = position->focus} : *position;
    }
    else if (data_.initialItem)
    {
        assert(data_.initialItem >= 0 && data_.initialItem < int(data_.cards.size()));
        selected_ = data_.initialItem;
        if (grid_.scrollable) revealCard_ = selected_;
    }
    if (data_.doubleClickConfirms)
        cards_->onDoubleClick([this](int index) {
            const auto& card = *visible_[index];
            return card.actionEnabled && card.secondaryActionLabel.empty() ? resultAction(card.choiceId) : UiAction{};
        });
    cards_->onClick([this] { confirmSelection(); });
    onOpen([this] { cards_->resetClicks(); });
    onClick([this] { confirmSelection(); });
    onBack([this](UiFlow ui) { return dismissSelection(ui); });
}

ChessSelectionPosition ChessSelectionScreen::position() const
{
    if (restore_) return *restore_;
    const auto* target = focusedChild();
    if (target == details_ && details_->focusedChild()) target = details_->focusedChild();
    const auto focus = !target || target == inspectorBody_ ? "" : target == cards_ ? "cards" : target == details_ ? "details"
        : static_cast<const ChessPanelControl*>(target)->key;
    ChessSelectionPosition saved{category_, visible_.empty() ? "" : current().key, focus, cards_->offset().y, details_->offset().y};
    saved.preview = inspection_ && inspection_->projected;
    if (!visible_.empty())
        for (const auto& option : current().options)
            if (option.choiceId == current().choiceId) saved.optionKey = option.key;
    return saved;
}

void ChessSelectionScreen::filter()
{
    cards_->resetClicks();
    visible_.clear();
    for (auto& item : data_.cards)
        if (category_.empty() || item.category == category_) visible_.push_back(&item);
    cards_->setVisible(false);
    cards_->scroll({UiNavigation::First});
    revealCard_.reset();
    select(0);
}

void ChessSelectionScreen::select(int index)
{
    selected_ = index;
    if (inspection_ && inspection_->projected && !visible_.empty() && !current().options.empty())
        return previewOption();
    expand(!visible_.empty() && !inspection_ && expanded());
    inspection_.reset();
}

void ChessSelectionScreen::expand(bool value)
{
    resetDetails();
    expandedCard_ = value && !current().character;
    inspector_.reset(value && !expandedCard_);
}

void ChessSelectionScreen::characterInspector(const ChessCharacterPresentation& character, UiRect frame,
    std::optional<UiRect> navigationFrame)
{
    inspectorFrame_ = frame;
    ChessInspectorActions actions{.body = *inspectorBody_, .place = controls_.panelButtons(),
        .combo = [this](int id) { return comboAction(id, inspection_ && data_.lineup); }};
    if (current().allowFavorite) actions.favoriteChanged = [this] { reloadFavorites(); };
    inspector_.layout(character, frame, "inspect:" + detailKey(), actions, navigationFrame);
}

void ChessSelectionScreen::drawInspectedCharacter(UiRect content, UiRect footer, const char* back, int gap)
{
    controls_.button("close-inspector", UiGeometry::gridCell(footer, 0, 2, 1, {gap, 0}), back,
        [this] { closeInspection(); }, {.icon = Icon::Left});
    characterInspector(inspection_->character, content, UiGeometry::gridCell(footer, 1, 2, 1, {gap, 0}));
}

void ChessSelectionScreen::drawListInspection(int top, const char* back)
{
    if (!inspection_) return;
    panel(592, top, 672, 704 - top);
    UIRenderer::getInstance()->fillColor(line, 604, 640, 648, 1);
    drawInspectedCharacter({592, top, 672, 640 - top}, {604, 648, 648, 44}, back, 16);
}

void ChessSelectionScreen::drawItemDetails(UiRect frame)
{
    using namespace UiGeometry;
    panel(frame.x, frame.y, frame.w, frame.h);
    const auto& item = current();
    auto contentFrame = frame;
    const UiRect footer{frame.x + 12, frame.y + frame.h - 60, frame.w - 24, 52};
    const bool confirmHere = !data_.browseOnly && item.options.empty();
    if (confirmHere || inspection_)
    {
        takeBottom(contentFrame, 64);
        UIRenderer::getInstance()->fillColor(line, footer.x, footer.y - 6, footer.w, 1);
        if (inspection_)
        {
            drawInspectedCharacter(contentFrame, footer, data_.inspectionBackLabel.c_str(), 8);
            return;
        }
    }
    if (item.character)
    {
        characterInspector(*item.character, contentFrame);
    }
    else
    {
        auto body = inset(contentFrame, 12);
        const bool reward = data_.layout == ChessSelectionLayout::ItemReward;
        const auto header = takeTop(body, reward ? 152 : 78, 12);
        const int x = body.x, width = body.w, size = 22;
        image(item.image, { x, header.y, header.h, header.h });
        const int textX = x + header.h + 12, textWidth = width - header.h - 12;
        label(item.title, size, textX, header.y + (reward ? 16 : 2), ink, textWidth, 2);
        label(item.badge, 16, textX, header.y + (reward ? 72 : 54), item.accent, textWidth);
        if (reward)
            label(item.subtitle, 16, textX, header.y + 100, muted, textWidth, 2);
        else if (!item.subtitle.empty())
        {
            const auto subtitle = takeTop(body, 48);
            label(item.subtitle, 17, x, subtitle.y, muted, width, 2);
        }
        const auto drawRows = [&](std::span<const PanelTextSourceRow> rows, UiRect viewport)
        {
            viewport.w -= 20;
            const auto text = layoutPanelText(rows, viewport.w, Type::body, true);
            layoutDetails(viewport, text.height);
            details_->drawText(text.lines, detailKey());
        };
        const bool expandable = item.drawDetails || item.expandEffectRows;
        if (expandable && expandedCard_)
        {
            const auto action = takeBottom(body, 44, 12);
            if (item.drawDetails) item.drawDetails(body);
            else drawRows(item.effectRows, body);
            controls_.button("collapse:" + item.key, {action.x + action.w - 112, action.y, 112, action.h},
                "收起", [this] { expand(false); }, {.icon = Icon::Collapse});
        }
        else if (!item.effectRows.empty() && !item.expandEffectRows)
            drawRows(item.effectRows, body);
        else
        {
            const auto action = takeBottom(body, 44);
            const auto facts = takeTop(body, static_cast<int>((item.facts.size() + 1) / 2) * 56);
            for (int i = 0; i < static_cast<int>(item.facts.size()); ++i)
            {
                const int columnX = x + i % 2 * width / 2;
                const int top = facts.y + i / 2 * 56;
                label(item.facts[i].first, 15, columnX, top, muted, width / 2 - 8);
                label(item.facts[i].second, size, columnX, top + 21, ink, width / 2 - 8);
            }
            if (!item.memberHeads.empty())
            {
                const auto related = takeBottom(body, 84, 8);
                label("羈絆成員", 15, x, related.y, muted, width);
                for (int i = 0; i < std::min(6, int(item.memberHeads.size())); ++i)
                    asset("head", item.memberHeads[i], {x + i * width / 6, related.y + 24, width / 6 - 8, 48});
            }
            if (!item.summary.empty())
            {
                const PanelTextSourceRow summary{.text = item.summary, .spacingAfter = 6};
                drawRows(std::span(&summary, 1), {x, body.y + 8, width, body.h - 16});
            }
            if (item.comboId >= 0 || expandable)
            {
                UiAction open = item.comboId >= 0 ? comboAction(item.comboId) : UiAction([this] { expand(true); });
                controls_.button("expand:" + item.key, action, "詳細資料", std::move(open), {.icon = Icon::Right});
            }
        }
    }
    if (confirmHere) confirmationButton(footer, selected_);
}

void ChessSelectionScreen::layout()
{
    controls_.beginLayout();
    details_->links.beginLayout();
    detailsUsed_ = false;
    drawing_ = { };
    {
        auto recording = UIRenderer::getInstance()->record(drawing_);
        compose();
    }
    details_->setVisible(detailsUsed_);
    if (!inspector_.expanded()) inspectorBody_->setVisible(false);
    cards_->setVisible(grid_.scrollable && !visible_.empty());
    details_->links.endLayout();
    controls_.endLayout();
    if (auto saved = std::exchange(restore_, std::nullopt); saved && !saved->focus.empty())
    {
        const auto& key = saved->focus;
        if (key == "cards") cards_->focus();
        else if (key == "details") details_->focus();
        else if (auto* control = controls_.find(key); control && control->available()) control->focus();
        else if (auto* link = details_->links.find(key); link && link->available()) link->focus();
    }
}

void ChessSelectionScreen::resetDetails()
{
    details_->setVisible(false);
    revealHistory_.reset();
    hiddenTierScroll_.reset();
    restore_.reset();
    details_->scroll({ UiNavigation::First });
}

void ChessSelectionScreen::layoutDetails(UiRect viewport, int contentHeight)
{
    detailsUsed_ = true;
    details_->layout(viewport, { viewport.w, contentHeight });
    if (restore_) details_->scrollBy({0, restore_->detailScroll - details_->offset().y});
}

void ChessSelectionScreen::drawCards(UiRect viewport, auto drawItem, const UiPages* pages)
{
    const int first = pages ? pages->first() : 0;
    const int end = pages ? pages->end() : int(visible_.size());
    cards_->layoutChoices(viewport, end - first, grid_.rowStep, grid_.columns, grid_.gap);
    if (restore_) cards_->scrollBy({0, restore_->cardScroll - cards_->offset().y});
    if (auto position = std::exchange(revealCard_, std::nullopt)) cards_->reveal(*position);
    const auto draw = [&](int pos, UiRect frame, ControlState state) {
        controlSurface(frame, state);
        drawItem(*visible_[pos], frame, pos);
    };
    if (grid_.scrollable) return cards_->drawItems(selected_, draw);

    // Fixed choices are separate Tab stops, interleaved with their confirm buttons.
    for (int pos = first; pos < end; ++pos)
    {
        const auto frame = cards_->itemFrame(pos - first);
        auto state = controls_.place("card:" + visible_[pos]->key, frame, [this, pos] {
            if (hasKeyboardFocus() && selected_ == pos) confirmSelection();
            else select(pos);
        }, true).interaction();
        state.selected = selected_ == pos;
        draw(pos, frame, state);
    }
}

void ChessSelectionScreen::drawNeigongCard(const ChessSelectionItem& item, UiRect frame, int index)
{
    using namespace UiGeometry;
    const bool compact = neigongPages_.end() - neigongPages_.first() > grid_.columns;
    const bool dense = frame.h < 200;
    auto body = dense ? inset(frame, 10, 8) : inset(frame, compact || frame.w < 200 ? 12 : 16);
    const auto action = data_.browseOnly ? UiRect{} : takeBottom(body, inspection_ ? 24 : 46, 10);
    const bool narrow = body.w < 155;
    const int titleSize = narrow ? Type::body : Type::sectionTitle;
    if (compact)
    {
        const int side = dense ? (frame.h < 150 ? 44 : 64) : narrow ? 54 : 76;
        const auto header = takeTop(body, narrow ? 62 : side, dense ? 10 : 14);
        image(item.image, {header.x, header.y, side, side});
        const int x = header.x + side + 10, width = header.w - side - 10;
        label(item.title, titleSize, x, header.y + (narrow || dense ? 0 : 8), ink, width, dense ? 1 : 2);
        label(item.badge, Type::metadata, x, header.y + header.h - 18, item.accent, width);
        if (data_.browseOnly && !item.subtitle.empty())
            label(item.subtitle, Type::metadata, x + 42, header.y + header.h - 18, gold, width - 42);
    }
    else
    {
        const int side = std::min(body.w, 242);
        const auto art = takeTop(body, side, 14);
        image(item.image, {art.x + (art.w - side) / 2, art.y, side, side});
        const auto title = takeTop(body, narrow ? 48 : 26, 22);
        label(item.title, titleSize, title.x, title.y, ink, narrow ? title.w : title.w - 40);
        label(item.badge, Type::metadata, narrow ? title.x : title.x + title.w - 32,
            title.y + (narrow ? 26 : 3), item.accent, 32);
        if (data_.browseOnly && !item.subtitle.empty())
            controlLabel(takeBottom(body, 26, 8), item.subtitle, Type::metadata, gold);
    }
    UIRenderer::getInstance()->fillColor(line, body.x, body.y - (dense ? 5 : 8), body.w, 1);
    auto effects = layoutPanelText(item.effectRows, body.w, Type::body, true);
    if (effects.scrollHeight() > body.h)
        effects = layoutPanelText(item.effectRows, body.w, Type::metadata, true);
    if (effects.scrollHeight() > body.h)
    {
        const auto more = takeTop(body, 44);
        controls_.button("effects:" + item.key, more, "查看效果",
            chessInfoPopoverAction(more, {.title = item.title, .rows = item.effectRows}), {.icon = Icon::Eye});
    }
    else
    {
        for (const auto& mark : drawChessTermLines(effects.lines, body.x, body.y))
        {
            const auto key = std::format("term:{}:{}:{}", item.key, mark.sourceRow, mark.sourceOffset);
            controls_.place(key, mark.frame, chessGlossaryAction(mark.frame, mark.topic), true).topic = mark.topic;
        }
    }
    if (data_.browseOnly) return;
    if (index == selected_ && !inspection_) confirmationButton(action, index);
    else controlLabel(action, item.subtitle, narrow ? Type::metadata : Type::body, item.subtitleColor);
}

void ChessSelectionScreen::draw()
{
    UIRenderer::getInstance()->draw(drawing_);
}

void ChessSelectionScreen::compose()
{
    const int titleRight = ChessUiStyle::page(data_.title, { }, Type::sectionTitle);
    int headerCursorX = titleRight + 24;
    for (const auto& headerTab : data_.headerTabs)
    {
        const int tabW = std::max(88, Font::getTextDrawSize(headerTab.label) * 9 + (headerTab.icon ? 44 : 28));
        const UiRect tabFrame{ headerCursorX, 20, tabW, 44 };
        controls_.button("header:" + headerTab.label, tabFrame, headerTab.label, [this, &headerTab] {
            if (!headerTab.selected)
            {
                headerTab.choose();
                complete(-1);
            }
        }, {.icon = headerTab.icon, .selected = headerTab.selected});
        headerCursorX += tabW + 8;
    }
    const bool nested = inspection_ || expanded();
    const bool showBack = nested || !data_.backLabel.empty();
    if (!visible_.empty() && (!data_.headerNote.empty() || !data_.headerFacts.empty()))
    {
        const auto note = chessSelectionHeaderNoteBounds(data_.headerTabs.empty() ? titleRight : headerCursorX - 8, showBack);
        if (data_.headerFacts.empty())
        {
            if (note.w) label(data_.headerNote, Type::metadata, note.x, note.y, muted, note.w);
        }
        else
        {
            const int count = int(data_.headerFacts.size());
            for (int i = 0; i < count; ++i)
            {
                const auto& fact = data_.headerFacts[i];
                const auto cell = UiGeometry::gridCell({note.x, 20, note.w, 44}, i, count, 1, {24, 0});
                if (i) UIRenderer::getInstance()->fillColor(line, cell.x - 12, cell.y + 4, 1, 36);
                label(fact.label, Type::metadata, cell.x, cell.y + 2, muted, cell.w);
                label(fact.value, Type::body, cell.x, cell.y + 23, fact.color, cell.w);
            }
        }
    }
    if (showBack)
        controls_.button("back", {1080, 20, 168, 44}, nested ? "返回" : data_.backLabel,
            backAction(), {.icon = Icon::Left});
    if (visible_.empty())
    {
        panel(16, 80, 1248, 560);
        label(data_.headerNote.empty() ? "沒有符合的項目" : data_.headerNote, Type::body, 48, 124, muted, 1184);
        return;
    }
    switch (data_.layout)
    {
    case ChessSelectionLayout::Overview: return drawOverview();
    case ChessSelectionLayout::Tabbed: return drawTabbed();
    case ChessSelectionLayout::Talent: return drawTalent();
    case ChessSelectionLayout::ShortChoice: return drawChoice();
    case ChessSelectionLayout::Catalogue:
    case ChessSelectionLayout::Neigong:
    case ChessSelectionLayout::ItemReward: break;
    }
    const bool neigong = data_.layout == ChessSelectionLayout::Neigong;
    auto catalogue = chessSelectionCatalogueFrame(data_.layout, data_.browseOnly);
    if (!data_.headerSynergies.empty())
    {
        const UiRect synergyBar{ 16, 72, 1248, 84 };
        panel(synergyBar.x, synergyBar.y, synergyBar.w, synergyBar.h);
        label("潛在羈絆", 16, synergyBar.x + 12, synergyBar.y + 33, muted, 76);
        constexpr int columns = 12;
        constexpr int capacity = columns * 2;
        const UiRect chips{ synergyBar.x + 96, synergyBar.y + 4, synergyBar.w - 108, 76 };
        const int visible = std::min(capacity, static_cast<int>(data_.headerSynergies.size()));
        for (int i = 0; i < visible; ++i)
        {
            const auto& badge = data_.headerSynergies[i];
            const auto chip = UiGeometry::gridCell(chips, i, columns, 2, { 4, 0 });
            if (i == capacity - 1 && data_.headerSynergies.size() > capacity)
            {
                controls_.button("overflow", chip, std::format("+{}", data_.headerSynergies.size() - i),
                    comboAction(-1), {.icon = Icon::More});
                break;
            }
            auto& ctrl = controls_.button(std::format("combo:{}", badge.comboId), chip, "", comboAction(badge.comboId));
            for (const auto& row : badge.tooltip)
            {
                if (!ctrl.tooltip.empty()) ctrl.tooltip += "\n";
                ctrl.tooltip += row.text;
            }
            badge.draw(chip, 20);
        }
        catalogue = { 16, 162, 1248, 478 };
    }
    const bool showDetails = !neigong || inspection_;
    const auto inspectionFrame = showDetails ? UiGeometry::takeRight(catalogue, 360, 16) : UiRect{};
    panel(catalogue.x, catalogue.y, catalogue.w, catalogue.h);
    int tabX = 32;
    const auto tab = [&](const std::string& caption, const std::string& category)
    {
        UiRect frame{ tabX, catalogue.y + 12, std::max(64, Font::getTextDrawSize(caption) * 8 + 28), 44 };
        if (category_ == category)
        {
            UIRenderer::getInstance()->fillColor(gold, frame.x + 8, frame.y + 40, frame.w - 16, 2);
        }
        controls_.button("category:" + category, frame, caption, [this, category]
            {
                category_ = category;
                filter();
            });
        tabX += frame.w + 4;
    };
    const bool hasCategories = categories_.size() > 1 && (!neigong || data_.cards.size() > chessNeigongSingleRow);
    if (hasCategories)
    {
        tab("全部", {});
        for (const auto& category : categories_) tab(category, category);
    }
    if (neigong)
    {
        neigongPages_.layout(int(visible_.size()), chessNeigongPageSize(data_.browseOnly), UiPages::Fill::Balanced);
        neigongPages_.reveal(selected_);
        const int slots = chessNeigongGridSlots(neigongPages_);
        grid_ = chessSelectionGrid(data_.layout, data_.browseOnly, slots);
        const bool paged = neigongPages_.count() > 1;
        if (paged)
        {
            const auto caption = std::format("共 {} 門　{}", visible_.size(), neigongPages_.caption());
            const int pagerWidth = displayTextAdvance(caption, Type::body) + 104;
            drawChessPager({catalogue.x + catalogue.w - 16 - pagerWidth, catalogue.y + 12, pagerWidth, 44},
                neigongPages_, "neigong", controls_.panelButtons(),
                [this](std::string) { select(neigongPages_.first()); }, caption);
        }
        auto cards = UiGeometry::inset(catalogue, 16);
        if (hasCategories || paged) UiGeometry::takeTop(cards, 54);
        const int width = std::min(cards.w, grid_.columns * 402 - grid_.gap.w);
        const int rows = (slots + grid_.columns - 1) / grid_.columns;
        const int height = rows * grid_.rowStep - grid_.gap.h;
        drawCards({cards.x + (cards.w - width) / 2, cards.y + (cards.h - height) / 2, width, height},
            [this](const auto& item, UiRect frame, int i) { drawNeigongCard(item, frame, i); }, &neigongPages_);
        if (inspection_) drawItemDetails(inspectionFrame);
        if (data_.lineup) drawLineupStrip();
        return;
    }
    UiRect cards = hasCategories
        ? UiRect{ catalogue.x + 16, catalogue.y + 70, catalogue.w - 52, catalogue.h - 86 }
        : UiRect{ catalogue.x + 16, catalogue.y + 16, catalogue.w - 52, catalogue.h - 32 };
    const bool singleRow = data_.layout == ChessSelectionLayout::ItemReward && int(data_.cards.size()) <= grid_.columns;
    if (singleRow)
    {
        const int height = grid_.rowStep - grid_.gap.h;
        cards.y += (cards.h - height) / 2;
        cards.h = height;
    }
    drawCards(cards, [&](const ChessSelectionItem& item, UiRect frame, int) {
        if (data_.layout == ChessSelectionLayout::ItemReward)
            return drawItemReward(item, frame, singleRow);
        image(item.image, {frame.x + 12, frame.y + 8, 60, 64});
        const bool banned = item.character && item.character->banned;
        if (banned) bannedOutline(frame);
        if (item.allowFavorite && item.character && Save::getInstance()->chessFavorites().contains(item.character->roleId))
            asset("chess-preparation", iconId(Icon::BookmarkFilled), {frame.x + frame.w - 32, frame.y + 8, 24, 24});
        label(item.badge, 15, frame.x + 84, frame.y + 16, item.accent, 108, 2);
        label(item.title, 19, frame.x + 12, frame.y + 80, item.character ? item.accent : ink, frame.w - 24);
        label(banned ? "已封禁 · 本局永久" : item.subtitle, 14, frame.x + 12, frame.y + 106,
            banned ? negative : data_.shopMode ? gold : item.subtitleColor, frame.w - 24);
    });
    drawItemDetails(inspectionFrame);
    if (data_.lineup) drawLineupStrip();
    else if (!current().options.empty()) drawOptions();
}

void ChessSelectionScreen::previewOption()
{
    const auto& item = current();
    const auto option = std::ranges::find(item.options, item.choiceId, &ChessSelectionOption::choiceId);
    assert(option != item.options.end());
    // Always project from the live lineup, including when switching options in the inspector.
    auto projected = std::make_unique<ChessSessionState>(*item.comboSource.state);
    auto character = option->project(*projected);
    inspection_.emplace(std::format("preview:{}", item.choiceId), std::move(character), -1, std::move(projected));
    inspector_.reset();
}

void ChessSelectionScreen::drawOptions()
{
    using namespace UiGeometry;
    const auto& item = current();
    const UiRect strip{16, 648, 1248, 64};
    panel(strip.x, strip.y, strip.w, strip.h);
    auto row = inset(strip, 12, 10);
    const auto confirm = takeRight(row, 208, 12);
    const auto preview = takeRight(row, 154, 16);
    auto choices = takeRight(row, row.w - 200, 12);
    label(item.optionLabel, Type::body, row.x, row.y + (item.optionNote.empty() ? 13 : 1), gold, row.w);
    label(item.optionNote, Type::metadata, row.x, row.y + 25, context, row.w);
    const int count = int(item.options.size());
    choices.w = std::min(choices.w, count * 160 - 8);
    for (int i = 0; i < count; ++i)
    {
        const auto& option = item.options[i];
        controls_.button(std::format("option:{}", option.choiceId), gridCell(choices, i, count, 1, {8, 0}),
            option.label, [this, id = option.choiceId] {
                visible_[selected_]->choiceId = id;
                if (inspection_) previewOption();
            },
            {.selected = option.choiceId == item.choiceId, .tooltip = option.tooltip});
    }
    if (!inspection_)
        controls_.button("preview", preview, data_.previewLabel, [this] { previewOption(); }, {.icon = Icon::Eye});
    confirmationButton(confirm, selected_);
}

void ChessSelectionScreen::drawOverview()
{
    panel(16, 80, 276, 624);
    const UiRect viewport{28, 92, 232, 600};
    const bool browse = data_.browseOnly;
    drawCards(viewport, [&](const ChessSelectionItem& item, UiRect area, int) {
        if (!data_.browseOnly)
        {
            image(item.image, {area.x + 6, area.y + 5, 34, 34});
            const int badgeX = area.x + area.w - 56;
            if (item.badgeIcon)
                asset("chess-preparation", iconId(*item.badgeIcon), {badgeX - 24, area.y + 12, 20, 20}, false, item.accent);
            label(item.title, Type::body, area.x + 48, area.y + 13, item.badgeIcon ? muted : ink,
                badgeX - area.x - (item.badgeIcon ? 76 : 56));
            label(item.badge, Type::metadata, badgeX, area.y + 14, item.accent, 48);
            return;
        }
        image(item.image, {area.x + 8, area.y + 8, 36, 36});
        label(item.title, 20, area.x + 54, area.y + 6, item.accent, area.w - 62);
        label(item.badge, 16, area.x + 54, area.y + 32, item.accent, area.w - 62);
    });

    auto& item = *visible_[selected_];
    item.prepareOverview();
    const int width = browse ? (inspection_ ? 276 : 960) : 536;
    panel(304, 80, width, 624);
    if (!data_.browseOnly) panel(852, 80, 412, 624);
    image(item.image, {324, 96, 48, 48});
    label(item.title, 28, 388, 104, gold, chessSelectionOverviewTitleWidth(width));
    if (data_.browseOnly)
    {
        if (!inspection_) label(item.badge + " · " + item.subtitle, 20, 900, 110, item.accent, 336);
        constexpr int bodyTop = 174;
        const int bodyBottom = viewport.y + viewport.h;
        drawOverviewBody({324, bodyTop, width - 40, bodyBottom - bodyTop}, 20);
        drawListInspection(80, "返回羈絆");
    }
    else
    {
        UIRenderer::getInstance()->fillColor(line, 864, 640, 388, 1);
        if (!inspection_) label(item.badge, Type::body, 1060, 110, item.accent, 176);
        label(item.subtitle, Type::body, 324, 152, muted, 500);
        drawOverviewBody({324, 190, inspection_ ? width - 28 : 920, 448}, Type::body);
        const UiRect footer{864, 648, 388, 44};
        if (inspection_) drawInspectedCharacter({852, 80, 412, 560}, footer, "返回獎勵", 12);
        else confirmationButton(footer, selected_);
    }
}

void ChessSelectionScreen::drawTabbed()
{
    panel(16, 76, 1248, 64);
    const int count = static_cast<int>(data_.cards.size());
    const UiRect tabs{ 24, 84, 1232, 52 };
    for (int i = 0; i < count; ++i)
        controls_.button("tab:" + data_.cards[i].key, UiGeometry::gridCell(tabs, i, count, 1, { 6, 0 }), data_.cards[i].title, [this, i]
            {
                select(i);
            },
            { .selected = selected_ == i });

    panel(16, 148, inspection_ ? 564 : 1248, 556);
    const auto& item = current();
    if (!item.subtitle.empty() && !inspection_) label(item.subtitle, 18, 40, 168, muted, 1180);
    const int top = item.subtitle.empty() || inspection_ ? 168 : 206;
    drawOverviewBody({40, top, inspection_ ? 520 : 1200, 686 - top}, 20);
    drawListInspection(148, "返回列表");
}

void ChessSelectionScreen::drawOverviewBody(UiRect frame, int fontSize)
{
    auto& item = *visible_[selected_];
    struct Row
    {
        int y, height{};
        PanelTextLayout text;
    };
    struct Column
    {
        int tableWidth, height = 3;
        std::vector<Row> rows;
    };
    constexpr int headingHeight = 34, gap = 8;
    const bool comboOverview = data_.browseOnly && data_.layout == ChessSelectionLayout::Overview;
    int headingSpace{}, contentHeight{};
    std::vector<Column> columns;
    for (int i = 0; i < int(item.overview.size()); ++i)
    {
        const auto& column = item.overview[i];
        auto& layout = columns.emplace_back(std::min(column.width - Spacing::padding, frame.w - Spacing::gap));
        if (comboOverview && inspection_ && inspection_->column != i) continue;
        for (const auto& row : column.visibleRows())
        {
            if (row.heading && !layout.rows.empty()) layout.height += Spacing::gap;
            auto& cell = layout.rows.emplace_back(layout.height);
            if (row.tier)
            {
                cell.text = layoutPanelText(row.tier->effects, layout.tableWidth - 2 * tierPadding, Type::body, true);
                cell.height = row.tier->kind == ChessOverviewTier::Kind::History ? 44
                    : 2 * tierPadding + tierHeadingHeight + cell.text.height;
            }
            else if (row.synergies)
            {
                const int perLine = (column.width - 80) / 90;
                cell.height = row.synergies->empty() ? 32 : (int(row.synergies->size()) + perLine - 1) / perLine * 40;
            }
            else
            {
                auto detail = row.detail;
                if (!row.cells && detail.text.empty()) detail.text = row.text;
                detail.wrapping = DisplayTextWrapping::Prose;
                detail.spacingAfter = row.cells ? 4 : gap;
                const int width = row.cells ? overviewCells(layout.tableWidth).width(1) - 8 : column.width - (row.inspect ? 48 : 16);
                const int size = row.cells ? (row.heading ? Type::metadata : Type::body) : fontSize;
                if (!detail.text.empty())
                    cell.text = layoutPanelText(std::span(&detail, 1), width, size, !row.cells && !inspection_);
                cell.height = row.cells ? (row.heading ? headingHeight : std::max(52, cell.text.height + 12))
                                        : cell.text.height + (row.heading ? 2 : 6);
            }
            layout.height += cell.height + gap;
            if (row.cells && row.heading && layout.rows.size() == 1) headingSpace = layout.height;
        }
        if (headingSpace) layout.height -= gap;
        contentHeight = std::max(contentHeight, layout.height);
    }
    auto viewport = frame;
    UiGeometry::takeTop(viewport, headingSpace);
    const float previousScroll = details_->offset().y;
    layoutDetails(viewport, contentHeight - headingSpace);
    // Inspecting a member hides the tier column and can clamp its longer scroll range.
    if (comboOverview && inspection_)
    {
        if (previousScroll > details_->maximum().y) hiddenTierScroll_ = previousScroll;
        else if (previousScroll < details_->maximum().y) hiddenTierScroll_.reset();
    }
    else if (const auto saved = std::exchange(hiddenTierScroll_, std::nullopt))
        details_->scrollBy({0, *saved - details_->offset().y});
    if (const auto top = std::exchange(revealHistory_, std::nullopt))
    {
        // Reveal as much history as fits without scrolling its toggle out of view.
        const int target = std::min(*top, columns.back().height - viewport.h);
        details_->scrollBy({0, std::max(0.f, target - details_->offset().y)});
    }
    auto* renderer = UIRenderer::getInstance();
    int x = frame.x;
    for (int i = 0; i < static_cast<int>(columns.size()); ++i)
    {
        if (inspection_ && inspection_->column != i) continue;
        auto& column = item.overview[i];
        const auto& layout = columns[i];
        const int width = column.width;
        // Keep short lineup and synergy lists visible while the longer column scrolls.
        const bool clampColumn = headingSpace || comboOverview;
        const int offset = clampColumn ? std::min(int(details_->offset().y), std::max(0, layout.height - frame.h))
                                       : int(details_->offset().y);
        int heading = -1;
        renderer->pushClip(viewport);
        for (int j = 0; j < int(layout.rows.size()); ++j)
        {
            const auto& row = column.rows[j];
            const auto& content = layout.rows[j];
            const int y = frame.y + content.y - offset;
            if (row.tier)
            {
                const UiRect area{x, y, layout.tableWidth, content.height};
                if (!UiGeometry::intersection(area, viewport)) continue;
                const auto key = std::format("tier:{}:{}", item.key, j);
                if (row.tier->kind == ChessOverviewTier::Kind::History)
                {
                    auto& toggle = details_->link(key, area, [this, &column, top = content.y] {
                        column.showReplaced = !column.showReplaced;
                        if (column.showReplaced) revealHistory_ = top;
                    });
                    controlSurface(area, toggle.interaction());
                }
                drawOverviewTier(row, area, content.text, *details_, key, column.showReplaced);
                continue;
            }
            if (row.cells && row.heading && y < viewport.y)
            {
                heading = j;
                continue;
            }
            const auto synergyControl = [&](int id, UiRect area) -> ChessPanelControl&
            {
                auto& target = details_->link(std::format("combo:{}:{}:{}:{}", item.key, i, j, id),
                    area, comboAction(id));
                controlSurface(area, target.interaction());
                return target;
            };
            if (row.synergies)
            {
                label(row.text, fontSize, x, y, row.color, 60);
                const int perLine = (width - 80) / 90;
                for (int n = 0; n < static_cast<int>(row.synergies->size()); ++n)
                {
                    const auto& entry = (*row.synergies)[n];
                    const UiRect area{ x + 64 + n % perLine * 90, y - 3 + n / perLine * 40, 88, 38 };
                    auto& badge = synergyControl(entry.id, area);
                    badge.tooltip = entry.tooltip;
                    drawChessCharacterSynergyIcon(entry, area);
                }
                continue;
            }
            const UiRect area = row.cells ? UiRect{x, y, layout.tableWidth, content.height}
                                          : UiRect{x, y - 3, width - 20, content.height + 6};
            if (row.inspect)
            {
                const auto key = std::format("row:{}:{}:{}", item.key, i, j);
                auto state = details_->link(key, area, [this, key, i, &row] {
                    inspection_.emplace(key, row.inspect(), i);
                    inspector_.reset();
                }).interaction();
                state.selected = inspection_ && inspection_->key == key;
                controlSurface(area, state);
                if (!row.cells) label("›", fontSize, area.x + area.w - 20, y, context, 20);
            }
            if (row.cells)
            {
                if (row.cells->comboId >= 0) synergyControl(row.cells->comboId, area);
                drawOverviewCells(row, area, content.text);
                continue;
            }
            for (const auto& line : content.text.lines)
            {
                const int lineY = y + line.y;
                if (lineY >= frame.y + frame.h || lineY + line.fontSize <= frame.y) continue;
                const auto marks = drawChessTermLine(line, x + (row.inspect ? 6 : 0), lineY, row.color);
                if (!marks.empty()) details_->addTerms(marks, std::format("{}:{}:{}", detailKey(), i, j));
            }
        }
        renderer->popClip();
        if (heading >= 0)
            drawOverviewCells(column.rows[heading], {x, viewport.y - gap - headingHeight, layout.tableWidth, headingHeight},
                layout.rows[heading].text);
        x += width;
    }
    details_->drawScrollbars();
}

void ChessSelectionScreen::drawTalent()
{
    // Fixed 1280x720 canvas; 5-6 talents fit cleanly without scrolling and 7+ scroll smoothly.
    auto* renderer = UIRenderer::getInstance();
    panel(16, 80, 336, 624);
    const bool listOverflows = int(visible_.size()) * grid_.rowStep - grid_.gap.h > 600;
    const UiRect listViewport{28, 92, listOverflows ? 296 : 312, 600};
    drawCards(listViewport, [&](const ChessSelectionItem& item, UiRect frame, int index) {
        const bool isSelected = selected_ == index;
        const UiRect thumb{frame.x + 12, frame.y + 10, 68, 68};
        renderer->fillRoundedRect(detailFill, thumb.x, thumb.y, thumb.w, thumb.h, Spacing::controlCorner);
        loadedAsset(item.image.group, item.image.id, {thumb.x + 1, thumb.y + 1, thumb.w - 2, thumb.h - 2});
        renderer->drawRoundedRect(isSelected ? Color{gold.r, gold.g, gold.b, 160} : line,
            thumb.x, thumb.y, thumb.w, thumb.h, Spacing::controlCorner);
        const int textX = frame.x + 92;
        const int textW = frame.w - (isSelected ? 118 : 102);
        label(item.title, 22, textX, frame.y + 16, isSelected ? gold : ink, textW);
        if (!item.subtitle.empty())
            label(item.subtitle, 15, textX, frame.y + 48, isSelected ? ink : muted, textW);
        if (isSelected)
            asset("chess-preparation", iconId(Icon::Right), {frame.x + frame.w - 24, frame.y + 36, 16, 16}, false, gold);
    });

    const auto& item = current();
    panel(364, 80, 900, 624);
    // Hero banner header with framed emblem, archetype pill, and plain-language summary.
    renderer->fillRoundedRect({38, 33, 28, 120}, 365, 81, 898, 174, Spacing::panelCorner);
    renderer->fillColor(line, 388, 255, 852, 1);

    const UiRect heroArt{388, 98, 138, 138};
    renderer->fillRoundedRect(detailFill, heroArt.x, heroArt.y, heroArt.w, heroArt.h, Spacing::controlCorner);
    loadedAsset(item.image.group, item.image.id, {heroArt.x + 2, heroArt.y + 2, heroArt.w - 4, heroArt.h - 4});
    renderer->drawRoundedRect({gold.r, gold.g, gold.b, 145}, heroArt.x, heroArt.y, heroArt.w, heroArt.h, Spacing::controlCorner);

    label(item.title, 30, 550, 102, gold, 320);
    if (!item.subtitle.empty())
    {
        const int titleW = Font::getTextDrawSize(item.title) * 30 / 2;
        const int pillX = 550 + titleW + 16;
        const int pillTextW = Font::getTextDrawSize(item.subtitle) * 15 / 2;
        const int pillW = std::min(1240 - pillX, pillTextW + 20);
        if (pillW > 36)
        {
            renderer->fillRoundedRect({gold.r, gold.g, gold.b, 26}, pillX, 106, pillW, 28, Spacing::controlCorner);
            renderer->drawRoundedRect({gold.r, gold.g, gold.b, 90}, pillX, 106, pillW, 28, Spacing::controlCorner);
            label(item.subtitle, 15, pillX + 10, 112, gold, pillW - 20);
        }
    }
    label(item.summary, 19, 550, 150, ink, 690, 3, 8);

    if (item.talent)
    {
        const auto frame = chessTalentSelectionTableFrame;
        const int height = item.talent->height;
        if (height <= frame.h)
            item.talent->draw(frame.x, frame.y);
        else
        {
            layoutDetails(frame, height);
            const auto clip = details_->clipContent();
            item.talent->draw(frame.x, frame.y - int(details_->offset().y));
        }
    }

    renderer->fillColor(line, 388, 630, 852, 1);
    label("↑↓ 切換天賦 · 選定後本局生效", 16, 388, 658, muted, 520);
    confirmationButton({936, 642, 304, 48}, selected_);
}

void ChessSelectionScreen::drawChoice()
{
    UiRect choices{16, 80, 1248, 560};
    if (inspection_) drawItemDetails(UiGeometry::takeRight(choices, 360, 16));
    panel(choices.x, choices.y, choices.w, choices.h);
    const bool hasItem = std::ranges::any_of(visible_, [](const auto* choice) { return choice->image.group == "item"; });
    drawCards(UiGeometry::inset(choices, 16, 28), [&](const ChessSelectionItem& item, UiRect frame, int index) {
        auto body = UiGeometry::inset(frame, 16, 12);
        std::optional<UiRect> cardConfirm;
        if (!inspection_ && !data_.browseOnly)
        {
            cardConfirm = UiGeometry::takeBottom(body, 48, 12);
        }
        const auto art = UiGeometry::takeTop(body, hasItem ? 208 : 128, 24);
        const int side = item.image.group == "item" ? art.h : 128;
        image(item.image, {art.x + (hasItem ? (art.w - side) / 2 : 0), art.y + (art.h - side) / 2, side, side});
        const auto title = UiGeometry::takeTop(body, 24, 20);
        label(item.title, 24, title.x + 4, title.y, item.accent, title.w - 8);
        const auto subtitle = UiGeometry::takeTop(body, 38, 20);
        label(item.subtitle, 18, subtitle.x, subtitle.y, muted, subtitle.w, 2);
        label(item.summary, 20, body.x, body.y, ink, body.w, std::min(6, (body.h + 6) / 26), 6);
        if (cardConfirm) confirmationButton(*cardConfirm, index);
    });
    if (data_.lineup) drawLineupStrip();
}

void ChessSelectionScreen::drawLineupStrip()
{
    assert(data_.lineup);
    const auto& panelData = *data_.lineup;
    const auto& lineup = panelData.context;
    auto* renderer = UIRenderer::getInstance();

    // Match the symmetric 16px horizontal margin of the selection header and card panel above.
    constexpr UiRect strip{ 16, 648, 1248, 64 };
    panel(strip.x, strip.y, strip.w, strip.h);
    renderer->drawRoundedRect({ gold.r, gold.g, gold.b, 64 }, strip.x, strip.y, strip.w, strip.h, Spacing::panelCorner);

    const UiRect drawerFrame{strip.x + strip.w - 154, strip.y + 10, 140, 44};
    const auto drawerAction = [this](int tab) -> UiAction {
        return [this, tab](UiFlow ui) -> UiTask<> {
            const auto& panel = *data_.lineup;
            co_await runChessSelection(ui, chessLineupSelection(*panel.session, panel.context, tab));
        };
    };
    controls_.button("drawer", drawerFrame, "查看陣容", drawerAction(panelData.defaultDrawerTab),
        {.icon = Icon::Eye, .action = true});

    // Top 3 current synergies placed left of the drawer button.
    const int shownSynergies = std::min(3, static_cast<int>(lineup.synergies.size()));
    int rightBound = drawerFrame.x - 10;
    for (int i = shownSynergies - 1; i >= 0; --i)
    {
        const auto& syn = lineup.synergies[i];
        const auto& text = syn.count;
        const int pillW = 78;
        const UiRect pill{ rightBound - pillW, strip.y + 13, pillW, 38 };
        rightBound = pill.x - 6;

        auto& synControl = controls_.place(std::format("lineup:combo:{}", syn.comboId), pill,
            comboAction(syn.comboId, true), true);
        if (!synControl.infoCard)
        {
            const auto& session = *panelData.session;
            const auto& combo = comboDefinition(session.content(), syn.comboId);
            ChessComboBadge badge(combo, evaluateChessComboProgress(session.state(), session.content(), combo));
            synControl.infoCard = ChessInfoCardContent{
                .title = std::format("{} · {}", text, syn.active ? "已啟動" : "未啟動"),
                .titleColor = syn.active ? positive : muted, .rows = std::move(badge.tooltip)};
        }
        auto state = synControl.interaction();
        state.selected = syn.active;
        controlSurface(pill, state);
        drawChessCharacterSynergyIcon({.value = text, .imageGroup = "chess-synergies",
            .imageId = syn.iconId, .active = syn.active}, pill);
    }

    // Keep the outer panel flush with the 16px margins above; on WASM convert #fs-btn bounds to logical UI coordinates.
#ifdef __EMSCRIPTEN__
    const int fsClearX = EM_ASM_INT({
        var btn = document.getElementById('fs-btn');
        var canvas = document.getElementById('canvas');
        if (!btn || !canvas) return 0;
        var br = btn.getBoundingClientRect();
        var cr = canvas.getBoundingClientRect();
        if (br.width <= 0 || cr.width <= 0 || br.bottom <= cr.top || br.top >= cr.bottom) return 0;
        var overlapPx = br.right - cr.left;
        return overlapPx > 0 ? Math.ceil(overlapPx * $0 / cr.width) + 12 : 0;
    }, Engine::getInstance()->getUIWidth());
    int x = std::max(strip.x + 16, fsClearX);
#else
    int x = strip.x + 16;
#endif
    label("出戰", 13, x, strip.y + 12, muted, 44);
    label(std::format("{}/{}", lineup.deployed.size(), lineup.deployedLimit), 15, x, strip.y + 32, gold, 48);
    x += 52;

    constexpr int chipW = 46, chipH = 48, chipGap = 6, chipY = strip.y + 8, moreW = 40;
    const auto drawUnitChip = [&](const ChessRewardLineupUnit& unit)
    {
        const UiRect frame{x, chipY, chipW, chipH};
        const auto key = std::format("lineup:piece:{}", unit.instanceId);
        const bool selected = inspection_ && inspection_->key == key;
        auto& unitControl = controls_.place(key, frame, [this, key, selected, id = unit.instanceId] {
            closeInspection();
            if (!selected) inspection_.emplace(key, chessLineupCharacter(*data_.lineup->session, id));
        }, true);
        if (selected) unitControl.infoCard.reset();
        else unitControl.infoCard = ChessInfoCardContent{.title = std::format("{} · {}費 · {}星", unit.name, unit.cost, unit.star),
            .description = unit.equipmentNames(), .titleColor = chessPieceTierColor(unit.cost)};
        unitControl.touchOpenLabel = selected ? "" : "查看棋子";

        auto state = unitControl.interaction();
        state.selected = selected;
        controlSurface(frame, state);

        asset("head", unit.headId, { frame.x + 7, frame.y + 5, 32, 32 });
        renderer->fillColor(chessPieceTierColor(unit.cost), frame.x + 2, frame.y + frame.h - 3, frame.w - 4, 2);

        const std::string stars = std::format("{}★", unit.star);
        renderer->fillColor({ 18, 16, 14, 200 }, frame.x + 2, frame.y + 2, 22, 13);
        label(stars, 11, frame.x + 3, frame.y + 2, gold, 22);

        if (unit.weaponItemId >= 0) renderer->fillColor(gold, frame.x + frame.w - 17, frame.y + frame.h - 11, 6, 6);
        if (unit.armorItemId >= 0) renderer->fillColor(gold, frame.x + frame.w - 9, frame.y + frame.h - 11, 6, 6);
    };

    const int right = rightBound - 8;
    int remaining = int(lineup.deployed.size() + lineup.bench.size());
    const auto fits = [&](int start) { return start + chipW + (remaining > 1 ? chipGap + moreW : 0) <= right; };
    const auto drawUnits = [&](const auto& units) {
        for (const auto& unit : units)
        {
            if (!fits(x)) break;
            drawUnitChip(unit);
            x += chipW + chipGap;
            --remaining;
        }
    };
    drawUnits(lineup.deployed);
    constexpr int benchLabelWidth = 48;
    if (!lineup.bench.empty() && remaining == int(lineup.bench.size()) && fits(x + benchLabelWidth))
    {
        renderer->fillColor(line, x + 2, strip.y + 14, 1, 36);
        label("候補", 13, x + 10, strip.y + 12, muted, 36);
        label(std::to_string(lineup.bench.size()), 15, x + 18, strip.y + 32, muted, 28);
        x += benchLabelWidth;
        drawUnits(lineup.bench);
    }
    if (remaining && x + moreW <= right)
    {
        controls_.button("more", {x, chipY, moreW, chipH}, std::format("+{}", remaining), drawerAction(0),
            {.tooltip = std::format("其餘 {} 枚棋子", remaining)});
    }
}

void ChessSelectionScreen::confirmationButton(UiRect frame, int index)
{
    assert(!inspection_ || inspection_->projected);
    const auto& item = *visible_[index];
    auto label = item.actionLabel.empty() ? data_.actionLabel : item.actionLabel;
    if (data_.layout == ChessSelectionLayout::Talent && item.actionLabel.empty()) label += " · " + item.title;
    const bool secondary = !item.secondaryActionLabel.empty();
    if (secondary)
    {
        const auto left = UiGeometry::gridCell(frame, 0, 2, 1, {8, 0});
        frame = UiGeometry::gridCell(frame, 1, 2, 1, {8, 0});
        assert(data_.chooseSecondary);
        controls_.button("secondary:" + item.key, left, item.secondaryActionLabel, [this, index] {
            if (index != selected_) select(index);
            data_.chooseSecondary();
            complete(current().choiceId);
        }, {.primary = true});
    }
    controls_.button("confirm:" + item.key, frame, label, [this, index] {
        if (index != selected_) select(index);
        complete(current().choiceId);
    }, {.primary = !secondary && selected_ == index, .action = secondary || selected_ != index, .enabled = item.actionEnabled});
}

Widget::PointerResult ChessSelectionScreen::onPointerEvent(const PointerEvent& event)
{
    if (event.phase != PointerPhase::Wheel || visible_.empty()) return PointerResult::Ignored;
    if (data_.layout == ChessSelectionLayout::Neigong && !inspection_ && event.wheel.y
        && chessSelectionCatalogueFrame(data_.layout, data_.browseOnly).contains(event.uiPosition)
        && neigongPages_.turn(event.wheel.y > 0 ? -1 : 1))
    {
        select(neigongPages_.first());
        focusChild(-1);
        return PointerResult::Handled;
    }
    if (inspectorBody_->getVisible() && inspectorFrame_.contains(event.uiPosition)) inspectorBody_->wheel(event.wheel);
    return PointerResult::Handled;
}

bool ChessSelectionScreen::onNavigate(UiNavigation navigation)
{
    if (navigation.repeated) return true;
    if (visible_.empty() || navigation.action == UiNavigation::Next || navigation.action == UiNavigation::Previous)
    {
        // The detail and card scroll areas precede the header in child order.
        if (grid_.scrollable && !focusedChild() && navigation.action == UiNavigation::Next) cards_->focus();
        return navigateFocus(navigation);
    }
    if (navigation.isScrollKey())
    {
        if (data_.layout == ChessSelectionLayout::Neigong && !inspection_)
        {
            select(navigation.isPage() ? neigongPages_.pageTarget(selected_, navigation.step())
                                       : navigation.step() < 0 ? 0 : int(visible_.size()) - 1);
            focusChild(-1);
            return true;
        }
        if (focusedChild() == cards_ && cards_->maximum().y > 0) return cards_->scroll(navigation);
        if (inspectorBody_->getVisible() && inspectorBody_->routeScrollKey(navigation)) return true;
        if (details_->getVisible() && details_->maximum().y > 0) return details_->scroll(navigation);
        if (grid_.scrollable && cards_->maximum().y > 0) return cards_->scroll(navigation);
        return expanded() || navigation.isPage();
    }
    if (expanded()) return true;
    if (!navigation.dx() && !navigation.dy()) return false;
    select(std::clamp(selected_ + navigation.step(grid_.columns), 0, int(visible_.size()) - 1));
    if (grid_.scrollable)
    {
        revealCard_ = selected_;
        cards_->focus();
    }
    else focusChild(-1);
    return true;
}

void ChessSelectionScreen::confirmSelection()
{
    if (visible_.empty() || expanded() || (inspection_ && !inspection_->projected) || data_.layout == ChessSelectionLayout::Tabbed) return;
    const auto& item = current();
    if (!data_.browseOnly)
    {
        if (item.actionEnabled && item.secondaryActionLabel.empty()) complete(item.choiceId);
    }
    else if (item.character || item.drawDetails || item.expandEffectRows)
        expand(true);
}

void ChessSelectionScreen::closeInspection()
{
    inspection_.reset();
    expandedCard_ = false;
    inspector_.reset();
}

UiTask<> ChessSelectionScreen::dismissSelection(UiFlow ui)
{
    if (inspection_ && inspector_.expanded()) inspector_.reset();
    else if (inspection_) closeInspection();
    else if (expanded()) expand(false);
    else if (!data_.backLabel.empty())
    {
        if (data_.backConfirmation && !co_await confirmChessAction(ui, *data_.backConfirmation)) co_return;
        complete(-1);
    }
}

void ChessSelectionScreen::reloadFavorites()
{
    if (!data_.favoriteLineup) return;
    const auto active = std::ranges::find(data_.headerTabs, true, &ChessSelectionHeaderTab::selected);
    assert(active != data_.headerTabs.end());
    active->choose();
    complete(-1);
}

UiAction ChessSelectionScreen::comboAction(int comboId, bool lineup)
{
    auto source = lineup ? ChessComboBrowseData{&data_.lineup->session->content(), &data_.lineup->session->state()}
                         : current().comboSource;
    if (inspection_ && inspection_->projected) source.state = inspection_->projected.get();
    assert(source.content);
    return [this, source, comboId](UiFlow ui) mutable -> UiTask<> {
        if (!data_.favoriteLineup)
        {
            co_await showChessComboOverview(ui, source, comboId);
            co_return;
        }
        source.favorites = true;
        auto* save = Save::getInstance();
        const auto before = save->chessFavorites();
        co_await showChessComboOverview(ui, source, comboId);
        if (save->chessFavorites() != before) reloadFavorites();
    };
}

} // namespace KysChess
