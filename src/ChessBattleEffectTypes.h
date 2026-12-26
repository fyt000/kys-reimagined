#ifndef KYS_SRC_CHESS_BATTLE_EFFECT_TYPES_H
#define KYS_SRC_CHESS_BATTLE_EFFECT_TYPES_H

#include "ChessDamageKind.h"

#include <array>
#include <cassert>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace KysChess
{

enum class EffectSourceKind
{
    Combo,
    Equipment,
    EquipmentSynergy,
    Neigong,
    Magic,
};

struct EffectSourceBinding
{
    EffectSourceKind kind{ };
    int sourceId{ };
    int ownerUnitId{ };
    int sourceTeam{ };
    // Permanent configured bindings use zero. Runtime-only aliases receive a
    // unique instance so identical borrowed magics keep independent state.
    std::uint64_t runtimeInstanceId{ };
    int comboPoints{ };

    bool sameBinding(const EffectSourceBinding& other) const
    {
        return kind == other.kind && sourceId == other.sourceId && ownerUnitId == other.ownerUnitId
            && sourceTeam == other.sourceTeam && runtimeInstanceId == other.runtimeInstanceId;
    }

    auto operator<=>(const EffectSourceBinding&) const = default;
};

// C++ battle instructions: gameplay definitions compose events, targets, conditions, and actions here.
// Config files and player descriptions use named gameplay effects rather than this runtime format directly.
enum class EffectEvent
{
    BattleInitialized,
    FrameAdvanced,
    CastPlanned,
    AttackCommitted,
    UltimateCommitted,
    AttackSpawned,
    MainHitBeforeDamage,
    HitBeforeDamage,
    DamageResolved,
    ProjectileIntercepted,
    CastContinuation = 11, // Preserve the remaining content IDs.
    CastSettled,
    ShieldBroken,
    UnitDied,
    AllyDied,
    StatusPersistent,
};

enum class EffectSelectorKind
{
    Self,
    SourceUnit,
    HitTarget = 3,
    OriginalAttackTarget,
    ComboMembers,
    AllLivingUnits,
    Allies,
    Enemies,
    LowestHpAllies,
    LowestMpAllies,
    HighestMpEnemy,
    StrongestEnemies,
    NearestEnemies,
    FarthestEnemy,
    UnitsInRadius,
    AlliesUsingMartialCategory = 17,
    StatusHolder,
    HighestCurrentHpAllies,
};

enum class EffectTeamFilter
{
    Any,
    Ally,
    Enemy,
};

enum class EffectTieBreak
{
    UnitId,
    BattleRandom,
};

enum class EffectRequiredTarget
{
    Self,
    HitTarget = 3,
};

enum class EffectMartialCategory
{
    None = -1,
    Fist,
    Sword,
    Knife,
    Unusual,
};

struct EffectSelector
{
    EffectSelectorKind kind = EffectSelectorKind::Self;
    int count = 0;
    int radiusUnits = 0;
    EffectTeamFilter team = EffectTeamFilter::Any;
    EffectTieBreak tieBreak = EffectTieBreak::UnitId;
    bool excludeOwner = false;
    bool requiredBoundMagic = false;
    EffectMartialCategory requiredMartialCategory = EffectMartialCategory::None;
    std::optional<EffectRequiredTarget> requiredTarget;
    std::optional<int> requiredComboId;

    bool operator==(const EffectSelector&) const = default;
};

enum class BattleStatusKind
{
    Poison,
    Bleed,
    Stun,
    MpBlocked,
    ColdPoison,
    WitheredBone,
    SevenStarMark,
    NeutralizeForce,
    Blinded,
    NextAttackMiss,
    DamageBlockLayer,
    SingleHitCapLayer,
    BattleSpirit,
    TrueQi,
    PoisonExplosion,
    Shadowless,
    SwordGuard,
    NextAttackCritical,
    Berserk,
    Huagong,
    Ice,
    InternalInjury,
    Exposed,
    TransmittedPower,
    LifeDeathSeal,
    HealingBlocked,
    BladeParry,
    Count,
};

std::string_view battleStatusLabel(BattleStatusKind status);

enum class EffectNumberBase
{
    Constant,
    SourceStar,
    AttackByMissingHp,
    SourceMaxHp,
    SourceMissingHpRatio,
    SourceCurrentMpRatio,
    TargetMaxHp,
    TargetCurrentHp,
    TargetMaxMp,
    TargetCurrentCooldown = 9,
    FinalHpDamage,
    ApplicationTargetMaxHp = 14,
    Captured,
    SourceComboPoints,
    SourceFightsWon,
};

enum class StatusNumberScale
{
    Once,
    PerContributionLayer,
};

struct EffectNumber
{
    EffectNumberBase base = EffectNumberBase::Constant;
    int flat = 0;
    int percent = 0;
    std::optional<int> minimum;
    StatusNumberScale statusScale = StatusNumberScale::Once;
    int capturedValue{};

    bool operator==(const EffectNumber&) const = default;
};

// Predicates without arguments need no separate payload or allocation.
enum class EffectCheck
{
    MainHit,
    RootAttack,
    LastLivingAlly,
    LastLivingComboMember,
    TargetNotInvincible,
    TargetPoisoned,
    AttackDamage,
    PoisonTick,
    KilledTarget,
    AcceptedHit,
    PositiveHit,
    EventTargetInCombo,
    OwnerDealtDamage,
    OwnerReceivedDamage,
    TargetIsStatusHolder,
    EnemyHadNegativeStatus,
    FirstHitOnEnemy,
};

struct IsUltimateCondition
{
    bool expected = true;
};

struct SourceHpRatioBelowCondition
{
    int percent;
};

struct TargetHpRatioAtMostCondition
{
    int percent;
};

struct CastDistinctTargetCountAtLeastCondition
{
    int count;
};

struct AttackOrdinalEqualsCondition
{
    int ordinal;
};

using EffectCondition = std::variant<EffectCheck, IsUltimateCondition,
    SourceHpRatioBelowCondition, TargetHpRatioAtMostCondition,
    CastDistinctTargetCountAtLeastCondition, AttackOrdinalEqualsCondition>;

enum class BattleAttribute
{
    MaxHp,
    Attack,
    Defence,
    Speed,
    CriticalChance,
    CriticalDamage,
    DodgeChance,
    BlockChance,
    DamageReduction,
    SkillDamage,
    AttackSpeed,
    MpRecoveryBonus,
    ControlResistance,
    ProjectileReflectChance,
    SkillReflectPercent,
    CounterUltimateBlockChance,
    CriticalAfterDodge,
    DashChance,
    GuaranteedHit,
    MissChance,
    DodgeCounterPower,
};

enum class AttributeOperation
{
    FlatAdd,
    PercentAdd,
    PercentagePointAdd,
    Override,
    Multiply,
    AtLeast,
};

enum class EffectStackScope
{
    Shared,
    EventSource,
    SharedSourceAttribute,
};

enum class EffectStackPolicy
{
    Independent,
    Refresh,
    Replace,
    KeepStrongest,
    AddStack,
};

// The catalog supplies a formula. Dispatch freezes it to an integer before
// another action can change the source or target.
template<class Amount>
struct AttributeModifier
{
    BattleAttribute attribute{};
    Amount amount{};
    AttributeOperation operation{};
    int durationFrames = 0;
    EffectStackPolicy stack = EffectStackPolicy::Independent;
    std::optional<int> stackLimit;
    EffectStackScope stackScope = EffectStackScope::Shared;

    AttributeModifier<int> resolved(int value) const
    {
        return {attribute, value, operation, durationFrames, stack, stackLimit, stackScope};
    }
};

using ModifyAttributeAction = AttributeModifier<EffectNumber>;

enum class DamageModifierStage
{
    BeforeDefense,
    AfterDefense,
    Final,
};

// Modifiers still due at settlement. All paths share live area effects and protection layers.
enum class DamageModifierPass
{
    Full,
    DefenderStatuses,
    None,
};

enum class DamageModifierOperation
{
    FlatAdd,
    PercentAdd,
    Multiply,
    IgnoreDefensePercent,
    CapSingleHitAtMaxHpPercent,
    CapSingleHitAtValue,
    ExecuteBelowMaxHpPercent,
};

enum class DamageModifierPerspective
{
    Outgoing,
    Incoming,
};

template<class Amount>
struct DamageModifier
{
    DamageModifierPerspective perspective = DamageModifierPerspective::Outgoing;
    DamageModifierStage stage{};
    DamageChannel channel{};
    Amount amount{};
    DamageModifierOperation operation{};
    int durationFrames = 0;
    EffectStackPolicy stack = EffectStackPolicy::Independent;
    std::optional<int> stackLimit;
    EffectStackScope stackScope = EffectStackScope::Shared;

    DamageModifier<int> resolved(int value) const
    {
        return {perspective, stage, channel, value, operation, durationFrames, stack, stackLimit, stackScope};
    }

    bool persistent() const { return durationFrames > 0 || stack != EffectStackPolicy::Independent; }
};

using ModifyDamageAction = DamageModifier<EffectNumber>;

enum class BattleResource
{
    Hp,
    Mp,
    Shield,
    StatusShield,
    ControlShield,
    ActiveCooldown,
    InvincibilityFrames = 7,
};

enum class ResourceChangeKind
{
    Restore,
    Drain,
    Grant,
    Remove,
    Transfer,
    RefreshToAtLeast,
};

enum class EffectHealKind
{
    Direct,
    Team,
    Aura,
    OnHit,
    KillReward,
    DeathMedical,
    Rescue,
    Regeneration,
    Lifesteal,
    Count,
};

enum class EffectHealSourcePolicy
{
    RequireAlive,
    AllowDead,
};

struct ChangeResourceAction
{
    BattleResource resource{ };
    EffectNumber amount;
    ResourceChangeKind kind{ };
    std::optional<EffectSelector> transferDestination;
    EffectHealKind healKind = EffectHealKind::Direct;
    EffectHealSourcePolicy healSourcePolicy = EffectHealSourcePolicy::RequireAlive;
    bool healRequiresFullMp = false;
    std::optional<EffectNumber> additionalAmount;
    std::optional<int> sourceShieldMaxHpPct;
    int distinctHitLimit{};
    std::string activationLog;
};

struct HealingReceivedAction
{
    int percent{};
};

struct StatusBehaviorDefinition;

struct ApplyStatusAction
{
    BattleStatusKind status{};
    int durationFrames{};
    int stacks = 1;
    int stacksPerStar{};
    EffectStackPolicy stack = EffectStackPolicy::Replace;
    std::optional<int> stackLimit;
    int stackLimitPerStar{};
    int synergyTier{};
    std::shared_ptr<const StatusBehaviorDefinition> behavior;

    bool operator==(const ApplyStatusAction&) const = default;
};

struct RemoveStatusAction
{
    std::vector<BattleStatusKind> statuses;
    bool negativeOnly = false;
    bool controlOnly = false;
    int count = 0;
};

enum class ContactGuardKind
{
    OutgoingCast,
    IncomingHit,
};

struct PreventContactAction
{
    ContactGuardKind kind;
    int restoreMp{};
};

struct BlockPositiveDamageAction
{
    bool operator==(const BlockPositiveDamageAction&) const = default;
};

struct ConsumeThisStatusAction
{
    int quantity = 1;
    std::optional<ApplyStatusAction> whenDepleted;

    bool operator==(const ConsumeThisStatusAction&) const = default;
};

enum class AreaProjectileVisual
{
    DeathBlast,
    ShieldBlast,
};

struct AreaProjectileDamageDelivery
{
    int radiusUnits{ };
    int maximumTargets{ };
    int stunFrames{ };
    bool trackEventSource{ };
    AreaProjectileVisual visual{ };
};

struct DealDamageAction
{
    EffectNumber amount;
    BattleDamageKind kind{ };
    bool appliesDamageModifiers = true;
    bool triggersHurtInvincibility = true;
    std::optional<AreaProjectileDamageDelivery> areaProjectiles;
};

enum class AttackPatternKind
{
    Preserve,
    Fan,
    Flanks,
    SamePointSequence,
    MultiTarget,
    EchoNearestOthers,
};

struct AttackPattern
{
    AttackPatternKind kind = AttackPatternKind::Preserve;
    int projectileCount = 1;
    int spreadDegrees = 0;
    int intervalFrames = 0;
    int flankSpawnOffsetUnits = 0;

    bool operator==(const AttackPattern&) const = default;
};

enum class AttackTargetPolicy
{
    Preserve,
    SelectedTargets,
    SamePoint,
    SameTarget,
};

struct ProjectileBounceAttackBehavior
{
    int additionalHits{ };
    int chancePct{ };
    int radiusUnits{ };

    bool operator==(const ProjectileBounceAttackBehavior&) const = default;
};

struct NearbyTrackingAttackBehavior
{
    int radiusUnits{ };
    int damagePct{ };

    bool operator==(const NearbyTrackingAttackBehavior&) const = default;
};

struct DelayedAlternateAttackBehavior
{
    int delayFrames{ };
    int damagePct{ };
    int attackerBlockGainChancePct{ };

    bool operator==(const DelayedAlternateAttackBehavior&) const = default;
};

struct ExpandingSpiralAttackBehavior
{
    int projectileCount{ };
    int bleedStacks{ };
    int baseFrames{ };
    int framesPerStar{ };

    bool operator==(const ExpandingSpiralAttackBehavior&) const = default;
};

using AttackRuntimeBehavior = std::variant<
    std::monostate,
    ProjectileBounceAttackBehavior,
    NearbyTrackingAttackBehavior,
    DelayedAlternateAttackBehavior,
    ExpandingSpiralAttackBehavior>;

enum class CastPropagationPolicy
{
    SourceRules,
    SourceHitRulesOnly,
    SuppressUltimateRules,
    BorrowedUltimateRules,
    NoEffectRules,
};

struct IndependentProjectile
{
    int visualEffectId{ };
    int speed{ };
    int lifetimeFrames{ };
    int magicPower{ };

    bool operator==(const IndependentProjectile&) const = default;
};

struct AttackModification
{
    AttackPattern pattern;
    int strengthPct = 100;
    std::optional<bool> through;
    std::optional<bool> tracking;
    bool mainHit = true;
    int sameTargetHitLimit = 0;
    int projectileClearRadiusPct = 0;
    AttackTargetPolicy targets = AttackTargetPolicy::Preserve;
    CastPropagationPolicy propagation = CastPropagationPolicy::SourceRules;
    bool addToBaseAttack = false;
    std::optional<BattleDamageKind> damageKind;
    AttackRuntimeBehavior runtimeBehavior;
    std::optional<IndependentProjectile> independentProjectile;
    std::string activationLog;

    bool operator==(const AttackModification&) const = default;
};

// Source choice and damage are resolved once, against the triggering event.
struct ModifyAttackAction : AttackModification
{
    std::optional<EffectSelector> source;
    std::optional<int> soloStrengthPct;
    std::optional<EffectNumber> damageOverride;
};

enum class ForceMoveDirection
{
    AwayFromSource,
    TowardSource,
};

struct ForceMoveAction
{
    ForceMoveDirection direction{ };
    int distanceUnits{};
    bool resolveOnAttackHit{};
    int lockFrames = 1;
};

enum class AreaAnchor
{
    HitPosition,
    FollowSourceUnit,
};

enum class AreaSourceDeathPolicy
{
    PersistUntilExpiry,
    RemoveImmediately,
};

enum class AreaMergePolicy
{
    Independent,
    RefreshSameSource,
    ReplaceSameSource,
};

enum class AreaModifierKind
{
    Attribute,
    OutgoingDamage,
    AttackSpawn,
    ForcedMoveImmunity,
    PeriodicDamage,
    DamageRedirect,
};

enum class AreaOverlapPolicy
{
    Add,
    KeepStrongest,
    Any,
};

struct AreaModifier
{
    AreaModifierKind kind{ };
    EffectTeamFilter relation{ };
    BattleAttribute attribute{ };
    EffectNumber amount;
    EffectNumber targetMaxHpPercent;
    int percent = 0;
    int intervalFrames{ };
    DamageChannel damageChannel = DamageChannel::All;
    std::optional<bool> tracking;
    std::optional<int> speedPct;
    std::optional<ForceMoveDirection> blockedDirection;
    AreaOverlapPolicy overlap = AreaOverlapPolicy::KeepStrongest;
    std::optional<AreaOverlapPolicy> trackingOverlap;
    std::optional<AreaOverlapPolicy> speedOverlap;
};

struct CreateAreaAction
{
    EffectNumber radiusUnits;
    AreaAnchor anchor{ };
    EffectNumber durationFrames;
    AreaSourceDeathPolicy sourceDeath{ };
    AreaMergePolicy merge{ };
    std::vector<AreaModifier> modifiers;
};

enum class CastRangeMode
{
    Preserve,
    Ranged,
    Melee,
    Fan,
};

enum class CastMobilityPolicy
{
    Preserve,
    DashAttack,
    BlinkAttack,
};

struct AutoUltimateCastRequest
{
    bool consumeMp = false;
    bool announce = false;
};

struct SetCastMpCostAction
{
    int mpCost{};
};

struct FreeRepeatAction {};

struct CastDeliveryAction
{
    std::optional<CastRangeMode> rangeMode;
    int projectileSpeedPct = 0;
    int travelUnitsOverride = 0;
    int travelPct = 0;
    int additionalProjectiles = 0;
    CastMobilityPolicy mobility = CastMobilityPolicy::Preserve;
    int returnBlinkFrames{};
};

struct AddStunLayersAction
{
    int layers{};
    int limit{};
};

struct GrowingStunAction
{
    int baseFrames{};
    int framesPerLayer{};
    int maximumFrames{};
};

struct ChargeCastFromDamageAction {};

struct RecordMaximumDamageAction {};

struct ApplyRecordedMaximumAction
{
    int percent{};
    int percentPerExtraStar{};
    bool asShield{};

    int percentAtStar(int star) const { return percent + (star - 1) * percentPerExtraStar; }
};

struct StartDamageAbsorptionAction
{
    int absorbedPct{ };
    int durationFrames{ };
    int enemyCount{};
    int returnedPct = 100;

    EffectSelector returnTargets() const
    {
        return {.kind = EffectSelectorKind::Enemies, .count = enemyCount, .tieBreak = EffectTieBreak::BattleRandom};
    }
};

struct BorrowEffectRulesAction
{
    EffectSelector sourceUnits;
};

struct CopyAttackDefinitionAction
{
    EffectSelector sourceUnits;
    int copyCount = 1;
};

struct SettleRemainingStatusDamageAction
{
    BattleStatusKind status{ };
};

struct SpreadPoisonAction
{
    int radiusUnits{ };
    int targetCount{ };
};

struct TransferDebuffsAction
{
    int allyLimit{};
};

struct LifeDeathSealAction
{
    int sealFrames{};
    std::array<int, 3> stunFrames{};
};

struct StarSiphonAction
{
    std::array<int, 3> drain{};
    std::array<int, 3> restoreLimit{};
    std::array<int, 3> hpPerMp{};
    std::array<int, 3> attackPerMp{};
    std::array<int, 3> attackLimit{};
};

struct HealAttackerByMissingMpAction
{
    int mpCeiling{ };
};

struct GenerateClonesAction
{
    int count{ };
};

struct PreventDeathAction
{
    int invincibilityFrames{ };
};

struct FeignDeathAction
{
    int delayFrames{ };
    int hpPercent{ };
    int stunRadiusUnits{ };
    int stunFrames{ };

    bool operator==(const FeignDeathAction&) const = default;
};

enum class SynergyMechanic
{
    Disguise, Feud, Frost, NineYin, Protector, Escape, Ensemble, ReturnWind, ChillImmunity, ShareWeapons,
};

struct ConfigureSynergyAction
{
    SynergyMechanic mechanic{};
    int tier{};
    int requiredWeaponId = -1;
};

struct TransferRescueAction {};

struct ConfigureGuardChargesAction
{
    int initialCharges{ };
    int maximumCharges{ };
    int reductionPct{ };
    int recoveryIntervalFrames{ };
    int recoveryCharges{ };
};

struct ConfigurePoisonConversionAction
{
    int conversionPct{ };
    int healingWindowFrames{ };
    int healingMaxHpPct{ };
};

using EffectAction = std::variant<
    ModifyAttributeAction,
    ModifyDamageAction,
    ChangeResourceAction,
    HealingReceivedAction,
    ApplyStatusAction,
    RemoveStatusAction,
    DealDamageAction,
    ModifyAttackAction,
    ForceMoveAction,
    CreateAreaAction,
    CastDeliveryAction,
    SetCastMpCostAction,
    FreeRepeatAction,
    AutoUltimateCastRequest,
    AddStunLayersAction,
    GrowingStunAction,
    ChargeCastFromDamageAction,
    RecordMaximumDamageAction,
    ApplyRecordedMaximumAction,
    StartDamageAbsorptionAction,
    BorrowEffectRulesAction,
    CopyAttackDefinitionAction,
    SettleRemainingStatusDamageAction,
    GenerateClonesAction,
    PreventDeathAction,
    ConfigureSynergyAction,
    ConfigureGuardChargesAction,
    ConfigurePoisonConversionAction,
    SpreadPoisonAction,
    TransferDebuffsAction,
    LifeDeathSealAction,
    HealAttackerByMissingMpAction,
    StarSiphonAction,
    FeignDeathAction,
    TransferRescueAction,
    ConsumeThisStatusAction,
    PreventContactAction,
    BlockPositiveDamageAction>;

struct EffectRuleId
{
    std::uint64_t value{ };
    auto operator<=>(const EffectRuleId&) const = default;
};

enum class EffectActivationScope
{
    PerCastPerTarget,
    PerCast,
};

enum class EffectObservationScope
{
    Owner,
    OwnerTeamEventSource,
    EventTarget,
    StatusHolderEventSource,
    StatusHolderEventTarget,
    StatusSourceEventSource,
    SourceOwnerTeamEventSource,
    ComboMemberEventSource,
};

struct EffectActivationLimit
{
    EffectActivationScope scope{ };
    int maxEvaluations{ };
};

struct EffectRule
{
    EffectRuleId id;
    // Separate trigger rules of the same effect can share another rule's status capacity while keeping their own source and execution order.
    std::optional<EffectRuleId> statusProducerFamilyRuleId;
    EffectEvent event{ };
    EffectObservationScope observation = EffectObservationScope::Owner;
    EffectSelector selector;
    std::vector<EffectCondition> conditions;
    // Unset means guaranteed execution; an explicit 100% chance is still affected by hit-chance potency.
    std::optional<int> chancePct;
    int maxActivations = 0;
    bool bindOncePerTeam = false;
    // Rules bound once per eligible owner can share a source-scoped cooldown.
    // This preserves group triggers such as one combo member starting a buff
    // window for every member without collapsing per-owner activation counts.
    int sharedCooldownFrames = 0;
    // Each periodic rule counts down from application or its last trigger.
    int intervalFrames = 0;
    int initialIntervalFrames = 0;
    // Every-N activation counts otherwise eligible observed events per bound
    // rule. Zero means every event; N activates on N, 2N, and so on.
    int everyNthEvent = 0;
    // Offset the eligible-event ordinal before applying the every-N period.
    int eventOrdinalOffset{ };
    bool naturalCastsOnly = false;
    bool scheduledMpBarReleaseOnly = false;
    std::optional<EffectActivationLimit> activationLimit;
    std::vector<EffectAction> actions;
};

struct EffectActivationEvaluationRuntime
{
    std::uint64_t castId{ };
    int targetUnitId = -1;
    int count{ };

    bool operator==(const EffectActivationEvaluationRuntime&) const = default;
};

struct EffectRuleRuntimeState
{
    int activationCount{ };
    int eligibleEventCount{ };
    int intervalFramesRemaining{ };
    std::int64_t sharedCooldownUntilFrame = -1;
    std::vector<EffectActivationEvaluationRuntime> activationEvaluations;

    bool operator==(const EffectRuleRuntimeState&) const = default;
};

struct StatusBehaviorDefinition
{
    std::vector<EffectRule> rules;

    const PreventContactAction* contactGuard() const
    {
        if (rules.size() != 1 || rules.front().actions.size() != 1) return nullptr;
        return std::get_if<PreventContactAction>(&rules.front().actions.front());
    }

    std::span<const EffectAction> passiveActions() const
    {
        if (rules.empty() || rules.front().event != EffectEvent::StatusPersistent) return {};
        assert(rules.size() == 1);
        return rules.front().actions;
    }
};

class GameplayEffectDefinition;
using GameplayEffect = std::shared_ptr<const GameplayEffectDefinition>;

struct ChessMagicEffectDefinition
{
    int magicId = -1;
    std::string name;
    std::vector<EffectRule> rules;
    std::string purpose;
    std::vector<GameplayEffect> effects;
};

}    // namespace KysChess

#endif // KYS_SRC_CHESS_BATTLE_EFFECT_TYPES_H
