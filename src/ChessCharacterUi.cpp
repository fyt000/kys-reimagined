#include "ChessCharacterUi.h"

#include "ChessEquipment.h"
#include "Save.h"
#include "UiFlow.h"
#include "UiGeometry.h"
#include "UiScreen.h"

namespace KysChess
{
using namespace ChessUiStyle;

ChessPanelControl& ChessPanelControls::button(std::string key, UiRect frame, std::optional<std::string> text,
    UiAction activate, ChessPanelButtonOptions options)
{
    auto& control = place(std::move(key), frame, std::move(activate), options.enabled);
    control.tooltip = std::move(options.tooltip);
    if (!text) return control;
    auto state = control.interaction();
    state.selected = options.selected;
    state.primary = options.primary;
    state.action = options.action;
    controlButton(frame, *text, Type::body, state, options.icon);
    return control;
}

std::string chessPageKey(const std::string& key, int step)
{
    return key + (step < 0 ? "-prev" : "-next");
}

void drawChessPager(UiRect frame, UiPages& pages, const std::string& key, const ChessPanelPlacement& place,
    const ChessPanelRefresh& refresh, const std::string& caption)
{
    if (pages.count() == 1) return;
    const auto next = UiGeometry::takeRight(frame, 44, 8);
    const auto previous = UiGeometry::takeRight(frame, 44, 8);
    label(caption.empty() ? pages.caption() : caption, Type::body, frame.x, frame.y + (frame.h - Type::body) / 2, muted, frame.w);
    auto arrow = [&](int step, UiRect area, Icon icon, const char* tooltip) {
        place(chessPageKey(key, step), area, "", [&pages, key, step, refresh] {
            pages.turn(step);
            if (refresh) refresh(chessPageKey(key, pages.canTurn(step) ? step : -step));
        }, {.icon = icon, .tooltip = tooltip, .enabled = pages.canTurn(step)});
    };
    arrow(-1, previous, Icon::Left, "上一頁");
    arrow(1, next, Icon::Right, "下一頁");
}

void bindChessTerms(std::span<const ChessTermMark> marks, const std::string& key, const ChessPanelPlacement& place)
{
    for (const auto& mark : marks)
    {
        auto& term = place(std::format("{}:{}:{}", key, mark.sourceRow, mark.sourceOffset),
            mark.frame, std::nullopt, chessGlossaryAction(mark.frame, mark.topic), {});
        term.topic = mark.topic;
    }
}

void ChessCharacterInspector::show(Section section, int entry)
{
    section_ = section;
    entry_ = entry;
    pages_ = {};
}

bool ChessCharacterInspector::navigate(UiNavigation navigation)
{
    if (!expanded() || !navigation.isPage()) return false;
    if (!navigation.repeated) pages_.turn(navigation.step());
    return true;
}

bool ChessCharacterInspector::wheel(const PointerEvent& event)
{
    return expanded() && event.phase == PointerPhase::Wheel && event.wheel.y && frame_.contains(event.uiPosition)
        && pages_.turn(event.wheel.y > 0 ? -1 : 1);
}

namespace
{
void drawIdentity(const ChessCharacterPresentation& unit, UiRect area, bool bookmark)
{
    const UiRect portrait{area.x, area.y, area.h, area.h};
    asset("head", unit.headId, portrait);
    if (unit.banned) bannedOutline(portrait);
    const int x = area.x + area.h + 12;
    const int width = area.x + area.w - x - (unit.growthSummary ? 68 : 0);
    label(unit.name, 24, x, area.y + 2, unit.showCost ? chessPieceTierColor(unit.cost) : ink, width - (bookmark ? 44 : 0));
    const auto cost = unit.showCost ? chessPieceCostLabel(unit.printedCost, unit.cost) + " · " : "";
    label(cost + std::format("{}星", unit.star), 18, x, area.y + 34, chessPieceTierColor(unit.cost), width);
    if (unit.context != "商店預覽" && unit.context != "圖鑑預覽")
        label(unit.context, 18, x, area.y + 58, unit.banned ? negative : muted, width);
}

ChessInfoCardContent statInfo(const ChessCharacterPresentation& character, int index, std::string_view name, int value)
{
    const auto title = std::format("{} · {}", name, value);
    const double speed = std::max(0, value) * 0.004;
    switch (index)
    {
    case 0: return {title, "最大生命值。歸零時角色退場。", positive};
    case 1: return {title, "決定普通攻擊與絕招的基礎傷害。", negative};
    case 2: return {title, "降低受到物理與武學攻擊的傷害；純粹與流血傷害不受防禦減免。", ink};
    case 3: return {title, std::format(
        "同時影響移動速度與出招攻速。\n目前輕功提供 +{:.2f}/秒 基礎攻速（每 25 點 +0.10/秒）。", speed), context};
    }
    assert(index >= 4 && index < 8);
    if (character.activeMagicTypes[index - 3])
        return {title, std::format(
            "本星招式使用{}，提供 +{:.2f}/秒 基礎攻速（每 25 點 +0.10/秒）。\n"
            "攻防對抗：雙方{}每差 4 點增減 1% 傷害（上限 ±15%）。", name, speed, name), gold};
    return {title, std::format("本星招式未使用（仍參與防禦對抗：承受同類{}武學時，雙方每差 4 點增減 1% 傷害，上限 ±15%）。", name), muted};
}

void drawEntry(const ChessCharacterEntry& entry, UiRect frame, int size,
    bool stacked, int secondLineRightReserve = 0, const std::function<void(UiRect)>& bindForm = {})
{
    const bool hasArt = !entry.imageGroup.empty();
    const int art = std::min(frame.h - 8, size + 12);
    int x = frame.x + 4;
    int titleX = x;
    if (hasArt)
    {
        asset(entry.imageGroup, entry.imageId, { x, frame.y + 4, art, art }, false, std::nullopt);
        x += art + 8;
        titleX = x;
    }
    else if (entry.ultimate)
    {
        // Compact inline ultimate emblem beside the title so long names and the stacked stats row keep full width.
        const int ultIcon = std::min(18, size);
        asset("chess-preparation", iconId(Icon::Ultimate),
            { titleX, frame.y + 6 + (size - ultIcon) / 2, ultIcon, ultIcon }, false, gold);
        titleX += ultIcon + 5;
    }
    const auto color = entry.ultimate ? gold : entry.active ? positive : ink;
    const auto& value = entry.value;
    const int valueSize = entry.imageGroup == "chess-synergies" ? size + 2 : size - 2;
    const int formIconSize = stacked ? 18 : size;
    const int formIconSpace = formIconSize + 4;
    const std::string formText = entry.attackForm
        ? std::string(chessAttackFormLabel(*entry.attackForm))
        : std::string{};
    const int formTextWidth = entry.attackForm ? displayTextAdvance(formText, valueSize) : 0;
    const int styleWidth = entry.attackForm ? formIconSpace + formTextWidth + 8 : 0;
    const int valueWidth = Font::getTextDrawSize(value) * valueSize / 2 + 12 + styleWidth;
    label(entry.title, size, titleX, frame.y + 6, color,
        std::max(0, frame.x + frame.w - titleX - (stacked ? 4 : valueWidth)));
    const int valueX = stacked ? x : frame.x + frame.w - valueWidth;
    const int valueY = frame.y + (stacked ? size + 12 : 6);
    if (entry.attackForm)
    {
        if (bindForm) bindForm({valueX, valueY - 3, styleWidth, formIconSize + 6});
        asset("chess-preparation", iconId(attackFormIcon(*entry.attackForm)),
            {valueX, valueY, formIconSize, formIconSize}, false, stacked ? context : ink);
        label(formText, valueSize, valueX + formIconSpace, valueY,
            stacked ? context : muted, std::max(0, styleWidth - formIconSpace));
        if (stacked && formTextWidth > 0)
        {
            drawClickableUnderline(valueX + formIconSpace, valueY + valueSize, formTextWidth, context);
        }
    }
    const int availableValueWidth = stacked
        ? std::max(0, frame.x + frame.w - valueX - styleWidth - secondLineRightReserve)
        : std::max(0, valueWidth - styleWidth);
    label(value, valueSize, valueX + styleWidth, valueY,
        entry.imageGroup == "chess-synergies" && entry.active ? positive : muted,
        availableValueWidth);
}
} // namespace

// The layout is temporary. Deferred actions keep the inspector and copies of the host callbacks.
struct ChessCharacterInspector::Layout
{
    ChessCharacterInspector& inspector;
    const ChessCharacterPresentation& character;
    const ChessInspectorActions& actions;

