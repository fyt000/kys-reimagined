#include "BattleEffectAttackCastSystem.h"

#include "BattleMath.h"
#include "BattleRuntimeState.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <ranges>
#include <tuple>

namespace KysChess::Battle
{

namespace
{

using OrderedEffectCommands = std::pmr::vector<const EffectCommand*>;

bool sameActionGroup(const EffectCommand& lhs, const EffectCommand& rhs)
{
    const auto& a = lhs.metadata;
    const auto& b = rhs.metadata;
    return a.binding == b.binding && a.ruleId == b.ruleId && a.event == b.event
        && a.ruleOrder == b.ruleOrder && a.actionOrder == b.actionOrder;
}

std::optional<Pointf> targetPosition(const BattleCastInput& input, int unitId)
{
    if (unitId == input.target.id) return input.target.motion.position;
    for (const auto& candidate : input.state.units.live())
    {
        if (candidate.id == unitId && candidate.team != input.unit.team)
            return candidate.motion.position;
    }
    return std::nullopt;
}

double spreadAngleRadians(const AttackPattern& pattern, int index, int count)
{
    assert(index >= 0 && index < count);
    if (pattern.kind == AttackPatternKind::Flanks)
    {
        // Flank projectiles avoid the 0-degree main projectile axis, alternating outward left/right with an odd final shot on the negative side.
        const int pairCount = (count + 1) / 2;
        const int pairIndex = index / 2 + 1;
        const double magnitudeDegrees = pattern.spreadDegrees
            * static_cast<double>(pairIndex) / (pairCount * 2);
        const double offsetDegrees = index % 2 == 0
            ? -magnitudeDegrees
            : magnitudeDegrees;
        return offsetDegrees * BattlePi / 180.0;
    }
    if (pattern.kind != AttackPatternKind::Fan || count == 1)
    {
        return 0.0;
    }
    const double offsetDegrees = -pattern.spreadDegrees / 2.0
        + static_cast<double>(index) * pattern.spreadDegrees / (count - 1);
    return offsetDegrees * BattlePi / 180.0;
}

std::size_t prototypeIndex(std::span<const BattleAttackSpawnRequest> attacks)
{
    const auto main = std::ranges::find_if(attacks, [](const BattleAttackSpawnRequest& attack)
    {
        return attack.provenance.mainHit;
    });
    return main == attacks.end()
        ? 0
        : static_cast<std::size_t>(std::distance(attacks.begin(), main));
}

// A selected target's command also carries its resolved source and damage.
OrderedEffectCommands selectedProjectiles(std::span<const EffectCommand* const> group,
    const ModifyAttackEffectCommand& action, int primaryTarget, std::pmr::memory_resource* memory)
{
    OrderedEffectCommands selected(memory);
    if (action.targets != AttackTargetPolicy::SelectedTargets) return selected;
    for (const auto* command : group)
    {
        const int id = command->metadata.targetUnitId;
        if (id < 0 || (action.pattern.kind == AttackPatternKind::EchoNearestOthers && id == primaryTarget))
            continue;
        if (std::ranges::any_of(selected, [id](const auto* other) { return other->metadata.targetUnitId == id; }))
            continue;
        selected.push_back(command);
        if (static_cast<int>(selected.size()) == action.pattern.projectileCount) break;
    }
    return selected;
}

void aimProjectile(BattleAttackSpawnRequest& attack, const BattleCastInput& input,
    const EffectCommand& command, const ModifyAttackEffectCommand& action)
{
    auto& launch = attack.initial;
    if (action.source)
    {
        launch.attackSourceUnitId = action.source->unitId;
        launch.position = action.source->position;
    }
    if (action.targets == AttackTargetPolicy::Preserve) return;
    if (action.targets == AttackTargetPolicy::SamePoint)
    {
        launch.preferredTargetUnitId = -1;
        launch.requirePreferredTarget = false;
        return;
    }

    if (command.metadata.targetUnitId >= 0)
        launch.preferredTargetUnitId = command.metadata.targetUnitId;
    else if (launch.preferredTargetUnitId < 0)
        launch.preferredTargetUnitId = input.target.id;
    launch.primaryTargetUnitId = launch.preferredTargetUnitId;
    launch.requirePreferredTarget = true;
    const auto position = targetPosition(input, launch.preferredTargetUnitId);
    const double speed = launch.velocity.norm();
    if (!position || speed <= input.state.castConfig.minimumFacingNorm) return;
    const auto direction = *position - launch.position;
    if (direction.norm() > input.state.castConfig.minimumFacingNorm)
        launch.velocity = normalizedTo(direction, speed, input.state.castConfig.minimumFacingNorm);
}

void applyPatternGeometry(
    BattleAttackSpawnRequest& attack,
    const ModifyAttackEffectCommand& action,
    int projectileIndex,
    int projectileCount,
    const BattleCastInput& input)
{
    if (action.pattern.kind == AttackPatternKind::Fan
        || action.pattern.kind == AttackPatternKind::Flanks)
    {
        const double speed = attack.initial.velocity.norm();
        if (speed > input.state.castConfig.minimumFacingNorm)
        {
            auto& launch = attack.initial;
            const double angle = spreadAngleRadians(action.pattern, projectileIndex, projectileCount);
            if (action.pattern.flankSpawnOffsetUnits > 0)
            {
                const auto origin = action.source ? action.source->position : input.position;
                const double offset = std::copysign(action.pattern.flankSpawnOffsetUnits, angle);
                const Pointf perpendicular{-launch.velocity.y, launch.velocity.x, 0.0f};
                launch.position = origin + rotateBattlePoint(launch.position - origin, angle)
                    + normalizedTo(perpendicular, offset, input.state.castConfig.minimumFacingNorm);
            }
            launch.velocity = rotateBattlePoint(launch.velocity, angle);
        }
    }

    const int delayOrdinal = action.pattern.kind == AttackPatternKind::SamePointSequence
        ? projectileIndex + 1
        : projectileIndex;
    attack.spawnDelayFrames += delayOrdinal * action.pattern.intervalFrames;
}

void applyDamageAndClearing(BattleAttackPayload& launch, const EffectCommand& command)
{
    const auto& action = std::get<ModifyAttackEffectCommand>(command.value);
    launch.projectileClearRadiusPct = std::max(launch.projectileClearRadiusPct, action.projectileClearRadiusPct);
    if (action.damageOverride && *action.damageOverride > 0)
    {
        // Fixed damage is paid once per contact. Inherited hits would repeat the full amount.
        launch.additionalHitStrengthPcts.clear();
        launch.sharedMeleeSplashCount = 0;
        launch.scriptedDamage = *action.damageOverride;
        launch.scriptedDamageSource = command.metadata.binding;
        launch.payloadClass = BattleProjectilePayloadKind::ScriptedDamage;
    }
    launch.scaleStrength(action.strengthPct);
    if (action.damageKind) launch.damageKind = *action.damageKind;
}

void applyAttackPayload(BattleAttackSpawnRequest& attack, const EffectCommand& command,
    int sharedHitGroupId, bool rootAttack, BattleAttackOriginKind origin, std::optional<BattleAttackId> parentAttackId,
    BattleAttackPayload* rootReplacement)
{
    const auto& action = std::get<ModifyAttackEffectCommand>(command.value);
    if (action.through) attack.initial.through = *action.through;
    if (action.tracking) attack.initial.track = *action.tracking;
    applyDamageAndClearing(attack.initial, command);
    // Apply the same modifiers to each form's own base strength, without copying its delivery.
    if (rootAttack && rootReplacement) applyDamageAndClearing(*rootReplacement, command);

    auto& provenance = attack.provenance;
    provenance.propagation = action.propagation;
    provenance.origin = origin;
    provenance.parentAttackId = parentAttackId;
    provenance.rootAttack = rootAttack;
    provenance.mainHit = action.mainHit;
    provenance.sharedHitGroupId = sharedHitGroupId;
}

void applyCommandGroup(
    const BattleCastInput& input,
    std::pmr::vector<BattleAttackSpawnRequest>& attacks,
    std::span<const EffectCommand* const> group,
    std::optional<BattleAttackId> sourceAttackId, BattleAttackPayload* rootReplacement)
{
    const auto& firstCommand = *group.front();
    const auto& action = std::get<ModifyAttackEffectCommand>(firstCommand.value);
    assert(action.pattern.projectileCount > 0);
    assert(action.pattern.intervalFrames >= 0);
    assert(action.strengthPct >= 0);
    assert(action.sameTargetHitLimit >= 0);
    assert(input.state.effectIntegration.nextSharedHitGroupId > 0);

    if (attacks.empty() && !action.independentProjectile) return;
    if (action.pattern.kind == AttackPatternKind::Preserve && !action.addToBaseAttack)
    {
        const int groupId = action.sameTargetHitLimit == 1 ? input.state.effectIntegration.nextSharedHitGroupId++ : 0;
        for (auto& attack : attacks)
        {
            aimProjectile(attack, input, firstCommand, action);
            applyAttackPayload(attack, firstCommand, groupId, attack.provenance.rootAttack,
                BattleAttackOriginKind::CastDerived, std::nullopt, rootReplacement);
        }
        return;
    }

    const auto mainIndex = prototypeIndex(attacks);
    auto prototype = action.independentProjectile
        ? BattleAttackSpawnRequest{BattleAttackPayload(BattleAttackDelivery::Projectile,
            BattleProjectilePayloadKind::Combat, BattleAttackReflectionLineageKind::Ordinary)}
        : attacks[mainIndex];
    if (action.pattern.kind == AttackPatternKind::Fan && prototype.initial.delivery == BattleAttackDelivery::Contact)
    {
        if (action.addToBaseAttack)
        {
            attacks[mainIndex].initial.sharedMeleeSplashCount += action.pattern.projectileCount;
            return;
        }
        prototype.initial.additionalHitStrengthPcts.clear();
        applyPatternGeometry(prototype, action, 0, 1, input);
        applyAttackPayload(prototype, firstCommand, 0, prototype.provenance.rootAttack,
            BattleAttackOriginKind::CastDerived, prototype.provenance.parentAttackId, rootReplacement);
        prototype.initial.sharedMeleeSplashCount += action.pattern.projectileCount - 1;
        attacks.clear();
        attacks.push_back(std::move(prototype));
        return;
    }
    const int primaryTarget = prototype.initial.preferredTargetUnitId >= 0
        ? prototype.initial.preferredTargetUnitId : input.target.id;
    const auto selected = selectedProjectiles(group, action, primaryTarget, attacks.get_allocator().resource());
    int projectileCount = action.pattern.projectileCount;
    if (action.targets == AttackTargetPolicy::SelectedTargets)
        projectileCount = static_cast<int>(selected.size());
    if (projectileCount == 0) return;

    const int sharedHitGroupId = action.sameTargetHitLimit == 1
        ? input.state.effectIntegration.nextSharedHitGroupId++
        : 0;
    const auto parentAttackId = sourceAttackId ? sourceAttackId : prototype.provenance.parentAttackId;
    const auto origin = action.pattern.kind == AttackPatternKind::EchoNearestOthers
        ? BattleAttackOriginKind::Echo
        : BattleAttackOriginKind::CastDerived;

    if (!action.addToBaseAttack) attacks.clear();
    attacks.reserve(attacks.size() + projectileCount);
    for (int projectileIndex = 0; projectileIndex < projectileCount; ++projectileIndex)
    {
        auto attack = prototype;
        // Each fan blade and flank projectile resolves independently without copying the main projectile's additional hits.
        if (action.pattern.kind == AttackPatternKind::Flanks || action.pattern.kind == AttackPatternKind::Fan)
        {
            attack.initial.additionalHitStrengthPcts.clear();
            attack.initial.sharedMeleeSplashCount = 0;
        }
        const bool preservesPrototypeReservation = !action.addToBaseAttack
            && projectileIndex == 0;
        if (!preservesPrototypeReservation)
        {
            attack.provenance = {};
            attack.castWork = {};
        }

        const auto& command = selected.empty() ? firstCommand : *selected[projectileIndex];
        const auto& projectileCommand = std::get<ModifyAttackEffectCommand>(command.value);
        if (projectileCommand.independentProjectile)
        {
            const auto& projectile = *projectileCommand.independentProjectile;
            // Independent prototypes do not inherit melee, bounce, bleed, or delay properties from the triggering cast.
            assert(projectileCommand.source);
            attack.initial.potencySnapshot.emplace(
                projectileCommand.source->attack, projectile.magicPower);
            attack.initial.operationType = BattleOperationType::RangedProjectile;
            attack.initial.visualEffectId = projectile.visualEffectId;
            attack.initial.totalFrame = projectile.lifetimeFrames;
            attack.initial.velocity = {static_cast<float>(projectile.speed), 0.0f, 0.0f};
            attack.initial.suppressNearbyTrackingProjectileProc = true;
        }
        aimProjectile(attack, input, command, projectileCommand);
        applyPatternGeometry(attack, projectileCommand, projectileIndex, projectileCount, input);
        if (action.pattern.kind == AttackPatternKind::Fan && action.targets == AttackTargetPolicy::Preserve)
        {
            attack.initial.preferredTargetUnitId = -1;
            attack.initial.requirePreferredTarget = false;
        }
        applyAttackPayload(attack, command, sharedHitGroupId,
            preservesPrototypeReservation && prototype.provenance.rootAttack, origin, parentAttackId, rootReplacement);
        attacks.push_back(std::move(attack));
    }
}

}  // namespace

void BattleEffectAttackCastSystem::applyAttackCommands(const BattleCastInput& input,
    std::pmr::vector<BattleAttackSpawnRequest>& attacks, std::span<const EffectCommand> commands,
    std::optional<BattleAttackId> sourceAttackId, BattleAttackPayload* rootReplacement)
{
    // Attack modifications follow binding order, even across different sources.
    OrderedEffectCommands ordered(attacks.get_allocator().resource());
    for (const auto& command : commands)
    {
        const auto* attack = std::get_if<ModifyAttackEffectCommand>(&command.value);
        if (attack && std::holds_alternative<std::monostate>(attack->runtimeBehavior))
            ordered.push_back(&command);
    }
    // Equal actions keep selector order, including randomized ties.
    std::ranges::stable_sort(ordered, {}, [](const EffectCommand* command)
    {
        const auto& key = command->metadata;
        return std::tie(key.ruleOrder, key.actionOrder);
    });
    for (std::size_t begin = 0; begin < ordered.size();)
    {
        std::size_t end = begin + 1;
        while (end < ordered.size()
            && sameActionGroup(*ordered[begin], *ordered[end]))
        {
            ++end;
        }
        applyCommandGroup(input, attacks, std::span(ordered).subspan(begin, end - begin), sourceAttackId, rootReplacement);
        begin = end;
    }
}

}  // namespace KysChess::Battle
