#ifndef KYS_SRC_BATTLE_BATTLE_ATTACK_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_ATTACK_SYSTEM_H

#include "../ChessBattleEffectTypes.h"
#include "../Point.h"
#include "BattleAttackDelivery.h"
#include "BattleCastLifecycle.h"
#include "BattleCommonVfx.h"
#include "BattleDamageSystem.h"
#include "BattleOperation.h"

#include <cassert>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

inline constexpr int OptionalPreferredTargetUnitId = -1;

struct BattleRuntimeUnit;
class BattleRuntimeUnits;

struct BattleAttackPayload
{
    BattleAttackDelivery delivery;
    BattleProjectilePayloadKind payloadClass;
    BattleAttackReflectionLineageKind reflectionLineage;
    int attackSourceUnitId = -1;
    int jointCasterId = -1;
    int skillId = -1;
    std::string skillName;
    int skillHurtType = 0;
    int skillMagicType = 0;
    int skillEffectId = -1;
    std::optional<int> skillAttackerActProperty;
    int skillMagicPower = 0;
    // Steering may be cleared or redirected after release. Collateral checks keep the original aim.
    int primaryTargetUnitId = -1;
    int preferredTargetUnitId = OptionalPreferredTargetUnitId;
    bool requirePreferredTarget = false;
    int totalFrame = 1;
    bool track = false;
    bool through = false;
    BattleExecuteContact executeContact;
    int remainingBounces{};
    int bounceRange{};
    int bounceDamageReductionPerBouncePct = 25;
    int totalBounceFalloffPct{};
    int visualEffectId = -1;
    std::optional<BattleCommonVfx> commonVfx;
    BattleOperationType operationType = BattleOperationType::None;
    int scriptedDamage = 0;
    std::optional<EffectSourceBinding> scriptedDamageSource;
    bool scriptedDamageAppliesModifiers = false;
    bool scriptedDamageTriggersDefenseEffects = false;
    int scriptedStunFrames = 0;
    int scriptedBleedStacks = 0;
    std::optional<BattleStatusSource> scriptedBleedProducer;
    int projectileClearRadiusPct = 0;
    BattleAttackCastSubrequestKind castSubrequestKind = BattleAttackCastSubrequestKind::None;
    int roleAttackEchoActType = -1;
    int strengthPct = 100;
    // Built-in follow-up hits resolve on this contact. Extra projectiles have their own payloads.
    std::vector<int> additionalHitStrengthPcts;
    int sharedMeleeSplashCount{};
    BattleAttackForm attackForm{};
    Pointf travelOrigin;
    float fanLaunchOffset{};
    bool suppressNearbyTrackingProjectileProc = false;
    BattleDamageKind damageKind = BattleDamageKind::Physical;
    std::optional<BattleAttackPotencySnapshot> potencySnapshot;
    Pointf position;
    Pointf velocity;
    std::optional<double> skillProjectileSpeed;

    double derivedProjectileSpeed() const;
    void aimChainAt(Pointf target);
    void scaleStrength(int percent);

    bool isScriptedImpact() const
    {
        return scriptedDamage > 0 || scriptedStunFrames > 0 || scriptedBleedStacks > 0;
    }

    bool canReflect() const
    {
        return reflectionLineage == BattleAttackReflectionLineageKind::Ordinary
            && delivery == BattleAttackDelivery::Projectile
            && payloadClass == BattleProjectilePayloadKind::Combat
            && operationType == BattleOperationType::RangedProjectile;
    }

    BattleAttackPayload(BattleAttackDelivery delivery, BattleProjectilePayloadKind payloadClass,
        BattleAttackReflectionLineageKind reflectionLineage)
        : delivery(delivery), payloadClass(payloadClass), reflectionLineage(reflectionLineage),
          attackForm(delivery == BattleAttackDelivery::Contact ? BattleAttackForm::Melee : BattleAttackForm::Ranged)
    {
    }
};

struct BattleSpiralMotion
{
    Pointf center;
    float radius{};
    float radiusGrowth{};
    float angle{};
    float angularVelocity{};
};

struct BattleAttackInstance
{
    int id = -1;
    BattleAttackProvenance provenance;
    BattleAttackPayload state;
    CastWorkToken castWork;
    int frame = 0;
    // Independent paths from an ultimate chain keep its opening power on secondary hits.
    bool continuesUltimateChain{};
    std::vector<int> hitUnitIds;
    std::vector<int> invincibleBlockedUnitIds;
    Pointf previousPosition;
    std::optional<BattleSpiralMotion> spiral;
    // Impact can end damage before the projectile's final presentation frame.
    std::optional<AttackFinishReason> finishReason;
    std::optional<Pointf> ringIntercept;
    bool interceptedProjectile{};
    // Nearest contact at the back. Keep it there until its effects settle.
    std::vector<int> contactQueue;

    explicit BattleAttackInstance(BattleAttackPayload state) : state(std::move(state))
    {
    }
};