    ChessPanelControl& bind(const std::string& key, UiRect area, std::optional<std::string> label,
        UiAction activate, ChessPanelButtonOptions options = {}) const
    {
        return actions.place(inspector.key_ + ":" + key, area, std::move(label), std::move(activate), std::move(options));
    }

    auto paint(const std::string& key, UiRect area, UiAction activate, ChessPanelButtonOptions options) const
    {
        return bind(key, area, "", std::move(activate), std::move(options)).record();
    }

    UiAction section(Section tab, int entry = 0) const
    {
        return [&state = inspector, tab, entry, refresh = actions.refresh] {
            state.show(tab, entry);
            if (refresh) refresh({});
        };
    }

    UiAction equipmentAction(int slot) const
    {
        if (!actions.equip) return section(Equipment, slot);
        return [equip = actions.equip, slot] { equip(slot); };
    }

    ChessPanelControl& info(std::string key, UiRect area, ChessInfoCardContent card) const
    {
        auto& target = bind(key, area, "", chessInfoPopoverAction(area, card));
        target.infoCard = std::move(card);
        return target;
    }

    void identity(UiRect frame) const
    {
        drawIdentity(character, frame, bool(actions.favoriteChanged));
        if (!character.growthSummary) return;
        const auto& growth = *character.growthSummary;
        for (int i = 0; i < (growth.showLuck ? 2 : 1); ++i)
        {
            const UiRect area{frame.x + frame.w - 64, frame.y + i * 32, 64, 30};
            auto recording = paint(std::format("growth:{}", i), area, section(Stats),
                {.tooltip = i == 0 ? std::format("勝場 {} · 已計入屬性成長", growth.fightsWon)
                    : std::format("賭運 {} 層 · 免死與戰鬥重擲機率 {}%", growth.luckStacks, growth.luckChance)});
            asset("chess-preparation", iconId(i == 0 ? Icon::Victory : Icon::Luck), {area.x, area.y + 3, 24, 24}, false, gold);
            label(std::to_string(i == 0 ? growth.fightsWon : growth.luckStacks), 16, area.x + 28, area.y + 7, ink, area.w - 28);
        }
    }

