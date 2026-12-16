#pragma once

#include "../ChessBattleEffectTypes.h"
#include "BattleDamageSystem.h"
#include "BattleRescueRepositionSystem.h"
#include "BattleRuntimeActions.h"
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

struct BattleRuntimeUnitFrameTickConfig
{
    int frame{ };
    int mpRegenIntervalFrames = 3;
    int physicalPowerRegenIntervalFrames = 3;
    int mpRecoveryBonusPct{ };
};

struct BattleRuntimeUnitFrameTickResult
{
    bool skillFinished{ };
};

struct BattleRuntimeUnitActionState
{
    std::optional<BattleActionPlanSeed> planSeed;
    std::optional<BattlePendingCastAction> pendingCast;
    bool ultimateCaster = false;
};

struct BattleRescueUnitRuntime
{
    int forcePullProtectRemaining = 0;
    int forcePullExecuteRemaining = 0;

    bool operator==(const BattleRescueUnitRuntime&) const = default;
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
    void reserve(std::size_t memberCount, std::size_t appliedCount)
    {
        memberComboIds_.reserve(memberCount);
        appliedComboIds_.reserve(appliedCount);
    }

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

struct BattleRuntimeUnitRecord
{
    BattleRuntimeUnit core;
    BattleComboRuntimeFacts comboFacts;
    BattleStatusRuntimeUnit status;
    BattleDamageRuntimeUnit damage;
    BattleMovementAgentState movement;
    BattleRescueUnitRuntime rescue;
    BattleRuntimeUnitActionState action;
    std::vector<BattleSourceShield> sourceShields;
    std::optional<BattleMeleeGuard> meleeGuard;

    int id() const { return core.id; }

    bool alive() const { return core.alive; }

    void setShield(int amount)
    {
        assert(amount >= 0);
        int consumed = std::max(0, core.shield - amount);
        // Capped source shields absorb damage first and can be replenished by their source after depletion.
        for (auto& shield : sourceShields)
        {
            const int absorbed = std::min(consumed, shield.amount);
            shield.amount -= absorbed;
            consumed -= absorbed;
            if (consumed == 0)
            {
                break;
            }
        }
        std::erase_if(sourceShields, [](const auto& shield)
            {
                return shield.amount == 0;
            });
        core.shield = amount;
    }

    int grantSourceShield(const EffectSourceBinding& binding, EffectRuleId ruleId, int amount, int limit)
    {
        assert(amount >= 0 && limit >= 0);
        auto found = std::ranges::find_if(sourceShields, [&](const auto& shield)
            {
                return shield.binding == binding && shield.ruleId == ruleId;
            });
        const int existing = found == sourceShields.end() ? 0 : found->amount;
        const int granted = std::min({ amount, std::max(0, limit - existing),
            std::numeric_limits<int>::max() - core.shield });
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
        core.shield += granted;
        return granted;
    }

    BattleRuntimeUnitFrameTickResult advanceFrameTick(const BattleRuntimeUnitFrameTickConfig& config);

    const BattleActionPlanSeed* actionPlan() const
    {
        return action.planSeed ? &*action.planSeed : nullptr;
    }

    void setActionPlan(BattleActionPlanSeed seed)
    {
        action.planSeed = std::move(seed);
    }

    auto pendingCast(this auto& self)
    {
        return self.action.pendingCast ? &*self.action.pendingCast : nullptr;
    }

    void setPendingCast(BattlePendingCastAction pending)
    {
        assert(pending.effectCast.provenance.valid());
        assert(pending.effectCast.provenance.sourceUnitId == id());
        assert(pending.skillPlan.id == -1);
        action.pendingCast = std::move(pending);
    }

    void clearPendingCast()
    {
        action.pendingCast.reset();
    }

    BattlePendingCastAction takePendingCast()
    {
        assert(action.pendingCast);
        auto pending = std::move(*action.pendingCast);
        action.pendingCast.reset();
        return pending;
    }

    void markUltimateCaster()
    {
        action.ultimateCaster = true;
    }

    void clearUltimateCaster()
    {
        action.ultimateCaster = false;
    }

    bool isUltimateCaster() const
    {
        return action.ultimateCaster;
    }

    void clearActionOwners()
    {
        clearPendingCast();
        clearUltimateCaster();
    }

    const BattleStatusEffectState& statusEffects() const { return status.effects; }

    bool frozen() const { return status.effects.has(BattleStatusKind::Stun); }

    int frozenFrames() const { return status.effects.remainingFrames(BattleStatusKind::Stun); }

    bool mpBlocked() const { return status.effects.has(BattleStatusKind::MpBlocked); }

    void clearFrozen()
    {
        status.effects.clear(BattleStatusKind::Stun);
    }

    void setMpBlockFrames(int frames)
    {
        status.effects.setFrames(BattleStatusKind::MpBlocked, frames);
    }

    void commitFrozenPhysicsFrames(int frozenFrames)
    {
        assert(frozenFrames >= 0);
        if (frozenFrames == 0)
        {
            clearFrozen();
            return;
        }
        auto* stun = status.effects.find(BattleStatusKind::Stun);
        assert(stun);
        stun->remainingFrames = frozenFrames;
    }

    BattleStatusUnitState statusDamageState() const
    {
        return makeBattleStatusUnitState(status, core);
    }

    void writeStatusDamageResult(const BattleStatusUnitState& unit)
    {
        writeBattleStatusRuntimeUnit(status, unit);
    }

    BattleDamageUnitState damageState(int mpRecoveryBonusPct) const
    {
        assert(mpRecoveryBonusPct >= 0);
        auto unit = makeBattleDamageUnitState(core, &damage);
        unit.mpBlocked = mpBlocked();
        unit.mpRecoveryBonusPct = mpRecoveryBonusPct;
        return unit;
    }

    void writeDamageResult(const BattleDamageUnitState& unit)
    {
        writeBattleDamageRuntimeUnit(damage, unit);
    }

    int forcePullProtectRemaining() const
    {
        return rescue.forcePullProtectRemaining;
    }

    int forcePullExecuteRemaining() const
    {
        return rescue.forcePullExecuteRemaining;
    }

    void clearForcePullProtect()
    {
        rescue.forcePullProtectRemaining = 0;
    }

    void applyRescueCounterDelta(const BattleRescueCounterDelta& delta)
    {
        assert(delta.unitId == id());
        rescue.forcePullProtectRemaining = std::max(
            0,
            rescue.forcePullProtectRemaining + delta.protectRemainingDelta);
        rescue.forcePullExecuteRemaining = std::max(
            0,
            rescue.forcePullExecuteRemaining + delta.executeRemainingDelta);
    }
};

}
