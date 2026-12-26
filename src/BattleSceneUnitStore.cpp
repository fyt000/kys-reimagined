#include "BattleSceneUnitStore.h"

#include "BattleSceneRenderMath.h"
#include "battle/BattleMath.h"
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/split.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace
{
BattleSceneUnitPresentationState makeInitializedScenePresentationState(
    const KysChess::Battle::BattleRuntimeUnit& runtimeUnit)
{
    BattleSceneUnitPresentationState unit;
    unit.unitId = runtimeUnit.id;
    unit.previousHp = runtimeUnit.vitals.hp;
    unit.hpTrail = static_cast<float>(runtimeUnit.vitals.hp);
    unit.wasMpFull = runtimeUnit.vitals.maxMp > 0 && runtimeUnit.vitals.mp >= runtimeUnit.vitals.maxMp;
    return unit;
}

}  // namespace

void BattleWalkCycle::update(const KysChess::Battle::BattleRuntimeUnitRecord& unit,
    const KysChess::Battle::BattleRuntimeState& runtime)
{
    const auto& motion = unit.motion;
    const auto& stride = unit.stride;
    auto step = motion.position - std::exchange(previous, motion.position);
    step.z = 0;
    // Only the movement planner's approach and movement dash establish a stride.
    // In-range footwork stays in guard even if it covers a substantial distance.
    const bool heading = stride.direction.norm() > .01f;
    const bool freeToWalk = unit.alive && !unit.animation.acting() && unit.animation.actType < 0 && !unit.pendingCast
        && !motion.knockbackFrames && !motion.knockbackControlFrames && !motion.actionDashFrames
        && !motion.postDashRetreatFrames && motion.position.z == 0 && !unit.controlled();
    // Reserving the next dash costs a stationary tick. Hold the planted foot
    // across that gap, but never carry a partial approach across a stop.
    if (freeToWalk && heading && stride.pausedFrames == 1 && phase >= 0 && step.norm() <= .01f)
        return;
    if (!freeToWalk || (!heading && stride.displacement.norm() <= .01f) || stride.pausedFrames
        || unit.movement.targetId < 0)
    {
        *this = {.previous = motion.position};
        return;
    }

    const float tileWidth = static_cast<float>(runtime.movement.config.tileWidth);
    // Two footfalls per cycle, each covering 1 1/3 tiles at any movement speed.
    const float cycleLength = tileWidth * (8.f / 3.f);
    if (phase < 0)
    {
        approach += step;
        const float distance = approach.norm();
        const float halfTile = tileWidth * .5f;
        // With little room before attack range, wait for a full tile of
        // pursuit. A fleeing target can keep the gap small for a long time.
        // Always allow time for a step when the two fighters are closing.
        const auto& target = runtime.units.require(unit.movement.targetId);
        const float range = static_cast<float>(KysChess::Battle::battleDistance2d(motion.position, target.motion.position));
        const float closing = std::exchange(previousRange, range) - range;
        const auto gap = range - unit.reach;
        constexpr float minStepTicks = 5;
        if (!heading || distance < halfTile || !target.alive || (gap < halfTile && distance < tileWidth)
            || gap < std::max(0.f, closing * minStepTicks)) return;
        phase = std::min(step.norm(), distance - halfTile) / cycleLength;
    }
    else phase += step.norm() / cycleLength;
    phase -= std::floor(phase);
}

int PaperFacingState::update(Pointf direction, Pointf forward, Pointf right, int nextActType, int nextFrame)
{
    const bool locked = actType >= 0 && nextActType == actType && nextFrame >= frame;
    actType = nextActType;
    frame = nextFrame;
    if (locked) return bank;

    direction.z = 0;
    if (direction.norm() > 0) direction.normTo(1);
    const float horizontal = direction.x * right.x + direction.y * right.y;
    const float depth = direction.x * forward.x + direction.y * forward.y;
    const auto positive = [&](float component, bool previous) {
        return bank >= 0 && std::abs(component) < 0.18f ? previous : component >= 0;
    };
    const bool facesRight = positive(horizontal, bank == Towards_RightUp || bank == Towards_RightDown);
    const bool facesAway = positive(depth, bank == Towards_RightUp || bank == Towards_LeftUp);
    bank = facesRight ? (facesAway ? Towards_RightUp : Towards_RightDown)
                      : (facesAway ? Towards_LeftUp : Towards_LeftDown);
    return bank;
}

