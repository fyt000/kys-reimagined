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
    control.touchOpenLabel.clear();
    control.infoCard.reset();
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

void ChessCharacterInspector::show(Section section, int entry)
{
    section_ = section;
    entry_ = entry;
    resetScroll_ = true;
}

namespace
{
constexpr auto attackFormColor = chessTermColor(ChessTermCategory::Mechanic);

void drawIdentity(const ChessCharacterPresentation& unit, UiRect area, bool bookmark)
{
    const UiRect portrait{area.x, area.y, area.h, area.h};
    asset("head", unit.headId, portrait);
    if (unit.banned) bannedOutline(portrait);
    const int x = area.x + area.h + 12;
    const int width = area.x + area.w - x;
    label(unit.name, 24, x, area.y + 2, unit.showCost ? chessPieceTierColor(unit.cost) : ink, width - (bookmark ? 44 : 0));
    const auto cost = unit.showCost ? chessPieceCostLabel(unit.printedCost, unit.cost) + " · " : "";
    label(cost + std::format("{}星", unit.star), 18, x, area.y + 34, chessPieceTierColor(unit.cost), width);
    if (unit.context != "商店預覽" && unit.context != "圖鑑預覽")
        label(unit.context, 18, x, area.y + 58, unit.banned ? negative : muted, width);
}

ChessInfoCardContent statInfo(const std::array<bool, 5>& activeMagicTypes, int index, std::string_view name, int value)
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
    if (activeMagicTypes[index - 3])
        return {title, std::format(
            "本星招式使用{}，提供 +{:.2f}/秒 基礎攻速（每 25 點 +0.10/秒）。\n"
            "攻防對抗：雙方{}每差 4 點增減 1% 傷害（上限 ±15%）。", name, speed, name), gold};
    return {title, std::format("本星招式未使用（仍參與防禦對抗：承受同類{}武學時，雙方每差 4 點增減 1% 傷害，上限 ±15%）。", name), muted};
}

