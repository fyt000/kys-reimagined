#include "BattleCoreActions.h"
#include "BattleSynergies.h"
#include "BattleRuntimeState.h"
#include "../ChessVfxIds.h"
#include "BattleCoreEffects.h"
#include "BattleAreaEffectSystem.h"
#include "BattleAttackForm.h"
#include "BattleCombatIntent.h"
#include "BattleEffectAttackCastSystem.h"
#include "BattleEffectEventBridge.h"
#include "BattleFrameContext.h"
#include "BattleGeometry.h"
#include "BattleLogSegments.h"
#include "BattleMath.h"
#include "BattleMovementPhysics.h"
#include "BattleResourceRules.h"
#include "BattleRuntimeEffects.h"
#include <algorithm>
#include <array>
#include <ranges>
#include <cassert>
#include <cstddef>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

namespace
{

struct BattleCopiedAttackDefinitionRequest
{
    int definitionOwnerUnitId = -1;
    EffectSourceBinding binding;
};

struct RuntimeCastPolicies
{
    const CastDeliveryAction* rangeOverride{};
    int travelPct = 100;
    int extraProjectiles{};
    bool dashAttack{};
    bool blinkAttack{};
    int returnBlinkFrames{};

    int openingBlink(const BattleRuntimeUnitRecord& unit) const
    {
        return unit.usedReturnBlink ? 0 : returnBlinkFrames;
    }
};

RuntimeCastPolicies runtimeCastPolicies(const BattleRuntimeState& state, const BattleCastProvenance& cast)
{
    RuntimeCastPolicies result;
    state.effectRules.visitCastTraits(EffectEvent::CastPlanned, cast, [&](const EffectRule& rule)
    {
        const auto& action = std::get<CastDeliveryAction>(rule.actions.front());
        if (!result.rangeOverride && action.rangeMode && action.rangeMode != CastRangeMode::Preserve)
            result.rangeOverride = &action;
        if (action.travelPct > 0) result.travelPct = result.travelPct * action.travelPct / 100;
        result.extraProjectiles += action.additionalProjectiles;
        result.dashAttack |= action.mobility == CastMobilityPolicy::DashAttack;
        result.blinkAttack |= action.mobility == CastMobilityPolicy::BlinkAttack;
        result.returnBlinkFrames = std::max(result.returnBlinkFrames, action.returnBlinkFrames);
    });
    return result;
}

RuntimeCastPolicies runtimeCastPoliciesForSkill(const BattleRuntimeState& state,
    const BattleRuntimeUnit& unit, int magicId, bool ultimate)
{
    assert(magicId >= 0);
    return runtimeCastPolicies(state, CoreDetail::plannedEffectCastProvenance(unit.id, magicId, ultimate));
}

// Resolve both events before applying either batch. Ultimate effects can
// modify the projectiles produced by the attack-committed rules.
std::array<EffectCommands, 2> committedEffects(const BattleCastInput& input, CastEventData event,
    BattleFrameVector<BattleAttackSpawnRequest>& requests, bool scheduledMpBarRelease = false,
    BattleAttackPayload* rootReplacement = nullptr)
{
    auto& state = input.state;
    const auto dispatch = [&](EffectEvent kind)
    {
        return dispatchEffects(state, CoreDetail::nextEffectEventHeader(state, input.unit.id), kind, event);
    };
    std::array<EffectCommands, 2> effects;
    event.scheduledMpBarRelease = scheduledMpBarRelease;
    effects[0] = dispatch(EffectEvent::AttackCommitted);
    if (event.provenance.ultimate)
    {
        effects[1] = dispatch(EffectEvent::UltimateCommitted);
    }
    for (const auto& batch : effects)
        BattleEffectAttackCastSystem::applyAttackCommands(input, requests, batch, {}, rootReplacement);
    return effects;
}

double runtimeBattleBlinkReach(const BattleCastSkillState& skill, const BattleRuntimeState& state)
{
    if (skill.form == BattleAttackForm::Melee) return skill.melee.blinkReachUnits;
    if (skill.form == BattleAttackForm::Ring) return skill.reach;
    const double reach = state.castGeometry.projectileSpawnOffset + skill.travelUnits;
    return std::min(state.movement.config.maxRangedReach, reach - 10.0);
}

struct UpcomingCast
{
    const BattleCastSkillState* skill{};
    RuntimeCastPolicies policies;
};

enum class ScheduledCast { Normal, FullMp, Transmitted };

ScheduledCast scheduledCast(const BattleRuntimeUnitRecord& unit)
{
    if (unit.actionPlan->ultimateSkill.id < 0) return ScheduledCast::Normal;
    if (unit.vitals.mp == unit.vitals.maxMp) return ScheduledCast::FullMp;
    return unit.status.has(BattleStatusKind::TransmittedPower) ? ScheduledCast::Transmitted : ScheduledCast::Normal;
}

UpcomingCast upcomingCast(const BattleRuntimeState& state, const BattleRuntimeUnitRecord& unit)
{
    const auto& plan = unit.actionPlan;
    if (!plan) return {};
    const bool ultimate = scheduledCast(unit) != ScheduledCast::Normal;
    const auto& skill = ultimate ? plan->ultimateSkill : plan->normalSkill;
    if (skill.id < 0) return {};
    return {&skill, runtimeCastPoliciesForSkill(state, unit, skill.id, ultimate)};
}

BattleSkillDeliverySettings deliveryFor(const BattleCastSkillState& seed, const RuntimeCastPolicies& policies)
{
    return battleSkillDeliverySettings(seed.form, seed.travelUnits, seed.projectileSpeedMultiplierPct,
        policies.rangeOverride);
}

double skillReach(const BattleRuntimeState& state, const BattleSkillDeliverySettings& delivery)
{
    return battleAttackReach(delivery.form, delivery.travelUnits, state.movement.config,
        state.castGeometry, state.attacks.tagConfig, state.attacks.hitRadius);
}

void resolveSkill(BattleCastInput& input, const RuntimeCastPolicies& policies)
{
    const auto& state = input.state;
    auto& skill = input.skill;
    const auto delivery = deliveryFor(skill, policies);
    if (policies.rangeOverride && policies.rangeOverride->rangeMode == CastRangeMode::Melee)
        skill.melee = {};
    skill.form = delivery.form;
    skill.travelUnits = delivery.travelUnits;
    skill.projectileSpeedMultiplierPct = delivery.projectileSpeedPct;
    skill.travelPct = policies.travelPct;
    skill.actProperty = input.unit.proficiency(skill.magicType, skill.actProperty);
    skill.reach = skillReach(state, delivery);
    skill.blinkReach = runtimeBattleBlinkReach(skill, state);
}

RuntimeCastPolicies refreshMobility(BattleCastInput& input, const BattleCastProvenance& provenance)
{
    const auto policies = runtimeCastPolicies(input.state, provenance);
    input.dashAttackEnabled = policies.dashAttack;
    input.blinkAttackEnabled = policies.blinkAttack;
    return policies;
}

Pointf positionForRuntimeGridCell(const BattleRuntimeState& state, int x, int y)
{
    const int coordCount = state.gridTransform.coordCount;
    const double tileWidth = state.gridTransform.tileWidth;
    assert(coordCount > 0);
    assert(tileWidth > 0.0);
    return {
        static_cast<float>(-y * tileWidth + x * tileWidth + coordCount * tileWidth),
        static_cast<float>(y * tileWidth + x * tileWidth),
        0.0f,
    };
}

struct Blink
{
    const BattleRuntimeUnit& target;
    bool weakest{};
    Point grid;
    Pointf position;
};

// Walk cells in stable grid order, keeping the first cell on a tie.
template<class Score>
std::optional<Point> bestBlinkCell(const BattleRuntimeState& state, int casterId,
    std::pmr::memory_resource* memory, Score score)
{
    const int size = state.gridTransform.coordCount;
    std::pmr::vector<unsigned char> occupied(size * size, 0, memory);
    for (const auto& unit : state.units.live())
    {
        const int x = unit.grid.x, y = unit.grid.y;
        if (unit.id != casterId && x >= 0 && y >= 0 && x < size && y < size)
            occupied[x * size + y] = 1;
    }
    std::optional<Point> best;
    std::optional<decltype(score(Pointf{}))> bestScore;
    for (int x = 0; x < size; ++x)
        for (int y = 0; y < size; ++y)
        {
            if (occupied[x * size + y]) continue;
            if (!state.movement.terrain.empty() && !state.movement.terrain.isWalkable(x, y)) continue;
            const auto value = score(positionForRuntimeGridCell(state, x, y));
            if (!bestScore || value < *bestScore)
            {
                best = Point{x, y};
                bestScore = value;
            }
        }
    return best;
}

std::optional<Blink> chooseOpeningBlink(const BattleCastInput& input, std::pmr::memory_resource* memory)
{
    const auto& state = input.state;
    const double radius = state.attacks.tagConfig.ring.ultimateRadiusUnits * input.skill.travelPct / 100.0;
    auto enemies = state.units.enemiesOf(input.unit.team);
    const auto cell = bestBlinkCell(state, input.unit.id, memory, [&](Pointf position)
    {
        int hits = 0;
        double total = 0;
        for (const auto& enemy : enemies)
        {
            if (!battleWithinRadius(position, enemy.motion.position, radius)) continue;
            ++hits;
            total += battleDistance2d(position, enemy.motion.position);
        }
        return std::pair{-hits, total};
    });
    if (!cell) return std::nullopt;
    const auto position = positionForRuntimeGridCell(state, cell->x, cell->y);
    const auto& target = *std::ranges::min_element(enemies, {},
        [&](const auto& unit) { return std::pair{battleDistanceSquared2d(position, unit.motion.position), unit.id}; });
    // If every reachable cell scored zero hits, cast in place and keep the blink.
    if (!battleWithinRadius(position, target.motion.position, radius)) return std::nullopt;
    return Blink{target, false, *cell, position};
}

void teleport(BattleFrameContext& frame, BattleRuntimeUnitRecord& record, Point grid, Pointf position, Pointf facing)
{
    record.movement.reservation.reset();
    record.motion.velocity = {};
    record.motion.acceleration = {};
    record.motion.position = position;
    record.grid = grid;
    record.motion.facing = facing;
    ++frame.output.blinkSoundCount;
}

void returnFromBlink(BattleRuntimeState& state, BattleFrameContext& frame, BattleRuntimeUnitRecord& record)
{
    const auto home = *record.blinkReturn;
    record.blinkReturn.reset();
    const auto cell = bestBlinkCell(state, record.id, &frame.memory,
        [&](Pointf position) { return battleDistanceSquared2d(home.position, position); });
    if (!cell) return;
    const auto position = cell->x == home.grid.x && cell->y == home.grid.y
        ? home.position : positionForRuntimeGridCell(state, cell->x, cell->y);
    frame.output.visualEvents.push_back({.type = BattleVisualEventType::BlinkReturn,
        .sourceUnitId = record.id, .durationFrames = 9, .position = record.motion.position,
        .velocity = record.motion.facing, .travelTarget = position});
    teleport(frame, record, *cell, position, home.facing);
}

std::optional<Blink> chooseBlink(BattleCastInput& input, int targetRoll, int cellRoll,
    std::pmr::memory_resource* memory)
{
    if (!input.blinkAttackEnabled) return std::nullopt;
    auto& state = input.state;
    auto& caster = input.unit;
    const bool weakest = caster.blinkTargetsWeakest;
    std::pmr::vector<const BattleRuntimeUnit*> enemies(memory);
    const BattleRuntimeUnit* target = nullptr;
    double weakestHealth{};
    for (const auto& enemy : state.units.enemiesOf(caster.team))
    {
        enemies.push_back(&enemy);
        if (!weakest || enemy.invincible > 0) continue;
        const auto health = enemy.vitals.maxHp + enemy.stats.defence * state.castConfig.blinkWeakTargetDefWeight;
        if (!target || health < weakestHealth)
        {
            target = &enemy;
            weakestHealth = health;
        }
    }
    if (enemies.empty()) return std::nullopt;
    if (!target) target = enemies[targetRoll % enemies.size()];
    caster.blinkTargetsWeakest = !weakest;

    const auto center = target->motion.position;
    const double reach = input.skill.blinkReach > 0.0 ? input.skill.blinkReach : input.skill.reach;
    const int radius = std::max(1, static_cast<int>(reach / state.gridTransform.tileWidth) + 1);
    const int size = state.gridTransform.coordCount;
    const auto inside = [size](int x, int y) { return x >= 0 && y >= 0 && x < size && y < size; };
    std::pmr::vector<unsigned char> unavailable(size * size, 0, memory);
    for (const auto& record : state.units.live())
    {
        const auto grid = record.grid;
        if (inside(grid.x, grid.y)) unavailable[grid.x * size + grid.y] = 1;
    }

    // First visit across all enemy neighborhoods fixes the order used by the random roll.
    std::pmr::vector<Point> candidates(memory);
    for (const auto* enemy : enemies)
    {
        for (int x = enemy->grid.x - radius; x <= enemy->grid.x + radius; ++x)
        {
            for (int y = enemy->grid.y - radius; y <= enemy->grid.y + radius; ++y)
            {
                if (!inside(x, y) || unavailable[x * size + y]) continue;
                unavailable[x * size + y] = 1;
                if (!state.movement.terrain.empty() && !state.movement.terrain.isWalkable(x, y)) continue;
                if (battlePointSegmentWithinRadius(positionForRuntimeGridCell(state, x, y), center, center, reach))
                    candidates.push_back({ x, y });
            }
        }
    }
    if (candidates.empty()) return std::nullopt;
    const auto cell = candidates[cellRoll % candidates.size()];
    return Blink{ *target, weakest, cell, positionForRuntimeGridCell(state, cell.x, cell.y) };
}

void finishBlink(BattleFrameContext& frame, BattleRuntimeUnitRecord& record, const Blink& blink, bool move,
    int returnFrames, int currentFrame)
{
    if (move)
    {
        if (returnFrames)
        {
            record.blinkReturn = BattleBlinkReturn{record.grid, record.motion.position, record.motion.facing,
                currentFrame + returnFrames};
            record.invincible = std::max(record.invincible, returnFrames);
            frame.output.visualEvents.push_back({.type = BattleVisualEventType::BlinkDeparture,
                .sourceUnitId = record.id, .durationFrames = returnFrames,
                .position = record.motion.position, .velocity = record.motion.facing, .travelTarget = blink.position});
        }
        teleport(frame, record, blink.grid, blink.position,
            normalizedTo(blink.target.motion.position - blink.position, 1.0, 0.01));
    }
    BattleLogEvent log;
    log.type = BattleLogEventType::Status;
    log.sourceUnitId = record.id;
    log.targetUnitId = blink.target.id;
    log.segments = battleLogText(returnFrames ? "驚鴻一現" : blink.weakest ? "閃擊追殺" : "閃擊突襲", BattleLogTextTone::SkillName);
    frame.output.logEvents.push_back(std::move(log));
}

void cancelRuntimeAction(BattleRuntimeState& state, BattleRuntimeUnitRecord& record)
{
    if (const auto& pending = record.pendingCast)
        CoreDetail::cancelEffectRootCast(state, pending->effectCast);
    record.animation = {};
    record.pendingCast.reset();
}

int jitteredActionCastFrame(BattleRuntimeState& state, BattleOperationType operationType)
{
    const int baseCastFrame = state.castConfig.castFrames[battleOperationIndex(operationType)];
    const int jitterRadius = state.castConfig.castFrameJitterRadius;
    assert(jitterRadius >= 0);
    assert(baseCastFrame > jitterRadius);
    if (jitterRadius == 0)
    {
        return baseCastFrame;
    }
    return baseCastFrame
        + state.random.nextInt(jitterRadius * 2 + 1)
        - jitterRadius;
}

void appendSpiralProjectiles(const BattleCastInput& input, const EffectCommandMetadata& producer,
    const ExpandingSpiralAttackBehavior& spiral, BattleFrameVector<BattleAttackSpawnRequest>& attacks)
{
    assert(producer.binding.ownerUnitId == input.unit.id);
    assert(spiral.projectileCount > 0);
    const auto& source = input.unit;
    const int group = input.state.effectIntegration.nextSharedHitGroupId++;
    double speed = input.state.projectileFollowUps.projectileSpeed;
    for (const auto& request : attacks)
    {
        const double candidate = request.initial.derivedProjectileSpeed();
        if (candidate <= 0.01) continue;
        speed = candidate;
        break;
    }
    for (int i = 0; i < spiral.projectileCount; ++i)
    {
        auto& request = attacks.emplace_back(BattleAttackPayload(
            BattleAttackDelivery::Projectile, BattleProjectilePayloadKind::ScriptedControl,
            BattleAttackReflectionLineageKind::Ordinary));
        auto& payload = request.initial;
        input.skill.applyTo(payload);
        payload.attackSourceUnitId = source.id;
        payload.operationType = BattleOperationType::RangedProjectile;
        payload.visualEffectId = VFX_BLADE_PROJECTILE;
        payload.position = source.motion.position;
        payload.totalFrame = spiral.baseFrames + source.star * spiral.framesPerStar;
        payload.scriptedBleedStacks = spiral.bleedStacks;
        payload.scriptedBleedProducer = producer.statusSource();
        payload.through = true;
        request.provenance.rootAttack = false;
        request.provenance.mainHit = false;
        request.provenance.sharedHitGroupId = group;
        request.provenance.origin = BattleAttackOriginKind::CastDerived;
        request.provenance.propagation = CastPropagationPolicy::SourceHitRulesOnly;
        request.spiral = BattleSpiralMotion{
            .center = source.motion.position,
            .radiusGrowth = static_cast<float>(speed * 0.9),
            .angle = static_cast<float>(2.0 * BattlePi * i / spiral.projectileCount),
            .angularVelocity = 0.42f,
        };
    }
}

void registerCast(const BattleCastInput& input, const BattleCastStart& cast, BattleOperationType operation,
    std::span<BattleAttackSpawnRequest> requests, std::shared_ptr<const BattleAttackPayload> originalOpeningAttack = {})
{
    auto& state = input.state;
    CoreDetail::reserveEffectRootCastAttacks(state.castLifecycle, cast, requests);
    state.effectIntegration.casts.emplace(cast.provenance.castId, BattleEffectCastRuntimeContext{
        .originalTargetUnitId = input.target.id,
        .skill = input.skill,
        .operationType = operation,
        .originalOpeningAttack = std::move(originalOpeningAttack),
    });
}

void queueChildAttacks(const BattleCastInput& input, const BattleCastStart& child, BattleOperationType operation,
    std::span<BattleAttackSpawnRequest> requests)
{
    for (auto& request : requests)
    {
        request.provenance.propagation = child.provenance.propagation;
        request.provenance.origin = BattleAttackOriginKind::CastDerived;
    }
    registerCast(input, child, operation, requests);
    for (auto& request : requests)
        input.state.pending.queueAttack(std::move(request));
}

void queueCopiedAttack(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleCastProvenance& parent, int parentTargetId, const BattleCopiedAttackDefinitionRequest& request)
{
    assert(request.definitionOwnerUnitId != parent.sourceUnitId);
    const auto& owner = state.units.require(request.definitionOwnerUnitId);
    const auto& plan = owner.actionPlan;
    if (!owner.alive || !plan || plan->ultimateSkill.id < 0) return;
    auto& copier = state.units.require(parent.sourceUnitId);
    const auto* target = state.units.castTarget(copier, parentTargetId);
    if (!target) return;

    const auto& seed = plan->ultimateSkill;
    BattleCastInput input{state, copier, *target, seed, true};
    resolveSkill(input, runtimeCastPoliciesForSkill(state, copier, seed.id, true));
    const auto& skill = input.skill;
    const auto child = state.castLifecycle.beginCast({
        .sourceUnitId = copier.id,
        .magicId = skill.id,
        .ultimate = true,
        .origin = CastOriginKind::CopiedAttack,
        .propagation = CastPropagationPolicy::SuppressUltimateRules,
        .parentCastId = parent.castId,
    });
    const auto operation = skill.operation();
    auto requests = input.release(operation, &frame.memory);
    auto effects = committedEffects(input, {child.provenance, input.target.id}, requests);
    for (auto& batch : effects) frame.queueEffectCommands(std::move(batch));
    queueChildAttacks(input, child, operation, requests);
    frame.commitBarriers.push_back(child.commitBarrier);

    auto log = CoreDetail::makeEffectLogEvent(state, request.binding, owner.id, state.movement.frame);
    log.statusId = BattleStatusSemanticId::AttackCopied;
    log.skillId = skill.id;
    log.skillName = skill.name;
    log.segments = battleLogText("複製絕招：" + skill.name, BattleLogTextTone::SkillName);
    frame.output.logEvents.push_back(std::move(log));
    input.emitStart(frame, operation, false);
    if (skill.soundId >= 0) frame.output.attackSoundIds.push_back(skill.soundId);
}

void releaseRootCast(BattleFrameContext& frame, BattleCastInput& input, BattleOperationType operation,
    const BattlePendingCastAction& pending, std::vector<BattleAttackSpawnRequest>& attackSpawns,
    const BattleAutoUltimateCommand* automatic = nullptr)
{
    auto& state = input.state;
    auto& record = input.unit;
    const auto policies = refreshMobility(input, pending.effectCast.provenance);
    const int returnFrames = automatic ? 0 : policies.openingBlink(record);
    const auto opening = returnFrames ? chooseOpeningBlink(input, &frame.memory) : std::nullopt;
    std::shared_ptr<BattleAttackPayload> replacement;
    if (opening)
    {
        record.usedReturnBlink = true;
        if (input.skill.form != BattleAttackForm::Ring)
        {
            BattleCastInput wave{state, record, opening->target, input.skill, true, opening->position};
            wave.skill.form = BattleAttackForm::Ring;
            auto ring = wave.release(wave.skill.operation(), &frame.memory);
            replacement = std::make_shared<BattleAttackPayload>(std::move(ring.front().initial));
        }
    }
    auto requests = input.release(operation, &frame.memory);
    int mpDelta = input.ultimate ? -record.vitals.maxMp : state.castConfig.normalCastMpDelta;
    for (const auto& command : pending.plannedAttackEffectCommands)
    {
        const auto* cost = std::get_if<SetCastMpCostAction>(&command.value);
        if (!cost) continue;
        mpDelta = -cost->mpCost;
        // Fixed-cost casts propagate their skill rules to every initial projectile.
        for (auto& request : requests)
        {
            request.provenance.propagation = CastPropagationPolicy::SourceRules;
            request.provenance.origin = BattleAttackOriginKind::CastDerived;
        }
    }
    BattleEffectAttackCastSystem::applyAttackCommands(input, requests, pending.plannedAttackEffectCommands, {}, replacement.get());
    if (automatic)
    {
        input.emitStart(frame, operation, false);
        if (automatic->announce)
        {
            BattleLogEvent log;
            log.type = BattleLogEventType::Status;
            log.sourceUnitId = record.id;
            log.targetUnitId = record.id;
            log.segments = battleLogText(std::format("自動絕招·{}", input.skill.name), BattleLogTextTone::SkillName);
            frame.output.logEvents.push_back(std::move(log));
        }
    }

    auto event = CastEventData{pending.effectCast.provenance, input.target.id};
    // All effects of this ultimate share the same history, including borrowed ones.
    // Normal attacks, cancelled windups and child casts never spend it.
    if (input.ultimate)
        event.highestReceivedHit = std::exchange(record.damage.highestHitSinceLastUltimate, 0);
    // These draws are part of the replay sequence even when the corresponding effects are absent.
    const int targetRoll = state.random.nextInt(std::numeric_limits<int>::max());
    const int cellRoll = state.random.nextInt(std::numeric_limits<int>::max());
    state.random.nextInt(100); // Former cast-time bounce roll.
    const DelayedAlternateAttackBehavior* alternate{};
    state.effectRules.visitCastTraits(EffectEvent::AttackCommitted, event.provenance, [&](const EffectRule& rule)
    {
        const auto& behavior = std::get<ModifyAttackAction>(rule.actions.front()).runtimeBehavior;
        if (!alternate) alternate = &std::get<DelayedAlternateAttackBehavior>(behavior);
    });
    if (!automatic) record.motion.facing = input.facing();
    if (alternate)
    {
        const int actType = automatic ? record.actionPlan->normalSkill.magicType : input.skill.magicType;
        appendDualWieldFollowUp(input, *alternate, actType, requests);
    }
    const auto blink = returnFrames ? opening : chooseBlink(input, targetRoll, cellRoll, &frame.memory);
    if (blink)
    {
        retargetBlinkAttacks(input, blink->target, blink->position, requests);
        if (!automatic) input.position = blink->position;
    }
    if (input.skill.soundId >= 0) frame.output.attackSoundIds.push_back(input.skill.soundId);

    // Lock the payment method at windup, but leave the charge intact if the cast is cancelled.
    if (pending.usesTransmittedPower)
    {
        const auto spent = BattleStatusSystem::consume(record, BattleStatusKind::TransmittedPower);
        assert(spent);
        CoreDetail::appendStatusConsumptionLog(state, frame.output.logEvents, *spent, state.movement.frame);
    }
    const bool spendMp = automatic ? automatic->consumeMp : !pending.usesTransmittedPower;
    auto effects = committedEffects(input, event, requests, !automatic && spendMp, replacement.get());
    std::pmr::vector<BattleCopiedAttackDefinitionRequest> copies(&frame.memory);
    for (auto& batch : effects)
    {
        for (const auto& command : batch)
        {
            if (const auto* attack = std::get_if<ModifyAttackEffectCommand>(&command.value))
            {
                if (const auto* spiral = std::get_if<ExpandingSpiralAttackBehavior>(&attack->runtimeBehavior))
                    appendSpiralProjectiles(input, command.metadata, *spiral, requests);
            }
            else if (const auto* copy = std::get_if<CopyAttackDefinitionCommand>(&command.value))
            {
                for (int owner : copy->sourceUnitIds) copies.push_back({owner, command.metadata.binding});
            }
        }
        frame.queueEffectCommands(std::move(batch));
    }
    const auto main = std::ranges::find_if(requests, [](const auto& shot) { return shot.provenance.rootAttack; });
    if (replacement)
    {
        // Expand the original skill first, then keep its modified root for afterimages.
        assert(main != requests.end());
        std::swap(main->initial, *replacement);
    }
    const int target = main != requests.end() && main->initial.primaryTargetUnitId >= 0
        ? main->initial.primaryTargetUnitId : blink ? blink->target.id : input.target.id;
    if (input.ultimate && policies.extraProjectiles > 0)
    {
        // Use the final aim after blink and cast patterns. Only the original skill gets those patterns.
        BattleCastInput shots{state, record, state.units.require(target), input.skill, true,
            blink ? blink->position : input.position};
        shots.appendUltimateProjectiles(requests, policies.extraProjectiles);
    }
    registerCast(input, pending.effectCast, operation, requests, std::move(replacement));
    for (const auto& copy : copies)
        queueCopiedAttack(state, frame, pending.effectCast.provenance, input.target.id, copy);
    frame.commitBarriers.push_back(pending.effectCast.commitBarrier);
    attackSpawns.append_range(requests | std::views::as_rvalue);
    if (blink) finishBlink(frame, record, *blink, !automatic, returnFrames, state.movement.frame);
    record.operationCount = advanceOperationCountAfterCommittedCast(record.operationCount,
        input.ultimate, opening ? BattleOperationType::RangedProjectile : operation,
        state.castConfig.strengthenedMeleeOperationCountThreshold);
    if (spendMp) changeBattleMp(state, record, mpDelta);
    CoreDetail::releaseSynergies(state, frame, input, pending.effectCast.provenance, automatic != nullptr,
        target, blink ? blink->position : input.position);
    if (!automatic && !opening && input.dashAttackEnabled)
        record.slideRetreat = SlideRetreat{isCloseSlideForm(input.skill.form), input.skill.reach};
}

bool startCast(BattleRuntimeState& state, BattleFrameContext& frame, BattleRuntimeUnitRecord& record,
    const BattleRuntimeUnit& target, std::vector<BattleAttackSpawnRequest>& attackSpawns,
    const BattleAutoUltimateCommand* automatic)
{
    const auto& plan = *record.actionPlan;
    const auto scheduled = scheduledCast(record);
    const bool ultimate = automatic || scheduled != ScheduledCast::Normal;
    const auto& seed = ultimate ? plan.ultimateSkill : plan.normalSkill;
    if (seed.id < 0) return false;

    BattleCastInput input{state, record, target, seed, ultimate};
    BattlePendingCastAction pending;
    pending.targetUnitId = target.id;
    pending.usesTransmittedPower = !automatic && scheduled == ScheduledCast::Transmitted;
    pending.effectCast = CoreDetail::beginEffectRootCast(state.castLifecycle, record.id, seed.id, ultimate);
    pending.plannedAttackEffectCommands = dispatchEffects(state,
        CoreDetail::nextEffectEventHeader(state, record.id), EffectEvent::CastPlanned, CastEventData{pending.effectCast.provenance, input.target.id});

    // Planning may borrow another unit's rules for this cast only.
    const auto policies = refreshMobility(input, pending.effectCast.provenance);
    resolveSkill(input, policies);
    if (policies.openingBlink(record)) input.blinkAttackEnabled = true;
    if (automatic && input.skill.form != BattleAttackForm::Fan)
        input.skill.form = seed.form;
    const auto operation = automatic ? input.skill.operation() : input.selectOperation();
    if (operation == BattleOperationType::None)
    {
        CoreDetail::cancelEffectRootCast(state, pending.effectCast);
        return false;
    }
    if (automatic)
    {
        releaseRootCast(frame, input, operation, pending, attackSpawns, automatic);
        return true;
    }

    input.emitStart(frame, operation, ultimate && !plan.hasEquippedSkill);
    const int cooldown = battleActionCooldownFrames(state.castConfig, operation,
        effectAndAreaAdjustedSpeed(state, record.id, record.stats.speed), input.skill.actProperty,
        effectAdjustedAttribute(state, record.id, BattleAttribute::AttackSpeed, 0));
    record.motion.facing = input.facing();
    record.animation = {cooldown, cooldown, 0, input.skill.magicType, operation};
    pending.castFrame = jitteredActionCastFrame(state, operation);
    pending.skillPlan = std::move(input.skill);
    record.setPendingCast(std::move(pending));
    record.motion.movementDashSpreadFrames = 0;
    return true;
}

}  // namespace

