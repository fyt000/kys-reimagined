#include "ChessEffectDescription.h"

#include <boost/algorithm/string/join.hpp>
#include <boost/range/iterator_range.hpp>
#include <algorithm>
#include <format>
#include <cassert>
#include <charconv>

namespace KysChess
{
namespace
{
// Preserve exact durations and hit-specific links while composing descriptions with std::format.
constexpr char tokenDelimiter = '\x1f';
constexpr std::string_view hitChanceToken = "\x1fhitChance\x1f";

std::string durationToken(int frames)
{
    return std::format("{}{}{}", tokenDelimiter, frames, tokenDelimiter);
}

ChessAnnotatedText annotateEffectText(std::string_view source)
{
    ChessAnnotatedText result;
    std::size_t cursor = 0;
    for (auto start = source.find(tokenDelimiter); start != std::string_view::npos;
         start = source.find(tokenDelimiter, cursor))
    {
        result.text += source.substr(cursor, start - cursor);
        if (source.substr(start).starts_with(hitChanceToken))
        {
            const auto offset = result.text.size();
            result.text += chessTermDefinition(ChessTerm::Chance).label;
            result.terms.push_back({ChessTerm::Chance, offset, result.text.size()});
            cursor = start + hitChanceToken.size();
            continue;
        }
        const auto end = source.find(tokenDelimiter, start + 1);
        assert(end != std::string_view::npos);
        int frames{};
        [[maybe_unused]] const auto parsed =
            std::from_chars(source.data() + start + 1, source.data() + end, frames);
        assert(parsed.ec == std::errc{} && parsed.ptr == source.data() + end);

        appendChessDuration(result, frames);
        cursor = end + 1;
    }
    result.text += source.substr(cursor);
    annotateChessGlossaryTerms(result);
    return result;
}
}

RenderedEffectDescription describeGameplayEffects(std::span<const GameplayEffect> effects, EffectDescriptionStyle style)
{
    RenderedEffectDescription result;
    if (effects.empty()) { return result; }
    RenderedEffectDescriptionSection section;
    const EffectDescriptionContext context{style, durationToken, hitChanceToken};
    for (const auto& effect : effects)
    {
        assert(effect);
        auto text = annotateEffectText(effect->describe(context));
        assert(!text.text.empty());
        RenderedEffectDescriptionBlock block;
        block.rows.push_back({
            .kind = EffectDescriptionRowKind::Prose,
            .text = std::move(text.text),
            .breakBefore
            = section.blocks.empty() ? EffectDescriptionSemanticBreak::None : EffectDescriptionSemanticBreak::Block,
            .wrapping = DisplayTextWrapping::Prose,
            .terms = std::move(text.terms),
            .glossary = annotateEffectText(effect->describeWithGlossary(context)),
        });
        section.blocks.push_back(std::move(block));
    }
    result.sections.push_back(std::move(section));
    return result;
}

RenderedEffectDescription describeGameplayEffectsAndManagementRules(
    std::span<const GameplayEffect> effects,
    std::span<const ChessNonBattleRule> managementRules,
    EffectDescriptionStyle style)
{
    auto result = describeGameplayEffects(effects, style);
    for (const auto& rule : managementRules)
    {
        appendStandaloneDescriptionRow(
            result,
            chessNonBattleRuleDescription(rule));
    }
    return result;
}

void appendStandaloneDescriptionRow(
    RenderedEffectDescription& description,
    std::string text)
{
    const bool followsExistingContent = !description.sections.empty();
    if (description.sections.empty()) description.sections.emplace_back();
    RenderedEffectDescriptionBlock block;
    auto terms = chessEffectTerms(text);
    block.rows.push_back({
        .kind = EffectDescriptionRowKind::Prose,
        .text = std::move(text),
        .indent = 0,
        .breakBefore = followsExistingContent
            ? EffectDescriptionSemanticBreak::Block
            : EffectDescriptionSemanticBreak::None,
        .terms = std::move(terms),
    });
    description.sections.back().blocks.push_back(std::move(block));
}

std::vector<std::string> effectDescriptionTextRows(const RenderedEffectDescription& rendered)
{
    std::vector<std::string> result;
    for (const auto& section : rendered.sections)
    {
        if (section.heading) { result.push_back(*section.heading); }
        for (const auto& block : section.blocks)
        {
            for (const auto& row : block.rows) { result.push_back(row.text); }
        }
    }
    return result;
}

std::string joinEffectDescriptionRows(const RenderedEffectDescription& rendered, std::string_view separator)
{
    const auto rows = effectDescriptionTextRows(rendered);
    // Leading empty rows never add a separator. Preserve later empty rows.
    const auto first = std::ranges::find_if(rows, [](const auto& row) { return !row.empty(); });
    return boost::algorithm::join(boost::make_iterator_range(first, rows.end()), separator);
}

}    // namespace KysChess
