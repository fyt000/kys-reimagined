#include "ChessComboResolver.h"

#include <algorithm>
#include <cassert>
#include <map>

namespace KysChess
{
namespace
{

// Only the named pair can exchange weapons. A learned membership or extra point cannot replace either role.
std::vector<ChessWeaponShare> weaponShares(
    std::span<const ChessComboResolverUnit> units, const ChessComboResolverDefinition& definition)
{
    std::vector<ChessWeaponShare> result;
    for (const auto& unit : units)
    {
        if (!std::ranges::contains(definition.memberRoleIds, unit.roleId)) continue;
        const ChessComboResolverUnit* partner = nullptr;
        for (const auto& other : units)
        {
            if (unit.roleId == other.roleId || !std::ranges::contains(definition.memberRoleIds, other.roleId)) continue;
            if (unit.weaponItemId != definition.requiredWeaponId && other.weaponItemId != definition.requiredWeaponId)
                continue;
            // Duplicate copies never pool a third weapon. Break ties independently of deployment order.
            if (!partner || other.star > partner->star || (other.star == partner->star && other.unitId < partner->unitId))
                partner = &other;
        }
        if (partner) result.push_back({unit.unitId, partner->roleId, partner->weaponItemId});
    }
    return result;
}

bool equipmentRuleApplies(
    const ChessComboResolverEquipmentRule& rule,
    const ChessComboResolverUnit& unit,
    const std::string& comboName,
    bool disguised)
{
    if (rule.equipmentItemId != unit.weaponItemId
        && rule.equipmentItemId != unit.armorItemId)
    {
        return false;
    }
    if (!rule.roleIds.empty() && !appliesExclusiveEquipmentBonus(rule.roleIds, unit.roleId, disguised))
    {
        return false;
    }
    return std::ranges::contains(rule.comboNames, comboName);
}

}

std::set<int> sharedComboBeneficiaries(std::span<const ResolvedChessCombo> groups,
    const ResolvedChessCombo& protectors)
{
    std::set<int> members;
    for (const auto& contribution : protectors.contributions)
        members.insert_range(contribution.unitIds);
    auto result = members;
    for (const auto& group : groups)
    {
        if (group.activeThresholdIndex < 0 || group.id == protectors.id) continue;
        const bool connected = std::ranges::any_of(group.contributions, [&](const auto& entry)
        {
            return std::ranges::any_of(entry.unitIds, [&](int id) { return members.contains(id); });
        });
        if (connected)
            for (const auto& entry : group.contributions) result.insert_range(entry.unitIds);
    }
    return result;
}

std::vector<ResolvedChessCombo> resolveChessCombos(
    std::span<const ChessComboResolverUnit> units,
    std::span<const ChessComboResolverEquipmentRule> equipmentRules,
    std::span<const ChessComboResolverDefinition> definitions,
    const ChessComboModifiers& modifiers)
{
    assert(modifiers.selectedComboBonus >= 0 && modifiers.selectedComboBonus <= 1);
    assert(modifiers.thresholdReduction >= 0);
    assert(modifiers.thresholdReduction == 0 || modifiers.thresholdReduction < modifiers.reducedThresholdMinimum);
    std::map<int, int> costByRole;
    for (const auto& unit : units)
    {
        assert(unit.roleId >= 0);
        assert(unit.star >= 1);
        if (unit.cost)
        {
            costByRole[unit.roleId] = *unit.cost;
        }
    }

    const auto resolve = [&](const ChessComboResolverDefinition& definition, const std::set<int>& disguised)
    {
        std::map<int, ResolvedChessComboContribution> contributionsByRole;
        for (const auto& unit : units)
        {
            const bool canBorrow = disguised.contains(unit.unitId);
            std::vector<int> equipmentItems;
            for (const auto& rule : equipmentRules)
            {
                if (!equipmentRuleApplies(rule, unit, definition.name, canBorrow))
                {
                    continue;
                }
                equipmentItems.push_back(rule.equipmentItemId);
            }
            const bool naturalMember = std::ranges::contains(definition.memberRoleIds, unit.roleId)
                || std::ranges::contains(unit.learnedComboIds, definition.id);
            if (!naturalMember && equipmentItems.empty())
            {
                continue;
            }
            auto& contribution = contributionsByRole[unit.roleId];
            contribution.roleId = unit.roleId;
            contribution.countedStar = std::max(contribution.countedStar, unit.star);
            contribution.naturalMember = contribution.naturalMember || naturalMember;
            contribution.equipmentItemIds.insert(
                contribution.equipmentItemIds.end(), equipmentItems.begin(), equipmentItems.end());
            if (unit.unitId >= 0)
            {
                contribution.unitIds.push_back(unit.unitId);
            }
        }

        ResolvedChessCombo resolved;
        resolved.id = definition.id;
        resolved.isAntiCombo = definition.isAntiCombo;
        for (const int count : definition.thresholdCounts)
        {
            resolved.requiredCounts.push_back(!definition.isAntiCombo && count >= modifiers.reducedThresholdMinimum
                ? count - modifiers.thresholdReduction : count);
        }
        for (auto& [roleId, contribution] : contributionsByRole)
        {
            resolved.memberRoleIds.insert(roleId);
            contribution.starBonusPoints = definition.starSynergyBonus
                ? contribution.countedStar - 1
                : 0;
            auto& equipmentItems = contribution.equipmentItemIds;
            std::ranges::sort(equipmentItems);
            equipmentItems.erase(std::unique(equipmentItems.begin(), equipmentItems.end()), equipmentItems.end());
            resolved.physicalMemberCount += contribution.physicalPoints;
            resolved.effectiveMemberCount += contribution.physicalPoints + contribution.starBonusPoints;
            resolved.contributions.push_back(std::move(contribution));
        }

        if (definition.thresholdCounts.empty())
        {
            return resolved;
        }
        if (definition.isAntiCombo)
        {
            int selectedRoleId = -1;
            int selectedCost = -1;
            for (const int roleId : resolved.memberRoleIds)
            {
                assert(costByRole.contains(roleId));
                const int cost = costByRole.at(roleId);
                if (cost > selectedCost)
                {
                    selectedRoleId = roleId;
                    selectedCost = cost;
                }
            }
            resolved.memberRoleIds.clear();
            resolved.contributions.erase(
                std::remove_if(
                    resolved.contributions.begin(),
                    resolved.contributions.end(),
                    [&](const auto& contribution) { return contribution.roleId != selectedRoleId; }),
                resolved.contributions.end());
            if (selectedRoleId >= 0)
            {
                resolved.memberRoleIds.insert(selectedRoleId);
                resolved.physicalMemberCount = 1;
                resolved.effectiveMemberCount = 1;
                resolved.activeThresholdIndex = 0;
                assert(resolved.contributions.size() == 1);
                auto& chosen = resolved.contributions.front();
                chosen.physicalPoints = 1;
                chosen.starBonusPoints = 0;
                if (chosen.unitIds.size() > 1)
                {
                    int winnerUnitId = -1;
                    int winnerStar = -1;
                    for (const auto& unit : units)
                    {
                        if (unit.roleId != selectedRoleId || unit.unitId < 0
                            || !std::ranges::contains(chosen.unitIds, unit.unitId))
                            continue;
                        if (winnerUnitId < 0 || unit.star > winnerStar
                            || (unit.star == winnerStar && unit.unitId < winnerUnitId))
                        {
                            winnerUnitId = unit.unitId;
                            winnerStar = unit.star;
                        }
                    }
                    if (winnerUnitId >= 0) chosen.unitIds = {winnerUnitId};
                }
            }
            else
            {
                resolved.physicalMemberCount = 0;
                resolved.effectiveMemberCount = 0;
            }
            return resolved;
        }

        if (definition.requiredWeaponId >= 0)
        {
            resolved.weaponShares = weaponShares(units, definition);
            if (resolved.weaponShares.empty())
            {
                resolved.nextThresholdIndex = 0;
                return resolved;
            }
        }
        if (definition.id == modifiers.selectedComboId)
        {
            resolved.effectiveMemberCount += modifiers.selectedComboBonus;
        }
        for (int index = 0; index < static_cast<int>(resolved.requiredCounts.size()); ++index)
        {
            if (resolved.effectiveMemberCount >= resolved.requiredCounts[index])
            {
                resolved.activeThresholdIndex = index;
                continue;
            }
            resolved.nextThresholdIndex = index;
            break;
        }
        return resolved;
    };

    // Resolve Disguise without borrowing so it cannot activate itself or depend on catalog order.
    std::vector<ResolvedChessCombo> result(definitions.size());
    std::set<int> disguised;
    for (std::size_t i = 0; i < definitions.size(); ++i)
    {
        const auto& thresholds = definitions[i].disguiseThresholdIndices;
        if (thresholds.empty()) continue;
        result[i] = resolve(definitions[i], {});
        if (std::ranges::contains(thresholds, result[i].activeThresholdIndex))
            for (const auto& contribution : result[i].contributions)
                disguised.insert_range(contribution.unitIds);
    }
    for (std::size_t i = 0; i < definitions.size(); ++i)
        if (definitions[i].disguiseThresholdIndices.empty())
            result[i] = resolve(definitions[i], disguised);
    return result;
}

}
