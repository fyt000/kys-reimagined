#pragma once

#include "ChessGameplayEffect.h"
#include "ChessMagicDefinition.h"
#include "SwarmBuild.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace KysChess::Swarm
{
// Requirements are permanent within a run. Unlocking a link adds its rules to
// the existing battle without resetting other rules, stacks or cooldowns.
struct TechniqueLink
{
    std::string name;
    Art art{};
    int rank = 1;
    Art partner = Art::Count;
    Manual manual = Manual::Count;
    Form form = Form::None;
    bool mastery{};
    std::vector<EffectRule> rules;
    std::string description;

    bool unlocked(const Build& build) const;
};

struct EquipmentLink
{
    Gear gear = Gear::Count;
    Relic relic = Relic::Count;
    Suit suit = Suit::Count;
    int pieces{};
    bool emitterOnly{};
    std::array<std::vector<EffectRule>, GearMax> rules;

    int rank(const Build& build) const;
    EffectSourceBinding source(int owner, int team) const;
};

struct Techniques
{
    std::vector<TechniqueLink> skills;
    std::vector<EquipmentLink> equipment;
    Table<Art, int> disciplines{};
    std::vector<EffectRule> venomTrap;
    std::vector<EffectRule> bladeTrap;
};

Techniques parseTechniques(const YAML::Node& root, std::span<const ChessMagicEffectDefinition> catalog);
Techniques loadTechniques(const std::filesystem::path& path, std::span<const ChessMagicEffectDefinition> catalog,
    const std::map<int, ChessMagicDefinition>& magics);
} // namespace KysChess::Swarm
