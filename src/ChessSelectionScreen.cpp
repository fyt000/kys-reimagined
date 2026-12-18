#include "ChessSelectionScreen.h"
#include "BattlefieldData.h"
#include "ChessBattleMapDefinition.h"
#include "ChessCharacterUi.h"
#include "ChessUiCommon.h"
#include "DisplayText.h"
#include "GameUtil.h"
#include "Save.h"
#include "UiGeometry.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include <algorithm>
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
    : UiScreen(data.layout == ChessSelectionLayout::CharacterDialog ? UiLayer::Dialog : UiLayer::Screen),
      data_(std::move(data)),
      details_(addChild<UiScrollArea>(UiScrollArea::Keys::Pages)),
      cards_(addChild<CardScrollArea>(*this)),
      controls_(*this, 2), detailControls_(*details_)
{
    assert(!data_.cards.empty() || data_.browseOnly);
    if (data_.layout == ChessSelectionLayout::Tabbed || data_.layout == ChessSelectionLayout::CharacterDialog)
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
    if (position)
    {
        const auto saved = std::ranges::find(visible_, position->selected, &ChessSelectionItem::key);
        if (saved != visible_.end()) selected_ = int(saved - visible_.begin());
        restore_ = saved == visible_.end() ? ChessSelectionPosition{.focus = position->focus} : *position;
    }
    else if (data_.initialItem)
    {
        assert(data_.initialItem >= 0 && data_.initialItem < int(data_.cards.size()));
        selected_ = data_.initialItem;
        if (grid_.scrollable) revealCard_ = selected_;
    }
    onOpen([this] { clicks_.reset(); });
    if (data_.layout != ChessSelectionLayout::CharacterDialog)
    {
        onClick([this] { confirmSelection(); });
        onBack([this](UiFlow ui) { return dismissSelection(ui); });
        return;
    }
    assert(data_.cards.size() == 1 && data_.cards.front().character);
    onBack(resultAction(-1));
    if (data_.equipmentSlot)
    {
        characterInspector_ = {.expanded = true, .section = 2, .entry = *data_.equipmentSlot};
    }
}

ChessSelectionPosition ChessSelectionScreen::position() const
{
    if (restore_) return *restore_;
    const auto* target = focusedChild();
    if (target == details_ && details_->focusedChild()) target = details_->focusedChild();
    const auto focus = !target ? "" : target == cards_ ? "cards" : target == details_ ? "details"
        : static_cast<const Control*>(target)->key;
    return {category_, visible_.empty() ? "" : current().key, focus, cards_->offset().y, details_->offset().y};
}

void ChessSelectionScreen::filter()
{
    clicks_.reset();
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
    expand(!inspection_ && characterInspector_.expanded);
    inspection_.reset();
}

ChessSelectionScreen::CardScrollArea::CardScrollArea(ChessSelectionScreen& screen) : screen_(screen)
{
    onClick([this] { screen_.confirmSelection(); });
}

bool ChessSelectionScreen::CardScrollArea::onTap(UiPoint start, UiPoint end, const PointerEvent& event)
{
    const int position = itemAt(start);
    if (position < 0 || position != itemAt(end))
    {
        screen_.clicks_.reset();
        return false;
    }
    screen_.select(position);
    const auto& card = screen_.current();
    if (std::exchange(screen_.clickScrollOffset_, offset().y) != offset().y) screen_.clicks_.reset();
    if (screen_.data_.doubleClickConfirms && card.actionEnabled)
    {
        const bool touch = event.source == PointerSource::Touch || GameUtil::isMobileDevice();
        if (screen_.clicks_.release(card.key, event.clicks, event.timestamp, touch))
            screen_.activate(screen_.resultAction(card.choiceId));
    }
    else screen_.clicks_.reset();
    return false;
}

void ChessSelectionScreen::expand(bool value)
{
    resetDetails();
    characterInspector_ = {.expanded = value};
}

