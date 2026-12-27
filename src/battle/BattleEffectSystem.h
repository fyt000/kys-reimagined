#ifndef KYS_SRC_BATTLE_BATTLE_EFFECT_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_EFFECT_SYSTEM_H

#include "../ChessBattleEffectSemantics.h"
#include "../Point.h"
#include "BattleAreaEffectSystem.h"
#include "BattleAttackDelivery.h"
#include "BattleCastLifecycle.h"
#include "BattleStatusSystem.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <compare>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeState;

class BattleRuntimeRandom;

struct EffectUnitSnapshot
{
    int id = -1;
    int team{ };
    int star = 1;
    int cost{ };
    int fightsWon{};
    bool alive = true;
    int hp{ };
    int maxHp{ };
    int mp{ };
    int maxMp{ };
    int shield{ };
    int activeCooldown{ };
    bool invincible = false;
    bool poisoned{};
    bool hasNegativeStatus{};
    int attack{ };
    int luckChancePct{};
    Pointf position;
    EffectMartialCategory martialCategory = EffectMartialCategory::None;
    int normalMagicId = -1;
    int ultimateMagicId = -1;
    // Membership is fixed before events run. Clones can inherit an applied
    // combo without counting toward the roster that unlocks it.
    std::span<const int> memberComboIds;
    std::span<const int> appliedComboIds;

    bool usesMagic(int magicId) const { return magicId >= 0 && (normalMagicId == magicId || ultimateMagicId == magicId); }
    bool hasCombo(int comboId) const
    {
        return std::ranges::contains(memberComboIds, comboId) || std::ranges::contains(appliedComboIds, comboId);
    }
};

struct BattleEffectReadView
{
    std::span<const EffectUnitSnapshot> units;
    // A local event has only participants as both candidates and status observers.
    bool participantsOnly{};

    const EffectUnitSnapshot* findUnit(int unitId) const;
};

struct EffectStatusContributionContext
{
    int holderUnitId = -1;
    int sourceUnitId = -1;
    BattleStatusKind kind{ };
    int quantity{ };
    std::uint64_t appliedSequence{ };
    EffectRuleId producerRuleId;
    std::uint32_t producerRuleOrder{ };
    std::uint32_t producerActionOrder{ };
    std::uint32_t behaviorRuleOrder{ };

    bool operator==(const EffectStatusContributionContext&) const = default;
};

struct FrameTickEventData
{
    int deltaFrames = 1;
};

struct CastEventData
{
    BattleCastProvenance provenance;
    int targetUnitId = -1;
    bool scheduledMpBarRelease{};
    int highestReceivedHit{};
};

struct AttackEventData
{
    BattleAttackProvenance provenance;
    // A spawn has an intended target but no contact yet.
    int targetUnitId = -1;
    int originalTargetUnitId = -1;
    Pointf position;
    BattleDamageKind damageKind = BattleDamageKind::Physical;
    bool firstHitOnEnemy{};
};

// A triggering attack already carries its cast. A rule can also run from a
// cast before any attack exists, or independently of a cast.
using EffectTrigger = std::variant<std::monostate, BattleCastProvenance, BattleAttackProvenance>;
const BattleCastProvenance* triggeringCast(const EffectTrigger& trigger);

struct EffectRuleDamageOrigin
{
    EffectRuleId ruleId;
    EffectSourceBinding binding;
    std::uint32_t actionOrder{};
    std::optional<EffectStatusContributionContext> statusContribution;
    EffectTrigger trigger;
};

// Environmental damage, a direct attack, or a rule (possibly owned by a status).
using EffectDamageOrigin = std::variant<std::monostate, BattleAttackProvenance, EffectRuleDamageOrigin>;
const BattleCastProvenance* effectDamageCastProvenance(const EffectDamageOrigin& origin);
const BattleAttackProvenance* effectDamageAttackProvenance(const EffectDamageOrigin& origin);

