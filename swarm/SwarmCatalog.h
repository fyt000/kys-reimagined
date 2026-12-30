#pragma once

#include "ChessGameContent.h"
#include "ChessItemDefinition.h"
#include "ChessMagicDefinition.h"
#include "SwarmEncounters.h"

#include <map>
#include <string_view>

namespace KysChess::Swarm
{
struct Garrison
{
    std::array<Appearance, 3> ranks;
    Appearance guard, elite, champion;
};

// Bind names once, before queuing textures. Each numeric ID belongs to its
// original chess namespace. Only the SWARM enum indices are saved in profiles.
class Catalog
{
public:
    explicit Catalog(const ChessGameContent& source);
    const ChessGameContent chess;
    Table<Hero, Appearance> heroes;
    Table<Stage, Appearance> bosses;
    Table<Stage, Appearance> hiddenBosses{};
    std::array<Appearance, StarCount-1> stars{};
    Table<Sect, Garrison> garrisons;
    std::vector<Appearance> cast;

    const ChessItemDefinition& item(std::string_view name) const { return *items_.at(name); }
    const ChessMagicDefinition& move(Art art) const { return *moves_[id(art)]; }
    const ChessMagicDefinition& inner(InnerSkill inner) const { return *innerSkills_[id(inner)]; }
    const ChessMagicDefinition& counter(Counter counter) const { return *counters_[id(counter)]; }
    const ChessMagicDefinition& traitSkill(Trait trait) const { return *traits_[id(trait)]; }
    Art artForMagic(int magicId) const;

private:
    std::map<std::string_view, const ChessItemDefinition*> items_;
    Table<Art, const ChessMagicDefinition*> moves_;
    Table<InnerSkill, const ChessMagicDefinition*> innerSkills_;
    Table<Counter, const ChessMagicDefinition*> counters_;
    Table<Trait, const ChessMagicDefinition*> traits_;
};
} // namespace KysChess::Swarm