    void stats(UiRect area, int rows) const
    {
        const auto values = chessCharacterStats(character.stats);
        const int w = area.w / 4, h = area.h / rows;
        for (int i = 0; i < 4 * rows; ++i)
        {
            const UiRect cell{area.x + i % 4 * w, area.y + i / 4 * h, w - 4, h - (rows > 1 ? 4 : 0)};
            const auto& [name, value] = values[i];
            auto& control = info(std::format("stat:{}", i), cell, statInfo(character, i, name, value));
            auto recording = control.record();
            label(name, 18, cell.x, cell.y, i >= 4 && character.activeMagicTypes[i - 3] ? gold : muted, cell.w - 8);
            label(std::to_string(value), 24, cell.x, cell.y + 24, control.infoCard->titleColor, cell.w - 8);
        }
    }

    void summary(UiRect body) const
    {
        stats(UiGeometry::takeTop(body, 56, 4), 1);
        const auto abilities = UiGeometry::takeTop(body, 86, 8);
        const int count = int(character.abilities.size());
        for (int i = 0; i < std::min(2, count); ++i)
        {
            const int index = i == 0 ? 0 : count - 1;
            const auto& ability = character.abilities[index];
            const UiRect area{body.x, abilities.y + i * 44, body.w, 42};
            auto recording = paint(std::format("ability:{}", index), area, section(Abilities, index), {.tooltip = ability.tooltip});
            drawEntry(ability, area, 20, false);
        }
        const auto equipmentRow = UiGeometry::takeTop(body, 54, 4);
        for (int slot = 0; slot < 2; ++slot)
        {
            const auto area = UiGeometry::gridCell(equipmentRow, slot, 2, 1, {8, 0});
            const auto& equipment = character.equipment[slot];
            const bool pick = bool(actions.equip);
            const std::string type = chessEquipmentTypeName(slot);
            auto recording = paint(std::format("equipment:{}", slot), area, equipmentAction(slot),
                {.tooltip = pick ? (equipment.id < 0 ? "選擇" : "更換") + type : equipment.id < 0 ? "未裝備" + type : "查看裝備效果",
                .equipmentSlot = pick ? std::optional(slot) : std::nullopt});
            if (equipment.id < 0)
                controlLabel(area, pick ? equipment.title : "—", 16, muted, slot == 0 ? Icon::Sword : Icon::Armor, muted);
            else drawEntry(equipment, area, 18, true);
        }
        const int synergies = int(character.synergies.size());
        const bool compact = synergies > 4;
        const int columns = compact ? 3 : 2;
        const int height = compact ? std::min(52, 104 / ((synergies + 2) / 3)) : 52;
        const int width = (body.w + 8) / columns;
        for (int i = 0; i < synergies; ++i)
        {
            const UiRect area{body.x + i % columns * (body.w + 8) / columns, body.y + i / columns * height, width - 8, height - 2};
            const auto& synergy = character.synergies[i];
            auto recording = paint(std::format("synergy:{}", synergy.id), area, section(Synergies, i), {.tooltip = synergy.tooltip});
            if (compact) drawChessCharacterSynergyIcon(synergy, area);
            else drawEntry(synergy, area, 18, true);
        }
    }

