#include "ChessSelectionScreen.h"
#include "ChessNeigong.h"
#include "Button.h"
#include "ChessCharacterUi.h"
#include "ChessRewardRules.h"
#include "ChessTalentUi.h"
#include "ChessUiCommon.h"
#include "DisplayText.h"
#include "GameUtil.h"
#include "Save.h"
#include "UiGeometry.h"
#include "TextureManager.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include <algorithm>
#include <cassert>
#include <format>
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

ChessSelectionItem chessNeigongCard(const NeigongDef& neigong, bool obtained)
{
    ChessSelectionItem card{
        .title = neigong.name,
        .subtitle = obtained ? "已獲得" : "",
        .badge = chessRewardTierLabel(neigong.tier),
        .image = {"item", neigong.itemId},
        .accent = chessRewardTierColor(neigong.tier),
        .category = chessRewardTierLabel(neigong.tier),
        .summary = joinEffectDescriptionRows(describeGameplayEffects(neigong.effects, EffectDescriptionStyle::Compact), " · "),
    };
    card.effectRows = panelTextRowsForEffectDescription(describeGameplayEffects(neigong.effects, EffectDescriptionStyle::Full));
    for (auto& row : card.effectRows) row.tone = PanelTextTone::Effect;
    return card;
}

ChessSelectionScreen::ChessSelectionScreen(std::string title, std::vector<ChessSelectionItem> items)
    : title_(std::move(title)), items_(std::move(items)),
      details_(addChild<ChessGlossaryScrollArea>(UiScrollArea::Keys::Pages)),
      cards_(addChild<CardScrollArea>(*this)),
      controls_(*this, 2), detailControls_(*details_)
{
    assert(!items_.empty());
    std::unordered_set<std::string_view> keys;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i)
    {
        auto& item = items_[i];
        if (item.key.empty())
            item.key = std::format("#{}", i);
        const bool unique = keys.insert(item.key).second;
        assert(unique);
        if (!item.category.empty() && std::ranges::find(categories_, item.category) == categories_.end())
            categories_.push_back(item.category);
    }
    filter();
    onOpen([this]
        {
            clicks_.reset();
        });
    onClick([this](UiFlow ui)
        {
            return confirmSelection(std::move(ui));
        });
    onBack([this](UiFlow ui)
        {
            return dismissSelection(std::move(ui));
        });
}

void ChessSelectionScreen::setCharacterDialog(bool keyboard, std::optional<int> equipmentSlot)
{
    assert(items_.size() == 1 && items_.front().character);
    layout_ = ChessSelectionLayout::CharacterDialog;
    browseOnly_ = true;
    setBackgroundPolicy(UiBackground::PreviousScreen);
    setDimBackground(true);
    setKeyboardFocusMode(keyboard);
    onBack(resultAction(-1));
    onClick({});
    if (equipmentSlot)
    {
        expanded_ = true;
        characterInspector_.showSection(2, *equipmentSlot);
    }
}

ChessSelectionPosition ChessSelectionScreen::position() const
{
    return { category_, items_[selected_].key, page_, restoredDetailScroll_.value_or(details_->offset().y),
        restoredFocus_.value_or(selectionFocus()), controlNavigation_,
        restoredCardScroll_.value_or(cards_->offset().y) };
}

void ChessSelectionScreen::restorePosition(const ChessSelectionPosition& position)
{
    category_ = position.category;
    filter();
    const auto findItem = [&](const std::string& key)
    {
        return std::ranges::find(visible_, key, [this](int index) -> const std::string&
            {
                return items_[index].key;
            });
    };
    if (const auto selected = findItem(position.selected); selected != visible_.end())
    {
        select(*selected);
    }
    if (!hasScrollableCards())
    {
        const int pages = std::max(1, (static_cast<int>(visible_.size()) + pageSize() - 1) / pageSize());
        page_ = std::clamp(position.page, 0, pages - 1);
        const auto& control = position.focus.control;
        if (control && control->kind == ControlKey::Item)
        {
            if (const auto focused = findItem(control->name); focused != visible_.end())
            {
                page_ = static_cast<int>(focused - visible_.begin()) / pageSize();
            }
        }
    }
    focusChild(-1);
    restoredDetailScroll_ = position.detailScroll;
    restoredCardScroll_ = position.cardScroll;
    restoredFocus_ = position.focus;
    controlNavigation_ = position.controlNavigation;
}

ChessSelectionFocus ChessSelectionScreen::selectionFocus() const
{
    if (focusedChild() == cards_)
    {
        return { .keyboard = usesKeyboardFocus(), .cards = true };
    }
    const bool inDetails = focusedChild() == details_;
    const auto* control = static_cast<const Control*>(inDetails ? details_->focusedChild() : focusedChild());
    return { control ? std::optional(control->key) : std::nullopt, inDetails, usesKeyboardFocus() };
}

void ChessSelectionScreen::restoreSelectionFocus(const ChessSelectionFocus& focus)
{
    setKeyboardFocusMode(focus.keyboard);
    if (focus.cards)
    {
        cards_->focus();
        return;
    }
    auto& group = focus.details ? detailControls_ : controls_;
    if (focus.details && details_->getVisible())
    {
        details_->focus();
        details_->focusChild(-1);
    }
    if (focus.control)
    {
        if (auto* control = group.find(*focus.control); control && control->getVisible() && control->enabled())
        {
            control->focus();
        }
    }
}

void ChessSelectionScreen::setSelectedItem(int index)
{
    assert(index >= 0 && index < static_cast<int>(items_.size()));
    selected_ = index;
    const auto found = std::ranges::find(visible_, index);
    if (found != visible_.end())
    {
        const int position = static_cast<int>(found - visible_.begin());
        if (hasScrollableCards())
            revealCard_ = position;
        else
            page_ = position / pageSize();
    }
}

void ChessSelectionScreen::filter()
{
    clicks_.reset();
    visible_.clear();
    for (int i = 0; i < static_cast<int>(items_.size()); ++i)
    {
        const auto& item = items_[i];
        if (!category_.empty() && item.category != category_) continue;
        visible_.push_back(i);
    }
    page_ = 0;
    cards_->scrollBy({0, -cards_->offset().y});
    revealCard_.reset();
    restoredCardScroll_.reset();
    if (!visible_.empty()) select(visible_.front());
}

void ChessSelectionScreen::select(int index)
{
    selected_ = index;
    inspectedRow_.reset();
    inspection_.reset();
    inspectedLineupInstanceId_ = -1;
    resetDetails();
    characterInspector_ = {.expanded = expanded_};
}

void ChessSelectionScreen::changePage(int step)
{
    clicks_.reset();
    const int pages = std::max(1, (static_cast<int>(visible_.size()) + pageSize() - 1) / pageSize());
    page_ = std::clamp(page_ + step, 0, pages - 1);
    // A queued input may arrive before the new layout; cancel active presses immediately on page turn.
    invalidateInteractions();
}

ChessSelectionScreen::CardScrollArea::CardScrollArea(ChessSelectionScreen& screen) : screen_(screen)
{
    onClick([this](UiFlow ui) { return screen_.confirmSelection(std::move(ui)); });
}

void ChessSelectionScreen::CardScrollArea::layoutCards(UiRect viewport, int columns, int rowStep, UiSize gap)
{
    columns_ = columns;
    rowStep_ = rowStep;
    gap_ = gap;
    cardWidth_ = (viewport.w - (columns - 1) * gap.w) / columns;
    const int rows = (static_cast<int>(screen_.visible_.size()) + columns - 1) / columns;
    layout(viewport, {viewport.w, std::max(0, rows * rowStep - gap.h)});
}

UiRect ChessSelectionScreen::CardScrollArea::cardFrame(int position) const
{
    const auto viewport = state().viewport();
    return {viewport.x + position % columns_ * (cardWidth_ + gap_.w),
        viewport.y + position / columns_ * rowStep_ - static_cast<int>(offset().y),
        cardWidth_, rowStep_ - gap_.h};
}