std::vector<int> BattleSceneUnitStore::initialize(
    const KysChess::Battle::BattleRuntimeSession& runtimeSession)
{
    runtime_session_ = &runtimeSession;
    presentation_.clear();
    return synchronizeRuntimeUnits();
}

void BattleSceneUnitStore::resetPaperFacing()
{
    for (auto& unit : presentation_) unit.paperFacing = {};
}

std::vector<int> BattleSceneUnitStore::synchronizeRuntimeUnits()
{
    assert(runtime_session_);
    std::vector<int> addedUnitIds;
    for (const auto& record : runtime_session_->runtime().units.all())
    {
        assert(record.id >= 0);
        const auto requiredSize = static_cast<std::size_t>(record.id + 1);
        if (presentation_.size() < requiredSize)
        {
            presentation_.resize(requiredSize);
        }
        auto& state = presentation_[static_cast<std::size_t>(record.id)];
        if (state.unitId == -1)
        {
            state = makeInitializedScenePresentationState(record);
            addedUnitIds.push_back(record.id);
        }
        else
        {
            assert(state.unitId == record.id);
            if (state.walk) state.walk->update(record, runtime_session_->runtime());
            state.updateHudMetrics(record.vitals.hp, record.vitals.maxHp, record.vitals.mp, record.vitals.maxMp);
        }
        // The commit consumes the pending cast, then advances actFrame before
        // publishing the tick. Keep its exact release through recovery.
        using KysChess::Battle::BattleOperationType;
        if (record.animation.operation != BattleOperationType::Melee && record.animation.operation != BattleOperationType::Dash)
            state.meleeReleaseFrame.reset();
        else if (const auto& cast = record.pendingCast)
            state.meleeReleaseFrame = cast->castFrame + 1;
        if (record.alive || record.feignedDeathFrames > 0)
        {
            state.corpseDirection.reset();
        }
        else if (!state.corpseDirection)
        {
            Pointf dir{record.motion.velocity.x, record.motion.velocity.y, 0.0f};
            if (dir.norm() <= 0.01f)
            {
                const auto facing = record.spriteFacing();
                dir = {-facing.x, -facing.y, 0.0f};
            }
            if (dir.norm() > 0.01f) dir.normTo(1.0f);
            else dir = {-1.0f, 0.0f, 0.0f};
            state.corpseDirection = dir;
        }
    }
    return addedUnitIds;
}

const BattleSceneUnitPresentationState& BattleSceneUnitStore::requirePresentation(int unitId) const
{
    assert(unitId >= 0);
    assert(static_cast<std::size_t>(unitId) < presentation_.size());
    assert(presentation_[unitId].unitId == unitId);
    return presentation_[unitId];
}

BattleSceneUnitPresentationState& BattleSceneUnitStore::requirePresentation(int unitId)
{
    assert(unitId >= 0);
    assert(static_cast<std::size_t>(unitId) < presentation_.size());
    assert(presentation_[unitId].unitId == unitId);
    return presentation_[unitId];
}

const KysChess::Battle::BattleRuntimeUnit& BattleSceneUnitStore::requireRuntimeUnit(int unitId) const
{
    assert(runtime_session_);
    return runtime_session_->requireRuntimeUnit(unitId);
}

Pointf BattleSceneUnitStore::presentationPosition(int unitId) const
{
    const auto& motion = requirePresentation(unitId).postBattleMotion;
    return motion ? motion->position : requireRuntimeUnit(unitId).motion.position;
}

