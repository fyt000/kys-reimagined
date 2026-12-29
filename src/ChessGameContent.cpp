#include "ChessGameContent.h"
#include "ChessProtagonist.h"
#include "ChessGameContentData.h"
#include "ChessBeveHash.h"
#include "ChessBattleEffectSemantics.h"

#include "BiomeKit.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace KysChess
{
// Keep the original item field names and order in the replay fingerprint.
struct ChessItemContentView
{
    int id, magicId, equipType, itemType;
    std::string_view name;
};

namespace
{

auto roleContentView(const ChessRoleDefinition& role)
{
    std::array<int, ROLE_MAGIC_COUNT> magicIds{};
    std::array<int, ROLE_MAGIC_COUNT> magicPower{};
    std::ranges::copy(role.MagicID, magicIds.begin());
    std::ranges::copy(role.MagicPower, magicPower.begin());
    // Portrait and fighter assignments only affect presentation, so art changes keep replays valid.
    return std::tuple{
        role.ID,
        role.Cost,
        role.Sexual,
        role.MaxHP,
        role.MPType,
        role.MaxMP,
        role.Attack,
        role.Speed,
        role.Defence,
        role.Medicine,
        role.UsePoison,
        role.Detoxification,
        role.AntiPoison,
        role.Fist,
        role.Sword,
        role.Knife,
        role.Unusual,
        role.HiddenWeapon,
        role.Knowledge,
        role.Morality,
        role.AttackWithPoison,
        role.AttackTwice,
        role.Fame,
        role.IQ,
        std::move(magicIds),
        std::move(magicPower),
        role.Name,
        role.Nick,
    };
}

auto magicContentView(const ChessMagicDefinition& magic)
{
    return std::tuple{
        magic.ID,
        magic.Name,
        magic.MagicType,
        magic.HurtType,
        magic.TravelUnits,
        magic.Melee.pursuitSpeed,
        magic.Melee.blinkReachUnits,
        magic.AttackForm,
        magic.BattleProjectileSpeedPct,
        magic.UltimateOpeningMpPct,
    };
}

auto itemContentViews(const std::map<int, ChessItemDefinition>& items)
{
    std::map<int, ChessItemContentView> result;
    for (const auto& [key, item] : items)
        result.emplace(key, ChessItemContentView{item.id, item.magicId, item.equipType, item.itemType, item.name});
    return result;
}

auto roleContentViews(const std::map<int, ChessRoleDefinition>& roles)
{
    using View = decltype(roleContentView(std::declval<const ChessRoleDefinition&>()));
    std::vector<std::pair<int, View>> result;
    result.reserve(roles.size());
    for (const auto& [id, role] : roles)
    {
        result.emplace_back(id, roleContentView(role));
    }
    return result;
}

auto magicContentViews(const std::map<int, ChessMagicDefinition>& magics)
{
    using View = decltype(magicContentView(std::declval<const ChessMagicDefinition&>()));
    std::vector<std::pair<int, View>> result;
    result.reserve(magics.size());
    for (const auto& [id, magic] : magics)
    {
        result.emplace_back(id, magicContentView(magic));
    }
    return result;
}

template<typename Value>
std::optional<ChessSha256> optionalContentHash(
    std::string_view domain,
    const std::optional<Value>& value)
{
    return value ? std::optional{ chessBeveSha256(domain, *value) } : std::nullopt;
}

enum class SavedStateSlot { StunLayers = 3 };

ChessSha256 effectNumberContentHash(const EffectNumber& number, std::optional<SavedStateSlot> slot = {},
    std::optional<int> maximum = {}, int rounding = 0)
{
    // V1 stored the missing-HP attack as an attack value multiplied by a second base.
    std::optional<EffectNumberBase> multiplier;
    if (number.base == EffectNumberBase::AttackByMissingHp) multiplier = EffectNumberBase::SourceMissingHpRatio;
    return chessBeveSha256("KYS_EFFECT_NUMBER", static_cast<int>(number.base), multiplier,
        std::optional<BattleStatusKind>{}, 0, slot, number.flat, number.percent, rounding,
        number.minimum, maximum, static_cast<int>(number.statusScale),
        std::int64_t{number.capturedValue}, std::int64_t{1});
}

ChessSha256 selectorContentHash(const EffectSelector& selector)
{
    const auto hash = chessBeveSha256(
        "KYS_EFFECT_SELECTOR",
        static_cast<int>(selector.kind),
        selector.count,
        selector.radiusUnits,
        0,
        static_cast<int>(selector.team),
        static_cast<int>(selector.tieBreak),
        selector.excludeOwner,
        selector.requiredBoundMagic,
        static_cast<int>(selector.requiredMartialCategory),
        selector.requiredTarget);
    return selector.requiredComboId
        ? chessBeveSha256("KYS_EFFECT_SELECTOR_COMBO", hash, *selector.requiredComboId) : hash;
}

ChessSha256 attackPatternContentHash(const AttackPattern& pattern)
{
    return chessBeveSha256(
        "KYS_EFFECT_ATTACK_PATTERN",
        static_cast<int>(pattern.kind),
        pattern.projectileCount,
        pattern.spreadDegrees,
        pattern.intervalFrames,
        pattern.flankSpawnOffsetUnits);
}

ChessSha256 attackRuntimeBehaviorContentHash(const AttackRuntimeBehavior& behavior)
{
    return std::visit(
        [&](const auto& typed)
        {
            using T = std::decay_t<decltype(typed)>;
            if constexpr (std::is_same_v<T, std::monostate>)
                return chessBeveSha256("KYS_EFFECT_ATTACK_RUNTIME", behavior.index());
            else if constexpr (std::is_same_v<T, ProjectileBounceAttackBehavior>)
                return chessBeveSha256("KYS_EFFECT_ATTACK_RUNTIME", behavior.index(),
                    typed.additionalHits, typed.chancePct, typed.radiusUnits);
            else if constexpr (std::is_same_v<T, NearbyTrackingAttackBehavior>)
                return chessBeveSha256("KYS_EFFECT_ATTACK_RUNTIME", behavior.index(),
                    typed.radiusUnits, typed.damagePct);
            else if constexpr (std::is_same_v<T, DelayedAlternateAttackBehavior>)
                return chessBeveSha256("KYS_EFFECT_ATTACK_RUNTIME", behavior.index(),
                    typed.delayFrames, typed.damagePct, typed.attackerBlockGainChancePct);
            else
                return chessBeveSha256("KYS_EFFECT_ATTACK_RUNTIME", behavior.index(),
                    typed.projectileCount, typed.bleedStacks, typed.baseFrames, typed.framesPerStar);
        },
        behavior);
}

// V1 fingerprints identify predicates by a stable tag and, in some cases, a
// parameter. Keep that representation out of the live effect definitions.
ChessSha256 conditionContentHash(const EffectCondition& condition)
{
    const auto hash = [](std::size_t tag, auto... arguments)
    {
        return chessBeveSha256("KYS_EFFECT_CONDITION", tag, arguments...);
    };
    return std::visit([&]<class T>(T value) -> ChessSha256
    {
        if constexpr (std::is_same_v<T, EffectCheck>)
        {
            using enum EffectCheck;
            switch (value)
            {
            case MainHit: return hash(2);
            case RootAttack: return hash(3);
            case LastLivingAlly: return hash(6);
            case TargetNotInvincible: return hash(8);
            case TargetPoisoned: return hash(10, static_cast<int>(BattleStatusKind::Poison));
            case AttackDamage: return hash(17);
            case KilledTarget: return hash(18);
            case AcceptedHit: return hash(19, false);
            case PositiveHit: return hash(19, true);
            case EventTargetInCombo: return hash(20);
            case OwnerDealtDamage: return hash(21, 0);
            case OwnerReceivedDamage: return hash(21, 1);
            case TargetIsStatusHolder: return hash(25);
            case LastLivingComboMember: return hash(26);
            case EnemyHadNegativeStatus: return hash(27);
            case PoisonTick: return hash(28);
            case FirstHitOnEnemy: return hash(29);
            case CriticalHit: return hash(30);
            }
            std::unreachable();
        }
        else if constexpr (std::is_same_v<T, IsUltimateCondition>) return hash(0, value.expected);
        else if constexpr (std::is_same_v<T, SourceHpRatioBelowCondition>) return hash(5, value.percent);
        else if constexpr (std::is_same_v<T, TargetHpRatioAtMostCondition>) return hash(7, value.percent);
        else if constexpr (std::is_same_v<T, CastDistinctTargetCountAtLeastCondition>) return hash(14, value.count);
        else if constexpr (std::is_same_v<T, AttackOrdinalEqualsCondition>) return hash(15, value.ordinal);
        else static_assert(false, "Unhandled condition content hash");
    }, condition);
}

std::vector<ChessSha256> conditionContentHashes(
    const std::vector<EffectCondition>& conditions)
{
    std::vector<ChessSha256> result;
    result.reserve(conditions.size());
    std::ranges::transform(conditions, std::back_inserter(result), conditionContentHash);
    return result;
}

ChessSha256 statusBehaviorContentHash(const StatusBehaviorDefinition& behavior);

ChessSha256 applyStatusContentHash(const ApplyStatusAction& action, std::optional<ChessSha256> duration = {})
{
    // The V1 fingerprint encodes separate quantity and reapplication tags.
    // Keep those wire values here so battle logic only needs the actual stack policy.
    const auto quantityHash = [&]
    {
        constexpr auto tag = "KYS_EFFECT_STATUS_QUANTITY";
        switch (statusCatalogEntry(action.status).quantity)
        {
        case StatusQuantityModel::Layers:
            return chessBeveSha256(tag, std::size_t{1}, action.stacks, *action.stackLimit);
        case StatusQuantityModel::SharedLayers:
            return chessBeveSha256(tag, std::size_t{2}, action.stacks);
        case StatusQuantityModel::Marks:
            return chessBeveSha256(tag, std::size_t{3}, action.stacks);
        case StatusQuantityModel::DamageBlockCharges:
            if (action.stack == EffectStackPolicy::AddStack)
                return chessBeveSha256(tag, std::size_t{4}, action.stacks, *action.stackLimit);
            return chessBeveSha256(tag, std::size_t{5}, action.stacks);
        case StatusQuantityModel::TriggerCharges:
            if (action.stackLimitPerStar)
                return chessBeveSha256(tag, std::size_t{6}, action.stacks, action.stacksPerStar, action.stackLimitPerStar);
            if (action.stacksPerStar)
                return chessBeveSha256(tag, std::size_t{6}, action.stacks, action.stacksPerStar);
            return chessBeveSha256(tag, std::size_t{6}, action.stacks);
        default:
            return chessBeveSha256(tag, std::size_t{0});
        }
    }();
    int reapplication{};
    if (action.status == BattleStatusKind::Stun)
        reapplication = action.stack == EffectStackPolicy::Independent ? 1 : 2;
    else if (action.status == BattleStatusKind::Poison)
        reapplication = action.stack == EffectStackPolicy::KeepStrongest ? 4 : 5;
    else if (action.stack == EffectStackPolicy::Refresh && action.status != BattleStatusKind::MpBlocked)
        reapplication = 3;
    return chessBeveSha256(
        "KYS_EFFECT_APPLY_STATUS",
        static_cast<int>(action.status),
        action.durationFrames,
        duration,
        quantityHash,
        reapplication,
        int{action.stack == EffectStackPolicy::KeepStrongest},
        action.behavior
            ? std::optional{ statusBehaviorContentHash(*action.behavior) }
            : std::nullopt);
}

ChessSha256 areaModifierContentHash(const AreaModifier& modifier)
{
    return chessBeveSha256(
        "KYS_EFFECT_AREA_MODIFIER",
        static_cast<int>(modifier.kind),
        static_cast<int>(modifier.relation),
        static_cast<int>(modifier.attribute),
        effectNumberContentHash(modifier.amount),
        modifier.percent,
        modifier.intervalFrames,
        static_cast<int>(modifier.damageChannel),
        modifier.tracking,
        modifier.speedPct,
        modifier.blockedDirection,
        static_cast<int>(modifier.overlap),
        modifier.trackingOverlap,
        modifier.speedOverlap);
}

std::vector<ChessSha256> areaModifierContentHashes(
    const std::vector<AreaModifier>& modifiers)
{
    std::vector<ChessSha256> result;
    result.reserve(modifiers.size());
    std::ranges::transform(modifiers, std::back_inserter(result), areaModifierContentHash);
    return result;
}

ChessSha256 actionContentHash(const EffectAction& action);

std::vector<ChessSha256> actionContentHashes(const std::vector<EffectAction>& actions)
{
    std::vector<ChessSha256> result;
    result.reserve(actions.size());
    std::ranges::transform(actions, std::back_inserter(result), actionContentHash);
    return result;
}

// BEVE encodes enum lists differently from packed integer arrays. The
// borrowed combat categories and the two copy restrictions are fixed rules.
enum class FilterTag : int {};
template<std::size_t Size>
constexpr auto filterTags()
{
    std::array<FilterTag, Size> result{};
    for (std::size_t i = 0; i < Size; ++i) result[i] = static_cast<FilterTag>(i);
    return result;
}

// The save format identifies an alternative by its condition and two lists of
// hashes. Keep that encoding local to content loading, outside battle execution.
ChessSha256 alternativeHash(ChessSha256 condition, ChessSha256 selected, std::vector<ChessSha256> otherwise)
{
    return chessBeveSha256("KYS_EFFECT_ACTION", std::size_t{17},
        std::vector{condition}, std::vector{selected}, otherwise);
}

ChessSha256 actionContentHash(const EffectAction& action)
{
    if (const auto* heal = std::get_if<ChangeResourceAction>(&action); heal && heal->distinctHitLimit)
    {
        auto amount = *heal;
        amount.distinctHitLimit = 0;
        std::vector<ChessSha256> previous;
        for (int count = 1; count <= heal->distinctHitLimit; ++count)
        {
            amount.amount.percent = heal->amount.percent * count;
            previous = {alternativeHash(conditionContentHash(CastDistinctTargetCountAtLeastCondition{count}),
                actionContentHash({amount}), std::move(previous))};
        }
        return previous.front();
    }
    if (const auto* attack = std::get_if<ModifyAttackAction>(&action); attack && attack->soloStrengthPct)
    {
        auto followup = *attack;
        followup.soloStrengthPct.reset();
        const auto ally = actionContentHash({followup});
        followup.source.reset();
        followup.strengthPct = *attack->soloStrengthPct;
        followup.mainHit = false;
        return alternativeHash(chessBeveSha256("KYS_EFFECT_CONDITION", std::size_t{13}),
            ally, {actionContentHash({followup})});
    }
    return std::visit(
        [&](const auto& typed)
        {
            using T = std::decay_t<decltype(typed)>;
            // These are save-format tags. Reordering or flattening the runtime variant must not change them.
            const auto hash = [](std::size_t tag, const auto&... fields)
            {
                return chessBeveSha256("KYS_EFFECT_ACTION", tag, fields...);
            };
            const auto stateHash = [&](std::size_t tag, const auto&... fields)
            {
                return hash(12, chessBeveSha256("KYS_EFFECT_STATE_MACHINE", tag, fields...));
            };
            if constexpr (std::is_same_v<T, ModifyAttributeAction>)
                return hash(0,
                    static_cast<int>(typed.attribute), effectNumberContentHash(typed.amount),
                    static_cast<int>(typed.operation), typed.durationFrames,
                    static_cast<int>(typed.stack), typed.stackLimit,
                    static_cast<int>(typed.stackScope));
            else if constexpr (std::is_same_v<T, ModifyDamageAction>)
                return hash(1,
                    static_cast<int>(typed.perspective), static_cast<int>(typed.stage),
                    static_cast<int>(typed.channel), effectNumberContentHash(typed.amount),
                    static_cast<int>(typed.operation), typed.durationFrames,
                    static_cast<int>(typed.stack), typed.stackLimit,
                    static_cast<int>(typed.stackScope));
            else if constexpr (std::is_same_v<T, ChangeResourceAction>)
                return hash(2,
                    static_cast<int>(typed.resource), effectNumberContentHash(typed.amount),
                    static_cast<int>(typed.kind),
                    typed.transferDestination ? std::optional{ selectorContentHash(*typed.transferDestination) } : std::nullopt,
                    static_cast<int>(typed.healKind), static_cast<int>(typed.healSourcePolicy),
                    typed.healRequiresFullMp,
                    typed.additionalAmount ? std::optional{effectNumberContentHash(*typed.additionalAmount)} : std::nullopt,
                    typed.sourceShieldMaxHpPct, typed.activationLog);
            else if constexpr (std::is_same_v<T, HealingReceivedAction>)
            {
                // V1 explicitly listed every kind of heal. Both healing penalties affect all of them.
                static const std::vector<std::string> kinds{
                    "直接", "隊伍", "光環", "命中", "擊殺獎勵", "死亡醫療", "救援", "生命回復", "吸血"};
                if (typed.percent == 0) return hash(3, 0, kinds, 100);
                return hash(3, 1, kinds, typed.percent);
            }
            else if constexpr (std::is_same_v<T, ApplyStatusAction>)
                return hash(4, applyStatusContentHash(typed));
            else if constexpr (std::is_same_v<T, ConsumeThisStatusAction>)
                return hash(13,
                    typed.quantity,
                    typed.whenDepleted ? std::optional{ applyStatusContentHash(*typed.whenDepleted) } : std::nullopt);
            else if constexpr (std::is_same_v<T, RemoveStatusAction>)
                // The content fingerprint encodes the team cleanse in both control slots.
                return hash(6,
                    typed.statuses, 0,
                    typed.negativeOnly, typed.controlOnly,
                    typed.controlOnly, typed.count, 0);
            else if constexpr (std::is_same_v<T, PreventContactAction>)
            {
                if (typed.kind == ContactGuardKind::OutgoingCast) return hash(14, std::optional<ChessSha256>{});
                if (typed.restoreMp) return hash(15, typed.restoreMp);
                return hash(15);
            }
            else if constexpr (std::is_same_v<T, BlockPositiveDamageAction>)
                return hash(16);
            else if constexpr (std::is_same_v<T, DealDamageAction>)
            {
                return hash(7, effectNumberContentHash(typed.amount), std::optional<ChessSha256>{},
                    static_cast<int>(typed.kind), typed.appliesDamageModifiers,
                    typed.triggersHurtInvincibility,
                    typed.areaProjectiles ? std::optional{ chessBeveSha256("KYS_EFFECT_AREA_PROJECTILES",
                        typed.areaProjectiles->radiusUnits, typed.areaProjectiles->maximumTargets,
                        typed.areaProjectiles->stunFrames, typed.areaProjectiles->trackEventSource,
                        static_cast<int>(typed.areaProjectiles->visual)) } : std::nullopt);
            }
            else if constexpr (std::is_same_v<T, ModifyAttackAction>)
            {
                const auto attackHash = hash(8,
                    attackPatternContentHash(typed.pattern), typed.strengthPct,
                    typed.through, typed.tracking, typed.mainHit,
                    typed.sameTargetHitLimit, typed.projectileClearRadiusPct, static_cast<int>(typed.targets),
                    static_cast<int>(typed.propagation), typed.addToBaseAttack,
                    typed.source ? std::optional{ selectorContentHash(*typed.source) } : std::nullopt,
                    typed.damageOverride ? std::optional{ effectNumberContentHash(*typed.damageOverride) } : std::nullopt,
                    typed.damageKind, attackRuntimeBehaviorContentHash(typed.runtimeBehavior));
                if (!typed.independentProjectile) return attackHash;
                const auto& projectile = *typed.independentProjectile;
                return chessBeveSha256("KYS_INDEPENDENT_PROJECTILE", attackHash,
                    projectile.visualEffectId, projectile.speed, projectile.lifetimeFrames, projectile.magicPower);
            }
            else if constexpr (std::is_same_v<T, ForceMoveAction>)
                return hash(9,
                    static_cast<int>(typed.direction), typed.distanceUnits, typed.resolveOnAttackHit,
                    typed.lockFrames, 1, 1); // V1 terrain-only collision and partial travel.
            else if constexpr (std::is_same_v<T, CreateAreaAction>)
                return hash(10,
                    effectNumberContentHash(typed.radiusUnits),
                    static_cast<int>(typed.anchor), effectNumberContentHash(typed.durationFrames),
                    static_cast<int>(typed.sourceDeath), static_cast<int>(typed.merge),
                    areaModifierContentHashes(typed.modifiers));
            else if constexpr (std::is_same_v<T, CastDeliveryAction> || std::is_same_v<T, SetCastMpCostAction>
                || std::is_same_v<T, FreeRepeatAction> || std::is_same_v<T, AutoUltimateCastRequest>)
            {
                // The V1 save format grouped these four effects under one tag.
                CastDeliveryAction delivery;
                std::optional<ChessSha256> cost;
                std::optional<ChessSha256> automatic;
                if constexpr (std::is_same_v<T, CastDeliveryAction>) delivery = typed;
                if constexpr (std::is_same_v<T, SetCastMpCostAction>) cost = effectNumberContentHash({.flat = typed.mpCost});
                if constexpr (std::is_same_v<T, AutoUltimateCastRequest>)
                    automatic = chessBeveSha256("KYS_EFFECT_AUTO_CAST", typed.consumeMp, typed.announce);
                constexpr bool repeat = std::is_same_v<T, FreeRepeatAction>;
                constexpr auto propagation = repeat ? CastPropagationPolicy::SuppressUltimateRules : CastPropagationPolicy::SourceRules;
                return hash(11, cost, delivery.rangeMode, delivery.projectileSpeedPct, delivery.travelUnitsOverride,
                    delivery.travelPct, delivery.additionalProjectiles, static_cast<int>(delivery.mobility), delivery.returnBlinkFrames,
                    automatic, std::optional<ChessSha256>{}, repeat, static_cast<int>(propagation));
            }
            else if constexpr (std::is_same_v<T, AddStunLayersAction>)
                return stateHash(0, 3, typed.layers, std::optional<std::int64_t>{}, std::optional<std::int64_t>{typed.limit});
            else if constexpr (std::is_same_v<T, GrowingStunAction>)
            {
                // V1 encoded the stun duration as a formula on the permanent cast counter.
                const EffectNumber duration{.base = static_cast<EffectNumberBase>(13), .flat = typed.baseFrames,
                    .percent = typed.framesPerLayer * 100};
                return hash(4, applyStatusContentHash({.status = BattleStatusKind::Stun, .stack = EffectStackPolicy::Refresh},
                    effectNumberContentHash(duration, SavedStateSlot::StunLayers, typed.maximumFrames)));
            }
            else if constexpr (std::is_same_v<T, ChargeCastFromDamageAction>)
                return stateHash(1, 0, 1);
            else if constexpr (std::is_same_v<T, RecordMaximumDamageAction>)
                return stateHash(2, 1, static_cast<int>(DamageChannel::Strike));
            else if constexpr (std::is_same_v<T, ApplyRecordedMaximumAction>)
                return stateHash(3, 1, int{typed.asShield}, typed.percent, typed.percentPerExtraStar, true);
            else if constexpr (std::is_same_v<T, StartDamageAbsorptionAction>)
                return stateHash(4, 2, typed.absorbedPct, typed.durationFrames,
                    true, selectorContentHash(typed.returnTargets()),
                    static_cast<int>(BattleDamageKind::Pure), typed.returnedPct);
            else if constexpr (std::is_same_v<T, BorrowEffectRulesAction>)
                return stateHash(6,
                    selectorContentHash(typed.sourceUnits),
                    effectNumberContentHash({.base = EffectNumberBase::SourceStar, .percent = 50, .minimum = 1},
                        std::nullopt, 2, 2),
                    filterTags<14>(),
                    static_cast<int>(CastPropagationPolicy::BorrowedUltimateRules));
            else if constexpr (std::is_same_v<T, CopyAttackDefinitionAction>)
                return stateHash(7,
                    selectorContentHash(typed.sourceUnits), filterTags<2>(), typed.copyCount,
                    static_cast<int>(CastPropagationPolicy::SuppressUltimateRules));
            else if constexpr (std::is_same_v<T, SettleRemainingStatusDamageAction>)
                return stateHash(8, static_cast<int>(typed.status));
            else if constexpr (std::is_same_v<T, SpreadPoisonAction>)
                return stateHash(14,
                    typed.radiusUnits, typed.targetCount);
            else if constexpr (std::is_same_v<T, HealAttackerByMissingMpAction>)
                return stateHash(15, typed.mpCeiling);
            else if constexpr (std::is_same_v<T, StarSiphonAction>)
                return stateHash(18, typed.drain, typed.restoreLimit, typed.hpPerMp, typed.attackPerMp, typed.attackLimit);
            else if constexpr (std::is_same_v<T, TransferDebuffsAction>)
                return stateHash(19, typed.allyLimit);
            else if constexpr (std::is_same_v<T, LifeDeathSealAction>)
                return stateHash(20, typed.sealFrames, typed.stunFrames);
            else if constexpr (std::is_same_v<T, GenerateClonesAction>)
                return stateHash(9, typed.count);
            else if constexpr (std::is_same_v<T, PreventDeathAction>)
                return stateHash(10, typed.invincibilityFrames);
            else if constexpr (std::is_same_v<T, TransferRescueAction>)
                return stateHash(17, 1);
            else if constexpr (std::is_same_v<T, FeignDeathAction>)
                return stateHash(16,
                    typed.delayFrames, typed.hpPercent, typed.stunRadiusUnits, typed.stunFrames);
            else if constexpr (std::is_same_v<T, ConfigureGuardChargesAction>)
                return stateHash(12,
                    typed.initialCharges, typed.maximumCharges, typed.reductionPct,
                    typed.recoveryIntervalFrames, typed.recoveryCharges);
            else if constexpr (std::is_same_v<T, ConfigurePoisonConversionAction>)
                return stateHash(13,
                    typed.conversionPct, typed.healingWindowFrames, typed.healingMaxHpPct);
            else if constexpr (std::is_same_v<T, ConfigureSynergyAction>)
                return stateHash(11,
                    static_cast<int>(typed.mechanic), typed.tier, typed.requiredWeaponId);
            else
                static_assert(false, "Unhandled action hash");
        },
        action);
}

using RuleContentView = std::tuple<
    std::uint64_t,
    std::optional<std::uint64_t>,
    int,
    int,
    int,
    ChessSha256,
    std::vector<ChessSha256>,
    std::optional<int>,
    int,
    int,
    int,
    int,
    int,
    bool,
    bool,
    bool,
    int,
    std::optional<std::pair<int, int>>,
    std::optional<ChessSha256>,
    std::vector<ChessSha256>>;
using NonBattleRuleContentView = std::tuple<int, std::string, int, int, int>;

std::vector<RuleContentView> effectRuleContentViews(
    const std::vector<EffectRule>& rules)
{
    std::vector<RuleContentView> result;
    result.reserve(rules.size());
    for (const auto& rule : rules)
    {
        result.emplace_back(
            rule.id.value,
            rule.statusProducerFamilyRuleId
                ? std::optional{rule.statusProducerFamilyRuleId->value} : std::nullopt,
            static_cast<int>(rule.event),
            static_cast<int>(rule.observation),
            0, // V1 bound-magic matching
            selectorContentHash(rule.selector),
            conditionContentHashes(rule.conditions),
            rule.chancePct,
            rule.maxActivations,
            rule.sharedCooldownFrames,
            rule.intervalFrames,
            rule.initialIntervalFrames,
            rule.everyNthEvent,
            rule.naturalCastsOnly,
            rule.scheduledMpBarReleaseOnly,
            rule.bindOncePerTeam,
            rule.eventOrdinalOffset,
            rule.activationLimit
                ? std::optional{ std::pair{
                    static_cast<int>(rule.activationLimit->scope),
                    rule.activationLimit->maxEvaluations } }
                : std::nullopt,
            std::nullopt, // Reserved rule field in the save format.
            actionContentHashes(rule.actions));
    }
    return result;
}

ChessSha256 statusBehaviorContentHash(const StatusBehaviorDefinition& behavior)
{
    return chessBeveSha256(
        "KYS_STATUS_BEHAVIOR",
        effectRuleContentViews(behavior.rules));
}

NonBattleRuleContentView nonBattleRuleContentView(const ChessNonBattleRule& rule)
{
    return std::visit(
        [](const auto& typed) -> NonBattleRuleContentView
        {
            using T = std::decay_t<decltype(typed)>;
            if constexpr (std::is_same_v<T, CountsAsComboRule>)
            {
                return {
                    static_cast<int>(ChessNonBattleRuleKind::CountsAsCombo),
                    typed.comboName,
                    0,
                    0,
                    0,
                };
            }
            else if constexpr (std::is_same_v<T, VictoryGoldRule>)
            {
                return {
                    static_cast<int>(ChessNonBattleRuleKind::VictoryGold),
                    {},
                    typed.perHighestMemberStar,
                    0,
                    0,
                };
            }
            else if constexpr (std::is_same_v<T, FreeShopRefreshRule>)
            {
                return {
                    static_cast<int>(ChessNonBattleRuleKind::FreeShopRefresh),
                    {},
                    0,
                    0,
                    0,
                };
            }
            else if constexpr (std::is_same_v<T, BattleMapChoiceRule>)
            {
                return {
                    static_cast<int>(ChessNonBattleRuleKind::BattleMapChoice),
                    {},
                    0,
                    0,
                    0,
                };
            }
            else if constexpr (std::is_same_v<T, DeploymentCapacityRule>)
            {
                return {static_cast<int>(ChessNonBattleRuleKind::DeploymentCapacity), {}, 1, 0, 0};
            }
            else if constexpr (std::is_same_v<T, LowMidTierNeigongDoublingRule>)
            {
                return {static_cast<int>(ChessNonBattleRuleKind::LowMidTierNeigongDoubling), {}, 0, 0, 0};
            }
            else
            {
                static_assert(std::is_same_v<T, FightWinGrowthRule>);
                return {
                    static_cast<int>(ChessNonBattleRuleKind::FightWinGrowth),
                    {},
                    typed.maxHp,
                    typed.attack,
                    typed.defence,
                };
            }
        },
        rule);
}

std::vector<NonBattleRuleContentView> nonBattleRuleContentViews(
    const std::vector<ChessNonBattleRule>& rules)
{
    std::vector<NonBattleRuleContentView> result;
    result.reserve(rules.size());
    std::ranges::transform(rules, std::back_inserter(result), nonBattleRuleContentView);
    return result;
}

auto comboContentViews(const std::vector<ComboDef>& definitions)
{
    using ThresholdView = std::tuple<
        int,
        std::string,
        std::vector<RuleContentView>,
        std::vector<NonBattleRuleContentView>>;
    using DefinitionView = std::tuple<
        int,
        std::string,
        std::vector<int>,
        std::vector<ThresholdView>,
        bool,
        bool>;
    std::vector<DefinitionView> result;
    result.reserve(definitions.size());
    for (const auto& definition : definitions)
    {
        std::vector<ThresholdView> thresholds;
        thresholds.reserve(definition.thresholds.size());
        for (const auto& threshold : definition.thresholds)
        {
            thresholds.emplace_back(
                threshold.count,
                threshold.name,
                effectRuleContentViews(threshold.rules),
                nonBattleRuleContentViews(threshold.managementRules));
        }
        result.emplace_back(
            definition.id,
            definition.name,
            definition.memberRoleIds,
            std::move(thresholds),
            definition.isAntiCombo,
            definition.starSynergyBonus);
    }
    return result;
}

auto equipmentContentViews(const std::vector<EquipmentDef>& definitions)
{
    using DefinitionView = std::tuple<
        int,
        int,
        int,
        std::string,
        std::vector<RuleContentView>,
        std::vector<NonBattleRuleContentView>>;
    std::vector<DefinitionView> result;
    result.reserve(definitions.size());
    for (const auto& definition : definitions)
    {
        result.emplace_back(
            definition.itemId,
            definition.tier,
            definition.equipType,
            definition.name,
            effectRuleContentViews(definition.rules),
            nonBattleRuleContentViews(definition.managementRules));
    }
    return result;
}

auto equipmentSynergyContentViews(
    const std::vector<EquipmentSynergyDef>& definitions)
{
    using DefinitionView = std::tuple<
        std::vector<int>,
        int,
        std::vector<RuleContentView>,
        std::vector<NonBattleRuleContentView>>;
    std::vector<DefinitionView> result;
    result.reserve(definitions.size());
    for (const auto& definition : definitions)
    {
        result.emplace_back(
            definition.roleIds,
            definition.equipmentId,
            effectRuleContentViews(definition.rules),
            nonBattleRuleContentViews(definition.managementRules));
    }
    return result;
}

auto neigongContentViews(const std::vector<NeigongDef>& definitions)
{
    using DefinitionView = std::tuple<
        int,
        int,
        int,
        std::string,
        std::vector<RuleContentView>>;
    std::vector<DefinitionView> result;
    result.reserve(definitions.size());
    for (const auto& definition : definitions)
    {
        result.emplace_back(
            definition.itemId,
            definition.magicId,
            definition.tier,
            definition.name,
            effectRuleContentViews(definition.rules));
    }
    return result;
}

auto magicEffectContentViews(const std::vector<ChessMagicEffectDefinition>& definitions)
{
    using DefinitionView = std::tuple<
        int,
        std::vector<RuleContentView>>;
    std::vector<DefinitionView> result;
    result.reserve(definitions.size());
    for (const auto& definition : definitions)
    {
        result.emplace_back(
            definition.magicId,
            effectRuleContentViews(definition.rules));
    }
    return result;
}

ChessSha256 chessContentFingerprint(const ChessGameContentData& data)
{
    const auto roles = roleContentViews(data.roles);
    const auto magics = magicContentViews(data.magics);
    const auto combos = comboContentViews(data.combos);
    const auto equipment = equipmentContentViews(data.equipment);
    const auto equipmentSynergies = equipmentSynergyContentViews(
        data.equipmentSynergies);
    const auto neigong = neigongContentViews(data.neigong);
    const auto magicEffects = magicEffectContentViews(data.magicEffects);
    // Combat rules version protects replay determinism whenever compiled combat mechanics change.
    constexpr int kCombatRulesVersion = 4;
    const auto fingerprint = chessBeveSha256(
        "KYS_CHESS_CONTENT_V2",
        kCombatRulesVersion,
        data.difficulty,
        data.balance,
        data.attackTags,
        roles,
        magics,
        itemContentViews(data.items),
        data.poolRoleIds,
        combos,
        equipment,
        equipmentSynergies,
        data.neigongConfig,
        neigong,
        magicEffects,
        data.battleMaps,
        data.battlefields);

    // Preserve the 0.2.19 rule fingerprint when no NPC-only combos are used, while still hashing them when enabled.
    std::vector<int> npcOnlyComboIds;
    for (const auto& combo : data.combos)
    {
        if (combo.isNpcOnly) npcOnlyComboIds.push_back(combo.id);
    }
    auto result = npcOnlyComboIds.empty()
        ? fingerprint
        : chessBeveSha256("KYS_CHESS_NPC_CONTENT", fingerprint, npcOnlyComboIds);

    // Hash effective BiomeKit occupancy so collision changes on kit-backed battlefields invalidate stale replays.
    std::vector<std::pair<int, std::vector<std::uint8_t>>> biomeKitOccupancies;
    for (const auto& [battlefieldId, battlefield] : data.battlefields)
    {
        if (battlefield.layers.size() >= static_cast<std::size_t>(BiomeKitScenePlan::kCellCount * 2))
        {
            if (const auto plan = resolveBattlefieldBiomeKit(battlefield))
            {
                std::vector<std::uint8_t> occupied(BiomeKitScenePlan::kCellCount, 0);
                for (int i = 0; i < BiomeKitScenePlan::kCellCount; ++i)
                {
                    occupied[static_cast<std::size_t>(i)] = plan->cells[static_cast<std::size_t>(i)].occupied ? 1 : 0;
                }
                biomeKitOccupancies.emplace_back(battlefieldId, std::move(occupied));
            }
        }
    }
    return biomeKitOccupancies.empty()
        ? result
        : chessBeveSha256("KYS_CHESS_BIOME_KIT_OCCUPANCY", result, biomeKitOccupancies);
}

}

ChessSha256 statusBehaviorContentFingerprint(
    const StatusBehaviorDefinition& behavior)
{
    return statusBehaviorContentHash(behavior);
}

bool statusBehaviorsEquivalent(
    const std::shared_ptr<const StatusBehaviorDefinition>& lhs,
    const std::shared_ptr<const StatusBehaviorDefinition>& rhs)
{
    if (lhs == rhs) return true;
    if (!lhs || !rhs) return false;
    return statusBehaviorContentHash(*lhs) == statusBehaviorContentHash(*rhs);
}

struct ChessGameContent::BackboneConversion
{
    ChessRoleCombatBase stats;
    std::array<std::optional<ChessRoleCastSlots>, ROLE_MAGIC_COUNT / SLOTS_PER_STAR> castSlots;
};

Difficulty ChessGameContent::difficulty() const
{
    return data_->difficulty;
}

const BalanceConfig& ChessGameContent::balance() const
{
    return data_->balance;
}

const Battle::BattleAttackTagConfig& ChessGameContent::attackTags() const
{
    return data_->attackTags;
}

const std::map<int, ChessRoleDefinition>& ChessGameContent::roles() const
{
    return data_->roles;
}

const std::map<int, ChessMagicDefinition>& ChessGameContent::magics() const
{
    return data_->magics;
}

const std::map<int, ChessItemDefinition>& ChessGameContent::items() const
{
    return data_->items;
}

const std::vector<int>& ChessGameContent::poolRoleIds() const
{
    return data_->poolRoleIds;
}

const std::vector<ComboDef>& ChessGameContent::combos() const
{
    return data_->combos;
}

const std::vector<EquipmentDef>& ChessGameContent::equipment() const
{
    return data_->equipment;
}

const std::vector<EquipmentSynergyDef>& ChessGameContent::equipmentSynergies() const
{
    return data_->equipmentSynergies;
}

const NeigongConfig& ChessGameContent::neigongConfig() const
{
    return data_->neigongConfig;
}

const std::vector<NeigongDef>& ChessGameContent::neigong() const
{
    return data_->neigong;
}

const std::vector<ChessMagicEffectDefinition>& ChessGameContent::magicEffects() const
{
    return data_->magicEffects;
}

const std::map<int, ChessBattleMapDefinition>& ChessGameContent::battleMaps() const
{
    return data_->battleMaps;
}

const std::map<int, ChessBattlefieldDefinition>& ChessGameContent::battlefields() const
{
    return data_->battlefields;
}

ChessGameContent::ChessGameContent(ChessGameContentData data, std::string gameVersion)
    : data_(std::make_shared<const ChessGameContentData>(std::move(data))),
      backboneConversions_(std::make_shared<const BackboneConversions>(buildBackboneConversions())),
      contentFingerprint_(chessContentFingerprint(*data_)),
      gameVersion_(std::move(gameVersion))
{
    // The catalog validates every playable layout against the largest supported formation.
    for (const auto& [id, map] : data_->battleMaps)
        if (map.inRotation) battleMapRotation_.push_back(id);
}

std::shared_ptr<const ChessGameContent> ChessGameContent::withGameVersion(
    std::string gameVersion) const
{
    auto result = std::make_shared<ChessGameContent>(*this);
    result->gameVersion_ = std::move(gameVersion);
    return result;
}

const ChessRoleDefinition* ChessGameContent::role(int roleId) const
{
    const auto found = data_->roles.find(roleId);
    return found == data_->roles.end() ? nullptr : &found->second;
}

const ChessMagicDefinition* ChessGameContent::magic(int magicId) const
{
    const auto found = data_->magics.find(magicId);
    return found == data_->magics.end() ? nullptr : &found->second;
}

const ChessMagicEffectDefinition* ChessGameContent::magicEffect(int magicId) const
{
    const auto& definitions = magicEffects();
    const auto found = std::ranges::find(definitions, magicId, &ChessMagicEffectDefinition::magicId);
    return found == definitions.end() ? nullptr : &*found;
}

int ChessGameContent::effectiveTier(int roleId, int backboneConvertedRoleId) const
{
    const auto* definition = role(roleId);
    assert(definition);
    return roleId == backboneConvertedRoleId
        ? balance().talent(ChessTalentId::Backbone).targetTier : definition->Cost;
}

int ChessGameContent::itemIconId(int itemId) const
{
    return data_->items.at(itemId).iconId;
}

const ChessItemDefinition* ChessGameContent::item(int itemId) const
{
    const auto found = data_->items.find(itemId);
    return found == data_->items.end() ? nullptr : &found->second;
}

std::vector<std::pair<const ChessMagicDefinition*, int>> chessRoleMagicsForStar(
    const ChessGameContent& content,
    const ChessRoleDefinition& role,
    int star)
{
    std::vector<std::pair<const ChessMagicDefinition*, int>> result;
    for (int index = RoleSave::getMagicSlotStart(star);
         index < RoleSave::getMagicSlotEnd(star);
         ++index)
    {
        if (role.MagicID[index] <= 0)
        {
            continue;
        }
        if (const auto* magic = content.magic(role.MagicID[index]))
        {
            result.emplace_back(magic, role.MagicPower[index]);
        }
    }
    std::ranges::sort(result, [](const auto& lhs, const auto& rhs) {
        return std::tuple{lhs.second, lhs.first->ID}
            < std::tuple{rhs.second, rhs.first->ID};
    });
    return result;
}

namespace
{
ChessRoleCombatBase authoredRoleCombatBase(const ChessRoleDefinition& role)
{
    return {role.MaxHP, role.Attack, role.Defence, role.Speed};
}

std::optional<ChessRoleCastSlots> authoredRoleCastSlots(
    const ChessGameContent& content, const ChessRoleDefinition& role, int star)
{
    const auto authored = chessRoleMagicsForStar(content, role, star);
    if (authored.empty()) return std::nullopt;
    return ChessRoleCastSlots{authored.front(), authored.back(), authored.size() == 2};
}
}

ChessGameContent::BackboneConversions ChessGameContent::buildBackboneConversions() const
{
    BackboneConversions conversions;
    if (!balance().allowsTalent(ChessTalentId::Backbone)) return conversions;

    const auto& backbone = balance().talent(ChessTalentId::Backbone);
    constexpr std::array attributes{&ChessRoleCombatBase::hp, &ChessRoleCombatBase::attack,
        &ChessRoleCombatBase::defence, &ChessRoleCombatBase::speed};
    std::array<std::vector<ChessRoleCombatBase>, 5> statsByTier;
    for (const int roleId : poolRoleIds())
    {
        const auto* definition = role(roleId);
        if (definition && (definition->Cost == backbone.targetTier || backbone.canConvertTier(definition->Cost)))
            statsByTier.at(definition->Cost - 1).push_back(authoredRoleCombatBase(*definition));
    }
    const auto targetIndex = backbone.targetTier - 1;
    if (statsByTier.at(targetIndex).empty()) return conversions;

    std::array<std::array<double, attributes.size()>, statsByTier.size()> medians{};
    for (std::size_t tier = 0; tier < statsByTier.size(); ++tier)
    {
        auto& stats = statsByTier[tier];
        if (stats.empty()) continue;
        for (std::size_t i = 0; i < attributes.size(); ++i)
        {
            const auto attribute = attributes[i];
            std::ranges::sort(stats, {}, attribute);
            const double lower = stats[(stats.size() - 1) / 2].*attribute;
            const double upper = stats[stats.size() / 2].*attribute;
            medians[tier][i] = (lower + upper) * 0.5;
        }
    }

    const auto& target = medians[targetIndex];
    for (const int roleId : poolRoleIds())
    {
        const auto* definition = role(roleId);
        if (!definition || !backbone.canConvertTier(definition->Cost)) continue;

        auto& conversion = conversions[roleId];
        conversion.stats = authoredRoleCombatBase(*definition);
        const auto sourceIndex = definition->Cost - 1;
        const auto& source = medians[sourceIndex];
        for (std::size_t i = 0; i < attributes.size(); ++i)
        {
            auto& value = conversion.stats.*attributes[i];
            value = static_cast<int>(std::lround(target[i] + 0.5 * (value - source[i])));
        }

        const auto& offsets = backbone.backbonePowerOffsets[sourceIndex];
        for (std::size_t i = 0; i < conversion.castSlots.size(); ++i)
        {
            auto& slots = conversion.castSlots[i];
            slots = authoredRoleCastSlots(*this, *definition, static_cast<int>(i) + 1);
            if (!slots) continue;
            slots->normal.second = std::max(0, slots->normal.second + offsets.normalPowerOffset);
            slots->ultimate.second = std::max(0, slots->ultimate.second + offsets.ultimatePowerOffset);
        }
    }
    return conversions;
}

const ChessRoleCombatBase* ChessGameContent::backboneCombatBase(int roleId) const
{
    const auto found = backboneConversions_->find(roleId);
    return found == backboneConversions_->end() ? nullptr : &found->second.stats;
}

ChessRoleCombatBase ChessGameContent::roleCombatBase(const ChessRoleDefinition& role, int tier) const
{
    if (tier == role.Cost) return authoredRoleCombatBase(role);
    assert(tier == balance().talent(ChessTalentId::Backbone).targetTier);
    return backboneConversions_->at(role.ID).stats;
}

std::optional<ChessRoleCastSlots> ChessGameContent::roleCastSlots(
    const ChessRoleDefinition& role, int star, int tier, const ChessProtagonist* protagonist) const
{
    if (protagonist)
    {
        auto slots = authoredRoleCastSlots(*this, role, star);
        assert(role.ID == balance().protagonist().protagonistRoleId && slots && slots->hasTwoAuthoredSkills);
        if (protagonist->normal.magicId >= 0) slots->normal.first = magic(protagonist->normal.magicId);
        if (protagonist->ultimate.magicId >= 0) slots->ultimate.first = magic(protagonist->ultimate.magicId);
        return slots;
    }
    if (tier == role.Cost) return authoredRoleCastSlots(*this, role, star);
    assert(tier == balance().talent(ChessTalentId::Backbone).targetTier);
    return backboneConversions_->at(role.ID).castSlots[RoleSave::normalizeMagicStar(star) - 1];
}

}
