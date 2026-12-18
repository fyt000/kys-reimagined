#ifndef KYS_TESTS_CHESS_BATTLE_EFFECT_TEST_HELPERS_H
#define KYS_TESTS_CHESS_BATTLE_EFFECT_TEST_HELPERS_H

#include "ChessGameplayEffect.h"

#include <catch2/catch_test_macros.hpp>
#include <yaml-cpp/yaml.h>

namespace KysChess::Battle::Test
{

inline std::vector<EffectRule> namedRules(std::string_view yaml, std::uint64_t nextId = 0)
{
    std::vector<GameplayEffect> effects;
    std::vector<EffectRule> rules;
    ChessDiagnosticCollector diagnostics;
    REQUIRE(parseGameplayEffects(YAML::Load(std::string(yaml)), effects, rules, nextId, "戰鬥效果測試", diagnostics.sink()));
    REQUIRE_FALSE(diagnostics.hasErrors());
    return rules;
}

inline ChessMagicEffectDefinition parsedMagicDefinition(int magicId, std::string_view configured)
{
    ChessMagicEffectDefinition definition;
    definition.magicId = magicId;
    definition.name = "測試效果";
    definition.rules = namedRules(configured);
    return definition;
}

}  // namespace KysChess::Battle::Test

#endif // KYS_TESTS_CHESS_BATTLE_EFFECT_TEST_HELPERS_H
