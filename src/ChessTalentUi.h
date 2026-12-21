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
    case TalentEquipment: return ChessUiStyle::exclusive;
    case Shop: return ChessUiStyle::context;
    case Mechanic: return ChessUiStyle::gold;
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
    struct CardSlice
    {
        ChessTalentFactKind kind{};
        std::string category;
        std::string label;
        int first{};
        int count{};
        bool compactRow{};
        int x{};
        int y{};
        int w{};
        int h{};
    };
    struct Page
    {
        int height{};
        bool showScheduleLegend{};
        std::vector<CardSlice> cards;
    };

    int fontSize{};
    int bodySize{};
    int width{};
    bool equipment{};
    bool wide{};
    std::vector<std::string> lines;
    std::vector<Page> pages;

    ChessTalentTable(const ChessTalentPresentation& presentation, int tableWidth, int size,
        int viewportHeight = std::numeric_limits<int>::max(), int pagerHeight = 0)
        : fontSize(size),
          bodySize(std::max(14, size - (tableWidth >= 680 ? 1 : 2))),
          width(tableWidth),
          equipment(chessTalentPresentationUsesEquipmentTable(presentation)),
          wide(tableWidth >= 680)
    {
        assert(width >= 300 && !presentation.facts.empty());
        const int lineStep = bodySize + (wide ? 6 : 5);
        const int headerH = fontSize + (wide ? 18 : 12);
        const int cardBodyPad = wide ? 18 : 14;
        const int colGap = equipment ? 12 : 14;
        const int rowGap = wide ? (equipment ? 8 : 12) : (equipment ? 5 : 8);

        auto wrapValue = [&](const std::string& text, int textWidth) {
            const int first = int(lines.size());
            auto wrapped = wrapDisplayText(text, displayTextUnitsForPixelWidth(bodySize, std::max(60, textWidth)),
                true, DisplayTextWrapping::Prose);
            if (wrapped.empty()) wrapped.emplace_back();
            for (auto& row : wrapped) lines.push_back(std::move(row));
            return std::pair{first, int(lines.size()) - first};
        };

        auto makeCard = [&](const ChessTalentFactRow& fact, int cardW, bool allowCompact) {
            CardSlice slice{
                .kind = fact.kind,
                .category = fact.category,
                .label = fact.label,
                .w = cardW,
            };
            const int compactValueMaxW = wide
                ? (fact.kind == ChessTalentFactKind::Shop ? cardW - 250 : cardW - 208)
                : cardW - 154;
            const int compactValueSize = wide ? bodySize : std::max(14, bodySize - 1);
            const bool fitsCompact = allowCompact && !fact.value.contains('\n')
                && Font::getTextDrawSize(fact.value) * compactValueSize / 2 <= compactValueMaxW;
            if (fitsCompact)
            {
                slice.compactRow = true;
                slice.first = int(lines.size());
                slice.count = 1;
                lines.push_back(fact.value);
                slice.h = wide ? (fact.kind == ChessTalentFactKind::Shop ? 52 : 46) : 36;
                return slice;
            }
            const auto [first, count] = wrapValue(fact.value, cardW - (wide ? 32 : 24));
            slice.first = first;
            slice.count = count;
            slice.h = headerH + cardBodyPad + count * lineStep;
            return slice;
        };

        if (wide && viewportHeight == std::numeric_limits<int>::max())
        {
            auto& page = pages.emplace_back();
            int cursorY = 0;
            if (equipment)
            {
                page.showScheduleLegend = true;
                cursorY = 28;
                std::vector<const ChessTalentFactRow*> stages;
                std::vector<const ChessTalentFactRow*> shops;
                for (const auto& fact : presentation.facts)
                {
                    if (fact.kind == ChessTalentFactKind::Shop) shops.push_back(&fact);
                    else stages.push_back(&fact);
                }
                const int halfW = (width - colGap) / 2;
                for (std::size_t i = 0; i < stages.size(); i += 2)
                {
                    auto left = makeCard(*stages[i], halfW, true);
                    left.x = 0;
                    left.y = cursorY;
                    int rowH = left.h;
                    if (i + 1 < stages.size())
                    {
                        auto right = makeCard(*stages[i + 1], halfW, true);
                        right.x = halfW + colGap;
                        right.y = cursorY;
                        rowH = std::max(left.h, right.h);
                        left.h = right.h = rowH;
                        page.cards.push_back(std::move(left));
                        page.cards.push_back(std::move(right));
                    }
                    else
                    {
                        page.cards.push_back(std::move(left));
                    }
                    cursorY += rowH + rowGap;
                }
                if (!shops.empty())
                {
                    if (!stages.empty()) cursorY += 4;
                    for (const auto* shop : shops)
                    {
                        auto card = makeCard(*shop, width, true);
                        card.x = 0;
                        card.y = cursorY;
                        cursorY += card.h + rowGap;
                        page.cards.push_back(std::move(card));
                    }
                }
                page.height = std::max(0, cursorY - rowGap);
                return;
            }

            const int cols = presentation.facts.size() >= 4 ? 2 : 1;
            const int cardW = cols == 2 ? (width - colGap) / 2 : width;
            for (std::size_t i = 0; i < presentation.facts.size(); i += cols)
            {
                auto left = makeCard(presentation.facts[i], cardW, false);
                left.x = 0;
                left.y = cursorY;
                int rowH = left.h;
                if (cols == 2 && i + 1 < presentation.facts.size())
                {
                    auto right = makeCard(presentation.facts[i + 1], cardW, false);
                    right.x = cardW + colGap;
                    right.y = cursorY;
                    rowH = std::max(left.h, right.h);
                    left.h = right.h = rowH;
                    page.cards.push_back(std::move(left));
                    page.cards.push_back(std::move(right));
                }
                else
                {
                    page.cards.push_back(std::move(left));
                }
                cursorY += rowH + rowGap;
            }
            page.height = std::max(0, cursorY - rowGap);
            return;
        }

        // Single-column layout with whole-card or line-slice pagination for inspector and bounded views.
        std::vector<CardSlice> items;
        items.reserve(presentation.facts.size());
        int fullHeight = 0;
        for (const auto& fact : presentation.facts)
        {
            const bool allowCompact = fact.kind == ChessTalentFactKind::Equipment
                || fact.kind == ChessTalentFactKind::TalentEquipment;
            auto card = makeCard(fact, width, allowCompact);
            if (!items.empty()) fullHeight += rowGap;
            card.x = 0;
            card.y = fullHeight;
            fullHeight += card.h;
            items.push_back(std::move(card));
        }
        if (fullHeight <= viewportHeight)
        {
            pages.push_back({.height = fullHeight, .cards = std::move(items)});
            return;
        }

        const int limit = viewportHeight - pagerHeight;
        const int maxLines = (limit - headerH - cardBodyPad) / lineStep;
        assert(maxLines > 0);
        pages.emplace_back();
        auto appendToPage = [&](CardSlice slice) {
            auto& page = pages.back();
            const int needed = page.cards.empty() ? slice.h : rowGap + slice.h;
            if (!page.cards.empty() && page.height + needed > limit)
                pages.emplace_back();
            auto& target = pages.back();
            slice.x = 0;
            slice.y = target.cards.empty() ? 0 : target.height + rowGap;
            target.height = slice.y + slice.h;
            target.cards.push_back(std::move(slice));
        };
        for (const auto& card : items)
        {
            if (card.h <= limit)
            {
                appendToPage(card);
                continue;
            }
            for (int start = 0; start < card.count; start += maxLines)
            {
                const int count = std::min(maxLines, card.count - start);
                CardSlice part = card;
                part.compactRow = false;
                part.first = card.first + start;
                part.count = count;
                part.h = headerH + cardBodyPad + count * lineStep;
                appendToPage(std::move(part));
            }
        }
    }

    std::span<const std::string> text(const CardSlice& card) const
    {
        return std::span(lines).subspan(card.first, card.count);
    }

    void draw(int x, int y, int index = 0) const
    {
        using namespace ChessUiStyle;
        const auto& page = pages[index];
        auto* renderer = UIRenderer::getInstance();
        auto* font = Font::getInstance();

        if (page.showScheduleLegend)
        {
            font->draw("裝備獎勵時程", 15, x, y + 3, muted);
            const std::array legend{
                std::pair{"基本獎勵", chessTalentFactAccent(ChessTalentFactKind::Equipment)},
                std::pair{"天賦額外", chessTalentFactAccent(ChessTalentFactKind::TalentEquipment)},
                std::pair{"神兵商店", chessTalentFactAccent(ChessTalentFactKind::Shop)},
            };
            int rx = x + width;
            for (int i = int(legend.size()) - 1; i >= 0; --i)
            {
                const int labelW = Font::getTextDrawSize(legend[i].first) * 14 / 2;
                rx -= labelW;
                font->draw(legend[i].first, 14, rx, y + 4, muted);
                rx -= 14;
                renderer->fillRoundedRect(legend[i].second, rx, y + 8, 8, 8, 2);
                rx -= 16;
            }
        }

        const int lineStep = bodySize + (wide ? 6 : 5);
        const int headerH = fontSize + (wide ? 18 : 12);
        const int tagSize = std::max(13, fontSize - (wide ? 4 : 4));

        for (const auto& card : page.cards)
        {
            const int cx = x + card.x;
            const int cy = y + card.y;
            const auto accent = chessTalentFactAccent(card.kind);
            const Color cardFill = card.kind == ChessTalentFactKind::Shop
                ? Color{32, 38, 41, 180}
                : Color{18, 16, 15, 165};
            renderer->fillRoundedRect(cardFill, cx, cy, card.w, card.h, Spacing::controlCorner);
            renderer->drawRoundedRect(card.kind == ChessTalentFactKind::Shop
                ? Color{context.r, context.g, context.b, 85} : line, cx, cy, card.w, card.h, Spacing::controlCorner);
            renderer->fillColor(accent, cx + 1, cy + 4, 4, card.h - 8);

            if (card.compactRow)
            {
                const int midY = cy + card.h / 2;
                const auto& value = lines[card.first];
                if (wide)
                {
                    if (card.kind == ChessTalentFactKind::Shop)
                    {
                        font->draw(card.category, fontSize, cx + 16, midY - fontSize / 2, accent);
                        const int catW = Font::getTextDrawSize(card.category) * fontSize / 2;
                        const int pillX = cx + 28 + catW;
                        const int pillTextW = Font::getTextDrawSize(card.label) * tagSize / 2;
                        const int pillW = pillTextW + 18;
                        renderer->fillRoundedRect({accent.r, accent.g, accent.b, 30}, pillX, midY - 13, pillW, 26, 4);
                        font->draw(card.label, tagSize, pillX + 9, midY - tagSize / 2, accent);
                        const int valW = Font::getTextDrawSize(value) * bodySize / 2;
                        font->draw(value, bodySize, cx + card.w - 16 - valW, midY - bodySize / 2, ink);
                    }
                    else
                    {
                        font->draw(card.label, fontSize - 1, cx + 16, midY - (fontSize - 1) / 2, ink);
                        const int pillX = cx + 96;
                        const int pillTextW = Font::getTextDrawSize(card.category) * tagSize / 2;
                        const int pillW = pillTextW + 14;
                        renderer->fillRoundedRect({accent.r, accent.g, accent.b, 28}, pillX, midY - 12, pillW, 24, 4);
                        font->draw(card.category, tagSize, pillX + 7, midY - tagSize / 2, accent);
                        const int valW = Font::getTextDrawSize(value) * bodySize / 2;
                        font->draw(value, bodySize, cx + card.w - 14 - valW, midY - bodySize / 2, ink);
                    }
                }
                else
                {
                    const int valSize = std::max(14, bodySize - 1);
                    font->draw(card.label, bodySize, cx + 12, midY - bodySize / 2, ink);
                    const std::string shortCat = card.kind == ChessTalentFactKind::Equipment ? "基本" : card.category;
                    font->draw(shortCat, tagSize, cx + 76, midY - tagSize / 2, accent);
                    const int valW = Font::getTextDrawSize(value) * valSize / 2;
                    font->draw(value, valSize, cx + card.w - 10 - valW, midY - valSize / 2, ink);
                }
                continue;
            }

            // Stacked rule card: accented title + subtle cyan badge pill on top, full-width body below.
            const int headerPadX = wide ? 16 : 12;
            const int titleY = cy + (headerH - fontSize) / 2 + 1;
            const Color tagColor = card.kind == ChessTalentFactKind::Mechanic ? context : accent;
            const int tagW = Font::getTextDrawSize(card.label) * tagSize / 2;
            const int pillW = tagW + (wide ? 16 : 12);
            const int pillH = tagSize + (wide ? 10 : 6);
            const int pillX = cx + card.w - headerPadX - pillW;
            const int pillY = cy + (headerH - pillH) / 2 + 1;

            const int titleMaxW = std::max(40, pillX - (cx + headerPadX) - 8);
            label(card.category, fontSize, cx + headerPadX, titleY, accent, titleMaxW);
            if (!card.label.empty())
            {
                renderer->fillRoundedRect({tagColor.r, tagColor.g, tagColor.b, 26}, pillX, pillY, pillW, pillH, 4);
                renderer->drawRoundedRect({tagColor.r, tagColor.g, tagColor.b, 64}, pillX, pillY, pillW, pillH, 4);
                font->draw(card.label, tagSize, pillX + (wide ? 8 : 6), pillY + (pillH - tagSize) / 2, tagColor);
            }
            renderer->fillColor(line, cx + headerPadX, cy + headerH, card.w - headerPadX * 2, 1);

            int top = cy + headerH + (wide ? 10 : 7);
            for (const auto& row : text(card))
            {
                font->draw(row, bodySize, cx + headerPadX, top, ink);
                top += lineStep;
            }
        }
    }
};

} // namespace KysChess
