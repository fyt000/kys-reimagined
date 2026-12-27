#include "BattleCastLifecycle.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <utility>

namespace KysChess::Battle
{

namespace
{
void assertCastProvenance(const BattleCastProvenance& provenance)
{
    assert(provenance.valid());
    assert(provenance.sourceUnitId >= 0);
    assert(provenance.magicId >= -1);
    if (provenance.parentCastId)
    {
        assert(provenance.parentCastId->valid());
        assert(provenance.castId != provenance.rootCastId);
    }
    else
    {
        assert(provenance.castId == provenance.rootCastId);
    }
}

}  // namespace

double BattleAttackProvenance::hitProcChancePct(std::optional<int> baseChancePct) const
{
    if (!baseChancePct) return 100.0;
    assert(hitPotencyBasisPoints >= 0);
    const int potency = static_cast<int>(std::min<std::int64_t>(hitPotencyBasisPoints, 10'000));
    return std::clamp(*baseChancePct, 0, 100) * potency / 10'000.0;
}

BattleAttackId battleAttackIdFromRuntimeId(int runtimeAttackId)
{
    assert(runtimeAttackId >= 0);
    assert(static_cast<std::uint64_t>(runtimeAttackId) < std::numeric_limits<std::uint64_t>::max());
    return BattleAttackId{ static_cast<std::uint64_t>(runtimeAttackId) + 1 };
}

BattleCastRuntime& BattleCastLifecycle::cast(BattleCastId id)
{
    assert(id.valid() && id.value() <= casts_.size());
    auto& record = casts_[id.value() - 1];
    assert(!record.terminalReason);
    return record;
}

bool BattleCastLifecycle::containsCast(BattleCastId id) const
{
    return std::ranges::binary_search(active_, id);
}

BattleCastStart BattleCastLifecycle::beginCast(const BattleCastRequest& request)
{
    assert(!battleEndedFrame_);
    const BattleCastId id{casts_.size() + 1};
    auto& record = casts_.emplace_back();
    auto root = id;
    if (request.parentCastId)
    {
        const auto parent = *request.parentCastId;
        assert(parent < id);
        root = cast(parent).provenance.rootCastId;
        record.parentChildWork = reserveWork(parent, CastWorkKind::ChildCast).token;
    }
    record.provenance = {root, id, request.parentCastId, request.sourceUnitId, request.magicId,
        request.ultimate, request.origin, request.propagation};
    assertCastProvenance(record.provenance);
    active_.push_back(id);
    return {record.provenance, reserveWork(id, CastWorkKind::CommitBarrier).token};
}

void BattleCastLifecycle::releaseParent(BattleCastRuntime& child)
{
    if (const auto parent = std::exchange(child.parentChildWork, {})) completeWork(*parent);
}

void BattleCastLifecycle::cancelPlannedCast(const BattleCastStart& start, int frame)
{
    auto& record = cast(start.provenance.castId);
    assert(frame >= 0 && record.provenance == start.provenance);
    assert(record.outstandingWork == 1 && record.nextAttackOrdinal == 0);
    assert(work_.at(start.commitBarrier.id).kind == CastWorkKind::CommitBarrier);
    completeWork(start.commitBarrier);
    record.cancelledFrame = frame;
    record.terminalReason = BattleCastTerminalReason::PlannedCastCancelled;
    releaseParent(record);
}

void BattleCastLifecycle::cancelOutstandingForBattleEnd(int frame)
{
    assert(frame >= 0 && !battleEndedFrame_);
    battleEndedFrame_ = frame;
    while (!work_.empty())
    {
        const auto& pending = work_.begin()->second;
        if (pending.attackOrdinal) completeWork(pending.token, AttackFinishReason::BattleEnded);
        else completeWork(pending.token);
    }
    for (auto id : active_)
    {
        auto& record = casts_[id.value() - 1];
        assert(record.outstandingWork == 0);
        if (record.terminalReason) continue;
        record.parentChildWork.reset();
        record.continuationWindowOpen = false;
        record.cancelledFrame = frame;
        record.terminalReason = BattleCastTerminalReason::BattleEnded;
    }
    active_.clear();
}

BattleCastWork& BattleCastLifecycle::reserveWork(BattleCastId id, CastWorkKind kind)
{
    auto& record = cast(id);
    assert(!battleEndedFrame_);
    assert(!record.continuationFrame || record.continuationWindowOpen);
    const BattleCastWorkId workId{nextWorkId_++};
    ++record.outstandingWork;
    return work_.emplace(workId, BattleCastWork{{workId, id}, kind}).first->second;
}

BattleAttackReservation BattleCastLifecycle::reserveAttack(
    BattleCastId id, const BattleAttackReservationRequest& request)
{
    auto& record = cast(id);
    assert(request.sharedHitGroupId >= 0);
    assert(!request.parentAttackId || (request.parentAttackId->valid() && !request.rootAttack));
    if (request.rootAttack)
    {
        assert(record.nextAttackOrdinal == 0);
        record.rootAttackReserved = true;
    }
    auto& pending = reserveWork(id, CastWorkKind::QueuedAttack);
    pending.attackOrdinal = record.nextAttackOrdinal++;
    auto origin = request.origin.value_or(BattleAttackOriginKind::CastDerived);
    if (request.rootAttack) origin = BattleAttackOriginKind::Initial;
    return {{
        .cast = record.provenance,
        .propagation = request.propagation.value_or(record.provenance.propagation),
        .origin = origin,
        .parentAttackId = request.parentAttackId,
        .attackOrdinal = *pending.attackOrdinal,
        .rootAttack = request.rootAttack,
        .mainHit = request.mainHit,
        .sharedHitGroupId = request.sharedHitGroupId,
    }, pending.token};
}

CastWorkToken BattleCastLifecycle::reserveDelayedEffectCommand(BattleCastId id)
{
    return reserveWork(id, CastWorkKind::DelayedEffectCommand).token;
}

BattleAttackProvenance BattleCastLifecycle::activateAttack(BattleAttackReservation reservation, BattleAttackId attackId)
{
    auto& pending = work_.at(reservation.work.id);
    auto& attack = reservation.provenance;
    assert(pending.kind == CastWorkKind::QueuedAttack && attackId.valid());
    assert(pending.token.castId == reservation.work.castId && pending.token.castId == attack.cast.castId);
    assert(pending.attackOrdinal == attack.attackOrdinal && !attack.attackId.valid());
    pending.kind = CastWorkKind::LiveAttack;
    pending.attackId = attackId;
    attack.attackId = attackId;
    return attack;
}

void BattleCastLifecycle::completeWork(CastWorkToken token, std::optional<AttackFinishReason> reason)
{
    auto& record = cast(token.castId);
    const auto it = work_.find(token.id);
    assert(it != work_.end() && it->second.token.castId == token.castId);
    const auto& pending = it->second;
    assert(pending.attackOrdinal.has_value() == reason.has_value());
    if (reason)
    {
        auto& attack = record.aggregate.attacksByOrdinal[*pending.attackOrdinal];
        assert(!attack.finishReason);
        attack.attackOrdinal = *pending.attackOrdinal;
        if (pending.attackId) attack.attackId = *pending.attackId;
        attack.finishReason = *reason;
    }
    assert(record.outstandingWork > 0);
    --record.outstandingWork;
    work_.erase(it);
}

void BattleCastLifecycle::recordHit(const BattleAttackProvenance& provenance, int targetUnitId)
{
    assert(provenance.valid() && targetUnitId >= 0);
    auto& aggregate = cast(provenance.cast.castId).aggregate;
    aggregate.distinctHitUnitIds.insert(targetUnitId);
    auto& attack = aggregate.attacksByOrdinal[provenance.attackOrdinal];
    assert(!attack.finishReason);
    attack.attackId = provenance.attackId;
    attack.attackOrdinal = provenance.attackOrdinal;
    attack.hitUnitIds.insert(targetUnitId);
}

bool BattleCastLifecycle::tryGrantMeleeGuard(BattleCastId id)
{
    return !std::exchange(cast(id).grantedMeleeGuard, true);
}

void BattleCastLifecycle::recordActualHpDamage(
    const BattleAttackProvenance& provenance, int targetUnitId, int actualHpDamage)
{
    assert(actualHpDamage >= 0);
    auto& aggregate = cast(provenance.cast.castId).aggregate;
    auto& attack = aggregate.attacksByOrdinal.at(provenance.attackOrdinal);
    assert(attack.attackId == provenance.attackId && attack.hitUnitIds.contains(targetUnitId));
    attack.highestActualHpDamage = std::max(attack.highestActualHpDamage, actualHpDamage);
    attack.totalActualHpDamage += actualHpDamage;
    aggregate.highestActualHpDamage = std::max(aggregate.highestActualHpDamage, actualHpDamage);
    aggregate.totalActualHpDamage += actualHpDamage;
}

std::pmr::vector<BattleCastLifecycleEvent> BattleCastLifecycle::drainReadyEvents(int frame,
    std::pmr::memory_resource* memory)
{
    assert(frame >= 0);
    std::pmr::vector<BattleCastLifecycleEvent> events(memory);
    const auto emit = [&](BattleCastLifecycleEventType type, const BattleCastRuntime& record)
    {
        events.push_back({type, record.provenance, static_cast<int>(record.aggregate.distinctHitUnitIds.size())});
    };

    // All continuations run before any settlement. They may reserve new work.
    std::erase_if(active_, [&](BattleCastId id)
    {
        auto& record = casts_[id.value() - 1];
        if (record.terminalReason) return true;
        record.continuationWindowOpen = false;
        if (!record.outstandingWork && !record.continuationFrame)
        {
            record.continuationFrame = frame;
            record.continuationWindowOpen = true;
            emit(BattleCastLifecycleEventType::CastContinuation, record);
        }
        return false;
    });
    if (!events.empty()) return events;

    // Parents always have lower IDs. Releasing a child can only make a parent
    // eligible for the next drain, never for this settlement batch.
    std::erase_if(active_, [&](BattleCastId id)
    {
        auto& record = cast(id);
        if (record.outstandingWork) return false;
        assert(record.continuationFrame && frame >= *record.continuationFrame);
        record.settledFrame = frame;
        record.terminalReason = BattleCastTerminalReason::Settled;
        emit(BattleCastLifecycleEventType::CastSettled, record);
        releaseParent(record);
        return true;
    });
    return events;
}

}  // namespace KysChess::Battle