    void attributes(UiRect body) const
    {
        const auto statsFrame = UiGeometry::takeTop(body, 132, 12);
        constexpr int rowHeight = 34;
        std::vector<std::pair<std::string, int>> gains;
        if (character.growthSummary)
            for (const auto& stat : chessCharacterStats(character.growthSummary->stats))
                if (stat.second) gains.push_back(stat);
        const int contextHeight = character.growthSummary ? 28 + std::max(1, (int(gains.size()) + 3) / 4) * rowHeight
            : character.statsNote.empty() ? 0 : 48;
        const bool separate = contextHeight > body.h;
        auto& pages = inspector.pages_;
        pages.layout(separate ? 2 : 1);
        if (pages.index() == 0) stats(statsFrame, 2);
        if (separate && pages.index() == 0) return;

        const int top = separate ? statsFrame.y : body.y;
        if (!character.growthSummary) return label(character.statsNote, 15, body.x, top, muted, body.w, 2);
        label("勝場加成", 18, body.x, top, gold, body.w);
        if (gains.empty()) label("尚無加成", 16, body.x, top + 28, muted, body.w);
        for (int i = 0; i < int(gains.size()); ++i)
        {
            const int x = body.x + i % 4 * body.w / 4, y = top + 28 + i / 4 * rowHeight;
            label(gains[i].first, 14, x, y, muted, body.w / 4 - 8);
            label(std::format("{:+}", gains[i].second), 16, x, y + 16, positive, body.w / 4 - 8);
        }
    }

    static constexpr std::array names{"屬性", "武學", "裝備", "羈絆"};

