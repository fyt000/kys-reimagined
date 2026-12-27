#include "ChessUiCommon.h"
#include "ChessRoleDefinition.h"
#include "ChessSelectionScreen.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "Audio.h"
#include "Button.h"
#include "Engine.h"
#include "Font.h"
#include "UiGeometry.h"
#include "UiRegion.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "ChessPreparationModel.h"

#include <array>
#include <format>
#include <set>
#include <vector>

namespace KysChess
{

namespace
{

constexpr std::array kChessMusicIds = {
#include "ChessMusic.inc"
};
constexpr std::array kBattleMusicIds = {
#include "BattleMusic.inc"
};

template <size_t N>
int pickRandomMusic(const std::array<int, N>& musicIds)
{
    static int lastPlayed = -1;

    int idx = rand() % musicIds.size();
    if (musicIds.size() > 1 && musicIds[idx] == lastPlayed)
    {
        idx = (idx + 1) % musicIds.size();
    }
    lastPlayed = musicIds[idx];
    return musicIds[idx];
}

template <size_t N>
bool containsMusicId(const std::array<int, N>& musicIds, int musicId)
{
    for (int value : musicIds)
    {
        if (value == musicId)
        {
            return true;
        }
    }
    return false;
}

}    // namespace

[[nodiscard]] UiTask<void> showChessMessage(UiFlow& ui, const std::string& text, int fontSize,
    bool highlightValues)
{
    struct Message : UiScreen<>
    {
        std::vector<std::string> rows;
        int size{};
        bool highlightValues{};
        void drawRow(const std::string& row, int size, int x, int y) const
        {
            using namespace ChessUiStyle;
            std::size_t drawn{};
            const auto drawThrough = [&](std::size_t end, Color color) {
                const auto text = row.substr(drawn, end - drawn);
                Font::getInstance()->draw(text, size, x, y, color);
                x += displayTextWidth(text) * size / 2;
                drawn = end;
            };
            if (highlightValues)
            {
                for (auto start = row.find_first_of("0123456789"); start != std::string::npos;)
                {
                    auto end = row.find_first_not_of("0123456789", start);
                    if (end == std::string::npos) end = row.size();
                    const bool money = start > 0 && row[start - 1] == '$';
                    const auto suffix = std::string_view(row).substr(end);
                    const bool progress = suffix.starts_with("關") || suffix.starts_with("場") || suffix.starts_with("勝");
                    if (money || progress)
                    {
                        auto begin = money ? start - 1 : start;
                        if (money && begin > 0 && row[begin - 1] == '+') --begin;
                        drawThrough(begin, ink);
                        drawThrough(end, money ? gold : context);
                    }
                    start = row.find_first_of("0123456789", end);
                }
            }
            drawThrough(row.size(), ink);
        }

        void draw() override
        {
            using namespace ChessUiStyle;
            auto* engine = Engine::getInstance();
            const int height = static_cast<int>(rows.size()) * (size + 10) + 108;
            const int top = (engine->getUIHeight() - height) / 2;
            const int left = (engine->getUIWidth() - 920) / 2;
            UIRenderer::getInstance()->fillColor(dialogScrim, 0, 0, -1, -1);
            popupSurface({left, top, 920, height});
            int y = top + 32;
            for (const auto& row : rows)
            {
                drawRow(row, size, left + 32, y);
                y += size + 10;
            }
            UIRenderer::getInstance()->fillColor(line, left + 32, y + 8, 856, 1);
            Font::getInstance()->draw("輕觸或按確認繼續", 18, left + 32, y + 28, muted);
        }
    };

    Message box;
    box.highlightValues = highlightValues;
    box.rows = ChessUiStyle::wrapLines(text, 64);
    box.size = std::min(fontSize, 26);
    box.addChild<UiCanvasRegion>();
    box.onBack(box.resultAction());
    box.onClick(box.backAction());
    co_await ui.run(box);
}

UiTask<bool> confirmChessAction(UiFlow& ui, ChessConfirmation prompt)
{
    using namespace ChessUiStyle;
    struct Dialog : UiScreen<bool>
    {
        Dialog() : UiScreen(UiLayer::Dialog) {}
        std::string title;
        std::vector<ChessLabeledValue> facts;
        std::vector<std::string> notes;
        UiRect frame;

        int factRows() const { return (int(facts.size()) + 1) / 2; }
        int factsHeight() const { return facts.empty() ? 0 : factRows() * 36 + Spacing::gap; }

        void draw() override
        {
            modalShell(frame, title, true);
            int y = frame.y + 84;
            if (!facts.empty())
            {
                const UiRect table{frame.x + 32, y, frame.w - 64, factsHeight() - Spacing::gap};
                for (int i = 0; i < int(facts.size()); ++i)
                {
                    auto cell = UiGeometry::gridCell(table, i, 2, factRows(), {24, 0});
                    if (i % 2 == 0 && i + 1 == int(facts.size())) cell.w = table.w;
                    const auto value = UiGeometry::takeRight(cell, cell.w - 120, Spacing::gap);
                    label(facts[i].label, Type::metadata, cell.x, cell.y + 2, muted, cell.w);
                    label(facts[i].value, Type::body, value.x, value.y, facts[i].color, value.w);
                }
                y += factsHeight();
                UIRenderer::getInstance()->fillColor(line, table.x, y - 16, table.w, 1);
            }
            for (const auto& text : notes)
            {
                label(text, Type::body, frame.x + 32, y, muted, frame.w - 64);
                y += 24;
            }
        }
    } dialog;
    dialog.title = std::move(prompt.title);
    dialog.facts = std::move(prompt.facts);
    dialog.notes = wrapLines(prompt.description, 736 * 2 / Type::body);
    const int height = 192 + dialog.factsHeight() + 24 * int(dialog.notes.size());
    const auto frame = dialog.frame = {240, (720 - height) / 2, 800, height};
    const int y = frame.y + frame.h - 96;
    dialog.setFocusNavigation(UiFocusDirection::Spatial);
    dialog.onBack(dialog.resultAction(false));
    auto* cancel = dialog.addChild<Button>(std::move(prompt.cancel), UiRect{272, y, 360, 60}, Type::body);
    auto* accept = dialog.addChild<Button>(std::move(prompt.accept), UiRect{648, y, 360, 60}, Type::body, !prompt.destructive);
    cancel->onClick(dialog.backAction());
    accept->destructive = prompt.destructive;
    accept->onClick(dialog.resultAction(true));
    dialog.addChild<Button>("", UiRect{frame.x + frame.w - 56, frame.y + 12, 44, 44}, Type::body, false, Icon::Close)
        ->onClick(dialog.backAction());
    (prompt.destructive ? cancel : accept)->focus();
    co_return co_await ui.run(dialog);
}

std::string chessBattleComboCount(const ChessComboMetadata& combo)
{
    const auto& target = combo.nextThresholdIndex < 0 ? combo.thresholds.back() : combo.thresholds[combo.nextThresholdIndex];
    return std::format("{}/{}", combo.effectiveCount, target.requiredCount);
}

void drawFormationPortrait(UiPoint center, int headId)
{
    using namespace ChessUiStyle;
    const UiRect ghost{std::clamp(int(center.x) - 22, 0, 1236), std::clamp(int(center.y) - 22, 0, 676), 44, 44};
    panel(ghost.x, ghost.y, ghost.w, ghost.h, darkLabel);
    loadedAsset("head", headId, UiGeometry::inset(ghost, 2));
}

ChessComboBadge::ChessComboBadge(const ComboDef& combo, const ChessComboProgress& progress)
    : comboId(combo.id), iconId(combo.iconId), count(chessCompactComboCount(progress)), active(progress.active)
{
    if (combo.thresholds.empty()) return;
    const auto& tier = combo.thresholds[std::max(0, progress.activeThresholdIndex)];
    tooltip = panelTextRowsForEffectDescription(describeGameplayEffectsAndManagementRules(
        tier.effects, tier.managementRules, EffectDescriptionStyle::Compact));
    tooltip.insert(tooltip.begin(), {.text = combo.name + " · " + tier.name,
        .spacingAfter = 6, .tone = PanelTextTone::Heading});
}

void ChessComboBadge::draw(UiRect frame, int fontSize, bool grantsCapacity) const
{
    using namespace ChessUiStyle;
    asset("chess-synergies", iconId, {frame.x, frame.y + 2, 36, 36}, false,
        grantsCapacity ? positive : active ? gold : muted);
    const int size = std::min(fontSize, (frame.w - 38) * 2 / Font::getTextDrawSize(count));
    label(count, size, frame.x + 38, frame.y + (frame.h - size) / 2,
        grantsCapacity ? positive : active ? ink : muted, frame.w - 38);
}

namespace
{
ChessSelectionItem comboOverviewItem(const ChessComboBrowseData& source, const ChessComboMetadata& metadata,
    std::span<const int> deployedRoles = {}, const std::string& bonusNote = {})
{
    using namespace ChessUiStyle;
    const auto& content = *source.content;
    const auto* state = source.state;
    const auto& combo = comboDefinition(content, metadata.comboId);
    ChessSelectionItem item{
        .title = combo.name, .subtitle = metadata.active ? "已啟動" : "未啟動",
        .badge = metadata.progressCount,
        .image = {"chess-synergies", combo.iconId}, .accent = metadata.active ? positive : muted,
        .key = std::format("combo:{}", metadata.comboId), .allowFavorite = true,
    };
    item.comboSource = source;
    ChessOverviewColumn members{.width = 256};
    members.rows.push_back({source.favorites ? "成員 · 收藏標記 ✓" : "成員 · 出戰標記 ✓", gold, true});
    auto memberRoleIds = combo.memberRoleIds;
    const int convertedRoleId = state ? state->backboneConvertedRoleId : -1;
    const auto battleUnitFor = [&](int roleId) {
        const ChessPreparedBattleUnitAnalysis* member{};
        for (const auto& unit : source.units)
            if (unit.team == source.team && unit.roleId == roleId && (!member || unit.star > member->star))
                member = &unit;
        return member;
    };
    const auto tierFor = [&](int id) {
        const auto* unit = battleUnitFor(id);
        return unit ? unit->tier : content.effectiveTier(id, convertedRoleId);
    };
    std::ranges::stable_sort(memberRoleIds, {}, tierFor);
    for (const int id : memberRoleIds)
    {
        const auto* battleUnit = battleUnitFor(id);
        const bool deployed = battleUnit || std::ranges::contains(deployedRoles, id);
        if (!std::ranges::contains(content.poolRoleIds(), id) && !deployed) continue;
        const auto* role = content.role(id);
        const int tier = tierFor(id);
        members.rows.push_back({.text = std::format("{} · {}費{}", role->Name, tier, deployed ? " ✓" : ""),
            .color = chessPieceTierColor(tier),
            .inspect = [&content, state, id, battleUnit, combos = source.combos] {
                if (battleUnit)
                {
                    auto member = buildChessBattleCharacterPresentation(content, *battleUnit, combos);
                    member.showCost = true;
                    return member;
                }
                if (state)
                    return buildChessCharacterPresentation(content, *state, id, 1, -1, ChessCharacterContext::RunPool);
                return buildChessCharacterPresentation(content, ChessSessionState{}, id);
            }});
    }
    if (state)
    {
        if (const auto* heroPiece = chessProtagonistPiece(*state); heroPiece && !std::ranges::contains(memberRoleIds, heroPiece->roleId))
        {
            const auto& hero = *heroPiece->protagonist;
            const bool activeMember = comboHasContributor(metadata, heroPiece->instanceId);
            const int pendingStar = !activeMember && heroPiece->star < 2 && hero.normal.comboId == combo.id ? 2
                : !activeMember && heroPiece->star < 3 && hero.ultimate.comboId == combo.id ? 3 : 0;
            if (activeMember || pendingStar > 0)
            {
                const auto* role = content.role(heroPiece->roleId);
                const char* tag = hero.disciplineId == combo.id ? "本門"
                    : hero.soloEnabled() && combo.id == hero.ultimate.comboId ? "野球拳"
                    : hero.normal.comboId == combo.id || hero.ultimate.comboId == combo.id ? "習藝" : "裝備";
                members.rows.push_back({
                    .text = activeMember ? std::format("{} · {} ✓", role->Name, tag)
                        : std::format("{} · {}★生效", role->Name, pendingStar),
                    .color = activeMember ? gold : context,
                    .inspect = [&content, state, id = heroPiece->roleId, star = heroPiece->star, instanceId = heroPiece->instanceId] {
                        return buildChessCharacterPresentation(content, *state, id, star, instanceId, ChessCharacterContext::Owned);
                    },
                });
            }
        }
    }
    else
    {
        std::set<int> seenExtraRoles;
        for (const auto& unit : source.units)
        {
            if (unit.team != source.team || std::ranges::contains(memberRoleIds, unit.roleId)
                || !comboHasContributor(metadata, unit.unitId)
                || !seenExtraRoles.insert(unit.roleId).second) continue;
            members.rows.push_back({
                .text = std::format("{} · {}費 ✓", unit.name, unit.tier),
                .color = content.balance().allowsTalent(ChessTalentId::Protagonist)
                    && unit.roleId == content.balance().protagonist().protagonistRoleId ? gold : chessPieceTierColor(unit.tier),
                .inspect = [&content, &unit, combos = source.combos] {
                    auto member = buildChessBattleCharacterPresentation(content, unit, combos);
                    member.showCost = true;
                    return member;
                },
            });
        }
    }
    ChessOverviewColumn effects{.width = 664};
    if (combo.starSynergyBonus) effects.rows.push_back({"★ 星級計點 · 每多一星增加一點", gold, true});
    if (!bonusNote.empty()) effects.rows.push_back({bonusNote, context, true});
    using Kind = ChessOverviewTier::Kind;
    const auto addTier = [&](int i, Kind kind, std::string status = {})
    {
        const auto& threshold = metadata.thresholds[i];
        auto lines = panelTextRowsForEffectDescription(threshold.effects, 0, 6);
        if (kind == Kind::Replaced)
        {
            for (auto& line : lines)
            {
                line.highlightValues = false;
                line.tone = PanelTextTone::Inactive;
            }
        }
        effects.rows.push_back({.text = std::format("{} 點　{}", threshold.requiredCount, threshold.name),
            .tier = ChessOverviewTier{kind, std::move(status), std::move(lines)}});
    };
    effects.replacedCount = std::max(0, metadata.activeThresholdIndex);
    for (int i = effects.replacedCount; i < int(metadata.thresholds.size()); ++i)
    {
        if (i == metadata.activeThresholdIndex) addTier(i, Kind::Current, "✓ 生效中");
        else if (i == metadata.nextThresholdIndex)
        {
            const int missing = metadata.thresholds[i].requiredCount - metadata.effectiveCount;
            addTier(i, Kind::Next, metadata.active ? std::format("下一階 · 差 {} 點", missing) : std::format("差 {} 點啟動", missing));
        }
        else addTier(i, Kind::Locked, "未啟動");
    }
    if (effects.replacedCount)
    {
        std::string points;
        for (int i = 0; i < effects.replacedCount; ++i)
        {
            if (i) points += "、";
            points += std::format("{} 點", metadata.thresholds[i].requiredCount);
        }
        effects.rows.push_back({.text = std::format("已被取代的階級（{}）", effects.replacedCount),
            .tier = ChessOverviewTier{Kind::History, std::move(points)}});
        for (int i = 0; i < effects.replacedCount; ++i) addTier(i, Kind::Replaced);
    }
    item.overview = {std::move(members), std::move(effects)};
    return item;
}

} // namespace

ChessSelection chessComboSelection(const ChessComboBrowseData& source, int comboId)
{
    const auto& content = *source.content;
    const auto& state = *source.state;
    ChessSelection data{.title = source.favorites ? "收藏羈絆" : "羈絆一覽", .layout = ChessSelectionLayout::Overview, .browseOnly = true};
    std::vector<int> deployedRoles;
    for (const auto& [id, piece] : state.roster) if (piece.deployed) deployedRoles.push_back(piece.roleId);
    for (const auto& row : chessPreparationCombos(state, content))
    {
        const auto& combo = *row.definition;
        if (std::ranges::none_of(combo.memberRoleIds, [&](int role) { return std::ranges::contains(content.poolRoleIds(), role); })) continue;
        if (combo.id == comboId) data.initialItem = int(data.cards.size());
        const auto metadata = chessComboMetadata(content, combo, row.progress.physicalCount, row.progress.effectiveCount,
            row.progress.activeThresholdIndex, row.progress.nextThresholdIndex, row.progress.contributions,
            EffectDescriptionStyle::Full, row.progress.requiredCounts);
        std::string bonusNote;
        if (state.selectedTalentComboId == combo.id)
            bonusNote = std::format("合縱 · 永久 +{}點", content.balance().talent(state.talent).selectedComboBonus);
        else if (const auto* heroPiece = chessProtagonistPiece(state))
        {
            const auto& hero = *heroPiece->protagonist;
            if (hero.disciplineId == combo.id) bonusNote = "入局 · 小蝦米本門（已生效）";
            else if (hero.normal.comboId == combo.id)
                bonusNote = heroPiece->star >= 2 ? "入局 · 小蝦米普攻習藝（已生效）" : "入局 · 小蝦米普攻習藝（二星生效）";
            else if (hero.soloEnabled() && combo.id == hero.ultimate.comboId)
                bonusNote = "入局 · 小蝦米以野球拳加入獨行";
            else if (hero.ultimate.comboId == combo.id)
                bonusNote = heroPiece->star >= 3 ? "入局 · 小蝦米絕招習藝（已生效）" : "入局 · 小蝦米絕招習藝（三星生效）";
        }
        auto item = comboOverviewItem(source, metadata, deployedRoles, bonusNote);
        if (!row.progress.protectedUnitIds.empty())
        {
            auto& effects = item.overview.back().rows;
            std::vector<ChessOverviewRow> rows;
            std::set<int> seenProtectedRoles;
            for (int id : row.progress.protectedUnitIds)
            {
                const int roleId = state.roster.at(id).roleId;
                if (!seenProtectedRoles.insert(roleId).second) continue;
                const auto& name = content.role(roleId)->Name;
                if (rows.empty() || displayTextWidth(rows.back().text) + displayTextWidth(name) > 36)
                    rows.push_back({"守護", ChessUiStyle::positive, true});
                rows.back().text += "  " + name;
            }
            effects.insert(effects.begin(), rows.begin(), rows.end());
        }
        data.cards.push_back(std::move(item));
    }
    return data;
}

UiTask<> showChessComboOverview(UiFlow ui, ChessComboBrowseData source, int comboId)
{
    if (source.state)
    {
        co_await runChessSelection(ui, chessComboSelection(source, comboId));
        co_return;
    }
    const auto selected = std::ranges::find(source.combos, comboId, &ChessComboMetadata::comboId);
    if (selected == source.combos.end())
    {
        const auto& definitions = source.content->combos();
        const auto requested = std::ranges::find(definitions, comboId, &ComboDef::id);
        assert(requested != definitions.end());
        co_await showChessMessage(ui, std::format("{}尚未啟動「{}」",
            source.team == 0 ? "我方" : "敵方", requested->name));
        co_return;
    }

    ChessSelection data{.title = source.title, .layout = ChessSelectionLayout::Overview,
        .initialItem = int(selected - source.combos.begin()), .browseOnly = true};
    for (const auto& combo : source.combos) data.cards.push_back(comboOverviewItem(source, combo));
    co_await runChessSelection(ui, std::move(data));
}

void playChessUpgradeSound()
{
    Audio::getInstance()->playESound(72);
}

int getRandomChessMusic()
{
    return pickRandomMusic(kChessMusicIds);
}

int getRandomBattleMusic()
{
    return pickRandomMusic(kBattleMusicIds);
}

bool isChessSceneMusic(int musicId)
{
    return containsMusicId(kChessMusicIds, musicId);
}

}    // namespace KysChess