ChessSelectionScreen::Control& ChessSelectionScreen::detailControl(std::string key, UiRect frame, UiAction activate)
{
    const auto hitFrame = UiGeometry::intersection(frame, details_->viewport());
    auto& target = detailControls_.place(std::move(key), hitFrame.value_or(UiRect{ }), std::move(activate), true);
    target.setVisible(hitFrame.has_value());
    target.deferTapToParent();
    return target;
}

ChessSelectionScreen::Control& ChessSelectionScreen::button(std::string key, UiRect frame, const std::string& text,
    UiAction activate, ChessSelectionButtonOptions options)
{
    auto& control = controls_.place(std::move(key), frame, std::move(activate), options.enabled);
    auto state = control.interaction();
    state.selected = options.selected;
    state.primary = options.primary;
    state.action = options.action;
    controlButton(frame, text, Type::body, state, options.icon);
    return control;
}

void ChessSelectionScreen::characterInspector(const ChessCharacterPresentation& character, UiRect frame,
    std::optional<UiRect> navigationFrame)
{
    const auto& item = current();
    characterFrame_ = frame;
    ChessInspectorActions actions{[this](int id) { return comboAction(id, inspection_ && inspection_->column < 0); }};
    if (item.allowFavorite) actions.favoriteChanged = [this] { reloadFavorites(); };
    auto content = composeChessCharacterInspector(character, frame, characterInspector_, std::move(actions), navigationFrame);
    for (auto& control : content.controls)
    {
        auto& target = button("inspect:" + detailKey() + ":" + control.key, control.frame, control.label,
            std::move(control.activate), {.icon = control.icon, .selected = control.selected, .action = control.action});
        target.tooltip = std::move(control.tooltip);
        target.infoCard = std::move(control.infoCard);
        UIRenderer::getInstance()->draw(control.drawing);
    }
    UIRenderer::getInstance()->draw(content.drawing);
    auto& pages = characterInspector_.pages;
    drawChessPager(content.pager, pages, [&](int step, UiRect area, Icon icon, const char* tooltip) {
        button(step < 0 ? "inspect-prev" : "inspect-next", area, "", [&pages, step] { pages.turn(step); },
            {.icon = icon, .enabled = pages.canTurn(step)}).tooltip = tooltip;
    });
    addGlossary(content.glossaryMarks);
}

void ChessSelectionScreen::addGlossary(std::span<const ChessTermMark> marks, bool inScroll, int column, int row)
{
    if (marks.empty()) return;
    for (const auto& mark : marks)
    {
        const auto frame = inScroll ? UiGeometry::intersection(mark.frame, details_->viewport())
                                    : std::optional{mark.frame};
        if (!frame) continue;
        auto action = chessGlossaryAction(*frame, mark.topic);
        auto termKey = std::format("term:{}:{}:{}:{}:{}:{}:{}", detailKey(), column, row,
            characterInspector_.section, characterInspector_.entry, mark.sourceRow, mark.sourceOffset);
        auto& target = inScroll ? detailControl(std::move(termKey), *frame, std::move(action))
            : controls_.place(std::move(termKey), *frame, std::move(action), true);
        glossaryTargets_.push_back({mark.topic, &target});
    }
}