// Damage, shield break and death observe the same hit. The board is read
// afresh for each observer, but attacker and target facts stay at contact.
struct DamageEventData
{
    EffectDamageOrigin origin;
    std::optional<EffectUnitSnapshot> attackerBefore;
    EffectUnitSnapshot defenderBefore;
    int finalHpDamage{ };
    BattleDamageKind damageKind = BattleDamageKind::Physical;
    bool blocked = false;
    bool killed = false;
    bool critical{};
};

struct CastAggregateEventData
{
    BattleCastProvenance provenance;
    int originalTargetUnitId = -1;
    int distinctTargetCount{};
};

using EffectEventPayload = std::variant<
    std::monostate,
    FrameTickEventData,
    CastEventData,
    AttackEventData,
    DamageEventData,
    CastAggregateEventData>;

struct EffectEventHeader
{
    int frame{ };
    std::uint64_t eventOrdinal{ };
    EffectSourceBinding binding;
    const EffectUnitSnapshot* owner = nullptr;
    BattleEffectReadView battle;
    std::optional<EffectStatusContributionContext> statusContribution;
    // Events may carry a resolved cast provenance, but cannot retain work for a retired cast.
    bool retainCastUntilDamageDescendants = true;
    std::optional<int> executionFrame;
};

struct EffectEventData
{
    EffectEvent event{ };
    EffectEventHeader header;
    EffectEventPayload payload;
};

struct EffectEvaluationScope
{
    EffectSourceBinding binding;
    const EffectUnitSnapshot* owner{ };
    std::optional<EffectStatusContributionContext> statusContribution;
    // A borrowed attack owns its cast. The actual trigger stays in the event.
    EffectTrigger borrowed;
};

// Borrows an immutable event; only the rule observer and effective provenance may be overridden.
struct EffectEventContext
{
    EffectEventContext(const EffectEventData& data) : event(data.event), header(data.header), payload(data.payload), scope{ data.header.binding, data.header.owner, data.header.statusContribution }
    {
    }

    const EffectEvent& event;
    const EffectEventHeader& header;
    const EffectEventPayload& payload;
    EffectEvaluationScope scope;
};

const BattleCastProvenance* effectEventCastProvenance(const EffectEventPayload& payload);
const BattleAttackProvenance* effectEventAttackProvenance(const EffectEventPayload& payload);
const BattleCastProvenance* effectCastProvenance(const EffectEventContext& context);
const BattleAttackProvenance* effectAttackProvenance(const EffectEventContext& context);

struct EffectExecutionInputs
{
    int frame{};
    EffectTrigger trigger;
    // Only the attack owner damaging the actual contact may claim hit credit.
    int acceptedTargetId = -1;
    bool retainCastUntilDamageDescendants = true;
};

struct EffectCommandMetadata
{
    EffectSourceBinding binding;
    EffectRuleId ruleId;
    std::optional<EffectRuleId> statusProducerFamilyRuleId;
    EffectEvent event{ };
    std::uint32_t ruleOrder{ };
    std::uint32_t actionOrder{ };
    int targetUnitId = -1;
    int eventSourceUnitId = -1;
    std::optional<EffectStatusContributionContext> statusContribution;

    BattleStatusSource statusSource() const;
};

// Configured rules precede their status behaviors. Holder and sequence
// resolve ties when several units share the same producer.
struct EffectExecutionOrderKey
{
    EffectSourceKind sourceKind{};
    std::uint32_t producerRuleOrder{ };
    bool statusBehavior{};
    std::uint32_t producerActionOrder{ };
    std::uint32_t behaviorRuleOrder{ };
    int holderUnitId = -1;
    std::uint64_t contributionSequence{ };
    std::uint32_t actionOrder{ };

    auto operator<=>(const EffectExecutionOrderKey&) const = default;
};

EffectExecutionOrderKey statusBehaviorExecutionOrderKey(
    const BattleStatusContribution& status, std::uint32_t ruleOrder,
    std::uint32_t actionOrder = 0, int holderUnitId = -1);

using ModifyAttributeEffectCommand = AttributeModifier<int>;
using ModifyDamageEffectCommand = DamageModifier<int>;