void ChessSelectionScreen::CardScrollArea::reveal(int position)
{
    const float top = static_cast<float>(position / columns_ * rowStep_);
    const float bottom = top + rowStep_ - gap_.h;
    if (top < offset().y)
        scrollBy({0, top - offset().y});
    else if (bottom > offset().y + state().viewport().h)
        scrollBy({0, bottom - offset().y - state().viewport().h});
}

int ChessSelectionScreen::CardScrollArea::firstVisible() const
{
    return static_cast<int>(offset().y) / rowStep_ * columns_;
}

int ChessSelectionScreen::CardScrollArea::endVisible() const
{
    const int bottom = static_cast<int>(offset().y) + state().viewport().h;
    return std::min(static_cast<int>(screen_.visible_.size()), (bottom + rowStep_ - 1) / rowStep_ * columns_);
}

int ChessSelectionScreen::CardScrollArea::cardAt(UiPoint point) const
{
    const int colStep = cardWidth_ + gap_.w;
    const int x = static_cast<int>(point.x), y = static_cast<int>(point.y);
    const int col = x / colStep;
    const int pos = y / rowStep_ * columns_ + col;
    if (col >= columns_ || x % colStep >= cardWidth_ || y % rowStep_ >= rowStep_ - gap_.h
        || pos >= static_cast<int>(screen_.visible_.size()))
        return -1;
    return screen_.visible_[pos];
}

bool ChessSelectionScreen::CardScrollArea::onTap(UiPoint start, UiPoint end, const PointerEvent& event)
{
    const int index = cardAt(start);
    if (index < 0 || index != cardAt(end))
    {
        screen_.clicks_.reset();
        return false;
    }
    screen_.controlNavigation_ = false;
    screen_.select(index);
    const auto& item = screen_.items_[index];
    if (screen_.doubleClickConfirms_ && item.actionEnabled)
    {
        if (screen_.clickScrollOffset_ != offset().y)
            screen_.clicks_.reset();
        screen_.clickScrollOffset_ = offset().y;
        if (screen_.clicks_.release(item.key, event.clicks, event.timestamp, event.source == PointerSource::Touch))
        {
            screen_.activate([owner = &screen_, index] { return owner->complete(index); });
        }
    }
    else
    {
        screen_.clicks_.reset();
    }
    return false;
}

ChessUiStyle::ControlState ChessSelectionScreen::cardInteraction(UiRect frame, int index) const
{
    const auto& pointer = PointerInput::instance();
    return {
        .hovered = pointer.hasMouseHover() && !cards_->state().dragging()
            && cards_->state().contains(pointer.logicalPointerUiPosition())
            && frame.contains(pointer.logicalPointerUiPosition()),
        .selected = index == selected_,
        .focused = cards_->hasKeyboardFocus() && index == selected_,
    };
}

void ChessSelectionScreen::favoriteControl(UiRect frame, int roleId)
{
    const bool favorite = Save::getInstance()->chessFavorites().contains(roleId);
    auto& control = button({ControlKey::Favorite, items_[selected_].key, {roleId}}, frame, {},
        [this, roleId]() -> UiTask<void>
        {
            Save::getInstance()->toggleChessFavorite(roleId);
            if (!headerSynergies_.empty())
            {
                co_await reloadHeaderTab();
            }
        },
        {.icon = favorite ? Icon::BookmarkFilled : Icon::Bookmark, .selected = favorite});
    control.tooltip = favorite ? "取消收藏" : "收藏後在商店標記此棋子";
}

void ChessSelectionScreen::expand(bool value)
{
    expanded_ = value;
    resetDetails();
    characterInspector_ = {.expanded = value};
}

ChessSelectionScreen::Control& ChessSelectionScreen::detailControl(ControlKey key, UiRect frame, UiAction activate)
{
    const auto hitFrame = UiGeometry::intersection(frame, details_->state().viewport());
    auto& target = detailControls_.place(std::move(key), hitFrame.value_or(UiRect{ }), std::move(activate), true, *this);
    target.setVisible(hitFrame.has_value());
    return target;
}

ChessSelectionScreen::Control& ChessSelectionScreen::itemControl(UiRect frame, int index)
{
    auto& target = controls_.place({ ControlKey::Item, items_[index].key }, frame, [this, index](UiFlow ui) -> UiTask<void>
        {
            select(index);
            if ((!controlNavigation_ && hasKeyboardFocus())
                || layout_ == ChessSelectionLayout::Command || layout_ == ChessSelectionLayout::Dialog)
            {
                co_await confirmSelection(std::move(ui));
            }
        }, true, *this);
    target.itemIndex = index;
    return target;
}

Widget::PointerResult ChessSelectionScreen::Control::onPointerEvent(const PointerEvent& event)
{
    if (event.phase == PointerPhase::ButtonDown)
    {
        screen.controlNavigation_ = false;
    }
    if (event.phase == PointerPhase::ButtonUp && event.button == SDL_BUTTON_LEFT && inSideUi(event.uiPosition))
    {
        if (screen.doubleClickConfirms_ && itemIndex >= 0 && screen.items_[itemIndex].actionEnabled)
        {
            if (screen.clicks_.release(key.name, event.clicks, event.timestamp,
                    event.source == PointerSource::Touch || GameUtil::isMobileDevice()))
            {
                activate([owner = &screen, index = itemIndex]
                    {
                        return owner->complete(index);
                    });
                return PointerResult::Handled;
            }
        }
        else
        {
            screen.clicks_.reset();
        }
    }
    return PointerResult::Ignored;
}

ChessSelectionScreen::Control& ChessSelectionScreen::button(ControlKey key, UiRect frame, const std::string& text,
    UiAction activate, ChessSelectionButtonOptions options)
{
    auto& control = controls_.place(std::move(key), frame, std::move(activate), options.enabled, *this);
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
    const bool allowFavorite = !visible_.empty() && items_[selected_].allowFavorite;
    auto content = composeChessCharacterInspector(character, frame, characterInspector_, navigationFrame, true, allowFavorite ? 44 : 0);
    for (auto& item : content.controls)
    {
        auto itemControl = std::move(item);
        auto drawing = std::move(itemControl.drawing);
        const auto [column, row] = inspectedRow_.value_or(std::pair{ -1, -1 });
        const std::string& itemKey = visible_.empty() ? std::string("lineup") : items_[selected_].key;
        auto& target = button({ ControlKey::Inspector, itemKey,
            { column, row, itemControl.section, std::max(itemControl.entry, itemControl.growthIndex),
                itemControl.entryStep, itemControl.pageStep, itemControl.comboId.value_or(-1),
                itemControl.icon ? static_cast<int>(*itemControl.icon) : -1, itemControl.infoIndex } },
            itemControl.frame, itemControl.label, [this, itemControl, index = selected_](UiFlow ui) -> UiTask<void>
            {
                if (itemControl.infoCard)
                {
                    co_await chessInfoPopoverAction(*this, itemControl.frame, *itemControl.infoCard)(ui);
                    co_return;
                }
                if (itemControl.comboId)
                {
                    co_await showCombo(ui, index, *itemControl.comboId);
                    co_return;
                }
                applyChessInspectorControl(characterInspector_, itemControl);
                if (!inspection_)
                {
                    expanded_ = characterInspector_.expanded;
                }
            },
            { .icon = itemControl.icon, .selected = itemControl.selected, .action = itemControl.action });
        target.tooltip = itemControl.tooltip;
        target.infoCard = std::move(itemControl.infoCard);
        UIRenderer::getInstance()->draw(drawing);
    }
    UIRenderer::getInstance()->draw(content.drawing);
    if (allowFavorite)
    {
        const int right = frame.x + frame.w - (character.growthSummary ? 68 : 0);
        favoriteControl({ right - 48, frame.y + 8, 40, 40 }, character.roleId);
    }
    addGlossary(content.glossaryMarks);
}

