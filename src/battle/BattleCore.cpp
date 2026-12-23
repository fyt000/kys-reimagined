#include "BattleCore.h"
#include "BattleMovement.h"
#include "BattleRuntimeState.h"
#include "BattlePresentation.h"
#include "BattleAreaEffectSystem.h"
#include "BattleEffectEventBridge.h"
#include "BattleFrameContext.h"
#include "BattleLogSegments.h"
#include "BattleProjectileEvents.h"
#include "BattleCoreActions.h"
#include "BattleCoreAttacks.h"
#include "BattleCoreDamage.h"
#include "BattleCoreEffects.h"
#include "BattleSynergies.h"
#include "BattleMovementPhysics.h"
#include "BattleRuntimeEffects.h"
#include <algorithm>
#include <cassert>
#include <format>
#include <memory_resource>
#include <optional>
#include <span>
#include <utility>

namespace KysChess::Battle
{

namespace
{

BattleMovementUnit movementPlanUnit(const BattleRuntimeState& state, BattleRuntimeUnitRecord& record)
{
    const auto retreat = std::exchange(record.slideRetreat, std::nullopt);
    auto speed = static_cast<double>(effectAndAreaAdjustedSpeed(state, record.id, record.stats.speed))
        / BattleRuntimeMoveSpeedDivisor;
    if (speed <= 0 && record.stats.speed > 0) speed = record.stats.speed;
    BattleMovementUnit plan{
        .id = record.id,
        .team = record.team,
        .startPosition = record.motion.position,
        .wasKnockedBack = record.motion.knockbackFrames || record.motion.knockbackControlFrames,
        .wasActionDashing = record.motion.actionDashFrames > 0,
        .motion = record.motion,
        .agent = record.movement,
        .speed = speed,
        .immobilized = record.frozen(),
        .retreat = retreat.has_value(),
        .retreatWithin = retreat && !retreat->closeRange ? retreat->reach * 0.65 : 0.0,
        .canAttack = record.animation.cooldown == 0,
        .canRepositionDuringCooldown = record.animation.cooldown > 0 && record.canAttack && !record.animation.acting() && !record.frozen(),
    };
    plan.taXue = CoreDetail::refreshMovementProfile(state, record, plan);
    plan.style = record.style;
    plan.reach = record.reach;
    if (!state.movement.terrain.empty())
        plan.physicsStep = record.motion.movementDashFrames > 0 ? MovementPhysicsStep::MovementDash : MovementPhysicsStep::Advanced;
    return plan;
}

void commitMovement(BattleRuntimeState& state, const BattleMovementUnit& plan)
{
    auto& record = state.units.require(plan.id);
    record.movement = plan.agent;
    auto step = plan.motion.position - plan.startPosition;
    step.z = 0;
    if (plan.wasKnockedBack || plan.wasActionDashing || record.animation.acting() || record.animation.actType >= 0)
        record.stride = {};
    else if (plan.action == MovementAction::Dash && step.norm() > 0.01f)
        record.stride = {step};
    else if (plan.approachingTarget)
        record.stride.advance(step, state.movement.config.tileWidth);
    else
        record.stride.pause();

    if (plan.physicsStep == MovementPhysicsStep::Pending) return;
    // Action dashes keep their physical displacement, even on the last step.
    auto& motion = record.motion;
    if (!motion.knockbackFrames && !motion.knockbackControlFrames && !motion.actionDashFrames
        && (!plan.wasActionDashing || record.frozen()))
    {
        motion = plan.motion;
        if (plan.action == MovementAction::Move) motion.velocity = {0, 0, motion.velocity.z};
    }
    record.grid = state.gridTransform.toGrid(motion.position);
}

void advanceMotionFrame(BattleRuntimeState& state, std::pmr::memory_resource* memory)
{
    auto& movement = state.movement;
    BattleFrameVector<BattleMovementUnit> plans(memory);
    plans.reserve(state.units.size());

    // Resolve area bonuses from the original poses before moving any living fighter.
    for (auto& record : state.units.all())
    {
        if (record.alive)
        {
            plans.push_back(movementPlanUnit(state, record));
            continue;
        }
        record.stride = {};
        record.movement.reservation.reset();
        record.movement.yieldRequest.reset();
        record.movement.detourSide = 0;
        auto& motion = record.motion;
        if (movement.terrain.empty() || record.feignedDeathFrames || !needsCorpsePhysics(motion))
            continue;
        if (!record.frozen() || motion.knockbackFrames || motion.knockbackControlFrames)
            advanceMovementPhysics(motion, movement, record.id);
        record.grid = state.gridTransform.toGrid(motion.position);
        record.tickFrozenMotion();
    }

    // Each collision sees the positions already reached by earlier fighters.
    for (auto& plan : plans)
    {
        if (plan.physicsStep == MovementPhysicsStep::Pending) continue;
        auto& record = state.units.require(plan.id);
        if (record.frozen() && !plan.wasKnockedBack) continue;
        auto& motion = record.motion;
        const bool ignoreUnits = motion.knockbackFrames > 0
            ? motion.knockbackIgnoresUnitCollision
            : battleMovementTaXueUnstable(plan.taXue, motion);
        std::span<const BattleMovementUnit> obstacles;
        if (!ignoreUnits) obstacles = plans;
        advanceMovementPhysics(motion, movement, plan.id, obstacles);
        plan.motion = motion;
    }

    planMovement(movement, plans, memory);
    for (const auto& plan : plans) commitMovement(state, plan);
}

void advanceFeignedDeaths(BattleRuntimeState& state, BattleFrameContext& frame, int frameNumber)
{
    std::vector<int> revivedUnitIds;
    for (auto& record : state.units.all())
    {
        if (record.feignedDeathFrames == 0) continue;
        assert(!record.alive && record.damage.feignedDeath && record.damage.feignedDeath->used);
        if (--record.feignedDeathFrames > 0) continue;
        revivedUnitIds.push_back(record.id);

        const auto& recovery = *record.damage.feignedDeath;
        const auto& config = recovery.config;
        record.alive = true;
        record.vitals.hp = std::max(1, static_cast<int>(
            static_cast<std::int64_t>(record.vitals.maxHp) * config.hpPercent / 100));
        record.vitals.mp = record.vitals.maxMp;
        record.animation = {};
        record.clearFrozen();
        // Reset only effect rule activation counts; preserve per-battle usage state for luck retry and feign death.
        state.effectRules.resetOwnerBattleActivationCounts(record.id);

        auto log = CoreDetail::makeEffectLogEvent(state, recovery.binding, record.id, frameNumber);
        log.statusId = BattleStatusSemanticId::Revived;
        log.amount = record.vitals.hp;
        log.secondaryAmount = record.vitals.mp;
        log.segments = battleLogText(std::format("假死復甦：恢復{}生命及全滿內力，周圍{}×{}格眩暈{}",
            record.vitals.hp, config.stunWidthTiles, config.stunWidthTiles, BattleTerms::formatBattleSeconds(config.stunFrames)),
            BattleLogTextTone::Positive);
        frame.output.logEvents.push_back(std::move(log));
        frame.output.gameplayEvents.push_back({.type = BattleGameplayEventType::StatusApplied,
            .frame = frameNumber, .sourceUnitId = record.id, .targetUnitId = record.id,
            .amount = record.vitals.hp, .statusId = BattleStatusSemanticId::Revived});
    }
    for (int unitId : revivedUnitIds)
    {
        const auto& record = state.units.require(unitId);
        const auto& recovery = *record.damage.feignedDeath;
        const auto& config = recovery.config;
        const double halfSide = config.stunWidthTiles * state.gridTransform.tileWidth / 2.0;
        std::vector<EffectCommand> commands;
        for (const auto& target : state.units.live())
        {
            if (target.team == record.team
                || std::abs(target.motion.position.x - record.motion.position.x) > halfSide
                || std::abs(target.motion.position.y - record.motion.position.y) > halfSide) continue;
            const ApplyStatusAction stun{.status = BattleStatusKind::Stun,
                .durationFrames = config.stunFrames,
                .stack = EffectStackPolicy::Refresh};
            commands.push_back({.metadata = {.binding = recovery.binding, .ruleId = recovery.ruleId,
                .event = EffectEvent::FrameAdvanced,
                .targetUnitId = target.id, .eventSourceUnitId = record.id},
                .value = stun,
                .execution = {.frame = frameNumber}});
        }
        frame.queueEffectCommands(std::move(commands));
    }
}
}  // namespace

void cancelBattleRuntimeForBattleEnd(BattleRuntimeState& state, int frame)
{
    assert(state.result.ended);
    assert(frame >= 0);
    if (state.castLifecycle.battleEndedFrame()) return;

    state.attacks.completeFinished(state.castLifecycle);
    state.attacks.cancelAllForBattleEnd(state.castLifecycle);
    state.pending.cancelForBattleEnd(state.castLifecycle);

    for (const auto& [castId, context] : state.effectIntegration.casts)
    {
        (void)context;
        state.effectRules.removeCastScopedRules(castId);
    }
    state.effectIntegration.casts.clear();
    state.effectIntegration.damageContinuations.clear();
    for (auto& unit : state.units.all())
    {
        unit.pendingCast.reset();
    }
    state.castLifecycle.cancelOutstandingForBattleEnd(frame);
}

BattleFrameRunner::BattleFrameRunner()
    : frameMemoryStorage_(FrameMemoryBytes)
{
}

BattlePresentationFrame BattleFrameRunner::runFrame(BattleRuntimeState& state) const
{
    return runFrame(state, {});
}

BattlePresentationFrame BattleFrameRunner::runFrame(
    BattleRuntimeState& state,
    BattlePresentationFrame recycledPresentation) const
{
    assert(!state.units.empty());

    BattleFrameContext frame(state, std::move(recycledPresentation), frameMemoryStorage_);
    const int upcomingFrame = state.movement.frame + 1;
    for (auto& unit : state.units.inIdOrder())
    {
        if (!unit.guardCharges || !unit.alive) continue;
        auto& guard = *unit.guardCharges;
        const int before = guard.charges;
        guard.advanceTo(upcomingFrame);
        if (guard.charges > before)
        {
            CoreDetail::appendStatusEventLog(frame.output.logEvents, unit.id, unit.id,
                std::format("輪轉護身：回復{}層（現有{}/{}層）",
                    guard.charges - before, guard.charges, guard.config.maximumCharges));
            auto& log = frame.output.logEvents.back();
            log.frame = upcomingFrame;
            log.skillName = "輪轉護身";
            log.amount = guard.charges - before;
            log.previousAmount = before;
            log.newAmount = guard.charges;
        }
    }
    removeExpiredAreas(state, upcomingFrame, frame.output.logEvents);
    CoreDetail::settleDamageAbsorptions(state, frame, upcomingFrame);

    // One frame-start snapshot orders configured and status-owned rules
    // together. Commands are reduced before timers advance, so a configured
    // removal can suppress a later status rule while a surviving contribution
    // still receives its final eligible tick before expiry.
    auto deferredAutoUltimates = CoreDetail::dispatchFrameAdvancedEffects(
        state,
        frame,
        upcomingFrame);
    CoreDetail::tickSynergies(state, frame, upcomingFrame);
    advanceFeignedDeaths(state, frame, upcomingFrame);
    CoreDetail::advanceRuntimeUnits(state);
    CoreDetail::reduceEffectCommandBatches(state, frame);
    CoreDetail::reduceFrameCommands(state, frame, frame.spawns);

    advanceMotionFrame(state, &frame.memory);
    CoreDetail::advanceActionFrameUnits(state, frame);
    // Commit effects only after all fighters have chosen their actions.
    CoreDetail::reduceEffectCommandBatches(state, frame);
    CoreDetail::completeCastCommitBarriers(state, frame);
    CoreDetail::reduceFrameCommands(state, frame, frame.spawns);

    CoreDetail::advanceAttacksAndResolveHits(state, frame);
    CoreDetail::appendAreaDamagePulses(state, frame);
    CoreDetail::applyDamageAndLifecycle(state, frame);
    appendProjectileStatusLogEvents(state.attacks, frame.attackEvents, frame.output.logEvents, true);
    if (state.result.ended)
    {
        auto output = CoreDetail::finishPresentation(state, frame);
        cancelBattleRuntimeForBattleEnd(state, state.result.endedFrame);
        return output;
    }

    // The first pass commits late auto-ultimates. The second applies their
    // effects before the commit barrier is released. Hits now land next frame.
    frame.queueEffectCommands(std::move(deferredAutoUltimates));
    for (int pass = 0; pass < 2; ++pass)
    {
        CoreDetail::reduceEffectCommandBatches(state, frame);
        CoreDetail::reduceFrameCommands(state, frame, state.pending.attacks);
    }
    CoreDetail::completeCastCommitBarriers(state, frame);
    state.attacks.completeFinished(state.castLifecycle);
    if (state.movement.frame < state.maximumFrames)
        CoreDetail::dispatchReadyCastLifecycleEffects(state, frame);
    assert(frame.commands.empty());

    // Finished attacks still own the presentation data for their last contacts.
    auto output = CoreDetail::finishPresentation(state, frame);
    state.attacks.eraseFinished();
    return output;
}

}  // namespace KysChess::Battle
