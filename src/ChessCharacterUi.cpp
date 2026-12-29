#include "ChessCharacterUi.h"

#include "BattlePieceInspector.h"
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

struct CharacterStat
{
    const char* name;
    int ChessCalculatedStats::*field;
    std::string_view group;
    int icon;
    int magicType{};
};

// Each column uses the same fields for totals and accumulated win bonuses.
constexpr CharacterStat characterStats[] = {
    {"生命", &ChessCalculatedStats::maxHp, "chess-status", int(BattleEffectIcon::Health)},
    {"攻擊", &ChessCalculatedStats::attack, "chess-status", int(BattleEffectIcon::Attack)},
    {"防禦", &ChessCalculatedStats::defence, "chess-status", int(BattleEffectIcon::Defence)},
    {"輕功", &ChessCalculatedStats::speed, "chess-status", int(BattleEffectIcon::Speed)},
    {"內力", &ChessCalculatedStats::maxMp, "chess-status", int(BattleEffectIcon::TrueQi)},
    {"拳掌", &ChessCalculatedStats::fist, "chess-synergies", 19, 1},
    {"御劍", &ChessCalculatedStats::sword, "chess-synergies", 18, 2},
    {"耍刀", &ChessCalculatedStats::knife, "chess-synergies", 21, 3},
    {"奇門", &ChessCalculatedStats::unusual, "chess-synergies", 20, 4},
    {"暗器", &ChessCalculatedStats::hiddenWeapon, "chess-preparation", int(Icon::RangedStrike)},
};

ChessInfoCardContent statDescription(const CharacterStat& stat, int value, bool active)
{
    const auto name = stat.name;
    const auto title = std::format("{} · {}", name, value);
    const double speed = std::max(0, value) * 0.004;
    if (stat.field == &ChessCalculatedStats::maxHp) return {title, "最大生命值。歸零時角色退場。", positive};
    if (stat.field == &ChessCalculatedStats::attack) return {title, "決定普通攻擊與絕招的基礎傷害。", negative};
    if (stat.field == &ChessCalculatedStats::defence)
        return {title, "降低受到物理與武學攻擊的傷害；純粹與流血傷害不受防禦減免。", ink};
    if (stat.field == &ChessCalculatedStats::speed) return {title, std::format(
        "同時影響移動速度與出招攻速。\n目前輕功提供 +{:.2f}/秒 基礎攻速（每 25 點 +0.10/秒）。", speed), context};
    if (stat.field == &ChessCalculatedStats::maxMp) return {title, "內力上限。內力蓄滿時可施放絕招。", context};
    if (stat.field == &ChessCalculatedStats::hiddenWeapon)
        return {title, "暗器熟練度隨勝場成長，目前不參與武學攻速與傷害計算。", muted};
    if (active)
        return {title, std::format(
            "本星招式使用{}，提供 +{:.2f}/秒 基礎攻速（每 25 點 +0.10/秒）。\n"
            "攻防對抗：雙方{}每差 4 點增減 1% 傷害（上限 ±15%）。", name, speed, name), gold};
    return {title, std::format("本星招式未使用（仍參與防禦對抗：承受同類{}武學時，雙方每差 4 點增減 1% 傷害，上限 ±15%）。", name), muted};
}

ChessInfoCardContent statInfo(const CharacterStat& stat, int value, bool active, int gain, bool doubleGrowth)
{
    auto card = statDescription(stat, value, active);
    if (gain) card.description += std::format("\n已含{}勝場加成 {:+}", doubleGrowth ? "雙倍" : "", gain);
    return card;
}

void drawStat(UiRect cell, const CharacterStat& stat, int value, int gain, Color color, bool active)
{
    const auto content = UiGeometry::inset(cell, 12, 0);
    const int center = content.y + content.h / 2;
    asset(stat.group, stat.icon, {content.x, center - 13, 26, 26}, false, color);
    label(stat.name, Type::body, content.x + 32, center - Type::body / 2, active ? gold : muted);
    const auto right = [&](const std::string& text, int size, int y, Color tint) {
        label(text, size, content.x + content.w - displayTextAdvance(text, size), y, tint);
    };
    const int top = center - (Type::pageTitle + (gain ? Type::body : 0)) / 2;
    right(std::to_string(value), Type::pageTitle, top, active ? gold : ink);
    if (gain) right(std::format("{:+}", gain), Type::body, top + Type::pageTitle, gain > 0 ? positive : negative);
}