void ChessSelectionScreen::addGlossary(std::span<const ChessTermMark> marks, bool inScroll)
{
    if (marks.empty()) return;
    const auto [column, row] = inspectedRow_.value_or(std::pair{-1, -1});
    const std::string& key = visible_.empty() ? std::string("lineup") : items_[selected_].key;
    for (const auto& mark : marks)
    {
        const auto frame = inScroll ? UiGeometry::intersection(mark.frame, details_->state().viewport())
                                    : std::optional{mark.frame};
        if (!frame) continue;
        auto action = chessGlossaryAction(*this, *frame, mark.topic);
        ControlKey termKey{ControlKey::GlossaryTerm, key,
            {column, row, characterInspector_.section, characterInspector_.entry,
                mark.sourceColumn, mark.sourceRow, mark.sourceOffset}};
        if (inScroll)
        {
            auto& target = detailControl(std::move(termKey), *frame, {});
            details_->addTerm(target, std::move(action));
            glossaryTargets_.push_back({mark.topic, &target});
        }
        else
        {
            auto& target = controls_.place(std::move(termKey), mark.frame, std::move(action), true, *this);
            glossaryTargets_.push_back({mark.topic, &target});
        }
    }
}

void ChessSelectionScreen::inspector(UiRect frame)
{
    using namespace UiGeometry;
    const bool showConfirm = !browseOnly_ && !visible_.empty();
    panel(frame.x, frame.y, frame.w, frame.h);
    const UiRect contentFrame = showConfirm
        ? UiRect{ frame.x, frame.y, frame.w, frame.h - 64 }
        : frame;
    if (inspection_)
    {
        const UiRect footer{ contentFrame.x + 12, contentFrame.y + contentFrame.h - 56, contentFrame.w - 24, 44 };
        const int halfW = (footer.w - 8) / 2;
        button({ ControlKey::CloseInspector }, { footer.x, footer.y, halfW, footer.h }, "返回獎勵", [this]
            {
                closeInspection();
            },
            { .icon = Icon::Left });
        characterInspector(*inspection_, contentFrame, UiRect{ footer.x + halfW + 8, footer.y, footer.w - halfW - 8, footer.h });
    }
    else if (!visible_.empty() && items_[selected_].character)
    {
        characterInspector(*items_[selected_].character, contentFrame);
    }
    else if (!visible_.empty())
    {
        const auto& item = items_[selected_];
        auto body = inset(contentFrame, 12);
        const auto header = takeTop(body, 78, 12);
        const int x = body.x, width = body.w, size = 22;
        image(item.image, { x, header.y, header.h, header.h });
        label(item.title, size, x + header.h + 12, header.y + 2, layout_ == ChessSelectionLayout::ShortChoice ? item.accent : ink, width - header.h - 12, 2);
        label(item.badge, 16, x + header.h + 12, header.y + header.h - 24, item.accent, width - header.h - 12);
        if (!item.subtitle.empty())
        {
            const auto subtitle = takeTop(body, 48);
            label(item.subtitle, 17, x, subtitle.y, muted, width, 2);
        }
        const bool hasDetails = detailRenderer_ || !item.description.empty() || !item.effectRows.empty();
        const auto drawScrollableText = [&](const std::string& value, UiRect viewport)
        {
            constexpr int fontSize = 18, rowHeight = fontSize + 6;
            viewport.w -= 20;
            const auto rows = wrapLines(value, viewport.w * 2 / fontSize);
            layoutDetails(viewport, static_cast<int>(rows.size()) * rowHeight);
            auto* renderer = UIRenderer::getInstance();
            renderer->pushClip(viewport);
            for (int i = 0; i < static_cast<int>(rows.size()); ++i)
                Font::getInstance()->draw(rows[i], fontSize, viewport.x, viewport.y + i * rowHeight - int(details_->offset().y), ink);
            renderer->popClip();
            details_->drawScrollbars();
        };
        const auto collapseButton = [&](UiRect action)
        {
            button({ ControlKey::CollapseDetails, item.key }, { action.x + action.w - 112, action.y, 112, action.h }, "收起", [this]
                {
                    expand(false);
                },
                { .icon = Icon::Collapse });
        };
        if (!item.effectRows.empty() && (!item.expandEffectRows || expanded_))
        {
            const auto collapse = item.expandEffectRows ? std::optional{takeBottom(body, 44, 12)} : std::nullopt;
            const int fontSize = 18;
            auto viewport = body;
            viewport.w -= 20;
            const auto text = layoutPanelText(item.effectRows, viewport.w, fontSize, true);
            std::vector<ChessTermMark> glossaryMarks;
            layoutDetails(viewport, text.height);
            auto* renderer = UIRenderer::getInstance();
            renderer->pushClip(viewport);
            for (const auto& row : text.lines)
            {
                const int y = viewport.y + row.y - int(details_->offset().y);
                if (y >= viewport.y + viewport.h || y + row.fontSize <= viewport.y) continue;
                auto marks = drawChessTermLine(row, x + row.indentPixels, y, panelTextColor(row.tone));
                glossaryMarks.insert(glossaryMarks.end(), marks.begin(), marks.end());
            }
            renderer->popClip();
            details_->drawScrollbars();
            addGlossary(glossaryMarks, true);
            if (collapse) collapseButton(*collapse);
        }
        else if (expanded_ && hasDetails)
        {
            const auto action = takeBottom(body, 44, 12);
            if (detailRenderer_)
            {
                detailRenderer_(selected_, body);
            }
            else
            {
                drawScrollableText(item.description, body);
            }
            collapseButton(action);
        }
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
            if (!item.related.empty())
            {
                const auto related = takeBottom(body, 84, 8);
                label(item.relatedTitle, 15, x, related.y, muted, width);
                for (int i = 0; i < std::min(6, static_cast<int>(item.related.size())); ++i)
                {
                    image(item.related[i], { x + i * width / 6, related.y + 24, width / 6 - 8, 48 });
                }
            }
            if (!item.summary.empty())
                drawScrollableText(item.summary, {x, body.y + 8, width, body.h - 16});
            if (item.comboId >= 0)
                button({ ControlKey::ExpandDetails, item.key }, action, "詳細資料",
                    [this, index = selected_, id = item.comboId](UiFlow ui) { return showCombo(std::move(ui), index, id); },
                    { .icon = Icon::Right });
            else if (hasDetails)
            {
                button({ ControlKey::ExpandDetails, item.key }, action, "詳細資料", [this]
                    {
                        expand(true);
                    },
                    { .icon = Icon::Right });
            }
        }
    }
    if (showConfirm)
    {
        const auto& item = items_[selected_];
        const UiRect action{ frame.x + 12, frame.y + frame.h - 60, frame.w - 24, 52 };
        UIRenderer::getInstance()->fillColor(line, frame.x + 12, action.y - 6, frame.w - 24, 1);
        button({ ControlKey::Confirm, item.key }, action, confirmationLabel(), [this, index = selected_]
            {
                return complete(index);
            },
            { .primary = true, .enabled = item.actionEnabled });
    }
}

void ChessSelectionScreen::drawTopmostOverlay()
{
    if (!isInputOwner())
    {
        return;
    }
    for (const auto& link : glossaryTargets_)
        drawChessTermFocus(*link.control);
    auto& pointer = PointerInput::instance();
    auto* target = hoverTarget(pointer.logicalPointerUiPosition());
    if ((usesKeyboardFocus() || pointer.hasMouseHover()) && drawChessTermPreview(glossaryTargets_, target))
        return;
    if (GameUtil::isMobileDevice()) return;
    if (!target || target == this || target == details_ || target == cards_)
    {
        return;
    }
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
    tooltipSurface(tooltip);
    for (const auto& line : layout.lines)
        drawChessTermLine(line, tooltip.x + 12, tooltip.y + 12 + line.y, ink);
}

