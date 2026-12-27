#ifndef KYS_SRC_BATTLE_BATTLE_EFFECT_COMMAND_SYSTEM_H
#define KYS_SRC_BATTLE_BATTLE_EFFECT_COMMAND_SYSTEM_H

#include "BattleAreaEffectSystem.h"
#include "BattleDamageSystem.h"
#include "BattleEffectSystem.h"
#include "BattleStatusSystem.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory_resource>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace KysChess::Battle
{

struct BattleRuntimeState;

bool modifierIsNegative(const ModifyAttributeEffectCommand& command);
bool modifierIsNegative(const ModifyDamageEffectCommand& command);

struct BattleModifierInstance
{
    std::uint64_t sequence{};
    std::uint64_t negativeEffectSequence{};
    EffectSourceBinding binding;
    EffectRuleId ruleId;
    std::uint32_t actionOrder{};
    int targetUnitId = -1;
    int eventSourceUnitId = -1;
    int amount{};
    int appliedFrame{};
    std::optional<std::int64_t> expiresFrameExclusive;
    int stackCount = 1;
    bool negative{};
    bool fromInitialization{};

    bool active(int frame) const
    {
        return appliedFrame <= frame && (!expiresFrameExclusive || frame < *expiresFrameExclusive);
    }
};

struct BattleAttributeModifierInstance : BattleModifierInstance
{
    BattleAttribute attribute{};
    AttributeOperation operation{};
};

struct BattleDamageModifierInstance : BattleModifierInstance
{
    DamageModifierPerspective perspective = DamageModifierPerspective::Outgoing;
    DamageModifierStage stage{};
    DamageChannel channel{};
    DamageModifierOperation operation{};

    bool appliesTo(int attackerId, int defenderId, DamageChannel damage, int frame) const
    {
        if (perspective == DamageModifierPerspective::Incoming) std::swap(attackerId, defenderId);
        return targetUnitId == attackerId && (eventSourceUnitId < 0 || eventSourceUnitId == defenderId)
            && matchesDamageChannel(channel, damage) && active(frame);
    }
};

struct BattleDamageAbsorptionInstance : StartDamageAbsorptionAction
{
    EffectRuleDamageOrigin source;
    int targetUnitId = -1;
    int appliedFrame{};
    std::int64_t expiresFrameExclusive{};
    std::int64_t accumulatedDamage{};
};

struct BattleOpeningAttribute
{
    int baseValue{};
    std::int64_t flatTotal{};
    std::int64_t percentTotal{};

    void add(const ModifyAttributeEffectCommand& command);
    int value() const;
};

struct BattleEffectCommandRuntimeState
{
    std::uint64_t nextAttributeSequence = 1;
    std::uint64_t nextDamageSequence = 1;
    std::vector<BattleAttributeModifierInstance> attributeModifiers;
    std::vector<BattleDamageModifierInstance> damageModifiers;
    std::int64_t nextModifierExpiry = std::numeric_limits<std::int64_t>::max();
    std::vector<BattleDamageAbsorptionInstance> damageAbsorptions;

    void expireModifiers(int frame);
    void inheritModifiers(int sourceUnitId, BattleRuntimeUnitRecord& target, std::optional<int> comboId = {});
};

struct BattleAttributeQuery
{
    int unitId = -1;
    BattleAttribute attribute{};
    int baseValue{};
    int frame{};
    int eventSourceUnitId = -1;
};

struct BattleResourceDelta
{
    int unitId = -1;
    int before{};
    int after{};
};

// The target changes first. Only drains and transfers also have a recipient.
using BattleResourceEffectResult = std::array<BattleResourceDelta, 2>;

class BattleFrameContext;

namespace CoreDetail
{
struct BattleHitEffectModifier
{
    EffectCommandMetadata metadata;
    ModifyDamageEffectCommand modifier;
};

// Initialization and status prediction use the same mutations without frame
// output. The return value marks a damage action for ordered continuations.
bool reduceEffectCommand(BattleRuntimeState& state, const EffectCommand& command,
    BattleFrameContext* frame = nullptr, std::pmr::vector<BattleHitEffectModifier>* hitModifiers = nullptr);
}

class BattleEffectCommandSystem
{
public:
    static std::optional<int> contributionQuantity(
        const BattleStatusEffectState& effects, std::uint64_t sequence, BattleStatusKind kind);

    static int queryAttribute(
        const BattleRuntimeState& state,
        const BattleAttributeQuery& query);

    static int queryAttribute(
        const BattleEffectCommandRuntimeState& runtime,
        const BattleAttributeQuery& query);

    static BattleResourceDelta changeResource(
        BattleRuntimeUnitRecord& unit, BattleResource resource, ResourceChangeKind kind, int amount);
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_EFFECT_COMMAND_SYSTEM_H
