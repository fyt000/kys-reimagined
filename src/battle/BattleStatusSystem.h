#ifndef KYS_SRC_BATTLE_BATTLE_STATUS_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_STATUS_SYSTEM_H

#include "../ChessBattleEffectTypes.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeUnit;
struct BattleRuntimeUnitRecord;
class BattleRuntimeUnits;

inline constexpr int DurationlessNegativeStatusShieldCost = 50;

// Direct control effects only need an owner. A configured effect also identifies
// its rule and nested action. Borrowed instances share a family for stack limits.
struct BattleStatusSource
{
    EffectSourceBinding binding{.ownerUnitId = -1};
    std::optional<EffectRuleId> ruleId;
    std::uint32_t ruleOrder{};
    std::uint32_t actionOrder{};
    std::uint32_t behaviorRuleOrder{};
    std::uint32_t behaviorActionOrder{};
    EffectRuleId familyRuleId = ruleId.value_or(EffectRuleId{});

    auto family() const
    {
        return std::tuple(binding.kind, binding.sourceId, binding.ownerUnitId, familyRuleId,
            actionOrder, behaviorRuleOrder, behaviorActionOrder);
    }

    bool operator==(const BattleStatusSource&) const = default;
};

struct BattleStatusContribution
{
    BattleStatusKind kind{};
    BattleStatusSource source;
    std::optional<int> stackLimit;
    std::shared_ptr<const StatusBehaviorDefinition> behavior;
    std::vector<EffectRuleRuntimeState> behaviorRuntime;
    int remainingFrames = 0;
    int maximumFrames = 0;
    int stacks = 1;
    // Ice and internal injury keep the original tier when their damage credit changes.
    int synergyTier{};
    std::uint64_t appliedSequence{ };
    std::uint64_t negativeEffectSequence{ };

    bool operator==(const BattleStatusContribution&) const = default;
};

struct BattleStatusEffectState
{
    int controlResistancePct = 0;

    int statusShield = 0;
    int controlShield = 0;

    std::uint64_t nextStatusSequence = 1;
    std::uint64_t nextNegativeEffectSequence = 1;
    std::vector<BattleStatusContribution> statuses;

    bool operator==(const BattleStatusEffectState&) const = default;

    auto find(this auto& self, BattleStatusKind kind)
    {
        const auto status = std::ranges::find(self.statuses, kind, &BattleStatusContribution::kind);
        return status != self.statuses.end() ? &*status : nullptr;
    }

    bool has(BattleStatusKind kind) const;
    int remainingFrames(BattleStatusKind kind) const;
    void clear(BattleStatusKind kind);
};

struct BattleDotPreview
{
    int poisonHpLoss{};
    int bleedHpLoss{};
};

int poisonDamagePercent(
    const std::shared_ptr<const StatusBehaviorDefinition>& behavior);
int remainingPoisonDamage(const BattleRuntimeUnitRecord& target);
int previewBleedDamage(const BattleRuntimeUnitRecord& target, int horizonFrames);
BattleDotPreview previewDamageOverTimeHpLoss(const BattleRuntimeUnitRecord& target, int horizonFrames);

enum class BattleStatusApplyOutcome
{
    Applied,
    Refreshed,
    Replaced,
    StackChanged,
    BlockedByStatusShield,
    BlockedByControlShield,
    BlockedByControlImmunity,
    KeptStronger,
    TargetDead,
};

struct BattleStatusApplyResult
{
    int contributionStacks{};
    BattleStatusApplyOutcome outcome{ };
    bool applied = false;
    int value = 0;
    int appliedDurationFrames = 0;
};

// A charge may erase its status. Retain just the attribution and counts for the log.
struct BattleStatusConsumptionReceipt
{
    int targetUnitId;
    BattleStatusKind kind;
    EffectSourceBinding binding;
    bool fromRule;
    int stacks{};
    int remainingStacks{};
};

struct BattleStatusPersistentModifiers
{
    int healingReceivedPct = 100;
    int speedPctDelta = 0;
    int damageTakenPct = 0;
    int damageReductionPct = 0;
    int skillDamagePct = 0;
};

bool isNegativeBattleStatus(BattleStatusKind kind);
bool isControlBattleStatus(BattleStatusKind kind);

class BattleStatusSystem
{
public:
    static void tick(BattleRuntimeUnits& records);
    static BattleStatusApplyResult apply(
        BattleRuntimeUnitRecord& target,
        const ApplyStatusAction& request, const BattleStatusSource& source);
    static std::optional<BattleStatusConsumptionReceipt> consume(BattleRuntimeUnitRecord& target,
        BattleStatusKind kind, std::uint64_t appliedSequence = 0, int quantity = 1);
    // A partial shield shortens a timed effect. Permanent effects pay a fixed cost.
    static bool blockWithStatusShield(BattleStatusEffectState& status, int& durationFrames);
    static BattleStatusPersistentModifiers persistentModifiers(const BattleStatusEffectState& effects);
};

void rewriteBattleStatusSourceUnitId(
    BattleStatusEffectState& status,
    int sourceUnitId,
    int replacementUnitId);

}    // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_STATUS_SYSTEM_H