void ChessSelectionScreen::layout()
{
    controls_.beginLayout();
    detailControls_.beginLayout();
    details_->clearTerms();
    glossaryTargets_.clear();
    detailsUsed_ = false;
    drawing_ = { };
    {
        auto recording = UIRenderer::getInstance()->record(drawing_);
        compose();
    }
    details_->setVisible(detailsUsed_);
    cards_->setVisible(hasScrollableCards());
    detailControls_.endLayout();
    controls_.endLayout();
    if (auto focus = std::exchange(restoredFocus_, std::nullopt))
    {
        restoreSelectionFocus(*focus);
    }
}

void ChessSelectionScreen::resetDetails()
{
    details_->clearTerms();
    details_->invalidateContentGesture();
    restoredDetailScroll_.reset();
    details_->scroll({ UiNavigation::First });
}

void ChessSelectionScreen::layoutDetails(UiRect viewport, int contentHeight)
{
    detailsUsed_ = true;
    details_->layout(viewport, { viewport.w, contentHeight });
    if (auto offset = std::exchange(restoredDetailScroll_, std::nullopt))
    {
        details_->scrollBy({ 0, *offset - details_->offset().y });
    }
}

void ChessSelectionScreen::layoutCards(UiRect viewport, int columns, int rowStep, UiSize gap)
{
    cards_->layoutCards(viewport, columns, rowStep, gap);
    if (auto offset = std::exchange(restoredCardScroll_, std::nullopt))
        cards_->scrollBy({0, *offset - cards_->offset().y});
    if (auto position = std::exchange(revealCard_, std::nullopt))
        cards_->reveal(*position);
}

void ChessSelectionScreen::draw()
{
    UIRenderer::getInstance()->draw(drawing_);
}