void BattleSceneUnitStore::advancePostBattleMotion()
{
    using namespace KysChess::Battle;
    assert(runtime_session_ && runtime_session_->runtime().result.ended);
    const auto& runtime = runtime_session_->runtime();
    for (const auto& unit : runtimeUnits())
    {
        // Living and feigned-death units hold the ending frame; only truly dead corpses continue knockback physics.
        if (unit.alive || unit.feignedDeathFrames > 0) continue;
        auto& motion = requirePresentation(unit.id).postBattleMotion;
        if (!motion) motion = BattleMovementPhysicsState{static_cast<const BattleUnitMotion&>(unit.motion)};
        if (!needsCorpsePhysics(*motion)) continue;
        advanceMovementPhysics(*motion, runtime.movement, unit.id);
    }
}

void BattleSceneUnitStore::setUnitShake(int unitId, int shake)
{
    requirePresentation(unitId).shake = shake;
}

void BattleSceneUnitStore::setFightFrames(int unitId, std::array<int, 5> fightFrames, std::string_view meleeContacts)
{
    std::array<int, BattleSceneRenderMath::FightStyleCount> contacts{};
    std::vector<std::string> rows;
    boost::split(rows, meleeContacts, boost::is_any_of("\r\n"), boost::token_compress_on);
    for (const auto& row : rows)
    {
        if (row.empty()) continue;
        std::istringstream pair(row);
        int style{}, contact{};
        char comma{}, extra{};
        if (!(pair >> style >> comma >> contact) || comma != ',' || (pair >> extra)
            || style < 0 || style >= BattleSceneRenderMath::FightStyleCount
            || contact <= 0 || contact >= fightFrames[style] || contacts[style] != 0)
            throw std::invalid_argument("Invalid or duplicate melee-contact.txt entry: " + row);
        contacts[style] = contact;
    }
    // Unmarked strips typically land about two fifths of the way through.
    for (std::size_t i = 0; i < fightFrames.size(); ++i)
        if (contacts[i] == 0 && fightFrames[i] > 1)
            contacts[i] = std::max(1, fightFrames[i] * 2 / 5);
    auto& state = requirePresentation(unitId);
    state.fightFrames = fightFrames;
    state.meleeContactFrames = contacts;
}

int BattleSceneUnitPresentationState::fightFrame(const KysChess::Battle::BattleRuntimeUnit& unit) const
{
    const int frame = unit.animation.actFrame;
    const int style = unit.animation.actType;
    if (!meleeReleaseFrame || style < 0) return frame;
    const int bank = BattleSceneRenderMath::resolveRenderFightStyle(fightFrames, style);
    if (bank < 0) return frame;
    const int contact = meleeContactFrames[bank];
    const int release = *meleeReleaseFrame;
    if (frame >= release) return contact + frame - release;
    if (contact <= 1 || frame == 0) return 0;
    // Enter the windup immediately, then accelerate into the strike. No
    // pre-release tick can display the contact pose, even on a short cast.
    const float t = float(frame) / release;
    return 1 + int((contact - 1) * t * (1.f + t) * .5f);
}

void BattleSceneUnitPresentationState::updateHudMetrics(int hp, int maxHp, int mp, int maxMp)
{
    if (hp < previousHp)
    {
        hpTrail = std::max(hpTrail, static_cast<float>(previousHp));
        hpTrailHoldFrames = HpTrailHoldFrames;
    }
    else if (hp > previousHp)
    {
        hpTrail = static_cast<float>(hp);
        hpTrailHoldFrames = 0;
    }
    hpTrail = std::min(hpTrail, static_cast<float>(std::max(0, maxHp)));
    previousHp = hp;

    const bool mpFull = maxMp > 0 && mp >= maxMp;
    if (mpFull && !wasMpFull)
        mpFullFlashFrames = MpFullFlashFrames;
    else if (!mpFull)
        mpFullFlashFrames = 0;
    wasMpFull = mpFull;
}

void BattleSceneUnitPresentationState::advanceHudMetrics(int hp, int maxHp)
{
    BattleSceneRenderMath::decreaseToZero(mpFullFlashFrames);
    const float currentHp = static_cast<float>(hp);
    if (hpTrail > currentHp)
    {
        if (hpTrailHoldFrames > 0)
        {
            --hpTrailHoldFrames;
        }
        else
        {
            const float drain = std::max(1.0f, static_cast<float>(maxHp) * HpTrailDrainFractionPerFrame);
            hpTrail = std::max(currentHp, hpTrail - drain);
        }
    }
    else
    {
        hpTrail = currentHp;
        hpTrailHoldFrames = 0;
    }
}

