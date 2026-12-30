#pragma once

#include "ChessGameContentData.h"
#include "SwarmCatalog.h"

#include <map>
#include <string>
#include <utility>

namespace KysChess::Swarm
{
// Give each chess namespace a disjoint range. No test reads the live catalog.
constexpr int testMagicId(Art art) { return 500 + id(art); }

inline ChessGameContentData swarmTestData()
{
    ChessGameContentData data;
    std::map<std::string_view, int> roles, moves, items;
    const auto role = [&](std::string_view name) {
        const int key = 100 + int(roles.size());
        if (!roles.emplace(name, key).second) return;
        auto& actor = data.roles[key];
        actor.Name = name;
        actor.ID = key;
        actor.HeadID = key + 1000;
        actor.FighterID = key + 2000;
    };
    for (const auto& hero : Heroes) role(hero.name);
    for (const auto& stage : Stages) role(stage.bossRole);
    for (const auto& fight : HiddenFights)
        if (fight.feat != Feat::Count) role(fight.foe.role);
    for (const auto& sect : Sects)
    {
        for (auto name : sect.ranks) role(name);
        role(sect.guard);
        role(sect.elite.role);
        role(sect.champion.role);
    }

    const auto item = [&](std::string_view name, int variant = -1) -> ChessItemDefinition& {
        const auto [it, _] = items.emplace(name, variant < 0 ? 3000 + int(items.size()) : variant);
        auto& entry = data.items[it->second];
        entry.id = it->second;
        entry.iconId = 5000 + entry.id;
        entry.name = name;
        return entry;
    };
    for (const auto& gear : Equipment) item(gear.item);
    for (const auto& relic : Relics) item(relic.item);
    for (const auto& perk : Perks) item(perk.icon);
    for (const auto& artifact : Artifacts) item(artifact.icon, artifact.variant);

    const auto skill = [&](int key, std::string_view name) -> ChessMagicDefinition& {
        auto& move = data.magics[key];
        move.ID = key;
        move.Name = name;
        moves.emplace(name, key);
        move.IconID = 4000 + key;
        return move;
    };
    for (int i = 0; i < id(Art::Count); ++i)
    {
        const auto name = Arts[i].magic;
        const auto key = testMagicId(Art(i));
        skill(key, name).MagicType = Art(i) == Art::Swords ? 2 : 1;
    }
    for (int i = 0; i < id(InnerSkill::Count); ++i) skill(700 + i, InnerSkills[i].magic);
    for (int i = 0; i < id(Counter::Count); ++i)
        if (!moves.contains(Counters[i].magic)) skill(600 + i, Counters[i].magic);
    for (int i = 0; i < id(Trait::Count); ++i)
        if (!moves.contains(Traits[i].magic)) skill(800 + i, Traits[i].magic);
    for (const auto& hero : Heroes)
        data.roles.at(roles.at(hero.name)).MagicID[0] = testMagicId(hero.start);
    return data;
}

inline const Catalog& testCatalog()
{
    static const Catalog content{ChessGameContent(swarmTestData())};
    return content;
}
} // namespace KysChess::Swarm
