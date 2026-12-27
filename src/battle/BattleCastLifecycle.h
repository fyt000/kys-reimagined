#ifndef KYS_SRC_BATTLE_BATTLE_CAST_LIFECYCLE_H
#define KYS_SRC_BATTLE_BATTLE_CAST_LIFECYCLE_H

#include "../ChessBattleEffectTypes.h"

#include <compare>
#include <cstdint>
#include <deque>
#include <map>
#include <memory_resource>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

using ::KysChess::CastPropagationPolicy;

template <typename Tag>
class StrongId
{
public:
    constexpr StrongId() = default;

    constexpr explicit StrongId(std::uint64_t value) : value_(value)
    {
    }

    constexpr bool valid() const { return value_ != 0; }

    constexpr explicit operator bool() const { return valid(); }

    constexpr std::uint64_t value() const { return value_; }

    auto operator<=>(const StrongId&) const = default;

private:
    std::uint64_t value_{ };
};

using BattleCastId = StrongId<struct BattleCastIdTag>;
using BattleAttackId = StrongId<struct BattleAttackIdTag>;
using BattleCastWorkId = StrongId<struct BattleCastWorkIdTag>;

using SharedHitGroupId = int;

enum class CastOriginKind
{
    Normal,
    Ultimate,
    FreeRepeat,
    CopiedAttack,
    BorrowedEffect,
    Echo,
    Reflection,
    AssistedAttack,
    DodgeCounter,
};

enum class BattleAttackOriginKind
{
    Initial,
    CastDerived,
    Bounce,
    FollowUp,
    Echo,
    Scripted,
    Reflection,
};

struct BattleCastProvenance
{
    BattleCastId rootCastId;
    BattleCastId castId;
    std::optional<BattleCastId> parentCastId;
    int sourceUnitId = -1;
    int magicId = -1;
    bool ultimate = false;
    CastOriginKind origin = CastOriginKind::Normal;
    // Cast-level default policy; individual attacks may override this in their provenance below.
    CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules;

    bool natural() const { return origin == CastOriginKind::Normal || origin == CastOriginKind::Ultimate; }
    bool valid() const { return rootCastId.valid() && castId.valid(); }
    bool operator==(const BattleCastProvenance&) const = default;
};

constexpr CastPropagationPolicy derivedAttackPropagation(CastPropagationPolicy policy)
{
    if (policy == CastPropagationPolicy::SourceRules) return CastPropagationPolicy::SourceHitRulesOnly;
    return policy;
}

struct BattleAttackProvenance
{
    BattleCastProvenance cast;
    // Effective policy for this attack; need not match the cast's default policy.
    CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules;
    BattleAttackOriginKind origin = BattleAttackOriginKind::CastDerived;
    // Assigned by the attack system when a queued reservation becomes live.
    BattleAttackId attackId;
    std::optional<BattleAttackId> parentAttackId;
    int attackOrdinal{ };
    bool rootAttack = false;
    // Native chain hops still count as main hits even though they have a parent attack.
    bool mainHit = true;
    SharedHitGroupId sharedHitGroupId{ };
    // Resolved on hit; melee splash splits potency first, then caps the proc multiplier at 1x.
    std::int64_t hitPotencyBasisPoints = 10'000;

    double hitProcChancePct(std::optional<int> baseChancePct) const;

    bool valid() const { return cast.valid() && attackId.valid(); }
};

BattleAttackId battleAttackIdFromRuntimeId(int runtimeAttackId);

enum class CastWorkKind
{
    CommitBarrier,
    QueuedAttack,
    LiveAttack,
    ChildCast,
    DelayedEffectCommand,
};

enum class AttackFinishReason
{
    SpentOnHit,
    Expired,
    TargetLost,
    ProjectileCleared,
    ChainEnded,
    NoBounceTarget,
    ExplicitlyCancelled,
    BattleEnded,
    ReflectedAtHit,
};

struct CastWorkToken
{
    BattleCastWorkId id;
    BattleCastId castId;

    bool valid() const { return id.valid() && castId.valid(); }
};

struct CastAttackAggregate
{
    BattleAttackId attackId;
    int attackOrdinal{ };
    std::set<int> hitUnitIds;
    int highestActualHpDamage{ };
    std::int64_t totalActualHpDamage{ };
    std::optional<AttackFinishReason> finishReason;
};

struct CastAggregate
{
    std::set<int> distinctHitUnitIds;
    int highestActualHpDamage{ };
    std::int64_t totalActualHpDamage{ };
    std::map<int, CastAttackAggregate> attacksByOrdinal;
};

