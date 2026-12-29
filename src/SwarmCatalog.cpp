#include "SwarmCatalog.h"

#include "ChessRoleDefinition.h"

#include <algorithm>
#include <format>
#include <set>
#include <stdexcept>

namespace KysChess::Swarm
{
Catalog::Catalog(const ChessGameContent& source) : chess(source)
{
    // An item name normally identifies exactly one inventory entry. Different
    // editions of the same treasure map need both its name and its item ID.
    const auto bindItem = [&](std::string_view name, int variant = -1) -> const ChessItemDefinition& {
        const ChessItemDefinition* match{};
        for (const auto& [key, item] : chess.items())
        {
            if (item.name != name || (variant >= 0 && variant != key)) continue;
            if (match) throw std::invalid_argument(std::format("物品「{}」有多個版本，須指定物品編號", name));
            match = &item;
        }
        if (!match) throw std::invalid_argument(std::format("找不到物品「{}」", name));
        items_.emplace(match->name, match);
        return *match;
    };
    for (const auto& gear : Equipment) bindItem(gear.item);
    for (const auto& relic : Relics) bindItem(relic.item);
    for (const auto& perk : Perks) bindItem(perk.icon);
    for (const auto& artifact : Artifacts) bindItem(artifact.icon, artifact.variant);

    // Repeated NPC records can share artwork. Keep their multiplicity out of
    // the late draw deck, without discarding fighters that share a portrait.
    std::set<int> fighters;
    for (const auto& [key, role] : chess.roles())
        if (fighters.insert(role.FighterID).second) cast.push_back({key, role.HeadID, role.FighterID});
    const auto appearance = [&](std::string_view name) {
        const ChessRoleDefinition* match{};
        for (const auto& [key, role] : chess.roles())
        {
            if (role.Name != name) continue;
            if (!match) match = &role;
            else if (match->HeadID != role.HeadID || match->FighterID != role.FighterID)
                throw std::invalid_argument(std::format("「{}」對應多種角色外觀", name));
        }
        if (!match) throw std::invalid_argument(std::format("找不到角色「{}」", name));
        return Appearance{match->ID, match->HeadID, match->FighterID};
    };
    for (int i = 0; i < id(Hero::Count); ++i) heroes[i] = appearance(Heroes[i].name);
    for (int i = 0; i < id(Stage::Count); ++i) bosses[i] = appearance(Stages[i].bossRole);
    for (int i = 0; i < id(Sect::Count); ++i)
    {
        auto& units = garrisons[i];
        const auto& sect = Sects[i];
        std::ranges::transform(sect.ranks, units.ranks.begin(), appearance);
        units.guard = appearance(sect.guard);
        units.elite = appearance(sect.elite.role);
        units.champion = appearance(sect.champion.role);
    }

    // Skills come from chess_magics directly. If two moves share a name
    // (胡家刀法), the starting hero's chess loadout identifies the variant.
    const auto moveNamed = [&](std::string_view name) -> const ChessMagicDefinition* {
        std::vector<const ChessMagicDefinition*> candidates;
        for (const auto& [key, move] : chess.magics())
            if (move.Name == name) candidates.push_back(&move);

        if (candidates.size() > 1)
        {
            const auto hero = std::ranges::find_if(Heroes, [name](const HeroInfo& h) {
                return Arts[id(h.start)].magic == name;
            });
            if (hero == Heroes.end()) throw std::invalid_argument(std::format("武功「{}」有多個版本", name));
            const auto& role = *chess.role(heroes[hero - Heroes.begin()].role);
            std::erase_if(candidates, [&](const auto* move) { return !std::ranges::contains(role.MagicID, move->ID); });
            if (candidates.size() != 1) throw std::invalid_argument(std::format("無法辨認{}的「{}」", hero->name, name));
        }
        if (candidates.empty() || candidates.front()->IconID < 0)
            throw std::invalid_argument(std::format("找不到武功「{}」或其圖示", name));
        return candidates.front();
    };
    for (int i = 0; i < id(Art::Count); ++i) moves_[i] = moveNamed(Arts[i].magic);
    for (int i = 0; i < id(InnerSkill::Count); ++i) innerSkills_[i] = moveNamed(InnerSkills[i].magic);
    for (int i = 0; i < id(Counter::Count); ++i) counters_[i] = moveNamed(Counters[i].magic);
    for (int i = 0; i < id(Trait::Count); ++i) traits_[i] = moveNamed(Traits[i].magic);
}

Art Catalog::artForMagic(int magicId) const
{
    const auto found = std::ranges::find(moves_, magicId, &ChessMagicDefinition::ID);
    return Art(found - moves_.begin());
}
} // namespace KysChess::Swarm
