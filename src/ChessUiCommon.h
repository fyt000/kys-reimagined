#ifndef KYS_SRC_CHESS_UI_COMMON_H
#define KYS_SRC_CHESS_UI_COMMON_H

#include "UiFlow.h"
#include "ChessCombo.h"
#include "ChessNeigong.h"
#include "ChessEquipment.h"
#include "ChessRoleDefinition.h"
#include "ChessGameContent.h"

#include "ChessCatalogQueries.h"
#include "ChessEffectDescription.h"
#include "ChessUiStyle.h"
#include "DisplayText.h"
#include "Font.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace KysChess
{
struct ChessPreparedBattleUnitAnalysis;

struct ChessComboBrowseData
{
    const ChessGameContent* content{};
    const ChessSessionState* state{};
    std::span<const ChessComboMetadata> combos;
    std::span<const ChessPreparedBattleUnitAnalysis> units;
    int team{};
    std::string title;
    bool favorites{};
};

[[nodiscard]] UiTask<> showChessComboOverview(UiFlow ui, ChessComboBrowseData source, int comboId = -1);

inline const NeigongDef& neigongDefinition(const ChessGameContent& content, int id)
{
    const auto skill = std::ranges::find(content.neigong(), id, &NeigongDef::magicId);
    assert(skill != content.neigong().end());
    return *skill;
}

inline const ComboDef& comboDefinition(const ChessGameContent& content, int id)
{
    const auto found = std::ranges::find(content.combos(), id, &ComboDef::id);
    assert(found != content.combos().end());
    return *found;
}

std::string chessBattleComboCount(const ChessComboMetadata& combo);
void drawFormationPortrait(UiPoint center, int headId);

inline const EquipmentDef* equipmentDefinition(const ChessGameContent& content, int itemId)
{
    const auto found = std::ranges::find(content.equipment(), itemId, &EquipmentDef::itemId);
    return found == content.equipment().end() ? nullptr : &*found;
}

inline const ChessEquipmentInstance* equipmentInstance(const ChessSessionState& state, int instanceId)
{
    const auto found = state.equipmentInventory.find(instanceId);
    return found == state.equipmentInventory.end() ? nullptr : &found->second;
}

inline const ChessSessionPiece* rosterPiece(const ChessSessionState& state, int instanceId)
{
    const auto found = state.roster.find(instanceId);
    return found == state.roster.end() ? nullptr : &found->second;
}

struct PanelTextCursor
{
    Font* font;
    int x;
    int y;

    void line(const std::string& text, int fontSize, Color color, int extraSpacing = 4, int indent = 0)
    {
        font->draw(text, fontSize, x + indent, y, color);
        y += fontSize + extraSpacing;
    }

    void skip(int spacing)
    {
        y += spacing;
    }
};

enum class PanelTextTone
{
    Body,
    Heading,
    Effect,
    Exclusive,
    Inactive,
    Combo,
    Context
};

inline Color panelTextColor(PanelTextTone tone)
{
    using namespace ChessUiStyle;
    switch (tone)
    {
    case PanelTextTone::Heading: return gold;
    case PanelTextTone::Effect: return positive;
    case PanelTextTone::Exclusive: return exclusive;
    case PanelTextTone::Inactive: return muted;
    case PanelTextTone::Combo:
    case PanelTextTone::Context: return context;
    default: return ink;
    }
}

struct PanelPieceName
{
    int tier;
    std::size_t start;
    std::size_t end;
};

struct PanelTextSourceRow
{
    std::string text;
    int fontSizeDelta{ };
    int indentUnits{ };
    int spacingBefore{ };
    int spacingAfter{ };
    DisplayTextWrapping wrapping{ };
    PanelTextTone tone{ };
    std::vector<ChessTermSpan> terms;
    ChessAnnotatedText glossary;
    std::vector<PanelPieceName> pieces;

    void appendPiece(std::string_view name, int tier)
    {
        const auto start = text.size();
        text += name;
        pieces.push_back({tier, start, text.size()});
    }
};

struct ChessComboBadge
{
    ChessComboBadge(const ComboDef& combo, const ChessComboProgress& progress);
    void draw(UiRect frame, int fontSize, bool grantsCapacity = false) const;

    int comboId, iconId;
    std::string count;
    bool active;
    std::vector<PanelTextSourceRow> tooltip;
};

struct PanelTextPhysicalLine
{
    std::size_t sourceRow{ };
    std::string text;
    int fontSize{ };
    int indentPixels{ };
    int y{ };
    PanelTextTone tone{ };
    std::vector<ChessTermSpan> terms;
    std::size_t sourceOffset{};
    std::vector<PanelPieceName> pieces;
};

struct PanelTextLayout
{
    int baseFontSize{ };
    int height{ };
    std::vector<PanelTextPhysicalLine> lines;
    std::vector<ChessTerm> terms;
};

inline std::vector<PanelTextSourceRow> panelTextRowsForEffectDescription(
    const RenderedEffectDescription& rendered,
    int fontSizeDelta = 0,
    int extraSpacing = 3,
    int baseIndentUnits = 0)
{
    std::vector<PanelTextSourceRow> result;
    bool firstRow = true;
    const auto formatEffectRow = [](ChessAnnotatedText row) {
        for (const std::string_view separator : {"。", "；"})
        {
            for (auto pos = row.text.find(separator); pos != std::string::npos; pos = row.text.find(separator, pos))
            {
                row.text.replace(pos, separator.size(), "\n");
                for (auto& term : row.terms)
                {
                    if (term.start <= pos) continue;
                    term.start -= separator.size() - 1;
                    term.end -= separator.size() - 1;
                }
            }
        }
        while (row.text.ends_with('\n')) row.text.pop_back();
        return row;
    };
    for (const auto& section : rendered.sections)
    {
        if (section.heading)
        {
            result.push_back({
                .text = *section.heading,
                .fontSizeDelta = fontSizeDelta,
                .indentUnits = baseIndentUnits,
                .spacingBefore = firstRow ? 0 : extraSpacing,
                .spacingAfter = extraSpacing,
            });
            firstRow = false;
        }
        for (const auto& block : section.blocks)
        {
            for (const auto& row : block.rows)
            {
                auto annotated = formatEffectRow({row.text, row.terms});
                result.push_back({
                    .text = std::move(annotated.text),
                    .fontSizeDelta = fontSizeDelta,
                    .indentUnits = baseIndentUnits + row.indent * 2,
                    .spacingBefore = !firstRow
                            && row.breakBefore != EffectDescriptionSemanticBreak::None ?
                        extraSpacing :
                        0,
                    .spacingAfter = extraSpacing,
                    .wrapping = row.wrapping,
                    .terms = std::move(annotated.terms),
                    .glossary = formatEffectRow(row.glossary),
                });
                firstRow = false;
            }
        }
    }
    return result;
}

inline PanelTextSourceRow chessPieceNames(
    const ChessGameContent& content, std::span<const int> roleIds, int convertedRoleId)
{
    PanelTextSourceRow row;
    for (int id : roleIds)
    {
        if (!row.text.empty()) row.text += "、";
        row.appendPiece(content.role(id)->Name, content.effectiveTier(id, convertedRoleId));
    }
    return row;
}

inline std::vector<PanelTextSourceRow> panelTextRowsForEquipment(
    const ChessGameContent& content, const ChessEquipmentMetadata& equipment,
    std::optional<int> recipientRoleId = std::nullopt, int convertedRoleId = -1)
{
    std::vector<PanelTextSourceRow> rows;
    const auto appendText = [&](std::string text, PanelTextTone tone, bool heading = false)
    {
        rows.push_back({
            .text = std::move(text),
            .fontSizeDelta = heading ? 2 : 0,
            .spacingBefore = heading && !rows.empty() ? 6 : 0,
            .spacingAfter = 2,
            .tone = tone,
        });
    };
    const auto appendEffects = [&](const RenderedEffectDescription& effects, PanelTextTone tone, int indent = 0)
    {
        auto effectRows = panelTextRowsForEffectDescription(effects, 0, 2, indent);
        for (auto& row : effectRows)
        {
            row.tone = tone;
        }
        rows.insert(rows.end(),
            std::make_move_iterator(effectRows.begin()),
            std::make_move_iterator(effectRows.end()));
    };
    const auto appendCombos = [&](const std::vector<std::string>& names, PanelTextTone tone, int indent = 0)
    {
        for (const auto& name : names)
        {
            appendText(chessNonBattleRuleDescription(CountsAsComboRule{ name }), tone);
            rows.back().indentUnits = indent;
        }
    };
    if (!equipment.specialEffects.sections.empty())
    {
        appendText("特殊效果：", PanelTextTone::Heading, true);
        appendEffects(equipment.specialEffects, PanelTextTone::Effect);
    }
    appendCombos(equipment.countsAsCombos, PanelTextTone::Combo);
    for (const auto& bonus : equipment.characterBonuses)
    {
        auto heading = chessPieceNames(content, bonus.roleIds, convertedRoleId);
        heading.text += "專屬";
        const bool applicable = !recipientRoleId || std::ranges::contains(bonus.roleIds, *recipientRoleId);
        if (recipientRoleId)
        {
            heading.text += applicable ? "（適用）" : "（不適用）";
        }
        const auto tone = applicable ? PanelTextTone::Exclusive : PanelTextTone::Inactive;
        appendText(heading.text + "：", tone, true);
        rows.back().pieces = std::move(heading.pieces);
        appendCombos(bonus.countsAsCombos, applicable ? PanelTextTone::Combo : tone, 2);
        appendEffects(bonus.effects, tone, 2);
    }
    return rows;
}

inline PanelTextLayout layoutPanelText(
    std::span<const PanelTextSourceRow> rows,
    int pixelWidth,
    int baseFontSize,
    bool glossary = false);

[[nodiscard]] UiTask<void> showChessMessage(UiFlow& ui, const std::string& text, int fontSize = 32,
    bool highlightValues = false);
struct ChessConfirmation
{
    std::string title;
    std::string accept;
    std::string cancel = "取消";
    std::string description;
    bool destructive{};
};
[[nodiscard]] UiTask<bool> confirmChessAction(UiFlow& ui, ChessConfirmation prompt);
void playChessUpgradeSound();
int getRandomChessMusic();
int getRandomBattleMusic();
bool isChessSceneMusic(int musicId);

inline int displayTextUnitsForPixelWidth(int fontSize, int pixelWidth, int indent = 0)
{
    assert(fontSize > 0);
    assert(pixelWidth - indent >= fontSize);
    return (pixelWidth - indent) * 2 / fontSize;
}

inline PanelTextLayout layoutPanelText(
    std::span<const PanelTextSourceRow> rows,
    int pixelWidth,
    int baseFontSize,
    bool glossary)
{
    assert(pixelWidth > 0);
    assert(baseFontSize > 0);
    PanelTextLayout result{
        .baseFontSize = baseFontSize,
    };
    for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex)
    {
        const auto& row = rows[rowIndex];
        const bool useGlossaryText = glossary && !row.glossary.text.empty();
        const auto& source = useGlossaryText ? row.glossary.text : row.text;
        assert(!source.empty());
        const int fontSize = baseFontSize + row.fontSizeDelta;
        assert(fontSize > 0);
        const int indentPixels = row.indentUnits * fontSize / 2;
        const int displayWidth = displayTextUnitsForPixelWidth(
            fontSize,
            pixelWidth,
            indentPixels);
        std::vector<ChessTermSpan> links;
        std::vector<DisplayTextRange> unbreakable;
        if (glossary)
        {
            for (const auto& term : useGlossaryText ? row.glossary.terms : row.terms)
            {
                if (const auto* conceptTerm = std::get_if<ChessTerm>(&term.topic))
                {
                    if (std::ranges::contains(result.terms, *conceptTerm)) continue;
                    result.terms.push_back(*conceptTerm);
                }
                links.push_back(term);
                unbreakable.push_back({term.start, term.end});
            }
        }
        if (!useGlossaryText)
            for (const auto& piece : row.pieces) unbreakable.push_back({piece.start, piece.end});
        const auto lineCount = result.lines.size();
        for (std::size_t paragraph = source.find_first_not_of('\n'); paragraph < source.size();)
        {
            const auto newline = source.find('\n', paragraph);
            const auto section = source.substr(paragraph, newline - paragraph);
            const auto sectionEnd = paragraph + section.size();
            std::vector<DisplayTextRange> ranges;
            for (const auto& range : unbreakable)
            {
                if (range.start >= paragraph && range.end <= sectionEnd)
                    ranges.push_back({range.start - paragraph, range.end - paragraph});
            }
            const auto wrapped = wrapDisplayText(section, displayWidth, true, row.wrapping, ranges);
            std::size_t start = paragraph;
            for (const auto& text : wrapped)
            {
                result.height += result.lines.size() == lineCount ?
                    (paragraph == 0 ? row.spacingBefore : 0) : row.spacingAfter;
                const auto end = start + text.size();
                result.lines.push_back({
                    .sourceRow = rowIndex,
                    .text = text,
                    .fontSize = fontSize,
                    .indentPixels = indentPixels,
                    .y = result.height,
                    .tone = row.tone,
                    .sourceOffset = start,
                });
                for (const auto& occurrence : links)
                {
                    if (occurrence.start >= start && occurrence.end <= end)
                        result.lines.back().terms.push_back({occurrence.topic, occurrence.start - start, occurrence.end - start});
                }
                if (!useGlossaryText)
                {
                    for (const auto& piece : row.pieces)
                    {
                        if (piece.start < end && piece.end > start)
                            result.lines.back().pieces.push_back({piece.tier,
                                std::max(piece.start, start) - start, std::min(piece.end, end) - start});
                    }
                }
                start = source.find_first_not_of(' ', end);
                result.height += fontSize;
            }
            paragraph = source.find_first_not_of('\n', sectionEnd);
        }
        if (rowIndex + 1 < rows.size() && result.lines.size() != lineCount)
            result.height += row.spacingAfter;
    }
    return result;
}

inline std::vector<std::vector<PanelTextPhysicalLine>> paginatePanelText(
    const PanelTextLayout& layout, int pageHeight)
{
    assert(pageHeight >= layout.baseFontSize);
    std::vector<std::vector<PanelTextPhysicalLine>> pages(1);
    int origin{ };
    for (auto line : layout.lines)
    {
        if (!pages.back().empty() && line.y + line.fontSize - origin > pageHeight)
        {
            pages.emplace_back();
            origin = line.y;
        }
        line.y -= origin;
        pages.back().push_back(std::move(line));
    }
    return pages;
}

inline std::vector<std::vector<PanelTextPhysicalLine>> paginatePanelText(
    std::span<const PanelTextSourceRow> rows, int width, int fontSize, int pageHeight)
{
    return paginatePanelText(layoutPanelText(rows, width, fontSize), pageHeight);
}

}    // namespace KysChess

#endif // KYS_SRC_CHESS_UI_COMMON_H
