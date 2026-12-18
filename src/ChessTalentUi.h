#pragma once

#include "ChessBalance.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "DisplayText.h"
#include "UiGeometry.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace KysChess
{

inline Color chessTalentFactAccent(ChessTalentFactKind kind)
{
    using enum ChessTalentFactKind;
    switch (kind)
    {
    case Equipment: return ChessUiStyle::gold;
    case TalentEquipment: return {210, 182, 229, 255};
    case Shop: return ChessUiStyle::context;
    case Mechanic: return ChessUiStyle::positive;
    }
    std::unreachable();
}

inline bool chessTalentPresentationUsesEquipmentTable(const ChessTalentPresentation& presentation)
{
    return std::ranges::any_of(presentation.facts, [](const auto& fact) {
        return fact.kind != ChessTalentFactKind::Mechanic;
    });
}

struct ChessTalentTable
{
    using Line = std::array<std::string, 3>;
    struct Row
    {
        ChessTalentFactKind kind;
        int first, count;
    };
    struct Page
    {
        int height;
        std::vector<Row> rows;
    };

    int fontSize;
    bool equipment;
    UiGeometry::TableColumns<4> columns;
    std::vector<Line> lines;
    std::vector<Page> pages;

    ChessTalentTable(const ChessTalentPresentation& presentation, int width, int size,
        int viewportHeight = std::numeric_limits<int>::max(), int pagerHeight = 0)
        : fontSize(size), equipment(chessTalentPresentationUsesEquipmentTable(presentation))
    {
        assert(width >= 320 && !presentation.facts.empty());
        const int category = width * (width >= 800 ? 18 : 27) / 100;
        const int label = width * (width >= 800 ? 22 : 27) / 100;
        columns = {{0, category, category + label, width}};
        const int header = size + 16;
        auto& full = pages.emplace_back(header);
        for (const auto& fact : presentation.facts)
        {
            const int first = int(lines.size());
            const std::array cells{&fact.category, &fact.label, &fact.value};
            lines.emplace_back();
            for (int c = 0; c < 3; ++c)
            {
                auto wrapped = wrapDisplayText(*cells[c], displayTextUnitsForPixelWidth(size, columns.width(c) - 16));
                lines.resize(std::max(lines.size(), first + wrapped.size()));
                for (int i = 0; i < int(wrapped.size()); ++i)
                    lines[first + i][c] = std::move(wrapped[i]);
            }
            const int count = int(lines.size()) - first;
            full.rows.emplace_back(fact.kind, first, count);
            full.height += rowHeight(count);
        }
        if (full.height <= viewportHeight) return;

        // Preserve whole rows unless a single row exceeds the space below the repeated header.
        const int limit = viewportHeight - pagerHeight;
        const int maxLines = (limit - header - 9) / (size + 4);
        assert(maxLines > 0);
        const auto unpaged = std::exchange(full, Page{header});
        for (const auto& row : unpaged.rows)
            for (int start = 0; start < row.count; start += maxLines)
            {
                const int count = std::min(maxLines, row.count - start);
                if (pages.back().height + rowHeight(count) > limit)
                    pages.emplace_back(header);
                pages.back().rows.emplace_back(row.kind, row.first + start, count);
                pages.back().height += rowHeight(count);
            }
    }

    int rowHeight(int count) const { return count * (fontSize + 4) + 9; }
    std::span<const Line> text(const Row& row) const { return std::span(lines).subspan(row.first, row.count); }

    void draw(int x, int y, int index = 0) const
    {
        using namespace ChessUiStyle;
        const auto& page = pages[index];
        const int width = columns.boundaries.back();
        auto* renderer = UIRenderer::getInstance();
        renderer->fillRoundedRect(quietFill, x, y, width, page.height, 8);
        renderer->fillColor(activeFill, x + 1, y + 1, width - 2, fontSize + 14);
        auto drawLine = [&](const auto& cells, int top, std::array<Color, 3> colors) {
            for (int c = 0; c < 3; ++c)
                Font::getInstance()->draw(cells[c], fontSize, x + columns.boundaries[c] + 8, top, colors[c]);
        };
        drawLine(equipment ? std::array{"來源", "關卡", "獎勵內容"} : std::array{"機制", "條件", "效果"},
            y + 5, {muted, muted, muted});
        y += fontSize + 16;
        for (const auto& row : page.rows)
        {
            const int height = rowHeight(row.count);
            const auto accent = chessTalentFactAccent(row.kind);
            renderer->fillColor(accent, x + 1, y, 5, height - 1);
            int top = y + 4;
            for (const auto& cells : text(row))
            {
                drawLine(cells, top, {accent, muted, ink});
                top += fontSize + 4;
            }
            renderer->fillColor(line, x + 1, y + height - 2, width - 2, 1);
            y += height;
        }
    }
};

} // namespace KysChess