void drawEntry(const ChessCharacterEntry& entry, UiRect frame, int size,
    bool stacked, int secondLineRightReserve = 0, const std::function<void(UiRect)>& bindForm = {})
{
    const bool hasArt = !entry.imageGroup.empty();
    const int art = entry.attackForm ? frame.h - 8 : std::min(frame.h - 8, size + 12);
    int x = frame.x + 4;
    int titleX = x;
    if (hasArt)
    {
        asset(entry.imageGroup, entry.imageId, { x, frame.y + 4, art, art }, false, std::nullopt);
        x += art + 8;
        titleX = x;
    }
    if (entry.ultimate && stacked)
    {
        // Keep the full width for long ability names in the compact inspector.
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
        const auto wins = growth.stats == ChessCalculatedStats{}
            ? std::format("勝場 {} · 尚無勝場加成{}", growth.fightsWon, growth.doubleGrowth ? "（雙倍成長）" : "")
            : growth.doubleGrowth
                ? std::format("勝場 {}（計 {} 勝）· 已含雙倍勝場加成", growth.fightsWon, growth.fightsWon * 2)
                : std::format("勝場 {} · 屬性已含勝場加成", growth.fightsWon);
        for (int i = 0; i < (growth.showLuck ? 2 : 1); ++i)
        {
            const UiRect area{frame.x, frame.y + i * 32, frame.w, 30};
            auto recording = paint(std::format("growth:{}", i), area, section(Stats),
                {.tooltip = i == 0 ? wins
                    : std::format("賭運 {} 層 · 免死與戰鬥重擲機率 {}%", growth.luckStacks, growth.luckChance)}, "查看屬性");
            const auto content = UiGeometry::inset(area, 4, 0);
            asset("chess-preparation", iconId(i == 0 ? Icon::Victory : Icon::Luck), {content.x, content.y + 3, 24, 24}, false, gold);
            label(std::to_string(i == 0 ? growth.fightsWon : growth.luckStacks), 16, content.x + 28, content.y + 7, ink, content.w - 28);
        }
    }

    void summary(UiRect body) const
    {
        const auto area = UiGeometry::takeTop(body, 44, 16);
        auto* renderer = UIRenderer::getInstance();
        renderer->fillColor(line, area.x + 4, area.y + area.h + 5, area.w - 8, 1);
        for (int i = 0; i < 4; ++i)
        {
            const auto cell = UiGeometry::gridCell(area, i, 4, 1, {4, 0});
            if (i) renderer->fillColor(line, cell.x - 2, cell.y + 12, 1, cell.h - 24);
            const auto& stat = characterStats[i];
            const int value = character.stats.*stat.field;
            const auto& growth = character.growthSummary;
            auto& control = info(std::format("stat:{}", i), cell, statInfo(stat, value, false,
                growth ? growth->stats.*stat.field : 0, growth && growth->doubleGrowth));
            auto recording = control.record();
            const auto color = control.infoCard->titleColor;
            const auto text = std::to_string(value);
            const int size = std::min(Type::sectionTitle, (cell.w - 32) * 2 / int(text.size()));
            const int left = cell.x + (cell.w - 30 - displayTextAdvance(text, size)) / 2;
            asset(stat.group, stat.icon, {left, cell.y + (cell.h - 24) / 2, 24, 24}, false, color);
            label(text, size, left + 30, cell.y + (cell.h - size) / 2, color);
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
            if (!pick && equipment.id >= 0)
            {
                control.touchOpenLabel = "查看裝備";
                control.infoCard = ChessInfoCardContent{.title = equipment.title, .rows = equipment.details};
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
            auto recording = bind(std::format("synergy:{}", synergy.id), area, "", actions.combo(synergy.id),
                {.tooltip = synergy.tooltip}).record();
            if (compact) drawChessCharacterSynergyIcon(synergy, area);
            else drawEntry(synergy, area, 18, true);
        }
    }

    void attributes(UiRect body) const
    {
        constexpr int rows = std::size(characterStats) / 2;
        static constexpr UiSize gap{8, 7};
        const int footer = character.statsNote.empty() ? 0 : 48;
        body.h -= 8;
        const int gaps = (rows - 1) * gap.h;
        const int rowHeight = std::clamp((body.h - footer - gaps) / rows, 48, 64);
        const int gridHeight = rows * rowHeight + gaps;
        actions.body.setContent(body, gridHeight + footer, [values = character.stats, active = character.activeMagicTypes,
            growth = character.growthSummary, gridHeight, note = character.statsNote](ChessTextArea& area) {
            const auto clip = area.clipContent();
            auto grid = area.viewport();
            grid.y -= int(area.offset().y);
            grid.h = gridHeight;
            for (int i = 0; i < rows * 2; ++i)
            {
                const auto cell = UiGeometry::gridCell(grid, i, 2, rows, gap);
                const auto hit = UiGeometry::intersection(cell, area.viewport());
                if (!hit) continue;
                const auto& stat = characterStats[i % 2 * rows + i / 2];
                const bool used = stat.magicType && active[stat.magicType];
                const int value = values.*stat.field;
                const int gain = growth ? growth->stats.*stat.field : 0;
                auto card = statInfo(stat, value, used, gain, growth && growth->doubleGrowth);
                auto& control = area.link(std::format("stat:{}", i), *hit, chessInfoPopoverAction(*hit, card));
                control.infoCard = std::move(card);
                controlSurface(cell, control.interaction());
                drawStat(cell, stat, value, gain, control.infoCard->titleColor, used);
            }
            label(note, Type::metadata, grid.x + 4, grid.y + gridHeight + 8, muted, grid.w - 8, 2);
        });
    }

    static constexpr std::array names{"屬性", "武學", "裝備", "羈絆"};

    void details(UiRect body) const
    {
        const auto tab = inspector.section_;
        const auto tabs = UiGeometry::takeTop(body, 44, 16);
        for (int i = 0; i < int(names.size()); ++i)
        {
            const UiRect area{tabs.x + i * tabs.w / 4, tabs.y, tabs.w / 4 - 4, tabs.h};
            const auto key = std::format("tab:{}", i);
            if (i == Synergies)
            {
                const bool any = !character.synergies.empty();
                bind(key, area, any ? "羈絆 ›" : names[i], any ? actions.combo(character.synergies.front().id) : UiAction{},
                    {.enabled = any});
            }
            else bind(key, area, names[i], section(Section(i)), {.selected = tab == i});
        }
        if (tab == Stats) return attributes(body);

        const std::span<const ChessCharacterEntry> entries = tab == Abilities ? std::span(character.abilities)
            : std::span<const ChessCharacterEntry>(character.equipment);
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