void drawStat(UiRect cell, const std::string& name, int value, Color color, bool active)
{
    label(name, 18, cell.x, cell.y, active ? gold : muted, cell.w - 8);
    label(std::to_string(value), 24, cell.x, cell.y + 24, color, cell.w - 8);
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
            {valueX, valueY, formIconSize, formIconSize}, false, stacked ? attackFormColor : ink);
        label(formText, valueSize, valueX + formIconSpace, valueY,
            stacked ? attackFormColor : muted, std::max(0, styleWidth - formIconSpace));
        if (stacked && formTextWidth > 0)
        {
            drawClickableUnderline(valueX + formIconSpace, valueY + valueSize, formTextWidth, attackFormColor);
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

    auto paint(const std::string& key, UiRect area, UiAction activate, ChessPanelButtonOptions options,
        std::string touchOpenLabel) const
    {
        auto& control = bind(key, area, "", std::move(activate), std::move(options));
        control.touchOpenLabel = std::move(touchOpenLabel);
        return control.record();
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

    void growthSummary(UiRect frame) const
    {
        const auto& growth = *character.growthSummary;
        for (int i = 0; i < (growth.showLuck ? 2 : 1); ++i)
        {
            const UiRect area{frame.x, frame.y + i * 32, frame.w, 30};
            auto recording = paint(std::format("growth:{}", i), area, section(Stats),
                {.tooltip = i == 0 ? (growth.doubleGrowth
                    ? std::format("勝場 {} · 雙倍屬性成長（計 {} 勝）", growth.fightsWon, growth.fightsWon * 2)
                    : std::format("勝場 {} · 已計入屬性成長", growth.fightsWon))
                    : std::format("賭運 {} 層 · 免死與戰鬥重擲機率 {}%", growth.luckStacks, growth.luckChance)}, "查看屬性");
            const auto content = UiGeometry::inset(area, 4, 0);
            asset("chess-preparation", iconId(i == 0 ? Icon::Victory : Icon::Luck), {content.x, content.y + 3, 24, 24}, false, gold);
            label(std::to_string(i == 0 ? growth.fightsWon : growth.luckStacks), 16, content.x + 28, content.y + 7, ink, content.w - 28);
        }
    }

    void summary(UiRect body) const
    {
        const auto area = UiGeometry::takeTop(body, 56, 4);
        const auto values = chessCharacterStats(character.stats);
        for (int i = 0; i < 4; ++i)
        {
            const UiRect cell{area.x + i * (area.w / 4), area.y, area.w / 4 - 4, area.h};
            const auto& [name, value] = values[i];
            auto& control = info(std::format("stat:{}", i), cell, statInfo(character.activeMagicTypes, i, name, value));
            auto recording = control.record();
            drawStat(cell, name, value, control.infoCard->titleColor, false);
        }
        const auto abilities = UiGeometry::takeTop(body, 86, 8);
        const int count = int(character.abilities.size());
        for (int i = 0; i < std::min(2, count); ++i)
        {
            const int index = i == 0 ? 0 : count - 1;
            const auto& ability = character.abilities[index];
            const UiRect area{body.x, abilities.y + i * 44, body.w, 42};
            auto& control = bind(std::format("ability:{}", index), area, "", section(Abilities, index),
                {.tooltip = ability.tooltip});
            control.touchOpenLabel = "查看武學";
            if (ability.previewEffects)
                control.infoCard = ChessInfoCardContent{ability.title, ability.tooltip, gold, ability.details};
            auto recording = control.record();
            drawEntry(ability, area, 20, false);
        }
        const auto equipmentRow = UiGeometry::takeTop(body, 54, 4);
        for (int slot = 0; slot < 2; ++slot)
        {
            const auto area = UiGeometry::gridCell(equipmentRow, slot, 2, 1, {8, 0});
            const auto& equipment = character.equipment[slot];
            const bool pick = bool(actions.equip);
            const std::string type = chessEquipmentTypeName(slot);
            auto& control = bind(std::format("equipment:{}", slot), area, "", equipmentAction(slot),
                {.tooltip = pick ? (equipment.id < 0 ? "選擇" : "更換") + type : equipment.id < 0 ? "未裝備" + type : "查看裝備效果",
                .equipmentSlot = pick ? std::optional(slot) : std::nullopt});
            if (equipment.id >= 0)
            {
                control.touchOpenLabel = pick ? "管理裝備" : "查看裝備";
                if (!pick) control.infoCard = ChessInfoCardContent{.title = equipment.title, .rows = equipment.details};
            }
            auto recording = control.record();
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
            auto recording = paint(std::format("synergy:{}", synergy.id), area, section(Synergies, i),
                {.tooltip = synergy.tooltip}, "查看羈絆");
            if (compact) drawChessCharacterSynergyIcon(synergy, area);
            else drawEntry(synergy, area, 18, true);
        }
    }

    void attributes(UiRect body) const
    {
        constexpr int statsHeight = 132, rowHeight = 34, headingHeight = 28;
        std::vector<std::pair<std::string, int>> gains;
        if (character.growthSummary)
            for (const auto& stat : chessCharacterStats(character.growthSummary->stats))
                if (stat.second) gains.push_back(stat);
        const bool growth = character.growthSummary.has_value();
        const bool doubleGrowth = growth && character.growthSummary->doubleGrowth;
        const int gainsHeight = gains.empty() ? 16 : (int(gains.size()) - 1) / 4 * rowHeight + 32;
        const int contextHeight = growth ? headingHeight + gainsHeight : character.statsNote.empty() ? 0 : 48;
        body.h -= 8; // Keep the last value clear of the footer, even at maximum scroll.
        const int gap = contextHeight ? std::clamp(body.h - statsHeight - contextHeight, 4, 12) : 0;
        const int height = statsHeight + gap + contextHeight;
        actions.body.setContent(body, height, [values = chessCharacterStats(character.stats), active = character.activeMagicTypes,
            growth, doubleGrowth, gap, gains = std::move(gains), note = character.statsNote](ChessTextArea& area) {
            const auto clip = area.clipContent();
            auto frame = area.viewport();
            frame.y -= int(area.offset().y);
            const int width = frame.w / 4;
            for (int i = 0; i < 8; ++i)
            {
                const UiRect cell{frame.x + i % 4 * width, frame.y + i / 4 * (statsHeight / 2), width - 4, statsHeight / 2 - 4};
                const auto hit = UiGeometry::intersection(cell, area.viewport());
                if (!hit) continue;
                const auto& [name, value] = values[i];
                auto card = statInfo(active, i, name, value);
                auto& control = area.link(std::format("stat:{}", i), *hit, chessInfoPopoverAction(*hit, card));
                control.infoCard = std::move(card);
                controlSurface(cell, control.interaction());
                drawStat(cell, name, value, control.infoCard->titleColor, i >= 4 && active[i - 3]);
            }
            const int top = frame.y + statsHeight + gap;
            if (!growth) return label(note, 15, frame.x, top, muted, frame.w, 2);
            label(doubleGrowth ? "勝場加成（雙倍）" : "勝場加成", 18, frame.x, top, gold, frame.w);
            if (gains.empty()) label("尚無加成", 16, frame.x, top + headingHeight, muted, frame.w);
            for (int i = 0; i < int(gains.size()); ++i)
            {
                const int x = frame.x + i % 4 * width, y = top + headingHeight + i / 4 * rowHeight;
                label(gains[i].first, 14, x, y, muted, width - 8);
                label(std::format("{:+}", gains[i].second), 16, x, y + 16, positive, width - 8);
            }
        });
    }

    static constexpr std::array names{"屬性", "武學", "裝備", "羈絆"};

    void details(UiRect body) const
    {
        const auto tab = inspector.section_;
        const auto tabs = UiGeometry::takeTop(body, 44, 16);
        for (int i = 0; i < int(names.size()); ++i)
            bind(std::format("tab:{}", i), {tabs.x + i * tabs.w / 4, tabs.y, tabs.w / 4 - 4, tabs.h},
                names[i], section(Section(i)), {.selected = tab == i});
        if (tab == Stats) return attributes(body);

        const std::span<const ChessCharacterEntry> entries = tab == Abilities ? std::span(character.abilities)
            : tab == Synergies ? std::span(character.synergies) : std::span<const ChessCharacterEntry>(character.equipment);
        const int textSize = tab == Abilities ? Type::body : 19;
        if (entries.empty())
        {
            actions.body.setVisible(false);
            label("無", textSize, body.x, body.y, muted, body.w);
            return;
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
            assert(selected.attackReachUnits);
            auto geometry = formatEffectSentences(selected.attackGeometry);
            info("form", formTag, {.title = chessAttackFormLabel(*selected.attackForm), .titleColor = attackFormColor, .rows = {
                {.text = std::format("{} · 出招距離 {:.0f} 單位", chessMagicTypeLabel(selected.magicType), *selected.attackReachUnits),
                    .spacingAfter = 8},
                {.text = std::move(geometry.text), .spacingAfter = 5,
                    .wrapping = DisplayTextWrapping::Prose, .terms = std::move(geometry.terms)},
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
        static const std::array<PanelTextSourceRow, 1> normalAbilityNote{{
            {.text = "普攻無武功特效，僅決定攻擊形態、射程與彈速", .spacingAfter = 6, .tone = PanelTextTone::Inactive},
        }};
        const auto rows = tab == Abilities && !selected.ultimate && selected.details.empty()
            ? std::span<const PanelTextSourceRow>(normalAbilityNote)
            : std::span<const PanelTextSourceRow>(selected.details);
        actions.body.setText(body, rows, textSize);
    }
};

void ChessCharacterInspector::layout(const ChessCharacterPresentation& character, UiRect frame,
    const std::string& key, const ChessInspectorActions& actions, std::optional<UiRect> navigationFrame)
{
    key_ = key;
    const Layout view{*this, character, actions};
    auto body = UiGeometry::inset(frame, 12);
    const auto footer = navigationFrame ? *navigationFrame : UiGeometry::takeBottom(body, 44);
    auto identity = UiGeometry::takeTop(body, 78, expanded() ? 12 : 6);
    if (character.growthSummary)
        view.growthSummary(UiGeometry::takeRight(identity, 64, Spacing::gap));
    drawIdentity(character, identity, bool(actions.favoriteChanged));

    if (expanded())
    {
        if (std::exchange(resetScroll_, false))
        {
            actions.body.scroll({UiNavigation::First});
            actions.body.focusChild(-1);
        }
        view.details(body);
        view.bind("summary", footer, "角色摘要", view.section(Summary),
            {.icon = Icon::Collapse, .action = true});
    }
    else
    {
        actions.body.setVisible(false);
        view.summary(body);
        view.bind("details", footer, "詳細資料", view.section(Stats),
            {.icon = Icon::List, .action = true});
    }
    if (actions.favoriteChanged)
    {
        const auto corner = UiGeometry::inset(identity, -4);
        const bool favorite = Save::getInstance()->chessFavorites().contains(character.roleId);
        view.bind("favorite", {corner.x + corner.w - 40, corner.y, 40, 40}, "",
            [role = character.roleId, changed = actions.favoriteChanged] {
                Save::getInstance()->toggleChessFavorite(role);
                changed();
            },
            {.icon = favorite ? Icon::BookmarkFilled : Icon::Bookmark, .selected = favorite,
                .tooltip = favorite ? "取消收藏" : "收藏後在商店標記此棋子"});
    }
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
        controls_.beginLayout();
        drawing_ = {};
        auto recording = UIRenderer::getInstance()->record(drawing_);
        modalShell(frame, "角色詳情", true);
        auto& close = controls_.button("back", {frame.x + frame.w - 60, frame.y + 14, 44, 44}, "", backAction(), {.icon = Icon::Close});
        if (!focusedChild()) close.focus();
        auto body = UiGeometry::inset(frame, 12);
        UiGeometry::takeTop(body, 52);
        inspector_.layout(character_, body, "unit", {
            .body = *body_,
            .place = controls_.panelButtons(),
            .combo = [this](int id) { return [this, id](UiFlow ui) { return showChessComboOverview(ui, source_, id); }; }});
        controls_.endLayout();
    }

    void draw() override { UIRenderer::getInstance()->draw(drawing_); }
    void drawTopmostOverlay() override { drawHoverPreview(); }
    bool onNavigate(UiNavigation nav) override
    {
        if (nav.isScrollKey() && body_->getVisible()) return body_->routeScrollKey(nav);
        return nav.repeated || navigateFocus(nav);
    }
    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        return event.phase == PointerPhase::Wheel && frame.contains(event.uiPosition) && body_->getVisible()
            && body_->wheel(event.wheel) ? PointerResult::Handled : PointerResult::Ignored;
    }

    const ChessCharacterPresentation& character_;
    ChessComboBrowseData source_;
    ChessCharacterInspector inspector_;
    static constexpr UiRect frame{304, 38, 672, 644};
    ChessInspectorBody* body_ = addChild<ChessInspectorBody>();
    ChessPanelControls controls_{*this, 1};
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
