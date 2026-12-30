#include "SwarmTechniques.h"
#include "battle/BattleContactSession.h"

#include "YamlFile.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace KysChess::Swarm
{
namespace
{
Art technique(std::string_view magic)
{
    auto found = std::ranges::find(Arts, magic, &ArtInfo::magic);
    if (found == Arts.end()) throw std::invalid_argument(std::format("未知武功「{}」", magic));
    return Art(found - Arts.begin());
}

void importEffect(TechniqueLink& link, const Catalog& content, std::string_view type)
{
    const auto magic = content.move(link.art).ID;
    const auto& catalog = content.chess.magicEffects();
    const auto source = std::ranges::find(catalog, magic, &ChessMagicEffectDefinition::magicId);
    if (source != catalog.end())
    {
        std::size_t index{};
        for (const auto& effect : source->effects)
        {
            const auto size = effect->buildRules().size();
            if (effect->typeName() == type)
            {
                if (!link.rules.empty()) throw std::invalid_argument(std::format("武功 {} 有重複的「{}」效果", magic, type));
                // Keep the compiled rule IDs and any references to their producer.
                link.rules.assign_range(std::span(source->rules).subspan(index, size));
                link.description = effect->describe(EffectDescriptionContext::solo(EffectDescriptionStyle::Compact));
            }
            index += size;
        }
    }
    if (link.rules.empty()) throw std::invalid_argument(std::format("武功 {} 缺少「{}」效果", magic, type));
}

void validateKeys(const YAML::Node& node, std::initializer_list<std::string_view> allowed)
{
    if (!node.IsMap()) throw std::invalid_argument("戰訣設定必須是映射表");
    std::set<std::string> seen;
    for (const auto& field : node)
    {
        const auto key = field.first.as<std::string>();
        if (!std::ranges::contains(allowed, key) || !seen.insert(key).second)
            throw std::invalid_argument(std::format("未知或重複欄位「{}」", key));
    }
}

void validateRules(const std::string& name, const std::vector<EffectRule>& rules)
{
    if (rules.empty() || !std::ranges::all_of(rules, Battle::BattleContactSession::supports))
        throw std::invalid_argument(std::format("「{}」缺少效果或含有接觸戰無法執行的效果", name));
}

void requireHitTriggers(const std::vector<EffectRule>& rules, std::string_view name)
{
    if (std::ranges::any_of(rules, [](const auto& rule) { return rule.event == EffectEvent::AttackCommitted; }))
        throw std::invalid_argument(std::format("「{}」僅可使用命中或傷害效果", name));
}

void compileEffects(const YAML::Node& node, std::vector<EffectRule>& rules, std::uint64_t& nextRule,
    const std::string& name, std::string* description = nullptr)
{
    std::vector<GameplayEffect> effects;
    parseGameplayEffects(node, effects, rules, nextRule, name,
        [](const ChessDiagnostic& diagnostic) { throw std::invalid_argument(diagnostic.message); });
    validateRules(name, rules);
    if (description)
        for (const auto& effect : effects)
        {
            if (!description->empty()) *description += " · ";
            *description += effect->describe(EffectDescriptionContext::solo(EffectDescriptionStyle::Compact));
        }
}

EquipmentLink parseEquipment(const YAML::Node& entry, std::uint64_t& nextRule)
{
    validateKeys(entry, {"裝備", "珍寶", "套裝", "件數", "觸發", "效果"});
    const auto equipment = entry["裝備"], relic = entry["珍寶"], suit = entry["套裝"];
    if (int(bool(equipment)) + bool(relic) + bool(suit) != 1 || bool(suit) != bool(entry["件數"]))
        throw std::invalid_argument("行裝效果必須指定一件裝備、珍寶或套裝與件數");
    EquipmentLink link;
    if (equipment)
    {
        const auto gear = std::ranges::find(Equipment, equipment.as<std::string>(), &GearInfo::item);
        if (gear == Equipment.end()) throw std::invalid_argument("未知裝備");
        link.gear = Gear(gear - Equipment.begin());
        if (!entry["效果"].IsSequence()) throw std::invalid_argument("缺少裝備效果");
        for (int rank = 1; rank <= GearMax; ++rank)
        {
            // The inventory and the combat rule share one source for grade scaling.
            auto node = YAML::Clone(entry["效果"]);
            for (auto effect : node)
                for (auto field : effect)
                    if (field.second.IsScalar() && field.second.Scalar() == "品階數值")
                        field.second = gear->value(rank);
            compileEffects(node, link.rules[rank-1], nextRule, "裝備");
        }
    }
    else
    {
        if (relic)
        {
            const auto item = std::ranges::find(Relics, relic.as<std::string>(), &RelicInfo::item);
            if (item == Relics.end()) throw std::invalid_argument("未知珍寶");
            link.relic = Relic(item - Relics.begin());
        }
        else
        {
            const auto found = std::ranges::find(Suits, suit.as<std::string>(), &SuitInfo::name);
            if (found == Suits.end()) throw std::invalid_argument("未知套裝");
            link.suit = Suit(found - Suits.begin());
            link.pieces = entry["件數"].as<int>();
            if (link.pieces < 1 || link.pieces > id(Slot::Count)) throw std::invalid_argument("套裝件數超出範圍");
        }
        compileEffects(entry["效果"], link.rules.front(), nextRule, "行裝");
    }
    if (const auto trigger = entry["觸發"])
    {
        if (trigger.as<std::string>() != "毒霧" || (link.relic != Relic::Gourd && link.suit != Suit::Venom))
            throw std::invalid_argument("此行裝無法觸發指定效果");
        requireHitTriggers(link.rules.front(), "毒霧");
        link.emitterOnly = true;
    }
    return link;
}
}

bool TechniqueLink::unlocked(const Build& build) const
{
    const int needed = build.hero() == Hero::Scholar ? std::max(1, rank - 1) : rank;
    return build.rank(art) >= needed && (partner == Art::Count || build.rank(partner)) &&
        (inner == InnerSkill::Count || build.rank(inner)) && (form == Form::None || build.form(art) == form) &&
        (!mastery || build.evolved(art));
}

int EquipmentLink::rank(const Build& build) const
{
    if (relic != Relic::Count) return build.has(relic);
    if (suit != Suit::Count) return build.pieces(suit) >= pieces;
    const auto piece = build.worn(slotOf(gear));
    return piece.gear == gear ? piece.rank : 0;
}

EffectSourceBinding EquipmentLink::source(const Catalog& catalog, int owner, int team) const
{
    if (suit != Suit::Count) return {EffectSourceKind::EquipmentSynergy, id(suit), owner, team};
    const auto name = gear != Gear::Count ? Equipment[id(gear)].item : Relics[id(relic)].item;
    return {EffectSourceKind::Equipment, catalog.item(name).id, owner, team};
}

Techniques parseTechniques(const YAML::Node& root, const Catalog& catalog)
{
    validateKeys(root, {"戰訣", "行裝", "毒陣", "血陣"});
    if (!root["戰訣"].IsSequence() || !root["戰訣"].size())
        throw std::invalid_argument("缺少戰訣列表");
    Techniques links;
    std::set<std::string> names;
    std::set<std::pair<Art, EffectRuleId>> imports;
    // The upper half of the ID space is separate from imported magic IDs.
    std::uint64_t nextRule = std::uint64_t{1} << 63;
    for (const auto& entry : root["戰訣"])
    {
        validateKeys(entry, {"名稱", "武功", "重數", "同修", "心法", "分支", "絕學", "沿用", "效果"});
        auto& link = links.skills.emplace_back();
        link.name = entry["名稱"].as<std::string>();
        if (link.name.empty() || !names.insert(link.name).second) throw std::invalid_argument("戰訣名稱缺漏或重複");
        const auto fail = [&](std::string_view message) {
            throw std::invalid_argument(std::format("「{}」{}", link.name, message));
        };
        link.art = technique(entry["武功"].as<std::string>());
        if (entry["重數"]) link.rank = entry["重數"].as<int>();
        if (link.rank < 1 || link.rank > ArtMax) fail("重數超出範圍");
        if (entry["同修"]) link.partner = technique(entry["同修"].as<std::string>());
        if (link.art == link.partner) fail("不可與自身同修");
        if (entry["心法"])
        {
            const auto inner = std::ranges::find(InnerSkills, entry["心法"].as<std::string>(), &InnerInfo::magic);
            if (inner == InnerSkills.end()) fail("未知心法");
            link.inner = InnerSkill(inner - InnerSkills.begin());
        }
        if (entry["分支"])
        {
            const auto& forms = Forms[id(link.art)];
            const auto form = std::ranges::find(forms, entry["分支"].as<std::string>(), &FormInfo::name);
            if (form == forms.end()) fail("未知分支");
            link.form = Form(1 + (form - forms.begin()));
        }
        if (entry["絕學"]) link.mastery = entry["絕學"].as<bool>();
        if (bool(entry["沿用"]) == bool(entry["效果"])) fail("必須指定沿用或效果其中一項");
        if (entry["沿用"])
        {
            importEffect(link, catalog, entry["沿用"].as<std::string>());
            validateRules(link.name, link.rules);
            for (const auto& rule : link.rules)
                if (!imports.emplace(link.art, rule.id).second) fail("重複沿用同一武功效果");
        }
        else compileEffects(entry["效果"], link.rules, nextRule, link.name, &link.description);
    }
    if (const auto items = root["行裝"])
    {
        if (!items.IsSequence()) throw std::invalid_argument("行裝效果必須是列表");
        std::set<EffectSourceBinding> sources;
        for (const auto& entry : items)
        {
            const auto& link = links.equipment.emplace_back(parseEquipment(entry, nextRule));
            if (!sources.insert(link.source(catalog, 0, 0)).second) throw std::invalid_argument("重複的行裝來源");
        }
    }
    const auto trap = [&](const char* name, std::vector<EffectRule>& rules) {
        if (const auto effects = root[name])
        {
            compileEffects(effects, rules, nextRule, name);
            requireHitTriggers(rules, name);
        }
    };
    trap("毒陣", links.venomTrap);
    trap("血陣", links.bladeTrap);
    return links;
}

Techniques loadTechniques(const std::filesystem::path& path, const Catalog& catalog)
{
    try
    {
        return parseTechniques(loadYamlFile(path), catalog);
    }
    catch (const YAML::Exception& error)
    {
        throw std::runtime_error(pathToUtf8(path) + "：" + error.what());
    }
}
} // namespace KysChess::Swarm