enum class BattleCastTerminalReason
{
    Settled,
    PlannedCastCancelled,
    BattleEnded,
};

struct BattleCastRuntime
{
    BattleCastProvenance provenance;
    int outstandingWork{ };
    CastAggregate aggregate;
    int nextAttackOrdinal{};
    bool rootAttackReserved{};
    bool grantedMeleeGuard{};
    bool contactsSuppressed{};
    std::optional<CastWorkToken> parentChildWork;
    bool continuationWindowOpen{};
    std::optional<int> continuationFrame;
    std::optional<int> settledFrame;
    std::optional<int> cancelledFrame;
    std::optional<BattleCastTerminalReason> terminalReason;
};

struct BattleCastRequest
{
    int sourceUnitId = -1;
    int magicId = -1;
    bool ultimate = false;
    CastOriginKind origin = CastOriginKind::Normal;
    CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules;
    std::optional<BattleCastId> parentCastId;
};

struct BattleCastStart
{
    BattleCastProvenance provenance;
    CastWorkToken commitBarrier;
};

struct BattleAttackReservationRequest
{
    std::optional<BattleAttackId> parentAttackId;
    std::optional<BattleAttackOriginKind> origin;
    bool rootAttack = false;
    bool mainHit = true;
    SharedHitGroupId sharedHitGroupId{ };
    std::optional<CastPropagationPolicy> propagation;

    static BattleAttackReservationRequest followUp(const BattleAttackProvenance& source)
    {
        return {
            .parentAttackId = source.attackId,
            .origin = BattleAttackOriginKind::FollowUp,
            .mainHit = false,
            .sharedHitGroupId = source.sharedHitGroupId,
            .propagation = derivedAttackPropagation(source.propagation),
        };
    }
};

struct BattleAttackReservation
{
    BattleAttackProvenance provenance;
    CastWorkToken work;
};

enum class BattleCastLifecycleEventType
{
    CastContinuation,
    CastSettled,
};

struct BattleCastLifecycleEvent
{
    BattleCastLifecycleEventType type = BattleCastLifecycleEventType::CastContinuation;
    BattleCastProvenance provenance;
    int distinctTargetCount{};
};

struct BattleCastWork
{
    CastWorkToken token;
    CastWorkKind kind = CastWorkKind::CommitBarrier;
    std::optional<BattleAttackId> attackId;
    std::optional<int> attackOrdinal;
};

class BattleCastLifecycle
{
public:
    BattleCastStart beginCast(const BattleCastRequest& request);
    void cancelPlannedCast(const BattleCastStart& start, int frame);
    void cancelOutstandingForBattleEnd(int frame);

    BattleAttackReservation reserveAttack(BattleCastId castId, const BattleAttackReservationRequest& request = {});
    CastWorkToken reserveDelayedEffectCommand(BattleCastId castId);
    BattleAttackProvenance activateAttack(BattleAttackReservation reservation, BattleAttackId attackId);
    void completeWork(CastWorkToken token, std::optional<AttackFinishReason> reason = {});

    void recordHit(const BattleAttackProvenance& provenance, int targetUnitId);
    bool tryGrantMeleeGuard(BattleCastId castId);
    void suppressContacts(BattleCastId id) { cast(id).contactsSuppressed = true; }
    void recordActualHpDamage(const BattleAttackProvenance& provenance, int targetUnitId, int actualHpDamage);
    std::pmr::vector<BattleCastLifecycleEvent> drainReadyEvents(int frame,
        std::pmr::memory_resource* memory = std::pmr::get_default_resource());

    // Cast IDs start at one. Retain each record in ID order for reports and replay digests.
    const BattleCastRuntime& runtime(BattleCastId id) const { return casts_.at(id.value() - 1); }
    bool containsCast(BattleCastId id) const;
    const auto& casts() const { return casts_; }
    const auto& activeCastIds() const { return active_; }
    const auto& work() const { return work_; }
    std::optional<int> battleEndedFrame() const { return battleEndedFrame_; }
    std::uint64_t nextWorkId() const { return nextWorkId_; }

private:
    BattleCastRuntime& cast(BattleCastId id);
    BattleCastWork& reserveWork(BattleCastId id, CastWorkKind kind);
    void releaseParent(BattleCastRuntime& child);

    std::deque<BattleCastRuntime> casts_;
    std::vector<BattleCastId> active_;
    std::map<BattleCastWorkId, BattleCastWork> work_;
    std::uint64_t nextWorkId_ = 1;
    std::optional<int> battleEndedFrame_;
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_CAST_LIFECYCLE_H