void ChessSelectionScreen::compose()
{
    if (layout_ == ChessSelectionLayout::CharacterDialog)
    {
        constexpr UiRect dialog{ 304, 38, 672, 644 };
        modalShell(dialog, title_, true, { modalFill.r, modalFill.g, modalFill.b, 255 });
        auto& close = button({ ControlKey::Back }, { dialog.x + dialog.w - 60, dialog.y + 14, 44, 44 },
            {}, resultAction(-1), { .icon = Icon::Close });
        if (!focusedChild()) close.focus();
        auto body = UiGeometry::inset(dialog, 12);
        UiGeometry::takeTop(body, 52);
        characterInspector(*items_[selected_].character, body);
        return;
    }
    // Share the scene backdrop and a single translucent surface with management to avoid double-dimming.
    if (layout_ == ChessSelectionLayout::Dialog)
    {
        const int dialogColumns = 2;
        const int rowHeight = 60;
        const int rows = (static_cast<int>(items_.size()) + dialogColumns - 1) / dialogColumns;
        const int dialogWidth = 800, sidePadding = 32;
        const int contentWidth = dialogWidth - sidePadding * 2;
        const int noteSize = 18;
        const auto noteRows = wrapLines(headerNote_, contentWidth * 2 / noteSize);
        const int noteHeight = static_cast<int>(noteRows.size()) * (noteSize + 6);
        const int titleHeight = 84, bottomPadding = 36;
        const int choicesHeight = rows * rowHeight + (rows - 1) * 12;
        const int height = titleHeight + noteHeight + 12 + choicesHeight + bottomPadding;
        const UiRect dialog{ (1280 - dialogWidth) / 2, (720 - height) / 2, dialogWidth, height };
        UiRect choices{ dialog.x + sidePadding, dialog.y + titleHeight, contentWidth, height - titleHeight - bottomPadding };
        const auto note = UiGeometry::takeTop(choices, noteHeight, 12);
        modalShell(dialog, title_, exitable_);
        if (exitable_)
        {
            button({ ControlKey::Back }, { dialog.x + dialog.w - 56, dialog.y + 12, 44, 44 }, { }, [this](UiFlow ui)
                {
                    return dismissSelection(std::move(ui));
                },
                { .icon = Icon::Close });
        }
        for (int i = 0; i < static_cast<int>(noteRows.size()); ++i)
        {
            label(noteRows[i], noteSize, note.x, note.y + i * (noteSize + 6), muted, note.w);
        }
        for (int visual = 0; visual < static_cast<int>(items_.size()); ++visual)
        {
            const int i = dialogPrimary_ == 0 && items_.size() == 2 ? 1 - visual : visual;
            const auto frame = UiGeometry::gridCell(choices, visual, dialogColumns, rows, { 16, 12 });
            auto state = itemControl(frame, i).interaction();
            state.primary = dialogPrimary_ == i && dialogDestructive_ != i;
            state.destructive = dialogDestructive_ == i;
            controlButton(frame, items_[i].title, Type::body, state);
        }
        return;
    }
    const int titleRight = ChessUiStyle::page(title_, { }, Type::sectionTitle);
    int headerCursorX = titleRight + 24;
    for (const auto& headerTab : headerTabs_)
    {
        const int tabW = std::max(88, Font::getTextDrawSize(headerTab.label) * 9 + (headerTab.icon ? 44 : 28));
        const UiRect tabFrame{ headerCursorX, 20, tabW, 44 };
        button({ ControlKey::HeaderTab, headerTab.label, { headerTab.value } }, tabFrame, headerTab.label,
            [this, value = headerTab.value, selected = headerTab.selected]() -> UiTask<void>
            {
                if (selected)
                {
                    co_return;
                }
                selectedHeaderTab_ = value;
                co_await complete(-1);
            },
            { .icon = headerTab.icon, .selected = headerTab.selected });
        headerCursorX += tabW + 8;
    }
    if (!headerNote_.empty())
    {
        const auto note = chessSelectionHeaderNoteBounds(headerTabs_.empty() ? titleRight : headerCursorX - 24,
            exitable_, Engine::getInstance()->getUIWidth());
        if (note.width > 0)
        {
            label(headerNote_, Type::metadata, note.x, 34, muted, note.width);
        }
    }
    if (exitable_)
    {
        button({ ControlKey::Back }, { 1080, 20, 168, 44 }, "返回", [this](UiFlow ui)
            {
                return dismissSelection(std::move(ui));
            },
            { .icon = Icon::Left });
    }
    if (layout_ == ChessSelectionLayout::Overview)
    {
        drawOverview();
        return;
    }
    if (layout_ == ChessSelectionLayout::Tabbed)
    {
        drawTabbed();
        return;
    }
    if (layout_ == ChessSelectionLayout::Talent)
    {
        drawTalent();
        return;
    }
    if (layout_ == ChessSelectionLayout::ShortChoice)
    {
        drawChoice();
        return;
    }
    if (layout_ == ChessSelectionLayout::Command)
    {
        const int first = page_ * pageSize();
        const int count = std::min(pageSize(), static_cast<int>(items_.size()) - first);
        const int rowHeight = 64;
        const int top = (720 - count * rowHeight) / 2;
        const int left = 304, width = 672;
        panel(left - 16, top - 12, width + 32, count * rowHeight + 24);
        for (int local = 0; local < count; ++local)
        {
            const int i = first + local;
            const auto& item = items_[i];
            UiRect frame{ left, top + local * rowHeight, width, rowHeight - 4 };
            auto state = itemControl(frame, i).interaction();
            state.selected = selected_ == i;
            controlSurface(frame, state);
            const int iconSize = 24;
            image(item.image, {frame.x + 20, frame.y + (frame.h - iconSize) / 2, iconSize, iconSize});
            label(item.title, 22, frame.x + 76, frame.y + (frame.h - 22) / 2, ink, frame.w - 104, 2);
        }
        const int pages = std::max(1, (static_cast<int>(items_.size()) + pageSize() - 1) / pageSize());
        if (pages > 1)
        {
            panel(left - 16, 644, width + 32, 60);
            label(std::format("{} / {} · 共 {} 項", page_ + 1, pages, items_.size()),
                18, 488, 666, muted, 320);
        }
        if (page_ > 0)
        {
            button({ ControlKey::PreviousPage }, { 368, 652, 64, 44 }, { }, [this]
                {
                    changePage(-1);
                },
                { .icon = Icon::Left });
        }
        if (first + count < static_cast<int>(items_.size()))
            button({ ControlKey::NextPage }, { 824, 652, 64, 44 }, { }, [this]
                {
                    changePage(1);
                },
                { .icon = Icon::Right });
        return;
    }
    UiRect catalogue{ 16, 80, 1248, 560 };
    if (!headerSynergies_.empty())
    {
        const UiRect synergyBar{ 16, 72, 1248, 84 };
        panel(synergyBar.x, synergyBar.y, synergyBar.w, synergyBar.h);
        label("潛在羈絆", 16, synergyBar.x + 12, synergyBar.y + 33, muted, 76);
        constexpr int columns = 12;
        constexpr int capacity = columns * 2;
        const UiRect chips{ synergyBar.x + 96, synergyBar.y + 4, synergyBar.w - 108, 76 };
        const int visible = std::min(capacity, static_cast<int>(headerSynergies_.size()));
        for (int i = 0; i < visible; ++i)
        {
            const auto& badge = headerSynergies_[i];
            const auto chip = UiGeometry::gridCell(chips, i, columns, 2, { 4, 0 });
            std::string tip = badge.tooltipHeading;
            for (const auto& line : badge.tooltipEffects)
            {
                if (!tip.empty()) tip += "\n";
                tip += line;
            }
            auto& ctrl = button({ControlKey::Synergy, "header-synergy", {i}}, chip, {},
                [this, action = badge.onClick](UiFlow ui) -> UiTask<void>
                {
                    const auto before = Save::getInstance()->chessFavorites();
                    if (action) co_await action(std::move(ui));
                    if (Save::getInstance()->chessFavorites() != before)
                    {
                        co_await reloadHeaderTab();
                    }
                });
            ctrl.tooltip = std::move(tip);
            asset("chess-synergies", badge.iconId, { chip.x, chip.y + 2, 36, 36 }, false, badge.active ? gold : muted);
            const int countSize = std::min(20, (chip.w - 38) * 2 / std::max(1, Font::getTextDrawSize(badge.countText)));
            label(badge.countText, countSize, chip.x + 38, chip.y + (chip.h - countSize) / 2, badge.active ? ink : muted, chip.w - 38);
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
        button({ ControlKey::Category, category }, frame, caption, [this, category]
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
    layoutCards(cards, columns(), 138, {8, 10});
    auto* renderer = UIRenderer::getInstance();
    renderer->pushClip(cards);
    for (int pos = cards_->firstVisible(); pos < cards_->endVisible(); ++pos)
    {
        const int index = visible_[pos];
        const auto& item = items_[index];
        const auto frame = cards_->cardFrame(pos);
        controlSurface(frame, cardInteraction(frame, index));
        image(item.image, {frame.x + 12, frame.y + 8, 60, 64});
        const bool banned = item.character && item.character->banned;
        if (banned) bannedOutline(frame);
        if (item.allowFavorite && item.character && Save::getInstance()->chessFavorites().contains(item.character->roleId))
            asset("chess-preparation", iconId(Icon::BookmarkFilled), {frame.x + frame.w - 32, frame.y + 8, 24, 24});
        label(item.badge, 15, frame.x + 84, frame.y + 16, item.accent, 108, 2);
        label(item.title, 19, frame.x + 12, frame.y + 80, item.character ? item.accent : ink, frame.w - 24);
        label(banned ? "已封禁 · 本局永久" : item.subtitle, 14, frame.x + 12, frame.y + 106,
            banned ? negative : shopMode_ ? gold :
                                            muted,
            frame.w - 24);
    }
    renderer->popClip();
    cards_->drawScrollbars();
    if (visible_.empty()) label("沒有符合的項目", 20, catalogue.x + 32, catalogue.y + 110, muted, 768);
    if (!visible_.empty() || inspection_)
    {
        inspector(inspectionFrame);
    }
    if (lineup_)
    {
        drawLineupStrip();
    }
}

void ChessSelectionScreen::drawOverview()
{
    panel(16, 80, 276, 624);
    const UiRect viewport{28, 92, 232, 600};
    layoutCards(viewport, 1, browseOnly_ ? 60 : 50, {0, browseOnly_ ? 4 : 6});
    auto* renderer = UIRenderer::getInstance();
    renderer->pushClip(viewport);
    for (int pos = cards_->firstVisible(); pos < cards_->endVisible(); ++pos)
    {
        const int index = visible_[pos];
        const auto& item = items_[index];
        const auto area = cards_->cardFrame(pos);
        controlSurface(area, cardInteraction(area, index));
        if (!browseOnly_)
        {
            image(item.image, {area.x + 6, area.y + 5, 34, 34});
            const int badgeX = area.x + area.w - 56;
            if (item.badgeIcon)
                asset("chess-preparation", iconId(*item.badgeIcon), {badgeX - 24, area.y + 12, 20, 20}, false, item.accent);
            label(item.title, Type::body, area.x + 48, area.y + 13, item.badgeIcon ? muted : ink,
                badgeX - area.x - (item.badgeIcon ? 76 : 56));
            label(item.badge, Type::metadata, badgeX, area.y + 14, item.accent, 48);
            continue;
        }
        image(item.image, {area.x + 8, area.y + 8, 36, 36});
        label(item.title, 20, area.x + 54, area.y + 6, item.accent, area.w - 62);
        label(item.badge, 16, area.x + 54, area.y + 32, item.accent, area.w - 62);
    }
    renderer->popClip();
    cards_->drawScrollbars();

    const auto& item = items_[selected_];
    panel(304, 80, browseOnly_ ? (inspection_ ? 276 : 960) : 536, 624);
    if (!browseOnly_) panel(852, 80, 412, 624);
    image(item.image, {324, 96, 48, 48});
    label(item.title, 28, 388, 104, gold, chessSelectionOverviewTitleWidth(browseOnly_, inspection_.has_value()));
    if (browseOnly_)
    {
        if (!inspection_) label(item.badge + " · " + item.subtitle, 20, 900, 110, item.accent, 336);
        drawOverviewBody({324, 174, 920, 454}, 20);
        if (inspection_)
        {
            panel(592, 80, 672, 624);
            UIRenderer::getInstance()->fillColor(line, 604, 640, 648, 1);
            button({ ControlKey::CloseInspector }, { 604, 648, 316, 44 }, "返回羈絆", [this]
                {
                    closeInspection();
                },
                { .icon = Icon::Left });
            characterInspector(*inspection_, { 592, 80, 672, 560 }, UiRect{ 936, 648, 316, 44 });
        }
    }
    else
    {
        UIRenderer::getInstance()->fillColor(line, 864, 640, 388, 1);
        if (!inspection_) label(item.badge, Type::body, 1060, 110, item.accent, 176);
        label(item.subtitle, Type::body, 324, 152, muted, 500);
        drawOverviewBody({324, 190, 920, 502}, Type::body);
        if (inspection_)
        {
            UIRenderer::getInstance()->fillColor(line, 864, 572, 388, 1);
            button({ ControlKey::CloseInspector }, { 864, 584, 188, 44 }, "返回獎勵", [this]
                {
                    closeInspection();
                },
                { .icon = Icon::Left });
            characterInspector(*inspection_, { 852, 80, 412, 496 }, UiRect{ 1064, 584, 188, 44 });
        }
        button({ ControlKey::Confirm, item.key }, { 864, 648, 388, 44 }, confirmationLabel(), [this, index = selected_]
            {
                return complete(index);
            },
            { .primary = true });
    }
}

void ChessSelectionScreen::drawTabbed()
{
    panel(16, 76, 1248, 64);
    const int count = static_cast<int>(items_.size());
    const UiRect tabs{ 24, 84, 1232, 52 };
    for (int i = 0; i < count; ++i)
        button({ ControlKey::Tab, items_[i].key }, UiGeometry::gridCell(tabs, i, count, 1, { 6, 0 }), items_[i].title, [this, i]
            {
                select(i);
            },
            { .selected = selected_ == i });

    panel(16, 148, inspection_ ? 564 : 1248, 556);
    const auto& item = items_[selected_];
    if (!item.subtitle.empty() && !inspection_) label(item.subtitle, 18, 40, 168, muted, 1180);
    const int top = item.subtitle.empty() || inspection_ ? 168 : 206;
    drawOverviewBody({40, top, inspection_ ? 520 : 1200, 686 - top}, 20);
    if (inspection_)
    {
        panel(592, 148, 672, 556);
        UIRenderer::getInstance()->fillColor(line, 604, 640, 648, 1);
        button({ ControlKey::CloseInspector }, { 604, 648, 316, 44 }, "返回列表", [this]
            {
                closeInspection();
            },
            { .icon = Icon::Left });
        characterInspector(*inspection_, { 592, 148, 672, 492 }, UiRect{ 936, 648, 316, 44 });
    }
}

void ChessSelectionScreen::drawOverviewBody(UiRect frame, int fontSize)
{
    const auto& item = items_[selected_];
    const int lineHeight = fontSize + 6;

    struct Row
    {
        const ChessOverviewRow* source;
        int index;
        int y;
        int height{ };
        PanelTextLayout text;
        std::vector<ChessCharacterEntry> entries;
    };

    struct Column
    {
        std::vector<Row> rows;
        int height{};
    };
    std::vector<Column> columns;
    constexpr int headingHeight = 34;
    constexpr int rowGap = 8;
    int headingSpace{};
    int contentHeight{ };
    std::vector<ChessTermMark> glossaryMarks;
    std::vector<ChessTerm> linkedTerms;
    const auto tableWidth = [&](const ChessOverviewColumn& column)
    {
        return std::min(column.width - Spacing::padding, frame.w - Spacing::gap);
    };
    for (const auto& column : item.overview)
    {
        std::vector<Row> rows;
        int y = 3;
        for (int index = 0; index < static_cast<int>(column.rows.size()); ++index)
        {
            const auto& row = column.rows[index];
            if (row.heading && index > 0) y += rowGap;
            Row content{ .source = &row, .index = index, .y = y };
            if (row.synergies)
            {
                content.entries = row.synergies();
                const int perLine = (column.width - 80) / 90;
                content.height = content.entries.empty() ? 32 :
                    (static_cast<int>(content.entries.size()) + perLine - 1) / perLine * 40;
            }
            else
            {
                auto detail = row.detail;
                if (!row.cells && detail.text.empty()) detail.text = row.text;
                detail.wrapping = DisplayTextWrapping::Prose;
                detail.spacingAfter = row.cells ? 4 : 6;
                const bool linkTerms = !row.cells && !inspection_;
                if (linkTerms)
                {
                    auto& terms = detail.glossary.text.empty() ? detail.terms : detail.glossary.terms;
                    std::erase_if(terms, [&](const ChessTermSpan& term) {
                        const auto* conceptTerm = std::get_if<ChessTerm>(&term.topic);
                        return conceptTerm && std::ranges::contains(linkedTerms, *conceptTerm);
                    });
                }
                const int width = row.cells ? overviewCells(tableWidth(column)).width(1) - 8
                                            : column.width - (row.inspect ? 48 : 16);
                const int size = row.cells ? (row.heading ? Type::metadata : Type::body) : fontSize;
                if (!detail.text.empty())
                    content.text = layoutPanelText(std::span(&detail, 1), width, size, linkTerms);
                linkedTerms.insert(linkedTerms.end(), content.text.terms.begin(), content.text.terms.end());
                content.height = row.cells ? (row.heading ? headingHeight : std::max(52, content.text.height + 12))
                                           : static_cast<int>(content.text.lines.size()) * lineHeight;
                if (row.cells && row.heading && index == 0) headingSpace = y + headingHeight + rowGap;
            }
            y += content.height + rowGap;
            rows.push_back(std::move(content));
        }
        if (headingSpace) y -= rowGap;
        contentHeight = std::max(contentHeight, y);
        columns.push_back({std::move(rows), y});
    }
    // The tabbed drawer already supplies the narrower viewport when inspecting a unit.
    if (inspection_ && layout_ != ChessSelectionLayout::Tabbed)
    {
        frame.w = item.overview.front().width - (browseOnly_ ? 20 : 32);
    }
    if (layout_ == ChessSelectionLayout::Overview && !browseOnly_)
    {
        frame.h = 448;
    }
    auto viewport = frame;
    UiGeometry::takeTop(viewport, headingSpace);
    layoutDetails(viewport, contentHeight - headingSpace);
    auto* renderer = UIRenderer::getInstance();
    int x = frame.x;
    for (int i = 0; i < static_cast<int>(columns.size()); ++i)
    {
        if (inspection_ && layout_ != ChessSelectionLayout::Tabbed && i + 1 == static_cast<int>(columns.size()))
        {
            break;
        }
        if (inspection_ && layout_ == ChessSelectionLayout::Tabbed && i != inspectedRow_->first)
        {
            continue;
        }
        const int width = item.overview[i].width;
        // Keep short lineup lists visible while the longer column scrolls.
        const int offset = headingSpace ? std::min(int(details_->offset().y), std::max(0, columns[i].height - frame.h))
                                        : int(details_->offset().y);
        const Row* heading{};
        renderer->pushClip(viewport);
        for (const auto& content : columns[i].rows)
        {
            const auto& row = *content.source;
            const int y = frame.y + content.y - offset;
            if (row.cells && row.heading && y < viewport.y)
            {
                heading = &content;
                continue;
            }
            const auto synergyControl = [&](int id, UiRect area) -> Control&
            {
                auto& target = detailControl({ ControlKey::Synergy, item.key, { i, content.index, id } },
                    area, [this, index = selected_, id](UiFlow ui) { return showCombo(std::move(ui), index, id); });
                controlSurface(area, target.interaction());
                return target;
            };
            if (row.synergies)
            {
                label(row.text, fontSize, x, y, row.color, 60);
                const int perLine = (width - 80) / 90;
                for (int n = 0; n < static_cast<int>(content.entries.size()); ++n)
                {
                    const auto& entry = content.entries[n];
                    const UiRect area{ x + 64 + n % perLine * 90, y - 3 + n / perLine * 40, 88, 38 };
                    synergyControl(entry.id, area).tooltip = entry.tooltip;
                    drawChessCharacterSynergyIcon(entry, area);
                }
                continue;
            }
            const UiRect area = row.cells ? UiRect{x, y, tableWidth(item.overview[i]), content.height}
                                          : UiRect{x, y - 3, width - 20, content.height + 6};
            if (row.inspect)
            {
                const auto rowKey = std::pair{ i, content.index };
                auto state = detailControl({ ControlKey::InspectRow, item.key, { i, content.index } }, area,
                    [this, rowKey, inspect = row.inspect]
                    {
                        inspection_ = inspect();
                        characterInspector_ = { };
                        inspectedRow_ = rowKey;
                    }).interaction();
                state.selected = inspectedRow_ == rowKey;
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
                auto marks = drawChessTermLine(line, x + (row.inspect ? 6 : 0), lineY, row.color);
                for (auto& mark : marks)
                {
                    mark.sourceColumn = i;
                    mark.sourceRow = content.index;
                }
                glossaryMarks.insert(glossaryMarks.end(), marks.begin(), marks.end());
            }
        }
        renderer->popClip();
        if (heading)
            drawOverviewCells(*heading->source, {x, viewport.y - rowGap - headingHeight, tableWidth(item.overview[i]), headingHeight},
                heading->text);
        x += width;
    }
    details_->drawScrollbars();
    addGlossary(glossaryMarks, true);
}

void ChessSelectionScreen::drawTalent()
{
    // Fixed 1280x720 canvas; talent details overflowing the viewport are scrollable.
    panel(16, 80, 288, 624);
    for (int index = 0; index < static_cast<int>(items_.size()); ++index)
    {
        const auto& item = items_[index];
        const UiRect frame{ 28, 96 + index * 104, 264, 96 };
        auto state = itemControl(frame, index).interaction();
        state.selected = selected_ == index;
        controlSurface(frame, state);
        loadedAsset(item.image.group, item.image.id, {frame.x + 12, frame.y + 12, 72, 72});
        label(item.title, 28, frame.x + 104, frame.y + 30, selected_ == index ? gold : ink, 148);
    }

    const auto& item = items_[selected_];
    assert(item.talent);
    panel(316, 80, 948, 624);
    loadedAsset(item.image.group, item.image.id, {336, 100, 144, 144});
    label(item.title, 32, 504, 104, gold, 720);
    label(item.talent->description, 21, 504, 154, ink, 736, 4, 6);
    if (!item.talent->facts.empty())
    {
        const auto frame = chessTalentSelectionTableFrame;
        const auto metrics = measureChessTalentFactTable(*item.talent, frame.w, chessTalentSelectionTableFontSize);
        if (metrics.height <= frame.h)
        {
            drawChessTalentFactTable(*item.talent, frame.x, frame.y, metrics);
        }
        else
        {
            layoutDetails(frame, metrics.height);
            auto* renderer = UIRenderer::getInstance();
            renderer->pushClip(frame);
            drawChessTalentFactTable(*item.talent, frame.x, frame.y - int(details_->offset().y), metrics);
            renderer->popClip();
            details_->drawScrollbars();
        }
    }

    button({ ControlKey::Confirm, item.key }, { 936, 646, 312, 48 }, confirmationLabel(), [this, index = selected_]
        {
            return complete(index);
        },
        { .primary = true });
}

void ChessSelectionScreen::drawChoice()
{
    const bool simpleChoice = !detailRenderer_ && !inspection_ && std::ranges::all_of(items_, [](const auto& item)
        {
            return !item.character && item.effectRows.empty() && item.facts.empty()
                && item.related.empty() && item.description.empty();
        });
    UiRect choices{ 16, 80, 1248, 560 };
    std::optional<UiRect> inspectionFrame;
    if (!simpleChoice)
    {
        inspectionFrame = UiGeometry::takeRight(choices, 360, 16);
    }
    panel(choices.x, choices.y, choices.w, choices.h);
    const UiRect cards{ choices.x + 16, choices.y + 28, choices.w - 32, choices.h - 56 };
    for (int index = 0; index < static_cast<int>(items_.size()); ++index)
    {
        const auto& item = items_[index];
        const auto frame = UiGeometry::gridCell(cards, index, 3, 1, { 12, 0 });
        auto state = itemControl(frame, index).interaction();
        state.selected = selected_ == index;
        controlSurface(frame, state);
        auto body = UiGeometry::inset(frame, 16, 12);
        std::optional<UiRect> cardConfirm;
        if (simpleChoice && !browseOnly_)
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
        if (cardConfirm)
        {
            button({ ControlKey::Confirm, item.key }, *cardConfirm,
                item.actionLabel.empty() ? actionLabel_ : item.actionLabel,
                [this, index]
                {
                    select(index);
                    return complete(index);
                },
                { .primary = selected_ == index, .action = selected_ != index, .enabled = item.actionEnabled });
        }
    }
    if (inspectionFrame)
    {
        inspector(*inspectionFrame);
    }
    if (lineup_)
    {
        drawLineupStrip();
    }
}

void ChessSelectionScreen::drawLineupStrip()
{
    assert(lineup_);
    const auto& panelData = *lineup_;
    const auto& lineup = panelData.context;
    auto* renderer = UIRenderer::getInstance();

    // Match the symmetric 16px horizontal margin of the selection header and card panel above.
    constexpr UiRect strip{ 16, 648, 1248, 64 };
    panel(strip.x, strip.y, strip.w, strip.h);
    renderer->drawRoundedRect({ gold.r, gold.g, gold.b, 64 }, strip.x, strip.y, strip.w, strip.h, Spacing::panelCorner);

    // Rightmost: read-only full lineup drawer button.
    const UiRect drawerFrame{ strip.x + strip.w - 154, strip.y + 10, 140, 44 };
    if (panelData.openDrawer)
    {
        button({ ControlKey::LineupDrawer }, drawerFrame, "查看陣容",
            [this, tab = lineup.defaultDrawerTab](UiFlow ui)
            {
                return lineup_->openDrawer(std::move(ui), tab);
            },
            { .icon = Icon::Eye, .action = true });
    }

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

        auto& synControl = controls_.place({ ControlKey::LineupSynergy, std::to_string(syn.comboId) }, pill,
            [this, id = syn.comboId](UiFlow ui)
            {
                return showCombo(std::move(ui), -1, id);
            }, panelData.comboSource != nullptr, *this);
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
    label(std::format("{}/{}", lineup.deployedCount, lineup.deployedLimit), 15, x, strip.y + 32, gold, 48);
    x += 52;

    const int chipW = 46;
    const int chipH = 48;
    const int chipGap = 6;
    const int chipY = strip.y + 8;

    const auto drawUnitChip = [&](const ChessRewardLineupUnit& unit, int chipX)
    {
        const UiRect frame{ chipX, chipY, chipW, chipH };
        auto& unitControl = controls_.place({ ControlKey::LineupUnit, std::to_string(unit.instanceId) }, frame,
            [this, id = unit.instanceId]
            {
                if (inspectedLineupInstanceId_ == id)
                {
                    closeInspection();
                }
                else if (lineup_ && lineup_->inspectUnit)
                {
                    expanded_ = false;
                    inspection_ = lineup_->inspectUnit(id);
                    inspectedLineupInstanceId_ = id;
                    inspectedRow_.reset();
                    characterInspector_ = {};
                }
            }, panelData.inspectUnit != nullptr, *this);
        unitControl.infoCard = ChessInfoCardContent{.title = unit.name, .description = unit.equipmentNames(),
            .titleColor = chessPieceTierColor(unit.cost)};

        auto state = unitControl.interaction();
        state.selected = inspectedLineupInstanceId_ == unit.instanceId;
        controlSurface(frame, state);

        asset("head", unit.headId, { frame.x + 7, frame.y + 5, 32, 32 });
        renderer->fillColor(chessPieceTierColor(unit.cost), frame.x + 2, frame.y + frame.h - 3, frame.w - 4, 2);

        const std::string stars = std::format("{}★", unit.star);
        renderer->fillColor({ 18, 16, 14, 200 }, frame.x + 2, frame.y + 2, 22, 13);
        label(stars, 11, frame.x + 3, frame.y + 2, gold, 22);

        // Equipment slot indicators (left = weapon, right = armor) at bottom-right.
        const auto drawSlotDot = [&](int dotX, bool filled)
        {
            if (!filled) return;
            constexpr int dotSize = 6;
            const int dotY = frame.y + frame.h - 11;
            renderer->fillColor(gold, dotX, dotY, dotSize, dotSize);
        };
        drawSlotDot(frame.x + frame.w - 17, unit.weaponItemId >= 0);
        drawSlotDot(frame.x + frame.w - 9, unit.armorItemId >= 0);
    };

    const int maxChipsRight = rightBound - 8;
    int hiddenCount = 0;
    for (int i = 0; i < static_cast<int>(lineup.deployed.size()); ++i)
    {
        const int remainingAfter = static_cast<int>(lineup.deployed.size()) - i - 1 + static_cast<int>(lineup.bench.size());
        const int neededRight = remainingAfter > 0 ? x + chipW + chipGap + 40 : x + chipW;
        if (neededRight > maxChipsRight)
        {
            hiddenCount += static_cast<int>(lineup.deployed.size()) - i;
            break;
        }
        drawUnitChip(lineup.deployed[i], x);
        x += chipW + chipGap;
    }

    if (!lineup.bench.empty())
    {
        if (hiddenCount == 0 && x + 52 + chipW <= maxChipsRight)
        {
            renderer->fillColor(line, x + 2, strip.y + 14, 1, 36);
            x += 10;
            label("替補", 13, x, strip.y + 12, muted, 36);
            label(std::to_string(lineup.bench.size()), 15, x + 8, strip.y + 32, muted, 28);
            x += 38;
            for (int i = 0; i < static_cast<int>(lineup.bench.size()); ++i)
            {
                const int remainingAfter = static_cast<int>(lineup.bench.size()) - i - 1;
                const int neededRight = remainingAfter > 0 ? x + chipW + chipGap + 40 : x + chipW;
                if (neededRight > maxChipsRight)
                {
                    hiddenCount += static_cast<int>(lineup.bench.size()) - i;
                    break;
                }
                drawUnitChip(lineup.bench[i], x);
                x += chipW + chipGap;
            }
        }
        else
        {
            hiddenCount += static_cast<int>(lineup.bench.size());
        }
    }

    if (hiddenCount > 0 && x + 38 <= maxChipsRight && panelData.openDrawer)
    {
        const UiRect moreFrame{ x, chipY, 40, chipH };
        auto& moreBtn = button({ ControlKey::LineupDrawer, "more" }, moreFrame, std::format("+{}", hiddenCount),
            [this](UiFlow ui)
            {
                return lineup_->openDrawer(std::move(ui), 0);
            });
        moreBtn.tooltip = std::format("其餘 {} 枚棋子", hiddenCount);
    }
}

std::string ChessSelectionScreen::confirmationLabel() const
{
    if (!items_[selected_].actionLabel.empty())
    {
        return items_[selected_].actionLabel;
    }
    return layout_ == ChessSelectionLayout::Talent ? actionLabel_ + " · " + items_[selected_].title : actionLabel_;
}

Widget::PointerResult ChessSelectionScreen::onPointerEvent(const PointerEvent& event)
{
    if (event.phase == PointerPhase::Wheel)
    {
        if (inspection_ && event.uiPosition.x >= (browseOnly_ ? 592 : 852))
        {
            if (characterInspector_.expanded)
            {
                characterInspector_.page += event.wheel.y > 0 ? -1 : 1;
            }
            return PointerResult::Handled;
        }
        if (layout_ == ChessSelectionLayout::CharacterDialog)
        {
            if (expanded_ && event.wheel.y != 0) characterInspector_.page += event.wheel.y > 0 ? -1 : 1;
            return PointerResult::Handled;
        }
        if (items_[selected_].character && expanded_ && event.uiPosition.x >= 904)
        {
            characterInspector_.page += event.wheel.y > 0 ? -1 : 1;
            return PointerResult::Handled;
        }
        if (hasScrollableCards() || event.uiPosition.x >= 904 || layout_ == ChessSelectionLayout::Tabbed)
        {
            return PointerResult::Handled;
        }
        changePage(event.wheel.y > 0 ? -1 : 1);
        return PointerResult::Handled;
    }
    return PointerResult::Ignored;
}

bool ChessSelectionScreen::navigateControls(UiNavigation navigation)
{
    controlNavigation_ = true;
    if (!focusedChild())
    {
        // Start at Back or the first button, before walking the other visible controls.
        for (int index = 2; index < getChildCount(); ++index)
        {
            auto* child = getChild(index);
            if (child->getVisible() && child->enabled())
            {
                child->focus();
                break;
            }
        }
    }
    return navigateFocus(navigation);
}

bool ChessSelectionScreen::onNavigate(UiNavigation navigation)
{
    if (navigation.repeated)
        return true;
    if (navigation.action == UiNavigation::Next || navigation.action == UiNavigation::Previous)
    {
        return navigateControls(navigation);
    }
    const bool paging = navigation.action == UiNavigation::PageUp || navigation.action == UiNavigation::PageDown;
    const bool scrollKey = paging || navigation.action == UiNavigation::First || navigation.action == UiNavigation::Last;
    if (scrollKey && focusedChild() == cards_)
    {
        return cards_->scroll(navigation);
    }
    if (paging && ((items_[selected_].character && expanded_) || (inspection_ && characterInspector_.expanded)))
    {
        characterInspector_.page += navigation.step();
        return true;
    }
    if (layout_ == ChessSelectionLayout::CharacterDialog) return navigateControls(navigation);
    if (scrollKey && details_->getVisible() && details_->maximum().y > 0)
    {
        return details_->scroll(navigation);
    }
    if (scrollKey && hasScrollableCards())
    {
        return cards_->scroll(navigation);
    }
    if (expanded_)
    {
        return true;
    }
    if (paging)
    {
        changePage(navigation.step());
        return true;
    }
    if ((navigation.dx() || navigation.dy()) && !visible_.empty())
    {
        if (layout_ == ChessSelectionLayout::Command || layout_ == ChessSelectionLayout::Dialog)
        {
            navigateControls({ navigation.step() < 0 ? UiNavigation::Previous : UiNavigation::Next });
        }
        else
        {
            controlNavigation_ = false;
            const auto position = std::ranges::find(visible_, selected_) - visible_.begin();
            const int next =
                std::clamp(int(position) + navigation.dx() + navigation.dy() * columns(), 0, int(visible_.size()) - 1);
            select(visible_[next]);
            if (hasScrollableCards())
            {
                revealCard_ = next;
                cards_->focus();
            }
            else
            {
                page_ = next / pageSize();
                focusChild(-1);
            }
        }
        return true;
    }
    return false;
}

UiTask<void> ChessSelectionScreen::confirmSelection(UiFlow ui)
{
    if (expanded_ || inspection_.has_value() || layout_ == ChessSelectionLayout::Tabbed)
    {
        co_return;
    }
    else if (!visible_.empty())
    {
        if (browseOnly_)
        {
            const auto& item = items_[selected_];
            if (item.character || detailRenderer_ || !item.description.empty() || item.expandEffectRows)
                expand(true);
        }
        else if (items_[selected_].actionEnabled)
        {
            co_await complete(selected_);
        }
    }
    co_return;
}

void ChessSelectionScreen::closeInspection()
{
    inspectedRow_.reset();
    inspection_.reset();
    inspectedLineupInstanceId_ = -1;
    characterInspector_ = { };
}

UiTask<void> ChessSelectionScreen::dismissSelection(UiFlow ui)
{
    if (inspection_)
    {
        if (characterInspector_.expanded)
        {
            characterInspector_ = { };
        }
        else
        {
            closeInspection();
        }
    }
    else if (expanded_)
    {
        expand(false);
    }
    else if (exitable_)
    {
        co_await complete(-1);
    }

    co_return;
}

UiTask<void> ChessSelectionScreen::reloadHeaderTab()
{
    for (const auto& t : headerTabs_)
    {
        if (t.selected)
        {
            selectedHeaderTab_ = t.value;
            break;
        }
    }
    co_await complete(-1);
}

UiTask<void> ChessSelectionScreen::showCombo(UiFlow ui, int index, int comboId)
{
    const auto& comboProvider = (!visible_.empty() && index >= 0 && index < static_cast<int>(items_.size()) && items_[index].comboSource)
        ? items_[index].comboSource
        : (lineup_ ? lineup_->comboSource : std::function<ChessComboBrowseData()>{});
    assert(comboProvider);
    const auto source = comboProvider();
    assert(source.content);
    const auto before = Save::getInstance()->chessFavorites();
    if (source.state)
    {
        co_await showChessComboOverview(ui, *source.content, *source.state, comboId);
    }
    else
    {
        co_await showChessComboOverview(ui, source, comboId);
    }
    if (!headerSynergies_.empty() && Save::getInstance()->chessFavorites() != before)
    {
        co_await reloadHeaderTab();
    }
}

} // namespace KysChess
