#ifndef KYS_SRC_CHESS_GAMEPLAY_EFFECT_H
#define KYS_SRC_CHESS_GAMEPLAY_EFFECT_H

#include "ChessBattleEffectTypes.h"
#include "ChessBattleTerms.h"
#include "ChessDiagnostics.h"

#include <format>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace YAML
{
class Node;
}

namespace KysChess
{

enum class EffectDescriptionStyle
{
    Full,
    Compact
};

class EffectDescriptionContext
{
public:
    using DurationFormatter = std::string (*)(int);

    EffectDescriptionContext(EffectDescriptionStyle style,
        DurationFormatter formatDuration = BattleTerms::formatBattleSeconds, std::string_view hitChanceLabel = "機率")
        : style_(style), formatDuration_(formatDuration), hitChanceLabel_(hitChanceLabel) {}

    static EffectDescriptionContext solo(EffectDescriptionStyle style)
    {
        EffectDescriptionContext context(style);
        context.solo_ = true;
        return context;
    }

    bool operator==(EffectDescriptionStyle style) const { return style_ == style; }
    std::string_view allies(std::string_view group) const { return solo_ ? "自身" : group; }
    std::string duration(int frames) const { return formatDuration_(frames); }
    std::string hitChance(int percent) const { return std::format("{}%{}", percent, hitChanceLabel_); }
    EffectDescriptionContext withStyle(EffectDescriptionStyle style) const
    {
        auto context = *this;
        context.style_ = style;
        return context;
    }

private:
    EffectDescriptionStyle style_;
    DurationFormatter formatDuration_;
    std::string_view hitChanceLabel_;
    bool solo_ = false;
};

// Immutable gameplay definition. Compiled rules feed the existing battle scheduler; descriptions read only this definition.
class GameplayEffectDefinition
{
public:
    virtual ~GameplayEffectDefinition() = default;
    virtual std::string_view typeName() const = 0;
    virtual std::vector<EffectRule> doubledRules() const = 0;
    virtual std::string_view parameterError() const { return {}; }
    virtual std::vector<EffectRule> buildRules() const = 0;
    virtual std::string describe(EffectDescriptionContext context) const = 0;
    virtual std::string describeWithGlossary(EffectDescriptionContext) const { return {}; }
};

struct GameplayEffectParameter
{
    std::string_view name;
    int minimum{ };
    int maximum{ };
    std::span<const std::string_view> choices{ };
    std::optional<int> defaultValue;
    std::size_t count = 1;
};

struct GameplayEffectRegistration
{
    std::string_view name;
    std::vector<GameplayEffectParameter> parameters;
    std::function<GameplayEffect(std::span<const int>)> create;
};

std::span<const GameplayEffectRegistration> gameplayEffectCatalog();

std::vector<EffectRule> doubledGameplayEffectRules(
    std::span<const GameplayEffect> effects, std::span<const EffectRule> originalRules);

bool parseGameplayEffects(const YAML::Node& node, std::vector<GameplayEffect>& effects, std::vector<EffectRule>& rules,
    std::uint64_t& nextRuleId, const std::string& context,
    const ChessDiagnosticSink& diagnostics = { });

}    // namespace KysChess

#endif // KYS_SRC_CHESS_GAMEPLAY_EFFECT_H
