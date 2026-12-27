#pragma once

#include "../ChessBattleEffectTypes.h"
#include "../ChessSynergyRules.h"
#include "BattleDamageSystem.h"
#include "BattleEffectSystem.h"
#include "BattleStatusSystem.h"
#include "BattleTypes.h"
#include "BattleUnitStore.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

struct BattleSynergyState
{
    int protectorTier{};
    int feudTier{};
    int feudComboId = -1;
    int lastFeudAttackerId = -1;
    int frostTier{};
    int frostComboId = -1;
    int chill{};
    int chillReadyFrame{};
    bool chillImmune{};
    bool melted{};
    int yinTier{};
    int yinComboId = -1;
    int combinedUntil{};
    int soulShiftReadyFrame{};
    bool escape{};
    int fortuneUntil{};
    int ensembleTier{};
    int ensembleComboId = -1;
    int windTier{};
    int windComboId = -1;

    bool combined(int frame) const { return frame < combinedUntil; }
    bool upperVolumeActive(int frame) const { return yinTier && (SynergyRules::nineYin(yinTier).upperVolume(frame) || combined(frame)); }
    bool lowerVolumeActive(int frame) const { return yinTier && (!SynergyRules::nineYin(yinTier).upperVolume(frame) || combined(frame)); }
};

struct SlideRetreat
{
    bool closeRange{};
    double reach{};
};

class BattleComboRuntimeFacts
{
    std::vector<int> memberComboIds_;
    std::vector<int> appliedComboIds_;

    static void insertId(std::vector<int>& ids, int comboId)
    {
        const auto position = std::ranges::lower_bound(ids, comboId);
        if (position == ids.end() || *position != comboId)
        {
            ids.insert(position, comboId);
        }
    }

public:
    void addMember(int comboId) { insertId(memberComboIds_, comboId); }

    void addApplied(int comboId) { insertId(appliedComboIds_, comboId); }

    void clearMembership() { memberComboIds_.clear(); }

    std::span<const int> memberComboIds() const { return memberComboIds_; }

    std::span<const int> appliedComboIds() const { return appliedComboIds_; }

    bool isMember(int comboId) const
    {
        return std::ranges::binary_search(memberComboIds_, comboId);
    }

    bool hasApplied(int comboId) const
    {
        return std::ranges::binary_search(appliedComboIds_, comboId);
    }
};

struct BattleSourceShield
{
    EffectSourceBinding binding;
    EffectRuleId ruleId;
    int amount{ };
};

struct BattleMeleeGuard
{
    int opponentId{};
    int expiresFrameExclusive{};
};

struct BattleGuardCharges
{
    ConfigureGuardChargesAction config{};
    int charges{};
    int lastRecoveryFrame{};

    void advanceTo(int frame);
};

struct BattlePoisonConversion
{
    ConfigurePoisonConversionAction config{};
    EffectSourceBinding binding;
    // The healing budget is shared across all victims of this wearer's poison.
    std::vector<std::pair<int, int>> healingHistory;
};

struct BattlePendingCastAction
{
    int targetUnitId = -1;
    int castFrame{};
    bool usesTransmittedPower{};
    BattleCastSkillState skillPlan;
    BattleCastStart effectCast{};
    EffectCommands plannedAttackEffectCommands;
};

struct BattleBlinkReturn
{
    Point grid;
    Pointf position;
    Pointf facing;
    int frame{};
};

struct BattleRuntimeUnitRecord final : BattleRuntimeUnit
{
    BattleComboRuntimeFacts comboFacts;
    BattleStatusEffectState status;
    BattleDefenses damage;
    BattleMovementAgentState movement;
    BattleSynergyState synergy;
    std::optional<SlideRetreat> slideRetreat;
    std::optional<BattlePendingCastAction> pendingCast;
    bool blinkTargetsWeakest{};
    bool usedReturnBlink{};
    std::optional<BattleBlinkReturn> blinkReturn;
    std::vector<BattleSourceShield> sourceShields;
    std::optional<BattleMeleeGuard> meleeGuard;
    std::optional<BattleGuardCharges> guardCharges;
    std::optional<BattlePoisonConversion> poisonConversion;

    void resetMovement();

    int* coreAttribute(BattleAttribute attribute)
    {
        switch (attribute)
        {
        case BattleAttribute::MaxHp: return &vitals.maxHp;
        case BattleAttribute::Attack: return &stats.attack;
        case BattleAttribute::Defence: return &stats.defence;
        case BattleAttribute::Speed: return &stats.speed;
        default: return nullptr;
        }
    }

    void setShield(int amount)
    {
        assert(amount >= 0);
        int consumed = std::max(0, shield - amount);
        // Capped source shields absorb damage first and can be replenished by their source after depletion.
        for (auto& layer : sourceShields)
        {
            const int absorbed = std::min(consumed, layer.amount);
            layer.amount -= absorbed;
            consumed -= absorbed;
            if (consumed == 0) break;
        }
        std::erase_if(sourceShields, [](const auto& layer) { return layer.amount == 0; });
        shield = amount;
    }

    int grantSourceShield(const EffectSourceBinding& binding, EffectRuleId ruleId, int amount, int limit)
    {
        assert(amount >= 0 && limit >= 0);
        auto found = std::ranges::find_if(sourceShields, [&](const auto& layer)
            {
                return layer.binding == binding && layer.ruleId == ruleId;
            });
        const int existing = found == sourceShields.end() ? 0 : found->amount;
        const int granted = std::min({ amount, std::max(0, limit - existing),
            std::numeric_limits<int>::max() - shield });
        if (granted == 0)
        {
            return 0;
        }
        if (found == sourceShields.end())
        {
            sourceShields.push_back({ binding, ruleId, granted });
        }
        else
        {
            found->amount += granted;
        }
        shield += granted;
        return granted;
    }

    void setPendingCast(BattlePendingCastAction pending)
    {
        assert(animation.acting());
        assert(pending.effectCast.provenance.valid());
        assert(pending.effectCast.provenance.sourceUnitId == id);
        assert(pending.skillPlan.id == pending.effectCast.provenance.magicId);
        pendingCast = std::move(pending);
    }

    BattlePendingCastAction takePendingCast()
    {
        assert(pendingCast);
        auto cast = std::move(*pendingCast);
        pendingCast.reset();
        return cast;
    }

    bool controlled() const
    {
        return std::ranges::any_of(status.statuses, isControlBattleStatus, &BattleStatusContribution::kind);
    }

    bool mpBlocked() const { return status.has(BattleStatusKind::MpBlocked); }
};

}