struct BattleAttackSpawnRequest
{
    BattleAttackProvenance provenance;
    CastWorkToken castWork;
    BattleAttackPayload initial;
    int initialFrame = 0;
    int spawnDelayFrames = 0;
    int attackerDualWieldBlockGainChancePct = 0;
    std::optional<BattleSpiralMotion> spiral;

    bool reserved() const
    {
        return castWork.valid() && provenance.cast.valid() && castWork.castId == provenance.cast.castId
            && !provenance.attackId.valid();
    }

    void reserve(BattleCastLifecycle& lifecycle, BattleCastId cast, const BattleAttackReservationRequest& request)
    {
        assert(!castWork.valid() && !provenance.cast.valid());
        const auto reservation = lifecycle.reserveAttack(cast, request);
        provenance = reservation.provenance;
        castWork = reservation.work;
    }

    explicit BattleAttackSpawnRequest(BattleAttackPayload initial) : initial(std::move(initial))
    {
    }
};

enum class BattleAttackEventType
{
    AttackSpawned,
    Moved,
    Hit,
    Expired,
    TargetLost,
    ChainEnded,
    ChainNoTargetInRange,
    ProjectileCleared,
    Missed,
    BlockedByInvincible,
    Bounce
};

// Frames only append attacks until presentation finishes. Indices survive
// vector growth when a hit spawns a bounce. Capture the launch pose before
// movement and the contact point before subsequent hits can move the target.
struct BattleAttackEvent
{
    BattleAttackEventType type{};
    std::size_t attackIndex{};
    int unitId = -1;
    std::size_t bounceIndex{};
    Pointf position;
    Pointf velocity;
    std::optional<Pointf> projectileContact;
};

// Only a contact needs an independent payload. Settlement can grow the attack
// list and derived hits can change the damage, delivery and propagation policy.
struct BattleAttackHit
{
    int unitId = -1;
    int frame{};
    int travelDecayPct = BattleAttackTagConfig{}.ranged.travelDecayPct;
    int bounceDamageReductionPct{};
    // A target-specific multiplier must not pass to projectiles derived from the payload.
    int targetStrengthPct = 100;
    BattleAttackProvenance provenance;
    BattleAttackPayload payload{
        BattleAttackDelivery::Contact,
        BattleProjectilePayloadKind::Combat,
        BattleAttackReflectionLineageKind::Ordinary,
    };
    Pointf projectileImpactDirection;

    std::int64_t strengthPct() const { return std::int64_t{payload.strengthPct} * targetStrengthPct / 100; }
    std::int64_t hitPotencyBasisPoints() const;
};

struct BattleAttackState
{
    BattleAttackTagConfig tagConfig;
    double hitRadius{ };
    double waveTargetRadius{};
    double minimumVectorNorm{ };
    int nextAttackId = 0;
    double defaultProjectileSpeed{ };
    std::vector<BattleAttackInstance> active;
    std::unordered_map<int, std::vector<int>> sharedHitGroupTargets;

    BattleAttackEvent spawn(
        BattleAttackSpawnRequest&& request,
        BattleCastLifecycle& castLifecycle);
    void tick(const BattleRuntimeUnits& units, std::pmr::vector<BattleAttackEvent>& events);
    BattleAttackHit contact(const BattleAttackEvent& event) const;
    std::optional<BattleAttackSpawnRequest> settleHit(std::size_t attackIndex, const BattleRuntimeUnits& units,
        BattleCastLifecycle& castLifecycle, std::pmr::vector<BattleAttackEvent>& events, bool reflected = false,
        std::span<const ProjectileBounceAttackBehavior> extraPaths = {});
    void completeFinished(BattleCastLifecycle& castLifecycle);
    void eraseFinished();
    void cancelAllForBattleEnd(BattleCastLifecycle& castLifecycle);

private:
    BattleAttackEvent makeAttackEvent(BattleAttackEventType type, const BattleAttackInstance& attack, int unitId = -1) const;
    void publishNextContact(BattleAttackInstance& attack, const BattleRuntimeUnits& units,
        std::pmr::vector<BattleAttackEvent>& events);
    void clearProjectilesAlongPaths(const BattleRuntimeUnits& units);
    bool alreadyHit(const BattleAttackInstance& attack, int unitId) const;
    const BattleRuntimeUnit* selectTarget(const BattleRuntimeUnits& units, const BattleAttackInstance& attack) const;
    void moveAttack(BattleAttackInstance& attack) const;
    void trackTarget(BattleAttackInstance& attack, const BattleRuntimeUnit& target) const;
    bool canContactTarget(const BattleRuntimeUnits& units, const BattleAttackInstance& attack,
        const BattleRuntimeUnit& target) const;
    bool tryBounce(std::size_t attackIndex, const BattleRuntimeUnit& hitTarget, const BattleRuntimeUnits& units,
        BattleCastLifecycle& castLifecycle, std::pmr::vector<BattleAttackEvent>& events,
        const ProjectileBounceAttackBehavior* newPath);
};

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_ATTACK_SYSTEM_H