void ChessSelectionScreen::drawInspectedCharacter(UiRect content, UiRect footer, const char* back, int gap)
{
    button("close-inspector", UiGeometry::gridCell(footer, 0, 2, 1, {gap, 0}), back,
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
    if (!data_.browseOnly)
    {
        takeBottom(contentFrame, 64);
        UIRenderer::getInstance()->fillColor(line, footer.x, footer.y - 6, footer.w, 1);
        if (inspection_)
        {
            drawInspectedCharacter(contentFrame, footer, "返回獎勵", 8);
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
        const auto header = takeTop(body, 78, 12);
        const int x = body.x, width = body.w, size = 22;
        image(item.image, { x, header.y, header.h, header.h });
        label(item.title, size, x + header.h + 12, header.y + 2, ink, width - header.h - 12, 2);
        label(item.badge, 16, x + header.h + 12, header.y + header.h - 24, item.accent, width - header.h - 12);
        if (!item.subtitle.empty())
        {
            const auto subtitle = takeTop(body, 48);
            label(item.subtitle, 17, x, subtitle.y, muted, width, 2);
        }
        const auto drawRows = [&](std::span<const PanelTextSourceRow> rows, UiRect viewport)
        {
            viewport.w -= 20;
            const auto text = layoutPanelText(rows, viewport.w, Type::body, true);
            layoutDetails(viewport, text.height);
            addGlossary(drawChessTermLines(text.lines, *details_), true);
        };
        const bool expandable = item.drawDetails || item.expandEffectRows;
        if (expandable && characterInspector_.expanded)
        {
            const auto action = takeBottom(body, 44, 12);
            if (item.drawDetails) item.drawDetails(body);
            else drawRows(item.effectRows, body);
            button("collapse:" + item.key, {action.x + action.w - 112, action.y, 112, action.h},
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
                button("expand:" + item.key, action, "詳細資料", std::move(open), {.icon = Icon::Right});
            }
        }
    }
    if (!data_.browseOnly) confirmationButton(footer, selected_);
}

void ChessSelectionScreen::drawTopmostOverlay()
{
    auto* target = hoverTarget();
    if (!target || target == this || target == details_ || target == cards_) return;
    if (drawChessTermPreview(glossaryTargets_, target) || GameUtil::isMobileDevice()) return;
    const auto* item = static_cast<Control*>(target);
    if (item->infoCard)
    {
        drawChessInfoPreview(*item->infoCard, item->bounds());
        return;
    }
    if (item->tooltip.empty())
    {
        return;
    }
    const auto frame = item->bounds();
    const int width = 360, size = 18;
    const PanelTextSourceRow row{.text = item->tooltip, .spacingAfter = 4,
        .wrapping = DisplayTextWrapping::Prose, .terms = chessEffectTerms(item->tooltip)};
    const auto layout = layoutPanelText(std::span(&row, 1), width - 24, size, true);
    const int height = layout.height + 24;
    const auto tooltip = UiGeometry::placeNear(frame, { width, height }, { 12, 12, 1256, 696 });
    popupSurface(tooltip);
    for (const auto& line : layout.lines)
        drawChessTermLine(line, tooltip.x + 12, tooltip.y + 12 + line.y, ink);
}

void ChessSelectionScreen::layout()
{
    controls_.beginLayout();
    detailControls_.beginLayout();
    glossaryTargets_.clear();
    characterFrame_.reset();
    detailsUsed_ = false;
    drawing_ = { };
    {
        auto recording = UIRenderer::getInstance()->record(drawing_);
        compose();
    }
    details_->setVisible(detailsUsed_);
    cards_->setVisible(grid_.scrollable && !visible_.empty());
    detailControls_.endLayout();
    controls_.endLayout();
    if (auto saved = std::exchange(restore_, std::nullopt); saved && !saved->focus.empty())
    {
        const auto& key = saved->focus;
        if (key == "cards") cards_->focus();
        else if (key == "details") details_->focus();
        else if (auto* control = controls_.find(key); control && control->available()) control->focus();
        else if (auto* link = detailControls_.find(key); link && link->available()) link->focus();
    }
}

void ChessSelectionScreen::resetDetails()
{
    details_->setVisible(false);
    restore_.reset();
    details_->scroll({ UiNavigation::First });
}

void ChessSelectionScreen::layoutDetails(UiRect viewport, int contentHeight)
{
    detailsUsed_ = true;
    details_->layout(viewport, { viewport.w, contentHeight });
    if (restore_) details_->scrollBy({0, restore_->detailScroll - details_->offset().y});
}

void ChessSelectionScreen::drawCards(UiRect viewport, auto drawItem)
{
    cards_->layoutChoices(viewport, int(visible_.size()), grid_.rowStep, grid_.columns, grid_.gap);
    if (restore_) cards_->scrollBy({0, restore_->cardScroll - cards_->offset().y});
    if (auto position = std::exchange(revealCard_, std::nullopt)) cards_->reveal(*position);
    const auto draw = [&](int pos, UiRect frame, ControlState state) {
        controlSurface(frame, state);
        drawItem(*visible_[pos], frame, pos);
    };
    if (grid_.scrollable) return cards_->drawItems(selected_, draw);

    // Fixed choices are separate Tab stops, interleaved with their confirm buttons.
    for (int pos = 0; pos < int(visible_.size()); ++pos)
    {
        const auto frame = cards_->itemFrame(pos);
        auto state = controls_.place("card:" + visible_[pos]->key, frame, [this, pos] {
            if (hasKeyboardFocus() && selected_ == pos) confirmSelection();
            else select(pos);
        }, true).interaction();
        state.selected = selected_ == pos;
        draw(pos, frame, state);
    }
}

void ChessSelectionScreen::draw()
{
    UIRenderer::getInstance()->draw(drawing_);
}

void ChessSelectionScreen::compose()
{
    if (data_.layout == ChessSelectionLayout::CharacterDialog)
    {
        constexpr UiRect dialog{ 304, 38, 672, 644 };
        modalShell(dialog, data_.title, true, detailFill);
        auto& close = button("back", { dialog.x + dialog.w - 60, dialog.y + 14, 44, 44 },
            {}, backAction(), { .icon = Icon::Close });
        if (!focusedChild()) close.focus();
        auto body = UiGeometry::inset(dialog, 12);
        UiGeometry::takeTop(body, 52);
        characterInspector(*current().character, body);
        return;
    }
    const int titleRight = ChessUiStyle::page(data_.title, { }, Type::sectionTitle);
    int headerCursorX = titleRight + 24;
    for (const auto& headerTab : data_.headerTabs)
    {
        const int tabW = std::max(88, Font::getTextDrawSize(headerTab.label) * 9 + (headerTab.icon ? 44 : 28));
        const UiRect tabFrame{ headerCursorX, 20, tabW, 44 };
        button("header:" + headerTab.label, tabFrame, headerTab.label, [this, &headerTab] {
            if (!headerTab.selected)
            {
                headerTab.choose();
                complete(-1);
            }
        }, {.icon = headerTab.icon, .selected = headerTab.selected});
        headerCursorX += tabW + 8;
    }
    const bool nested = inspection_ || characterInspector_.expanded;
    const bool showBack = nested || !data_.backLabel.empty();
    if (!visible_.empty() && !data_.headerNote.empty())
    {
        const auto note = chessSelectionHeaderNoteBounds(headerCursorX - 24, showBack);
        if (note.w) label(data_.headerNote, Type::metadata, note.x, note.y, muted, note.w);
    }
    if (showBack)
        button("back", {1080, 20, 168, 44}, nested ? "返回" : data_.backLabel,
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
    case ChessSelectionLayout::CharacterDialog: std::unreachable();
    case ChessSelectionLayout::Catalogue: break;
    }
    UiRect catalogue{ 16, 80, 1248, 560 };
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
                button("overflow", chip, std::format("+{}", data_.headerSynergies.size() - i),
                    comboAction(-1), {.icon = Icon::More});
                break;
            }
            auto& ctrl = button(std::format("combo:{}", badge.comboId), chip, {}, comboAction(badge.comboId));
            ctrl.tooltip.clear();
            for (const auto& row : badge.tooltip)
            {
                if (!ctrl.tooltip.empty()) ctrl.tooltip += "\n";
                ctrl.tooltip += row.text;
            }
            badge.draw(chip, 20);
        }
        catalogue = { 16, 162, 1248, 478 };
    }
    const auto inspectionFrame = UiGeometry::takeRight(catalogue, 360, 16);
    panel(catalogue.x, catalogue.y, catalogue.w, catalogue.h);
    int tabX = 32;
    const auto tab = [&](const std::string& caption, const std::string& category)
    {
        UiRect frame{ tabX, catalogue.y + 12, std::max(64, Font::getTextDrawSize(caption) * 8 + 28), 44 };
        if (category_ == category)
        {
            UIRenderer::getInstance()->fillColor(gold, frame.x + 8, frame.y + 40, frame.w - 16, 2);
        }
        button("category:" + category, frame, caption, [this, category]
            {
                category_ = category;
                filter();
            });
        tabX += frame.w + 4;
    };
    const bool hasCategories = categories_.size() > 1;
    if (hasCategories)
    {
        tab("全部", {});
        for (const auto& category : categories_) tab(category, category);
    }
    const UiRect cards = hasCategories
        ? UiRect{ catalogue.x + 16, catalogue.y + 70, catalogue.w - 52, catalogue.h - 86 }
        : UiRect{ catalogue.x + 16, catalogue.y + 16, catalogue.w - 52, catalogue.h - 32 };
    drawCards(cards, [&](const ChessSelectionItem& item, UiRect frame, int) {
        image(item.image, {frame.x + 12, frame.y + 8, 60, 64});
        const bool banned = item.character && item.character->banned;
        if (banned) bannedOutline(frame);
        if (item.allowFavorite && item.character && Save::getInstance()->chessFavorites().contains(item.character->roleId))
            asset("chess-preparation", iconId(Icon::BookmarkFilled), {frame.x + frame.w - 32, frame.y + 8, 24, 24});
        label(item.badge, 15, frame.x + 84, frame.y + 16, item.accent, 108, 2);
        label(item.title, 19, frame.x + 12, frame.y + 80, item.character ? item.accent : ink, frame.w - 24);
        label(banned ? "已封禁 · 本局永久" : item.subtitle, 14, frame.x + 12, frame.y + 106,
            banned ? negative : data_.shopMode ? gold : muted, frame.w - 24);
    });
    drawItemDetails(inspectionFrame);
    if (data_.lineup) drawLineupStrip();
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

    auto& item = current();
    item.prepareOverview();
    const int width = browse ? (inspection_ ? 276 : 960) : 536;
    panel(304, 80, width, 624);
    if (!data_.browseOnly) panel(852, 80, 412, 624);
    image(item.image, {324, 96, 48, 48});
    label(item.title, 28, 388, 104, gold, chessSelectionOverviewTitleWidth(width));
    if (data_.browseOnly)
    {
        if (!inspection_) label(item.badge + " · " + item.subtitle, 20, 900, 110, item.accent, 336);
        drawOverviewBody({324, 174, width - 40, 454}, 20);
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
        button("tab:" + data_.cards[i].key, UiGeometry::gridCell(tabs, i, count, 1, { 6, 0 }), data_.cards[i].title, [this, i]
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
    const auto& item = current();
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
    int headingSpace{}, contentHeight{};
    std::vector<ChessTerm> linked;
    std::vector<Column> columns;
    for (const auto& column : item.overview)
    {
        auto& layout = columns.emplace_back(std::min(column.width - Spacing::padding, frame.w - Spacing::gap));
        for (const auto& row : column.rows)
        {
            if (row.heading && !layout.rows.empty()) layout.height += gap;
            auto& cell = layout.rows.emplace_back(layout.height);
            if (row.synergies)
            {
                const int perLine = (column.width - 80) / 90;
                cell.height = row.synergies->empty() ? 32 : (int(row.synergies->size()) + perLine - 1) / perLine * 40;
            }
            else
            {
                auto detail = row.detail;
                if (!row.cells && detail.text.empty()) detail.text = row.text;
                detail.wrapping = DisplayTextWrapping::Prose;
                detail.spacingAfter = row.cells ? 4 : 6;
                const int width = row.cells ? overviewCells(layout.tableWidth).width(1) - 8 : column.width - (row.inspect ? 48 : 16);
                const int size = row.cells ? (row.heading ? Type::metadata : Type::body) : fontSize;
                if (!detail.text.empty())
                    cell.text = layoutPanelText(std::span(&detail, 1), width, size, !row.cells && !inspection_, &linked);
                cell.height = row.cells ? (row.heading ? headingHeight : std::max(52, cell.text.height + 12))
                                        : int(cell.text.lines.size()) * (fontSize + 6);
            }
            layout.height += cell.height + gap;
            if (row.cells && row.heading && layout.rows.size() == 1) headingSpace = layout.height;
        }
        if (headingSpace) layout.height -= gap;
        contentHeight = std::max(contentHeight, layout.height);
    }
    auto viewport = frame;
    UiGeometry::takeTop(viewport, headingSpace);
    layoutDetails(viewport, contentHeight - headingSpace);
    auto* renderer = UIRenderer::getInstance();
    int x = frame.x;
    for (int i = 0; i < static_cast<int>(columns.size()); ++i)
    {
        if (inspection_ && inspection_->column != i) continue;
        const auto& column = item.overview[i];
        const auto& layout = columns[i];
        const int width = column.width;
        // Keep short lineup lists visible while the longer column scrolls.
        const int offset = headingSpace ? std::min(int(details_->offset().y), std::max(0, layout.height - frame.h))
                                        : int(details_->offset().y);
        int heading = -1;
        renderer->pushClip(viewport);
        for (int j = 0; j < int(column.rows.size()); ++j)
        {
            const auto& row = column.rows[j];
            const auto& content = layout.rows[j];
            const int y = frame.y + content.y - offset;
            if (row.cells && row.heading && y < viewport.y)
            {
                heading = j;
                continue;
            }
            const auto synergyControl = [&](int id, UiRect area) -> Control&
            {
                auto& target = detailControl(std::format("combo:{}:{}:{}:{}", item.key, i, j, id),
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
                    synergyControl(entry.id, area).tooltip = entry.tooltip;
                    drawChessCharacterSynergyIcon(entry, area);
                }
                continue;
            }
            const UiRect area = row.cells ? UiRect{x, y, layout.tableWidth, content.height}
                                          : UiRect{x, y - 3, width - 20, content.height + 6};
            if (row.inspect)
            {
                const auto key = std::format("row:{}:{}:{}", item.key, i, j);
                auto state = detailControl(key, area, [this, key, i, &row] {
                    inspection_.emplace(key, row.inspect(), i);
                    characterInspector_ = {};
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
                addGlossary(drawChessTermLine(line, x + (row.inspect ? 6 : 0), lineY, row.color), true, i, j);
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
    // Fixed 1280x720 canvas; talent details overflowing the viewport are scrollable.
    panel(16, 80, 288, 624);
    drawCards({28, 96, 264, 592}, [&](const ChessSelectionItem& item, UiRect frame, int index) {
        loadedAsset(item.image.group, item.image.id, {frame.x + 12, frame.y + 12, 72, 72});
        label(item.title, 28, frame.x + 104, frame.y + 30, selected_ == index ? gold : ink, 148);
    });

    const auto& item = current();
    panel(316, 80, 948, 624);
    loadedAsset(item.image.group, item.image.id, {336, 100, 144, 144});
    label(item.title, 32, 504, 104, gold, 720);
    label(item.summary, 21, 504, 154, ink, 736, 4, 6);
    if (item.talent)
    {
        const auto frame = chessTalentSelectionTableFrame;
        const int height = item.talent->pages.front().height;
        if (height <= frame.h)
            item.talent->draw(frame.x, frame.y);
        else
        {
            layoutDetails(frame, height);
            const auto clip = details_->clipContent();
            item.talent->draw(frame.x, frame.y - int(details_->offset().y));
        }
    }

    confirmationButton({936, 646, 312, 48}, selected_);
}

void ChessSelectionScreen::drawChoice()
{
    UiRect choices{16, 80, 1248, 560};
    if (inspection_) drawItemDetails(UiGeometry::takeRight(choices, 360, 16));
    panel(choices.x, choices.y, choices.w, choices.h);
    drawCards(UiGeometry::inset(choices, 16, 28), [&](const ChessSelectionItem& item, UiRect frame, int index) {
        auto body = UiGeometry::inset(frame, 16, 12);
        std::optional<UiRect> cardConfirm;
        if (!inspection_ && !data_.browseOnly)
        {
            cardConfirm = UiGeometry::takeBottom(body, 48, 12);
        }
        const auto art = UiGeometry::takeTop(body, 128, 24);
        image(item.image, { art.x, art.y, art.h, art.h });
        const auto title = UiGeometry::takeTop(body, 24, 20);
        label(item.title, 24, title.x + 4, title.y, item.accent, title.w - 8);
        const auto subtitle = UiGeometry::takeTop(body, 38, 20);
        label(item.subtitle, 18, subtitle.x, subtitle.y, muted, subtitle.w, 2);
        label(item.summary, 20, body.x, body.y, ink, body.w, 6, 6);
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
    button("drawer", drawerFrame, "查看陣容", drawerAction(panelData.defaultDrawerTab),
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
        synControl.tooltip = std::format("{} · {} · {}", syn.name, text, syn.active ? "已啟動" : "未啟動");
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
        unitControl.infoCard = ChessInfoCardContent{.title = unit.name, .description = unit.equipmentNames(),
            .titleColor = chessPieceTierColor(unit.cost)};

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
        auto& more = button("more", {x, chipY, moreW, chipH},
            std::format("+{}", remaining), drawerAction(0));
        more.tooltip = std::format("其餘 {} 枚棋子", remaining);
    }
}

void ChessSelectionScreen::confirmationButton(UiRect frame, int index)
{
    assert(!inspection_);
    const auto& item = *visible_[index];
    auto label = item.actionLabel.empty() ? data_.actionLabel : item.actionLabel;
    if (data_.layout == ChessSelectionLayout::Talent && item.actionLabel.empty()) label += " · " + item.title;
    button("confirm:" + item.key, frame, label, [this, index] {
        if (index != selected_) select(index);
        complete(current().choiceId);
    }, {.primary = selected_ == index, .action = selected_ != index, .enabled = item.actionEnabled});
}

Widget::PointerResult ChessSelectionScreen::onPointerEvent(const PointerEvent& event)
{
    if (event.phase != PointerPhase::Wheel || visible_.empty()) return PointerResult::Ignored;
    if (characterFrame_ && characterFrame_->contains(event.uiPosition) && characterInspector_.expanded && event.wheel.y)
        characterInspector_.pages.turn(event.wheel.y > 0 ? -1 : 1);
    return PointerResult::Handled;
}

bool ChessSelectionScreen::onNavigate(UiNavigation navigation)
{
    if (navigation.repeated)
        return true;
    if (visible_.empty() || navigation.action == UiNavigation::Next || navigation.action == UiNavigation::Previous)
    {
        // The detail and card scroll areas precede the header in child order.
        if (!focusedChild() && navigation.action == UiNavigation::Next) cards_->focus();
        return navigateFocus(navigation);
    }
    const bool paging = navigation.action == UiNavigation::PageUp || navigation.action == UiNavigation::PageDown;
    const bool scrollKey = paging || navigation.action == UiNavigation::First || navigation.action == UiNavigation::Last;
    if (scrollKey && focusedChild() == cards_)
    {
        return cards_->scroll(navigation);
    }
    if (paging && characterInspector_.expanded && (inspection_ || current().character))
    {
        characterInspector_.pages.turn(navigation.step());
        return true;
    }
    if (data_.layout == ChessSelectionLayout::CharacterDialog) return navigateFocus(navigation);
    if (scrollKey && details_->getVisible() && details_->maximum().y > 0)
    {
        return details_->scroll(navigation);
    }
    if (scrollKey && grid_.scrollable)
    {
        return cards_->scroll(navigation);
    }
    if (characterInspector_.expanded || paging) return true;
    if (!navigation.dx() && !navigation.dy()) return false;
    select(std::clamp(selected_ + navigation.dx() + navigation.dy() * grid_.columns, 0, int(visible_.size()) - 1));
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
    if (visible_.empty() || characterInspector_.expanded || inspection_ || data_.layout == ChessSelectionLayout::Tabbed) return;
    const auto& item = current();
    if (!data_.browseOnly)
    {
        if (item.actionEnabled) complete(item.choiceId);
    }
    else if (item.character || item.drawDetails || item.expandEffectRows)
        expand(true);
}

void ChessSelectionScreen::closeInspection()
{
    inspection_.reset();
    characterInspector_ = { };
}

UiTask<> ChessSelectionScreen::dismissSelection(UiFlow ui)
{
    if (inspection_ && characterInspector_.expanded) characterInspector_ = {};
    else if (inspection_) closeInspection();
    else if (characterInspector_.expanded) expand(false);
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