void BattleSceneUnitStore::decreaseTransientPresentationState()
{
    assert(presentation_.empty() || runtime_session_ != nullptr);
    for (auto& state : presentation_)
    {
        BattleSceneRenderMath::decreaseToZero(state.shake);
        if (state.unitId < 0) continue;
        const auto& unit = requireRuntimeUnit(state.unitId);
        state.advanceHudMetrics(unit.vitals.hp, unit.vitals.maxHp);
    }
}

void BattleSceneUnitStore::updateCombatVisibility(
    std::span<const KysChess::Battle::BattleGameplayEvent> events)
{
    // Reveal active units themselves without expanding terrain vision or letting corpses grant sight.
    for (auto& state : presentation_)
        BattleSceneRenderMath::decreaseToZero(state.combatRevealFrames);
    auto reveal = [this](int unitId)
    {
        if (unitId >= 0) requirePresentation(unitId).combatRevealFrames = 18;
    };
    const auto& runtime = runtime_session_->runtime();
    for (const auto& record : runtime.units.all())
    {
        if (!record.alive) continue;
        if (record.animation.actType >= 0) reveal(record.id);
        if (record.pendingCast)
        {
            reveal(record.id);
            if (record.team == 0) reveal(record.pendingCast->targetUnitId);
        }
    }
    for (const auto& attack : runtime.attacks.active)
    {
        if (attack.finishReason || attack.frame < 0) continue;
        reveal(attack.state.attackSourceUnitId);
        if (requireRuntimeUnit(attack.state.attackSourceUnitId).team == 0)
            reveal(attack.state.preferredTargetUnitId);
    }
    for (const auto& event : events)
    {
        using KysChess::Battle::BattleGameplayEventType;
        if (event.type == BattleGameplayEventType::CastStarted
            || event.type == BattleGameplayEventType::AttackSpawned
            || event.type == BattleGameplayEventType::ProjectileHit
            || event.type == BattleGameplayEventType::DamageApplied)
        {
            reveal(event.sourceUnitId);
            reveal(event.targetUnitId);
        }
    }
}

bool BattleSceneUnitStore::combatVisible(int unitId) const
{
    return requirePresentation(unitId).combatRevealFrames > 0;
}

BattlePostBattleSummary BattleSceneUnitStore::makePostBattleSummary(int battleResult) const
{
    assert(runtime_session_);
    return makePostBattleSummary(*runtime_session_, battleResult);
}

BattlePostBattleSummary BattleSceneUnitStore::makePostBattleSummary(
    const KysChess::Battle::BattleRuntimeSession& runtime, int battleResult)
{
    BattlePostBattleSummary summary;
    summary.outcome = runtime.runtime().result.outcome;
    summary.battleResult = battleResult;

    const auto append = [](const KysChess::Battle::BattleRuntimeUnit& source, std::vector<BattlePostBattleUnitSummary>& target)
    {
        BattlePostBattleUnitSummary unit;
        unit.identity = source.identity();
        unit.star = source.star;
        unit.tier = source.cost;
        unit.chessInstanceId = source.chessInstanceId;
        unit.hp = source.vitals.maxHp;
        unit.maxHp = source.vitals.maxHp;
        unit.attack = source.stats.attack;
        unit.defence = source.stats.defence;
        unit.speed = source.stats.speed;
        unit.weaponId = source.weaponId;
        unit.armorId = source.armorId;
        unit.skillNames = source.skillNames;
        unit.hpRemaining = source.vitals.hp;
        unit.maxHpRemaining = source.vitals.maxHp;
        unit.dead = !source.alive;
        target.push_back(std::move(unit));
    };

    for (const auto& unit : runtime.runtimeUnits())
    {
        if (unit.team == 0)
        {
            append(unit, summary.allies);
        }
        else if (unit.team == 1)
        {
            append(unit, summary.enemies);
        }
    }
    return summary;
}