// Initialization resources must be evaluated after base attributes finalize; mutually exclusive with fixed amounts on regular commands.
struct InitializationResourceAmount
{
    EffectNumber formula;
    std::optional<EffectNumber> additionalFormula;
};

using ResourceEffectAmount = std::variant<int, InitializationResourceAmount>;

struct ChangeResourceEffectCommand
{
    BattleResource resource{ };
    ResourceEffectAmount amount{ };
    ResourceChangeKind kind{ };
    EffectHealSourcePolicy healSourcePolicy = EffectHealSourcePolicy::RequireAlive;
    bool healRequiresFullMp = false;
    int transferDestinationId = -1;
    std::optional<int> sourceShieldMaxHpPct;
    std::string activationLog;

    int resolvedAmount() const { return std::get<int>(amount); }
};

ChangeResourceEffectCommand prepareChangeResource(
    const ChangeResourceAction& action, ResourceEffectAmount amount,
    int transferDestinationId = -1);

struct EffectDamageDelivery
{
    std::optional<AreaProjectileDamageDelivery> areaProjectiles;
    std::optional<int> displayedSourceMaxHpPercent;
    bool statusTickPresentation = true;
    std::vector<int> targetUnitIds;
};

struct DealDamageEffectCommand
{
    int amount{ };
    BattleDamageKind kind{ };
    DamageModifierPass modifierPass = DamageModifierPass::Full;
    bool triggersHurtInvincibility = true;
    EffectDamageDelivery delivery;
};

DealDamageEffectCommand prepareDealDamage(
    const DealDamageAction& action, int amount);

struct ResolvedEffectAttackSource
{
    int unitId = -1;
    Pointf position;
    int attack{ };
};

struct ModifyAttackEffectCommand : AttackModification
{
    std::optional<ResolvedEffectAttackSource> source;
    std::optional<int> damageOverride;
};

struct BorrowEffectRulesCommand
{
    std::vector<int> sourceUnitIds;
};

struct CopyAttackDefinitionCommand
{
    std::vector<int> sourceUnitIds;
};

struct StarSiphonCommand
{
    BattleCastId castId;
    int drain;
    int restoreLimit;
    int hpPerMp;
    int attackPerMp;
    int attackLimit;
};

using EffectCommandValue = std::variant<
    ModifyAttributeEffectCommand,
    ModifyDamageEffectCommand,
    ChangeResourceEffectCommand,
    StarSiphonCommand,
    ApplyStatusAction,
    ConsumeThisStatusAction,
    RemoveStatusAction,
    DealDamageEffectCommand,
    ModifyAttackEffectCommand,
    ForceMoveAction,
    BattleAreaEffect,
    SetCastMpCostAction,
    FreeRepeatAction,
    AutoUltimateCastRequest,
    BorrowEffectRulesCommand,
    CopyAttackDefinitionCommand,
    StartDamageAbsorptionAction,
    SettleRemainingStatusDamageAction,
    SpreadPoisonAction,
    TransferDebuffsAction,
    TransferRescueAction,
    GenerateClonesAction,
    PreventDeathAction,
    FeignDeathAction,
    ConfigureSynergyAction,
    ConfigureGuardChargesAction,
    ConfigurePoisonConversionAction>;

struct EffectCommand
{
    EffectCommandMetadata metadata;
    EffectCommandValue value;
    EffectExecutionInputs execution;

    EffectRuleDamageOrigin damageOrigin() const
    {
        return {metadata.ruleId, metadata.binding, metadata.actionOrder, metadata.statusContribution, execution.trigger};
    }
};

struct BoundEffectRule
{
    EffectSourceBinding binding;
    // Definition is immutable after binding; prediction branches only need to copy their own runtime state.
    std::shared_ptr<const EffectRule> definition;
    std::uint32_t order{ };
    std::optional<BattleCastId> castScope;
    EffectRuleRuntimeState runtime{ };
    // Only hits emitted by this item can activate its field rules.
    bool emitterOnly{};

    const EffectRule& rule() const { return *definition; }
};

