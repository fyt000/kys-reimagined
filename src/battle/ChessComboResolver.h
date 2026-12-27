#ifndef KYS_SRC_BATTLE_CHESS_COMBO_RESOLVER_H
#define KYS_SRC_BATTLE_CHESS_COMBO_RESOLVER_H

#include "../ChessBattleEffectTypes.h"
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <vector>

namespace KysChess
{

struct ChessComboModifiers
{
    int selectedComboId = -1;
    int selectedComboBonus{};
    int reducedThresholdMinimum{};
    int thresholdReduction{};

    auto operator<=>(const ChessComboModifiers&) const = default;
};

struct ChessComboResolverUnit
{
    int roleId = -1;
    int star = 1;
    std::optional<int> cost;
    int weaponItemId = -1;
    int armorItemId = -1;
    int unitId = -1;
    std::array<int, 3> learnedComboIds{-1, -1, -1};
};

struct ResolvedChessComboContribution
{
    int roleId = -1;
    std::vector<int> unitIds;
    int countedStar = 1;
    int physicalPoints = 1;
    int starBonusPoints{};
    bool naturalMember{};
    std::vector<int> equipmentItemIds;

    auto operator<=>(const ResolvedChessComboContribution&) const = default;
};

struct ChessComboResolverEquipmentRule
{
    int equipmentItemId = -1;
    std::vector<int> roleIds;
    std::vector<std::string> comboNames;
};

struct ChessComboResolverDefinition
{
    int id = -1;
    std::string name;
    std::vector<int> memberRoleIds;
    std::vector<int> thresholdCounts;
    bool isAntiCombo = false;
    bool starSynergyBonus = false;
    std::vector<int> disguiseThresholdIndices;
    int requiredWeaponId = -1;
};

struct ChessWeaponShare
{
    int unitId = -1;
    std::vector<int> partnerRoleIds;
    std::vector<int> additionalWeapons;

    bool appliesExclusive(std::span<const int> owners, int itemId, int roleId, int weapon, int armor, bool disguised) const
    {
        const bool isWeapon = itemId == weapon || std::ranges::contains(additionalWeapons, itemId);
        if (!isWeapon && itemId != armor) return false;
        if (disguised || std::ranges::contains(owners, roleId)) return true;
        return isWeapon && std::ranges::any_of(partnerRoleIds,
            [&](int partner) { return std::ranges::contains(owners, partner); });
    }
};

struct ResolvedChessCombo
{
    int id = -1;
    std::set<int> memberRoleIds;
    int physicalMemberCount{};
    int effectiveMemberCount{};
    int activeThresholdIndex = -1;
    int nextThresholdIndex = -1;
    bool isAntiCombo = false;
    std::vector<ResolvedChessComboContribution> contributions;
    std::vector<int> requiredCounts;
    std::vector<ChessWeaponShare> weaponShares;
};

// Equipment can qualify just one of several copies of the same role.
inline bool comboHasContributor(const auto& combo, int unitId)
{
    return std::ranges::any_of(combo.contributions, [unitId](const auto& contribution)
    {
        return std::ranges::contains(contribution.unitIds, unitId);
    });
}

inline const ConfigureSynergyAction* synergyAction(std::span<const EffectRule> rules, SynergyMechanic mechanic)
{
    for (const auto& rule : rules)
        for (const auto& action : rule.actions)
            if (const auto* synergy = std::get_if<ConfigureSynergyAction>(&action);
                synergy && synergy->mechanic == mechanic)
                return synergy;
    return nullptr;
}

inline int synergyTier(std::span<const EffectRule> rules, SynergyMechanic mechanic)
{
    const auto* action = synergyAction(rules, mechanic);
    return action ? action->tier : 0;
}

inline std::vector<ChessComboResolverDefinition> chessComboResolverDefinitions(const auto& combos)
{
    std::vector<ChessComboResolverDefinition> result;
    result.reserve(combos.size());
    for (const auto& combo : combos)
    {
        auto& definition = result.emplace_back();
        definition.id = combo.id;
        definition.name = combo.name;
        definition.memberRoleIds = combo.memberRoleIds;
        definition.isAntiCombo = combo.isAntiCombo;
        definition.starSynergyBonus = combo.starSynergyBonus;
        for (const auto& threshold : combo.thresholds)
        {
            if (synergyTier(threshold.rules, SynergyMechanic::Disguise))
                definition.disguiseThresholdIndices.push_back(static_cast<int>(definition.thresholdCounts.size()));
            if (const auto* sharing = synergyAction(threshold.rules, SynergyMechanic::ShareWeapons))
                definition.requiredWeaponId = sharing->requiredWeaponId;
            definition.thresholdCounts.push_back(threshold.count);
        }
    }
    return result;
}

inline bool appliesExclusiveEquipmentBonus(std::span<const int> owners, int roleId, bool disguised)
{
    return disguised || std::ranges::contains(owners, roleId);
}

// Only original contributors can extend protection, never their beneficiaries.
std::set<int> sharedComboBeneficiaries(std::span<const ResolvedChessCombo> groups,
    const ResolvedChessCombo& protectors);

std::vector<ResolvedChessCombo> resolveChessCombos(
    std::span<const ChessComboResolverUnit> units,
    std::span<const ChessComboResolverEquipmentRule> equipmentRules,
    std::span<const ChessComboResolverDefinition> definitions,
    const ChessComboModifiers& modifiers = {});

}

#endif // KYS_SRC_BATTLE_CHESS_COMBO_RESOLVER_H
