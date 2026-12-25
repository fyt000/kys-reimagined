#include "BattleRuntimeEffects.h"
#include "../ChessVfxIds.h"

#include "BattleRuntimeState.h"
#include "BattleAreaEffectSystem.h"
#include "BattleDamageSystem.h"
#include "BattleMath.h"
#include "BattleStatusSystem.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <ranges>

namespace KysChess::Battle
{

namespace
{

const ChessMagicEffectDefinition* findMagicDefinition(
    std::span<const ChessMagicEffectDefinition> definitions,
    int magicId)
{
    const auto definition = std::ranges::find(
        definitions,
        magicId,
        &ChessMagicEffectDefinition::magicId);
    return definition != definitions.end() ? &*definition : nullptr;
}

EffectMartialCategory selectedMartialCategory(const std::optional<BattleActionPlanSeed>& actionPlan)
{
    if (!actionPlan || actionPlan->normalSkill.magicType <= 0)
    {
        return EffectMartialCategory::None;
    }
    switch (actionPlan->normalSkill.magicType)
    {
    case 1: return EffectMartialCategory::Fist;
    case 2: return EffectMartialCategory::Sword;
    case 3: return EffectMartialCategory::Knife;
    case 4: return EffectMartialCategory::Unusual;
    default: assert(false && "武功類別必須是1至4"); std::unreachable();
    }
}

}  // namespace

int effectAdjustedAttribute(
    const BattleRuntimeState& runtime,
    int unitId,
    BattleAttribute attribute,
    int baseValue,
    int eventSourceUnitId)
{
    const int adjusted = BattleEffectCommandSystem::queryAttribute(
        runtime,
        {
            .unitId = unitId,
            .attribute = attribute,
            .baseValue = baseValue,
            .frame = runtime.movement.frame,
            .eventSourceUnitId = eventSourceUnitId,
        });
    // Attack and defense debuffs may exceed base stats; after all modifiers resolve, effective values clamp to a minimum of zero.
    return attribute == BattleAttribute::Attack || attribute == BattleAttribute::Defence
        ? std::max(0, adjusted) : adjusted;
}

int areaAdjustedSpeed(const BattleRuntimeState& state, int unitId, int baseSpeed)
{
    const auto factor = std::max<std::int64_t>(
        0,
        static_cast<std::int64_t>(100)
            + areaAttributeDelta(state, unitId, BattleAttribute::Speed));
    return std::max(0, battleSaturatedInt(
        static_cast<std::int64_t>(baseSpeed) * factor / 100));
}

int effectAndAreaAdjustedRateAttribute(
    const BattleRuntimeState& state,
    int unitId,
    BattleAttribute attribute,
    int baseValue)
{
    return effectAdjustedAttribute(state, unitId, attribute, baseValue)
        + areaAttributeDelta(state, unitId, attribute);
}

int effectAndAreaAdjustedSpeed(const BattleRuntimeState& state, int unitId, int baseSpeed)
{
    const auto status = BattleStatusSystem::persistentModifiers(
        state.units.require(unitId).status);
    const int effectAdjusted = effectAdjustedAttribute(
        state, unitId, BattleAttribute::Speed, baseSpeed);
    const auto statusFactor = std::max<std::int64_t>(
        0,
        static_cast<std::int64_t>(100) + status.speedPctDelta);
    const int statusAdjusted = std::max(0, battleSaturatedInt(
        static_cast<std::int64_t>(effectAdjusted) * statusFactor / 100));
    return areaAdjustedSpeed(
        state,
        unitId,
        statusAdjusted);
}

EffectUnitSnapshot makeEffectUnitSnapshot(const BattleRuntimeUnitRecord& record)
{
    const auto& actionPlan = record.actionPlan;
    EffectUnitSnapshot result;
    result.id = record.id;
    result.team = record.team;
    result.star = record.star;
    result.cost = record.cost;
    result.fightsWon = record.fightsWon;
    result.alive = record.alive;
    result.hp = record.vitals.hp;
    result.maxHp = record.vitals.maxHp;
    result.mp = record.vitals.mp;
    result.maxMp = record.vitals.maxMp;
    result.shield = record.shield;
    result.activeCooldown = record.animation.cooldown;
    result.invincible = record.invincible > 0;
    result.attack = record.stats.attack;
    result.position = record.motion.position;
    result.martialCategory = selectedMartialCategory(actionPlan);

    if (actionPlan)
    {
        result.normalMagicId = actionPlan->normalSkill.id;
        result.ultimateMagicId = actionPlan->ultimateSkill.id;
    }
    result.memberComboIds = record.comboFacts.memberComboIds();
    result.appliedComboIds = record.comboFacts.appliedComboIds();
    result.poisoned = record.status.has(BattleStatusKind::Poison);
    result.hasNegativeStatus = result.poisoned || std::ranges::any_of(record.status.statuses, [](const auto& status)
    {
        return isNegativeBattleStatus(status.kind);
    });
    return result;
}

bool isYueSwordEffect(const BattleRuntimeState& state, const EffectSourceBinding& source)
{
    if (source.kind != EffectSourceKind::Magic) return false;
    const auto& plan = state.units.require(source.ownerUnitId).actionPlan;
    return plan && plan->ultimateSkill.id == source.sourceId && plan->ultimateSkill.visualEffectId == VFX_YUE_SWORD;
}

void appendRuntimeMagicEffectRules(
    BattleRuntimeState& runtime,
    std::span<const ChessMagicEffectDefinition> definitions)
{
    for (const auto& record : runtime.units.all())
    {
        const auto& actionPlan = record.actionPlan;
        if (!actionPlan || actionPlan->ultimateSkill.id < 0)
        {
            continue;
        }

        const int magicId = actionPlan->ultimateSkill.id;
        const auto* definition = findMagicDefinition(definitions, magicId);
        if (!definition)
        {
            continue;
        }

        runtime.effectSourceNames.emplace(
            std::pair{ EffectSourceKind::Magic, magicId },
            definition->name);

        runtime.effectRules.append(
            {
                .kind = EffectSourceKind::Magic,
                .sourceId = magicId,
                .ownerUnitId = record.id,
                .sourceTeam = record.team,
            },
            definition->rules);
    }
}

EffectUnitSnapshot makeEffectUnitSnapshot(const BattleRuntimeState& runtime, const BattleRuntimeUnitRecord& record)
{
    auto result = makeEffectUnitSnapshot(record);
    result.luckChancePct = record.damage.luckChancePct();
    result.maxHp = effectAdjustedAttribute(runtime, record.id, BattleAttribute::MaxHp, result.maxHp);
    result.attack = effectAdjustedAttribute(runtime, record.id, BattleAttribute::Attack, result.attack);
    return result;
}

}  // namespace KysChess::Battle
