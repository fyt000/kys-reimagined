#ifndef KYS_SRC_BATTLE_BATTLE_HIT_RESOLVER_H
#define KYS_SRC_BATTLE_BATTLE_HIT_RESOLVER_H

#include "../ChessBattleEffectTypes.h"
#include "../Point.h"
#include "BattleAttackSystem.h"
#include "BattleDamageQueue.h"
#include "BattleOperation.h"
#include "BattleLogEvent.h"
#include "BattlePresentationStyle.h"
#include "BattleUnitValues.h"

#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

class BattleRuntimeRandom;
class BattleRuntimeUnits;
struct BattleRuntimeUnit;

struct BattleAutoUltimateCommand
{
    int unitId{};
    bool consumeMp = false;
    bool announce = false;
    bool reportSubmission = false;
};

struct BattleKnockbackCommand
{
    int targetUnitId{};
    Pointf direction;
    double distance = 0.0;
    int lockFrames = 1;
    ForceMoveDirection semanticDirection = ForceMoveDirection::AwayFromSource;
    bool ignoreUnitCollision = false;
    std::optional<EffectSourceBinding> effectSource;
};

struct BattleAreaProjectileFollowUp
{
    BattleCastProvenance cast;
    std::optional<BattleAttackProvenance> sourceAttack;
    CastWorkToken expansionWork;
    bool ownsRootCast = false;
    int radiusUnits{};
    int trackedTargetUnitId = -1;
    int maxTargets{};
    BattleAttackPayload projectile{BattleAttackDelivery::Projectile,
        BattleProjectilePayloadKind::ScriptedDamage, BattleAttackReflectionLineageKind::Ordinary};
    std::string logText;
};

struct BattleKnockbackProcDescriptor
{
    double chancePct{};
    int luckChancePct{};
    ForceMoveAction action;
};

struct BattleNearbyTrackingProcDescriptor
{
    double chancePct{};
    int luckChancePct{};
    NearbyTrackingAttackBehavior behavior;
};

struct BattleHitDamageModifier
{
    DamageModifierOperation operation{};
    int amount{};
    int stackCount = 1;
};

struct BattleHitDamageStages
{
    std::vector<BattleHitDamageModifier> beforeDefense;
    std::vector<BattleHitDamageModifier> afterDefense;
    std::vector<BattleHitDamageModifier> final;

    void add(DamageModifierStage stage, BattleHitDamageModifier modifier)
    {
        switch (stage)
        {
        case DamageModifierStage::BeforeDefense: beforeDefense.push_back(modifier); break;
        case DamageModifierStage::AfterDefense: afterDefense.push_back(modifier); break;
        case DamageModifierStage::Final: final.push_back(modifier); break;
        }
    }
};

struct BattleHitResolutionInput
{
    bool ignoreFacing{};
    bool impactStun = true;
    int volumeReductionPct{};
    Pointf attackerPosition;
    Pointf defenderPosition;
    Pointf defenderFacing;
    int defenderMaxHp{};
    int attackerLuck{};
    int defenderLuck{};
    int attackerActProperty{};
    int defenderActProperty{};
    int resolvedBaseDamage{};
    int attackerCriticalChancePct = 0;
    int attackerCriticalMultiplierPct = 150;
    bool forceCritical = false;
    int defenderProjectileReflectChancePct = 0;
    int defenderSkillReflectPercent = 0;
    BattleHitDamageStages outgoing;
    BattleHitDamageStages incoming;
    int randomDamageVariance = 0;
    std::vector<BattleKnockbackProcDescriptor> knockbackProcs;
    std::vector<BattleNearbyTrackingProcDescriptor> nearbyTrackingProcs;
    std::vector<ProjectileBounceAttackBehavior> bounceProcs;

    BattleFixed shapeDamage(const BattleAttackHit& event) const;
};

struct BattleHitResolutionResult
{
    std::vector<BattlePendingDamageIntent> damage;
    std::vector<BattleKnockbackCommand> knockbacks;
    std::vector<BattleNearbyTrackingProcDescriptor> tracking;
    std::vector<ProjectileBounceAttackBehavior> bouncePaths;
    std::vector<BattleLogEvent> logEvents;
    bool reflected{};
};

struct BattleProjectileFollowUpContext
{
    double projectileSpeed = 1.0;
    int minimumProjectileFrames = 20;
    int nearbyProjectileFramePadding = 18;
    int areaProjectileFramePadding = 15;
    double areaSpawnDistance = 54.0;
};

std::pmr::vector<BattleAttackSpawnRequest> nearbyProjectiles(
    const BattleAttackHit& hit,
    const NearbyTrackingAttackBehavior& behavior,
    const BattleProjectileFollowUpContext& context,
    const BattleRuntimeUnits& units,
    std::pmr::memory_resource* memory = std::pmr::get_default_resource());

std::pmr::vector<BattleAttackSpawnRequest> areaProjectiles(
    const BattleAreaProjectileFollowUp& followUp,
    const BattleProjectileFollowUpContext& context,
    const BattleRuntimeUnits& units,
    std::pmr::memory_resource* memory = std::pmr::get_default_resource());

class BattleHitResolver
{
public:
    BattleHitResolutionResult resolve(
        const BattleAttackHit& event,
        const BattleHitResolutionInput& input,
        BattleRuntimeRandom& random) const;
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_HIT_RESOLVER_H