    std::vector<ChessTermMark> details(UiRect body) const
    {
        const auto tab = inspector.section_;
        const auto tabs = UiGeometry::takeTop(body, 44, 16);
        for (int i = 0; i < int(names.size()); ++i)
            bind(std::format("tab:{}", i), {tabs.x + i * tabs.w / 4, tabs.y, tabs.w / 4 - 4, tabs.h},
                names[i], section(Section(i)), {.selected = tab == i});
        if (tab == Stats)
        {
            attributes(body);
            return {};
        }

        const std::span<const ChessCharacterEntry> entries = tab == Abilities ? std::span(character.abilities)
            : tab == Synergies ? std::span(character.synergies) : std::span<const ChessCharacterEntry>(character.equipment);
        const int textSize = tab == Abilities ? Type::body : 19;
        if (entries.empty())
        {
            inspector.pages_.layout(0);
            label("無", textSize, body.x, body.y, muted, body.w);
            return {};
        }
        auto& index = inspector.entry_;
        index = std::clamp(index, 0, int(entries.size()) - 1);
        const auto& selected = entries[index];
        const auto row = UiGeometry::takeTop(body, 64, 8);
        const auto heading = UiGeometry::inset(row, 44, 0);
        const UiRect previous{row.x, row.y, 40, row.h}, next{row.x + row.w - 40, row.y, 40, row.h};
        if (index > 0)
            bind("previous", previous, "", section(tab, index - 1),
                {.icon = Icon::Left, .tooltip = std::string("上一項") + names[tab]});
        if (index + 1 < int(entries.size()))
            bind("next", next, "", section(tab, index + 1),
                {.icon = Icon::Right, .tooltip = std::string("下一項") + names[tab]});

        const auto speedText = selected.attackSpeed ? std::format("{:.2f}攻擊/s", *selected.attackSpeed) : std::string{};
        const int textWidth = selected.attackSpeed ? displayTextAdvance(speedText, Type::metadata) : 0;
        const int speedWidth = selected.attackSpeed ? textWidth + 10 : 0;
        drawEntry(selected, heading, 20, true, speedWidth + 4, [&](UiRect formTag) {
            assert(selected.attackReachPixels);
            info("form", formTag, {.title = chessAttackFormLabel(*selected.attackForm), .rows = {
                {.text = std::format("{} · 出招距離 {:.0f} 像素", chessMagicTypeLabel(selected.magicType), *selected.attackReachPixels),
                    .spacingAfter = 8, .tone = PanelTextTone::Context},
                {.text = selected.attackGeometry.text, .spacingAfter = 5,
                    .wrapping = DisplayTextWrapping::Prose, .terms = selected.attackGeometry.terms},
            }});
        });

        body.h -= 8; // Space above the footer.
        if (tab == Equipment && actions.equip)
        {
            const auto equipFrame = UiGeometry::takeBottom(body, 44, 8);
            if (selected.id >= 0 && actions.unequip)
            {
                const int unequipWidth = std::max(88, (equipFrame.w - 8) * 34 / 100);
                const UiRect changeFrame{equipFrame.x, equipFrame.y, equipFrame.w - unequipWidth - 8, equipFrame.h};
                const UiRect unequipFrame{changeFrame.x + changeFrame.w + 8, equipFrame.y, unequipWidth, equipFrame.h};
                bind("equip", changeFrame, "更換裝備",
                    equipmentAction(index), {.icon = Icon::Bag, .action = true, .equipmentSlot = index});
                bind("unequip", unequipFrame, "卸下",
                    actions.unequip(index), {.icon = Icon::Bag, .tooltip = "卸下並放回行囊"});
            }
            else
                bind("equip", equipFrame, selected.id < 0 ? "選擇裝備" : "更換裝備",
                    equipmentAction(index), {.icon = Icon::Bag, .action = true, .equipmentSlot = index});
        }
        if (tab == Synergies)
            bind("combos", UiGeometry::takeBottom(body, 44, 8), "羈絆一覽", actions.combo(selected.id),
                {.icon = Icon::Link, .action = true});
        if (selected.attackSpeed)
        {
            const UiRect area{heading.x + heading.w - speedWidth, heading.y + 30, speedWidth, 24};
            auto& speed = info("speed", area, {.title = std::format("攻速 {}", speedText), .rows = selected.attackSpeedDetails});
            auto recording = speed.record();
            label(speedText, Type::metadata, area.x + 5, area.y + 3, context, textWidth + 2);
            drawClickableUnderline(area.x + 5, area.y + 3 + Type::metadata, textWidth, context);
        }
        const auto text = layoutPanelText(selected.details, body.w - 8, textSize, true);
        const auto pages = paginatePanelText(text, body.h);
        inspector.pages_.layout(int(pages.size()));
        return drawChessTermLines(pages[inspector.pages_.index()], body.x, body.y);
    }
};

void ChessCharacterInspector::layout(const ChessCharacterPresentation& character, UiRect frame,
    const std::string& key, const ChessInspectorActions& actions, std::optional<UiRect> navigationFrame)
{
    frame_ = frame;
    key_ = key;
    const Layout view{*this, character, actions};
    auto body = UiGeometry::inset(frame, 12);
    const auto footer = UiGeometry::takeBottom(body, 44);
    view.identity(UiGeometry::takeTop(body, 78, expanded() ? 12 : 6));

    std::vector<ChessTermMark> marks;
    if (expanded())
    {
        marks = view.details(body);
        const UiRect collapse{footer.x + footer.w - 148, footer.y, 148, footer.h};
        view.bind("summary", navigationFrame.value_or(collapse), "角色摘要", view.section(Summary),
            {.icon = Icon::Collapse, .action = true});
    }
    else
    {
        view.summary(body);
        view.bind("details", navigationFrame.value_or(footer), "詳細資料", view.section(Stats),
            {.icon = Icon::List, .action = true});
    }
    if (actions.favoriteChanged)
    {
        const int right = frame.x + frame.w - (character.growthSummary ? 68 : 0);
        const bool favorite = Save::getInstance()->chessFavorites().contains(character.roleId);
        view.bind("favorite", {right - 48, frame.y + 8, 40, 40}, "",
            [role = character.roleId, changed = actions.favoriteChanged] {
                Save::getInstance()->toggleChessFavorite(role);
                changed();
            },
            {.icon = favorite ? Icon::BookmarkFilled : Icon::Bookmark, .selected = favorite,
                .tooltip = favorite ? "取消收藏" : "收藏後在商店標記此棋子"});
    }
    drawChessPager({footer.x, footer.y, std::min(192, footer.w - 156), footer.h},
        pages_, key + ":page", actions.place, actions.refresh);
    if (!marks.empty()) bindChessTerms(marks, std::format("{}:term:{}:{}", key, int(section_), entry_), actions.place);
}

namespace
{
class CharacterDialog final : public UiScreen<>
{
public:
    CharacterDialog(const ChessCharacterPresentation& character, ChessComboBrowseData source, std::optional<int> slot)
        : UiScreen(UiLayer::Dialog), character_(character), source_(std::move(source))
    {
        onBack(resultAction());
        if (slot) inspector_.showEquipment(*slot);
    }

private:
    void layout() override
    {
        constexpr UiRect frame{304, 38, 672, 644};
        controls_.beginLayout();
        drawing_ = {};
        auto recording = UIRenderer::getInstance()->record(drawing_);
        modalShell(frame, "角色詳情", true, detailFill);
        auto& close = controls_.button("back", {frame.x + frame.w - 60, frame.y + 14, 44, 44}, "", backAction(), {.icon = Icon::Close});
        if (!focusedChild()) close.focus();
        auto body = UiGeometry::inset(frame, 12);
        UiGeometry::takeTop(body, 52);
        inspector_.layout(character_, body, "unit", {
            .place = controls_.panelButtons(),
            .combo = [this](int id) { return [this, id](UiFlow ui) { return showChessComboOverview(ui, source_, id); }; }});
        controls_.endLayout();
    }

    void draw() override { UIRenderer::getInstance()->draw(drawing_); }
    void drawTopmostOverlay() override { drawHoverPreview(); }
    bool onNavigate(UiNavigation nav) override { return nav.repeated || inspector_.navigate(nav) || navigateFocus(nav); }
    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        return inspector_.wheel(event) ? PointerResult::Handled : PointerResult::Ignored;
    }

    const ChessCharacterPresentation& character_;
    ChessComboBrowseData source_;
    ChessCharacterInspector inspector_;
    ChessPanelControls controls_{*this};
    UIRenderer::Drawing drawing_;
};
} // namespace

UiTask<> showChessCharacterDialog(UiFlow ui, ChessCharacterPresentation character,
    ChessComboBrowseData source, std::optional<int> equipmentSlot)
{
    CharacterDialog dialog(character, std::move(source), equipmentSlot);
    co_await ui.run(dialog);
}
} // namespace KysChess