namespace CoreDetail
{

void queueDodgeCounter(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAttackHit& hit, int powerPct)
{
    auto& defender = state.units.require(hit.unitId);
    const auto& attacker = state.units.require(hit.payload.attackSourceUnitId);
    if (!attacker.alive || attacker.team == defender.team || !defender.actionPlan
        || defender.actionPlan->normalSkill.id < 0) return;

    // A single cut at the attacker, independent of the defender's current windup, MP and cooldown.
    BattleCastInput input{state, defender, attacker, defender.actionPlan->normalSkill, false};
    input.skill.name = "探海斬蛟";
    input.skill.actProperty = defender.proficiency(input.skill.magicType, input.skill.actProperty);
    const auto counter = state.castLifecycle.beginCast({
        .sourceUnitId = defender.id,
        .magicId = input.skill.id,
        .origin = CastOriginKind::DodgeCounter,
        .propagation = CastPropagationPolicy::NoEffectRules,
    });
    constexpr auto operation = BattleOperationType::Melee;
    auto requests = input.release(operation, &frame.memory);
    auto& cut = requests.front().initial;
    cut.position = attacker.motion.position;
    cut.velocity = {};
    cut.track = false;
    cut.requirePreferredTarget = true;
    cut.strengthPct = powerPct;
    cut.totalFrame = state.castConfig.meleeHitTotalFrame;
    queueChildAttacks(input, counter, operation, requests);
    frame.commitBarriers.push_back(counter.commitBarrier);
    input.emitStart(frame, operation, false);
}

void queueFreeChildCast(BattleRuntimeState& state, BattleFrameContext& frame, const BattleCastLifecycleEvent& event,
    const BattleEffectCastRuntimeContext& parent, const EffectCommandMetadata& source)
{
    const auto& provenance = event.provenance;
    const auto child = state.castLifecycle.beginCast({
        .sourceUnitId = provenance.sourceUnitId,
        .magicId = parent.skill.id,
        .ultimate = provenance.ultimate,
        .origin = CastOriginKind::FreeRepeat,
        .propagation = CastPropagationPolicy::SuppressUltimateRules,
        .parentCastId = provenance.castId,
    });
    const int preferred = source.targetUnitId >= 0 ? source.targetUnitId : parent.originalTargetUnitId;
    auto& caster = state.units.require(provenance.sourceUnitId);
    const auto* target = state.units.castTarget(caster, preferred);
    if (!target)
    {
        state.castLifecycle.cancelPlannedCast(child, state.movement.frame);
        return;
    }

    BattleCastInput input{state, caster, *target, parent.skill, provenance.ultimate};
    auto requests = input.release(parent.operationType, &frame.memory);
    queueChildAttacks(input, child, parent.operationType, requests);
    auto log = makeEffectLogEvent(state, source.binding, target->id, state.movement.frame);
    log.statusId = BattleStatusSemanticId::FreeCast;
    log.skillId = input.skill.id;
    log.skillName = input.skill.name;
    log.segments = battleLogText("免費追加出招：" + input.skill.name, BattleLogTextTone::SkillName);
    frame.output.logEvents.push_back(std::move(log));
    state.castLifecycle.completeWork(child.commitBarrier);
}

bool applyKnockbackImpulse(
    BattleRuntimeState& state,
    const BattleKnockbackCommand& knockback)
{
    auto& record = state.units.require(knockback.targetUnitId);
    if (knockback.semanticDirection == ForceMoveDirection::AwayFromSource
        && upcomingCast(state, record).policies.dashAttack)
    {
        return false;
    }
    if (areaBlocksForcedMovement(state, knockback.targetUnitId, knockback.semanticDirection))
    {
        return false;
    }

    auto displacement = knockback.direction;
    if (displacement.norm() <= 0.01f || knockback.distance <= 0.0) return false;
    displacement.normTo(1.0f);
    displacement.normTo(static_cast<float>(knockback.distance));

    const auto frictionDistance = [&](int frames)
    {
        return state.movement.config.friction * (static_cast<double>(frames) * (frames - 1)) / 2.0;
    };

    // A second impulse adds the remaining displacement before solving for a new launch speed.
    auto& physics = record.motion;
    if (physics.knockbackFrames || physics.knockbackControlFrames)
    {
        const int frames = physics.knockbackFrames;
        const double distance = static_cast<double>(physics.velocity.norm()) * frames - frictionDistance(frames);
        Pointf remaining;
        if (distance > 0)
        {
            remaining = physics.velocity;
            remaining.normTo(static_cast<float>(distance));
        }
        displacement += remaining;
    }

    const int frames = std::max(physics.knockbackFrames, knockback.lockFrames);
    assert(frames > 0);
    displacement.normTo(static_cast<float>((displacement.norm() + frictionDistance(frames)) / frames));
    physics.velocity = displacement;
    physics.knockbackFrames = frames;
    physics.knockbackControlFrames = frames + 1;
    physics.knockbackIgnoresUnitCollision = knockback.ignoreUnitCollision;
    record.movement.reservation.reset();
    physics.movementDashFrames = 0;
    physics.actionDashFrames = 0;
    physics.actionDashVelocity = {};
    physics.postDashRetreatFrames = 0;
    physics.movementDashSpreadFrames = 0;
    return true;
}

void advanceActionFrameUnits(BattleRuntimeState& state, BattleFrameContext& frame)
{
    for (auto& record : state.units.all())
    {
        if (!record.alive)
        {
            record.blinkReturn.reset();
            cancelRuntimeAction(state, record);
            continue;
        }
        if (record.blinkReturn && state.movement.frame >= record.blinkReturn->frame)
            returnFromBlink(state, frame, record);
        auto& animation = record.animation;
        if (!animation.acting())
        {
            if (!record.actionPlan || !record.canAttack || animation.cooldown != 0 || record.controlled() || record.blinkReturn
                || record.motion.movementDashFrames > 0)
                continue;
            if (const auto* target = state.units.castTarget(record, record.movement.targetId))
                startCast(state, frame, record, *target, frame.spawns, nullptr);
            continue;
        }

        if (const auto& windup = record.pendingCast; windup && animation.actFrame == windup->castFrame)
        {
            const auto* target = state.units.castTarget(record, windup->targetUnitId);
            if (!target)
            {
                cancelRuntimeAction(state, record);
                continue;
            }
            auto pending = record.takePendingCast();
            const auto& provenance = pending.effectCast.provenance;
            BattleCastInput input{state, record, *target, std::move(pending.skillPlan), provenance.ultimate};
            releaseRootCast(frame, input, animation.operation, pending, frame.spawns);
        }

        ++animation.actFrame;
        if (animation.cooldown > 0 && animation.actType >= 0)
        {
            const auto index = battleOperationIndex(animation.operation);
            const auto& config = state.castConfig;
            if (animation.actFrame > config.castFrames[index] + config.recoveryFrames[index])
            {
                animation.operation = BattleOperationType::None;
                animation.actType = -1;
                record.pendingCast.reset();
            }
        }
    }
}

bool tryCommitAutoUltimate(BattleRuntimeState& state, BattleFrameContext& frame,
    const BattleAutoUltimateCommand& command, std::vector<BattleAttackSpawnRequest>& attackSpawns)
{
    auto& record = state.units.require(command.unitId);
    if (!record.alive || !record.actionPlan || record.actionPlan->ultimateSkill.id < 0)
        return false;
    const auto* target = state.units.castTarget(record);
    return target && startCast(state, frame, record, *target, attackSpawns, &command);
}

bool refreshMovementProfile(const BattleRuntimeState& state, BattleRuntimeUnitRecord& unit, BattleMovementUnit& plan)
{
    if (!unit.actionPlan) return false;
    const auto cast = upcomingCast(state, unit);
    if (!cast.skill)
    {
        unit.reach = state.movement.config.meleeAttackReach;
        unit.style = CombatStyle::Melee;
        return false;
    }
    const auto delivery = deliveryFor(*cast.skill, cast.policies);
    const auto reach = skillReach(state, delivery);
    unit.reach = reach > 0.0 ? reach : state.movement.config.meleeAttackReach;
    unit.style = delivery.form == BattleAttackForm::Melee ? CombatStyle::Melee : CombatStyle::Ranged;
    plan.closeSlide = cast.policies.dashAttack && isCloseSlideForm(delivery.form);
    plan.blink = cast.policies.blinkAttack || cast.policies.openingBlink(unit);
    // Hold the departure pose instead of walking towards the target during the windup.
    if (cast.policies.openingBlink(unit)) plan.immobilized = true;
    return cast.policies.dashAttack;
}

void cancelDeadRuntimeActions(BattleRuntimeState& state)
{
    for (auto& record : state.units.dead())
        cancelRuntimeAction(state, record);
}

double battleRuntimeUnitAttackSpeed(const BattleRuntimeState& state, int unitId)
{
    const auto& record = state.units.require(unitId);
    auto operation = BattleOperationType::Melee;
    int proficiency = 0;
    if (const auto& pending = record.pendingCast)
    {
        operation = record.animation.operation;
        proficiency = record.proficiency(pending->skillPlan.magicType, pending->skillPlan.actProperty);
    }
    else if (const auto cast = upcomingCast(state, record); cast.skill)
    {
        operation = battleSkillOperation(deliveryFor(*cast.skill, cast.policies).form);
        proficiency = record.proficiency(cast.skill->magicType, cast.skill->actProperty);
    }
    return battleEffectiveAttackSpeed(state.castConfig, operation,
        effectAndAreaAdjustedSpeed(state, unitId, record.stats.speed), proficiency,
        effectAdjustedAttribute(state, unitId, BattleAttribute::AttackSpeed, 0));
}

}  // namespace CoreDetail

}  // namespace KysChess::Battle