struct EffectCounterKey
{
    EffectSourceBinding source;
    BattleCastId castId{};

    auto operator<=>(const EffectCounterKey&) const = default;
};

struct EffectCounters
{
    int stunLayers{};
    int maximumHit{};
    int siphonRecovery{};
};

using EffectCounterMap = std::pmr::map<EffectCounterKey, EffectCounters>;

class BattleEffectRuleStore
{
public:
    std::size_t append(
        EffectSourceBinding binding,
        const EffectRule& rule);
    void append(EffectSourceBinding binding, std::span<const EffectRule> rules);
    void inheritRules(int sourceId, int targetId, int team, std::optional<int> comboId = {});

    std::span<const BoundEffectRule> rules() const;
    bool hasTriggers(EffectEvent event) const { return !byEvent_[static_cast<std::size_t>(event)].triggers.empty(); }
    void bindBorrowedUltimateRules(BattleCastId castId, int ownerUnitId, int ownerTeam,
        std::span<const int> sourceUnitIds);
    void removeCastScopedRules(BattleCastId castId);
    void removeEquipment(EffectSourceBinding source);
    int& siphonRecovery(const EffectSourceBinding& source, BattleCastId castId);
    std::size_t castScopedRuleCount(BattleCastId castId) const;
    int activationCount(const EffectSourceBinding& binding, EffectRuleId ruleId) const;

    // Delivery traits are read by the cast or hit itself. Previews neither roll
    // chance nor run trigger commands. Hit chances are rolled at contact.
    template <class Visitor>
    void visitCastTraits(const EffectEventContext& event, Visitor visit) const
    {
        for (const auto index : byEvent_[static_cast<std::size_t>(event.event)].traits)
        {
            const auto& bound = rules_[index];
            if (traitApplies(bound, event)) visit(bound.rule());
        }
    }

    template <class Visitor>
    void visitCastTraits(EffectEvent event, const BattleCastProvenance& cast, Visitor visit) const
    {
        const EffectUnitSnapshot owner{.id = cast.sourceUnitId};
        const EffectEventData data{event, {.owner = &owner}, CastEventData{cast}};
        visitCastTraits(EffectEventContext(data), visit);
    }

    void resetOwnerBattleActivationCounts(int ownerUnitId);
private:
    static constexpr std::size_t EventCount = static_cast<std::size_t>(EffectEvent::StatusPersistent) + 1;

    std::pmr::vector<BoundEffectRule> rules_;
    struct EventRules
    {
        std::vector<std::size_t> triggers;
        std::vector<std::size_t> traits;
    };
    std::array<EventRules, EventCount> byEvent_;
    EffectCounterMap counters_;
    std::uint64_t nextRuntimeInstanceId_ = 1;
    std::uint32_t nextRuleOrder_{ };

    std::size_t bind(EffectSourceBinding binding, std::shared_ptr<const EffectRule> definition,
        std::optional<BattleCastId> cast = {});
    void indexRule(std::size_t index);
    void rebuildIndex();
    static bool traitApplies(const BoundEffectRule& bound, const EffectEventContext& event);

    std::optional<EffectSourceBinding> contactEmitter_;
    friend class BattleContactSession;
    friend class BattleEffectSystem;
};

using EffectCommands = std::vector<EffectCommand>;

class BattleEffectSystem
{
public:
    BattleExecuteContact executeContactForAttack(
        const BattleEffectRuleStore& store,
        const EffectEventContext& context) const;
    EffectCommands dispatch(BattleRuntimeState& state, const EffectEventContext& context,
        BattleRuntimeRandom& random) const;

    static bool eventPayloadMatches(const EffectEventContext& context);
    static int evaluateNumber(const EffectNumber& number,
        const EffectEventContext& context,
        const EffectUnitSnapshot& target);
    static std::vector<int> selectTargets(const EffectSelector& selector,
        const EffectEventContext& context,
        BattleRuntimeRandom& random,
        const std::function<bool(
            const EffectUnitSnapshot&)>& candidateFilter = { });
};

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_EFFECT_SYSTEM_H
