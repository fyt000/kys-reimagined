#include "BattleRuntimeSession.h"
#include "BattleRuntimeState.h"
#include "BattlePresentation.h"

#include "BattleRuntimeEffects.h"

#include "../Find.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace KysChess::Battle
{
namespace
{
void configureAttackWorld(
    BattleAttackState& world,
    const BattleRuntimeRulesConfig& rules)
{
    world.tagConfig = rules.attackTags;
    world.hitRadius = rules.meleeAttackHitRadius;
    world.waveTargetRadius = rules.movementConfig.bodyRadius;
    world.minimumVectorNorm = rules.castConfig.minimumFacingNorm;
    world.defaultProjectileSpeed = rules.projectileFollowUps.projectileSpeed;
}

void deriveRuntimeState(
    BattleRuntimeState& runtime,
    BattleSetup&& input)
{
    runtime.movement.config = input.rules.movementConfig;
    runtime.movement.terrain = std::move(input.terrain);

    configureAttackWorld(runtime.attacks, input.rules);
    for (const auto& combo : input.comboDefinitions)
    {
        runtime.effectSourceNames.emplace(
            std::pair{ EffectSourceKind::Combo, combo.id },
            combo.name);
    }
    appendRuntimeMagicEffectRules(runtime, input.magicEffectDefinitions);

    runtime.rescue.reposition = BattleRescueRepositionSystem(std::move(input.rescueCells));
    runtime.rescue.executeUnattendedRadius = input.rules.rescueExecuteUnattendedRadius;
    runtime.rescue.counterAttack = input.rules.rescueCounterAttack;

    runtime.castConfig = input.rules.castConfig;
    runtime.castGeometry = input.rules.castGeometry;

    runtime.projectileFollowUps = input.rules.projectileFollowUps;
    runtime.maximumFrames = input.rules.maximumFrames;
}

}  // namespace

BattleRuntimeSession::BattleRuntimeSession(BattleRuntimeState runtime)
    : runtime_(std::move(runtime))
{
}

BattleRuntimeSessionCreationResult BattleRuntimeSession::createInitialized(BattleSetup input)
{
    BattleRuntimeState runtime;
    runtime.gridTransform = input.rules.gridTransform;
    runtime.movement.frame = input.battleFrame;
    runtime.random = BattleRuntimeRandom(input.randomSeed);
    runtime.talentRandom = BattleRuntimeRandom(input.talentBattleSeed);
    auto initialization = initializeBattle(runtime, input);
    deriveRuntimeState(runtime, std::move(input));
    return { BattleRuntimeSession(std::move(runtime)), std::move(initialization) };
}

BattlePresentationFrame BattleRuntimeSession::runFrame()
{
    return runFrame({});
}

BattlePresentationFrame BattleRuntimeSession::runFrame(BattlePresentationFrame recycledPresentation)
{
    frameStarted_ = true;
    // BattleFrameRunner advances combat; the session owns timeout and surrender.
    auto frame = runner_.runFrame(runtime_, std::move(recycledPresentation));
    if (!runtime_.result.ended && runtime_.movement.frame >= runtime_.maximumFrames)
    {
        endAsDefeat(BattleOutcome::Timeout, runtime_.maximumFrames, frame);
    }
    return frame;
}

BattlePresentationFrame BattleRuntimeSession::surrender()
{
    assert(!runtime_.result.ended);
    BattlePresentationFrame frame;
    endAsDefeat(BattleOutcome::PlayerDefeat, runtime_.movement.frame, frame);
    return frame;
}

void BattleRuntimeSession::endAsDefeat(
    BattleOutcome outcome, int frameNumber, BattlePresentationFrame& frame)
{
    runtime_.result.ended = true;
    runtime_.result.winningTeam = 1;
    runtime_.result.endedFrame = frameNumber;
    runtime_.result.eventEmitted = true;
    runtime_.result.outcome = outcome;
    frame.frame = frameNumber;
    frame.gameplayEvents.push_back({BattleGameplayEventType::BattleEnded, frameNumber, -1, -1, 1});
    frame.logEvents.push_back({BattleLogEventType::BattleEnded, frameNumber, -1, -1, 1});
    cancelBattleRuntimeForBattleEnd(runtime_, frameNumber);
}

void BattleRuntimeSession::swapSetupUnitPositions(int firstUnitId, int secondUnitId)
{
    assert(!frameStarted_);
    auto& first = runtime_.units.require(firstUnitId);
    auto& second = runtime_.units.require(secondUnitId);
    std::swap(first.grid, second.grid);
    std::swap(first.motion.position, second.motion.position);
    first.motion.velocity = { 0, 0, 0 };
    second.motion.velocity = { 0, 0, 0 };
}

const BattleRuntimeState& BattleRuntimeSession::runtime() const
{
    return runtime_;
}

const BattleRuntimeUnit& BattleRuntimeSession::requireRuntimeUnit(int unitId) const
{
    return runtime_.units.require(unitId);
}

}  // namespace KysChess::Battle
