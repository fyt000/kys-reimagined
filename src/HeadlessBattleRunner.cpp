#include "HeadlessBattleRunner.h"
#include "battle/BattlePresentation.h"
#include "BattleReportCollector.h"
#include "ChessBeveHash.h"
#include "ChessGameContent.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <type_traits>
#include <variant>

namespace KysChess
{

namespace
{

template <class Range, class Fn>
auto projectRange(const Range& range, Fn&& fn)
{
    using Elem = std::invoke_result_t<Fn, decltype(*std::begin(range))>;
    std::vector<Elem> result;
    if constexpr (std::ranges::sized_range<Range>)
    {
        result.reserve(std::ranges::size(range));
    }
    for (const auto& item : range)
    {
        result.push_back(fn(item));
    }
    return result;
}

template <class Range, class KeyProj, class Fn>
auto projectSortedRange(const Range& range, KeyProj&& keyProj, Fn&& fn)
{
    using Item = std::remove_reference_t<decltype(*std::begin(range))>;
    std::vector<const Item*> ptrs;
    if constexpr (std::ranges::sized_range<Range>)
    {
        ptrs.reserve(std::ranges::size(range));
    }
    for (const auto& item : range)
    {
        ptrs.push_back(&item);
    }
    std::ranges::sort(ptrs, {}, [&](const Item* ptr) { return keyProj(*ptr); });
    return projectRange(ptrs, [&](const Item* ptr) { return fn(*ptr); });
}

// Each projection returns a value-only std::tuple matching the exact V1 untagged BEVE field order and types.
auto randomDigest(const auto& random)
{
    return std::tuple(
        random.seed(),
        random.rawDrawCount());
}

auto unitDigest(const Battle::BattleRuntimeUnitRecord& record)
{
    return std::tuple(
        record.id,
        record.realRoleId,
        record.team,
        record.alive,
        record.feignedDeathFrames,
        record.vitals,
        record.shield,
        record.invincible,
        record.stats,
        record.star,
        record.chessInstanceId,
        record.meleeGuard);
}

auto statusDigest(int unitId, const Battle::BattleStatusEffectState& status)
{
    return std::tuple(
        unitId,
        status.controlResistancePct,
        0, 0, // V1 reserved two unused control protection fields.
        status.statusShield,
        status.controlShield,
        status.nextStatusSequence,
        projectRange(status.statuses, [](const auto& contribution)
        {
            // V1 serialized the producing action, its shared cap key and its log origin separately.
            const auto& source = contribution.source;
            const auto producer = source.ruleId.transform([&](auto id)
            {
                return std::tuple(source.binding, id, source.actionOrder, source.behaviorRuleOrder, source.behaviorActionOrder);
            });
            const auto family = source.ruleId.transform([&](auto) { return source.family(); });
            const auto origin = source.ruleId.transform([&](auto id) { return std::tuple(source.binding, id, source.ruleOrder); });
            auto familyLimit = contribution.stackLimit;
            if (contribution.kind == BattleStatusKind::Bleed) familyLimit.reset();
            return std::tuple(
                contribution.kind,
                producer,
                family,
                familyLimit,
                contribution.behavior
                    ? std::optional{ statusBehaviorContentFingerprint(*contribution.behavior) }
                    : std::nullopt,
                contribution.behaviorRuntime,
                source.binding.ownerUnitId,
                contribution.remainingFrames,
                contribution.maximumFrames,
                // Ice and internal injury have no stack count. Their tier occupies the quantity slot.
                contribution.synergyTier ? contribution.synergyTier : contribution.stacks,
                origin,
                contribution.appliedSequence);
        }));
}

auto areaModifierDigest(const AreaModifier& modifier)
{
    // Live area amounts are resolved at creation. Keep the two reserved status
    // fields in the V1 digest so formula changes do not alter replay evidence.
    const auto amount = [](const EffectNumber& number)
    {
        return std::tuple(number.base, std::optional<EffectNumberBase>{}, std::optional<BattleStatusKind>{}, 0,
            std::optional<int>{}, number.flat, number.percent, 0, number.minimum, std::optional<int>{},
            number.statusScale, std::int64_t{number.capturedValue}, std::int64_t{1});
    };
    return std::tuple(modifier.kind, modifier.relation, modifier.attribute, amount(modifier.amount),
        amount(modifier.targetMaxHpPercent), modifier.percent, modifier.intervalFrames,
        modifier.damageChannel, modifier.tracking, modifier.speedPct, modifier.blockedDirection,
        modifier.overlap, modifier.trackingOverlap, modifier.speedOverlap);
}

auto areaDigestState(const Battle::BattleAreaEffectState& state)
{
    return std::tuple(
        state.nextAreaId,
        projectRange(state.active, [](const auto& area)
        {
            const auto position = area.fixedPosition.value_or(Pointf{});
            const auto anchor = area.fixedPosition ? AreaAnchor::HitPosition : AreaAnchor::FollowSourceUnit;
            const int followedUnit = area.fixedPosition ? -1 : area.source.ownerUnitId;
            return std::tuple(
                area.id,
                area.source,
                area.source.sourceTeam,
                area.radiusUnits,
                anchor,
                position.x,
                position.y,
                position.z,
                followedUnit,
                area.createdFrame,
                area.expiresFrameExclusive,
                area.sourceDeath,
                std::tuple(area.source, area.ruleId, area.targetTeamDomain),
                area.merge,
                projectRange(area.modifiers, areaModifierDigest));
        }));
}

auto castProvenanceDigest(const Battle::BattleCastProvenance& provenance)
{
    return std::tuple(
        provenance.rootCastId.value(),
        provenance.castId.value(),
        provenance.parentCastId
            ? std::optional{ provenance.parentCastId->value() }
            : std::nullopt,
        provenance.sourceUnitId,
        provenance.magicId,
        provenance.ultimate,
        provenance.origin,
        provenance.propagation);
}

auto workTokenDigest(const Battle::CastWorkToken& token)
{
    return std::tuple(
        token.id.value(),
        token.castId.value());
}

auto attackProvenanceDigest(const Battle::BattleAttackProvenance& provenance)
{
    // A queued attack has a cast but no runtime ID. The empty damage-credit
    // entry still encodes a zero ID in the replay format.
    std::optional<std::uint64_t> attackId = provenance.attackId.value();
    if (provenance.cast.valid() && !provenance.attackId.valid()) attackId.reset();
    return std::tuple(
        castProvenanceDigest(provenance.cast),
        provenance.propagation,
        provenance.origin,
        attackId,
        provenance.parentAttackId
            ? std::optional{ provenance.parentAttackId->value() }
            : std::nullopt,
        provenance.attackOrdinal,
        provenance.rootAttack,
        provenance.mainHit,
        provenance.sharedHitGroupId,
        provenance.hitPotencyBasisPoints);
}

auto castAggregateDigest(const Battle::CastAggregate& aggregate)
{
    return std::tuple(
        std::vector<int>(
            aggregate.distinctHitUnitIds.begin(),
            aggregate.distinctHitUnitIds.end()),
        aggregate.highestActualHpDamage,
        aggregate.totalActualHpDamage,
        projectRange(aggregate.attacksByOrdinal, [](const auto& entry)
        {
            const auto& [ordinal, attack] = entry;
            assert(ordinal == attack.attackOrdinal);
            return std::tuple(
                attack.attackId.value(),
                attack.attackOrdinal,
                std::vector<int>(
                    attack.hitUnitIds.begin(),
                    attack.hitUnitIds.end()),
                attack.highestActualHpDamage,
                attack.totalActualHpDamage,
                attack.finishReason);
        }));
}

auto castRuntimeDigest(const Battle::BattleCastRuntime& runtime)
{
    return std::tuple(
        castProvenanceDigest(runtime.provenance),
        runtime.outstandingWork,
        castAggregateDigest(runtime.aggregate),
        runtime.terminalReason == Battle::BattleCastTerminalReason::PlannedCastCancelled,
        runtime.grantedMeleeGuard,
        runtime.continuationFrame.has_value(),
        runtime.settledFrame.has_value(), // V1 recorded settlement queued and dispatched together.
        runtime.settledFrame.has_value(),
        runtime.continuationFrame,
        runtime.settledFrame,
        runtime.cancelledFrame,
        runtime.terminalReason);
}

auto castLifecycleDigest(const Battle::BattleCastLifecycle& lifecycle)
{
    std::vector<decltype(castRuntimeDigest(std::declval<const Battle::BattleCastRuntime&>()))> retired;
    retired.reserve(lifecycle.casts().size() - lifecycle.activeCastIds().size());
    for (const auto& cast : lifecycle.casts())
        if (!lifecycle.containsCast(cast.provenance.castId)) retired.push_back(castRuntimeDigest(cast));
    return std::tuple(
        static_cast<int>(lifecycle.battleEndedFrame().has_value()),
        lifecycle.battleEndedFrame(),
        static_cast<std::uint64_t>(lifecycle.casts().size() + 1),
        lifecycle.nextWorkId(),
        projectRange(lifecycle.activeCastIds(), [&](auto id)
        {
            const auto& cast = lifecycle.runtime(id);
            return std::tuple(
                castRuntimeDigest(cast),
                cast.nextAttackOrdinal,
                cast.rootAttackReserved,
                cast.parentChildWork
                    ? std::optional{ workTokenDigest(*cast.parentChildWork) }
                    : std::nullopt,
                cast.continuationWindowOpen);
        }),
        std::move(retired),
        projectRange(lifecycle.work(), [](const auto& entry)
        {
            const auto& work = entry.second;
            return std::tuple(
                workTokenDigest(work.token),
                work.kind,
                work.attackId
                    ? std::optional{ work.attackId->value() }
                    : std::nullopt,
                work.attackOrdinal);
        }));
}

auto attackPayloadDigest(const Battle::BattleAttackPayload& payload)
{
    return std::tuple(
        payload.attackSourceUnitId,
        payload.skillId,
        payload.skillName,
        payload.skillHurtType,
        payload.skillMagicType,
        payload.skillEffectId,
        payload.skillAttackerActProperty,
        payload.skillMagicPower,
        payload.preferredTargetUnitId,
        payload.requirePreferredTarget,
        payload.totalFrame,
        payload.track,
        payload.through,
        payload.executeContact.mainHit,
        payload.executeContact.secondaryHit,
        // Preserve the V1 tuple slots for pooled bonus jumps and the cast-time roll.
        payload.remainingBounces,
        0,
        payload.bounceRange,
        payload.bounceRange > 0 ? 100 : 0,
        0,
        payload.bounceDamageReductionPerBouncePct,
        payload.totalBounceFalloffPct,
        payload.visualEffectId,
        payload.operationType,
        payload.scriptedDamage,
        payload.scriptedDamageSource,
        payload.scriptedDamageAppliesModifiers,
        payload.scriptedDamageTriggersDefenseEffects,
        payload.scriptedStunFrames,
        payload.scriptedBleedStacks,
        payload.projectileClearRadiusPct,
        payload.castSubrequestKind,
        payload.roleAttackEchoActType,
        payload.strengthPct,
        payload.suppressNearbyTrackingProjectileProc,
        payload.damageKind,
        payload.position.x,
        payload.position.y,
        payload.position.z,
        payload.velocity.x,
        payload.velocity.y,
        payload.velocity.z,
        payload.delivery,
        payload.payloadClass,
        payload.reflectionLineage,
        payload.potencySnapshot
            ? std::optional{ payload.potencySnapshot->effectiveAttack }
            : std::nullopt,
        payload.potencySnapshot
            ? std::optional{ payload.potencySnapshot->magicPower }
            : std::nullopt,
        payload.attackForm,
        payload.travelOrigin.x,
        payload.travelOrigin.y,
        payload.travelOrigin.z,
        payload.additionalHitStrengthPcts,
        payload.sharedMeleeSplashCount,
        payload.skillProjectileSpeed);
}

// V1 stored projectile acceleration and the old bounce defaults in both digests.
auto attackStateDigest(const Battle::BattleRuntimeState& runtime)
{
    const auto& state = runtime.attacks;
    const auto areaSpawnDistance = runtime.projectileFollowUps.areaSpawnDistance;
    return std::tuple(
        runtime.movement.frame,
        state.hitRadius,
        state.minimumVectorNorm,
        state.nextAttackId,
        areaSpawnDistance,
        state.defaultProjectileSpeed,
        20,
        true,
        projectSortedRange(
            state.active,
            [](const auto& attack) { return attack.id; },
            [&](const auto& attack)
            {
                const auto spiral = attack.spiral.value_or(Battle::BattleSpiralMotion{});
                return std::tuple(
                    attack.id,
                    attackProvenanceDigest(attack.provenance),
                    workTokenDigest(attack.castWork),
                    attackPayloadDigest(attack.state),
                    attack.frame,
                    attack.finishReason.has_value(),
                    runtime.castLifecycle.runtime(attack.provenance.cast.castId).contactsSuppressed,
                    attack.hitUnitIds,
                    attack.invincibleBlockedUnitIds,
                    attack.previousPosition.x,
                    attack.previousPosition.y,
                    attack.previousPosition.z,
                    0.0f, 0.0f, 0.0f,
                    attack.spiral.has_value(),
                    spiral.center.x,
                    spiral.center.y,
                    spiral.center.z,
                    spiral.radius,
                    spiral.radiusGrowth,
                    spiral.angle,
                    spiral.angularVelocity,
                    attack.finishReason,
                    // Completed attacks and in-flight contacts never cross a frame boundary.
                    std::optional<Battle::AttackFinishReason>{},
                    std::optional<int>{},
                    attack.contactQueue);
            }),
        projectSortedRange(
            state.sharedHitGroupTargets,
            [](const auto& entry) { return entry.first; },
            [](const auto& entry)
            {
                auto targetUnitIds = entry.second;
                std::ranges::sort(targetUnitIds);
                return std::tuple(
                    entry.first,
                    std::move(targetUnitIds));
            }));
}

auto queuedAttackDigest(const Battle::BattleAttackSpawnRequest& request)
{
    const auto spiral = request.spiral.value_or(Battle::BattleSpiralMotion{});
    return std::tuple(
        attackProvenanceDigest(request.provenance),
        workTokenDigest(request.castWork),
        attackPayloadDigest(request.initial),
        request.initialFrame,
        request.spawnDelayFrames,
        request.attackerDualWieldBlockGainChancePct,
        0.0f, 0.0f, 0.0f,
        request.spiral.has_value(),
        spiral.center.x,
        spiral.center.y,
        spiral.center.z,
        spiral.radius,
        spiral.radiusGrowth,
        spiral.angle,
        spiral.angularVelocity);
}

auto effectDamageOriginDigest(const Battle::EffectDamageOrigin& origin)
{
    // The replay format distinguishes direct attacks, status ticks, rule
    // damage and environmental damage independently of the C++ variant order.
    const auto* rule = std::get_if<Battle::EffectRuleDamageOrigin>(&origin);
    const auto* status = rule && rule->statusContribution ? &*rule->statusContribution : nullptr;
    std::uint64_t kind = 3;
    if (status) kind = 1;
    else if (rule) kind = 2;
    else if (std::holds_alternative<Battle::BattleAttackProvenance>(origin)) kind = 0;
    return std::tuple(
        kind,
        [&]() -> std::optional<decltype(castProvenanceDigest(std::declval<Battle::BattleCastProvenance>()))>
        {
            if (effectDamageAttackProvenance(origin)) return std::nullopt;
            if (const auto* cast = effectDamageCastProvenance(origin)) return castProvenanceDigest(*cast);
            return std::nullopt;
        }(),
        [&]() -> std::optional<decltype(attackProvenanceDigest(std::declval<Battle::BattleAttackProvenance>()))>
        {
            if (const auto* attack = effectDamageAttackProvenance(origin)) return attackProvenanceDigest(*attack);
            return std::nullopt;
        }(),
        status ? std::optional{ status->kind } : std::nullopt,
        status ? status->sourceUnitId : -1,
        status ? status->holderUnitId : -1,
        status ? status->quantity : 0,
        status ? status->appliedSequence : std::uint64_t{},
        status ? status->producerRuleOrder : std::uint32_t{},
        status ? status->producerActionOrder : std::uint32_t{},
        status ? status->behaviorRuleOrder : std::uint32_t{},
        status ? rule->actionOrder : std::uint32_t{},
        status ? status->producerRuleId.value : (rule ? rule->ruleId.value : std::uint64_t{}),
        rule && !status ? rule->actionOrder : std::uint32_t{},
        rule ? std::optional{ rule->binding } : std::nullopt);
}

auto queueStateDigest(const Battle::BattleRuntimeState& state)
{
    const auto& integration = state.effectIntegration;
    return std::tuple(
        projectRange(state.pending.attacks, queuedAttackDigest),
        projectRange(state.pending.damage, [](const auto& pending)
        {
            const auto* attack = pending.creditedAttack();
            return std::tuple(
                pending.request,
                pending.canTriggerDefenderBlock,
                attackProvenanceDigest(attack ? *attack : Battle::BattleAttackProvenance{}),
                workTokenDigest(pending.delayedCastWork),
                effectDamageOriginDigest(pending.effectOrigin),
                pending.effectCommandContinuationId);
        }),
        std::tuple(
            integration.nextEventOrdinal,
            integration.nextDamageTransactionId,
            integration.nextDamageContinuationId,
            integration.nextSharedHitGroupId,
            projectRange(integration.casts, [](const auto& entry)
            {
                return entry.first.value();
            }),
            std::vector<std::uint64_t>{}, // V1 reserved a slot for pending effect batches.
            projectRange(
                integration.damageContinuations,
                [](const auto& entry)
                {
                    const auto& [continuationId, continuation] = entry;
                    return std::tuple(
                        continuationId,
                        continuation.remainingDamageTransactions,
                        static_cast<std::uint64_t>(
                            continuation.commandBatch.size()));
                })));
}

}  // namespace

ChessSha256 HeadlessBattleRunner::digest(const HeadlessBattleResult& result)
{
    auto units = projectSortedRange(
        result.finalRuntime.units.all(),
        [](const auto& record) { return record.id; },
        unitDigest);
    auto statuses = projectSortedRange(
        result.finalRuntime.units.all(),
        [](const auto& record) { return record.id; },
        [](const auto& record)
        {
            return statusDigest(record.id, record.status);
        });
    const auto areas = areaDigestState(result.finalRuntime.areas);
    const auto lifecycle = castLifecycleDigest(result.finalRuntime.castLifecycle);
    const auto random = randomDigest(result.finalRuntime.random);
    const auto talentRandom = randomDigest(result.finalRuntime.talentRandom);
    std::map<int, std::optional<Battle::BattleLethalRecovery>> lethalRecoveries;
    std::map<int, Battle::BattleStrengthening> strengthening;
    std::map<int, std::optional<Battle::BattleFeignedDeath>> feignedDeaths;
    for (const auto& record : result.finalRuntime.units.all())
    {
        lethalRecoveries.emplace(record.id, record.damage.lethalRecovery);
        strengthening.emplace(record.id, record.damage.strengthening);
        feignedDeaths.emplace(record.id, record.damage.feignedDeath);
    }
    const auto attacks = attackStateDigest(result.finalRuntime);
    const auto queues = queueStateDigest(result.finalRuntime);
    return chessBeveSha256(
        "KYS_CHESS_BATTLE_LIFECYCLE_V1",
        talentRandom,
        lethalRecoveries,
        strengthening,
        feignedDeaths,
        result.digestEvents,
        result.summary.outcome,
        result.summary.endFrame,
        units,
        statuses,
        areas,
        lifecycle,
        random,
        attacks,
        queues,
        result.report.stats());
}

HeadlessBattleResult HeadlessBattleRunner::run(Battle::BattleSetup input)
{
    auto creation = Battle::BattleRuntimeSession::createInitialized(std::move(input));
    BattleReportCollector collector;
    collector.consumeInitialization(creation.initialization, creation.session);

    HeadlessBattleResult result;
    result.initialization = creation.initialization;
    Battle::BattlePresentationFrame frame;
    while (!creation.session.runtime().result.ended)
    {
        frame = creation.session.runFrame(std::move(frame));
        collector.consumeFrame(frame, creation.session);
        auto projected = Battle::battleDigestEvents(frame);
        result.digestEvents.insert(result.digestEvents.end(), projected.begin(), projected.end());
    }
    result.report = collector.report();
    result.summary = BattleSummaryBuilder::build(creation.session, result.report);
    result.finalRuntime = creation.session.runtime();
    result.digest = HeadlessBattleRunner::digest(result);
    return result;
}

}
