#ifndef KYS_SRC_CHESS_GAMEPLAY_EFFECT_INTERNAL_H
#define KYS_SRC_CHESS_GAMEPLAY_EFFECT_INTERNAL_H

#include "ChessBattleEffectSemantics.h"
#include "ChessBattleTerms.h"
#include "ChessGameplayEffect.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <format>
#include <limits>
#include <utility>

namespace KysChess::GameplayEffects
{

// Compact descriptions follow "<trigger>: <effect>", with chance after the colon and durations in seconds.
// Use "+N ATK / +N DEF" style for attack/defense and "<stat>+N" for others; keep runtime details in full descriptions only.
inline std::string compactAttributeDescription(BattleAttribute attribute, int amount, bool percent)
{
    const auto unit = percent ? "%" : "";
    switch (attribute)
    {
    case BattleAttribute::Attack: return std::format("{:+}{}攻", amount, unit);
    case BattleAttribute::Defence: return std::format("{:+}{}防", amount, unit);
    case BattleAttribute::Speed: return std::format("輕功{:+}{}", amount, unit);
    case BattleAttribute::BlockChance: return std::format("格擋{:+}{}", amount, unit);
    case BattleAttribute::DodgeChance: return std::format("閃避{:+}{}", amount, unit);
    case BattleAttribute::CriticalChance: return std::format("暴擊{:+}{}", amount, unit);
    case BattleAttribute::CriticalDamage: return std::format("暴傷{:+}{}", amount, unit);
    default: std::unreachable();
    }
}

// Each effect declares its inputs once. Catalog registration records the
// fields in declaration order. Compiling or describing an effect reads the
// validated values in the same order. Only the effect type can vary the schema.
struct EffectFields
{
    std::vector<GameplayEffectParameter>* schema{};
    std::span<const int> values;
    bool doubleMagnitudes{};

    int field(GameplayEffectParameter parameter, bool enabled = true)
    {
        if (!enabled) return 0;
        if (schema)
        {
            schema->push_back(parameter);
            return parameter.defaultValue.value_or(parameter.minimum);
        }
        assert(!values.empty());
        const int value = values.front();
        values = values.subspan(1);
        return value;
    }

    template<std::size_t N>
    std::array<int, N> integerList(std::string_view name, int minimum, int maximum)
    {
        std::array<int, N> result{};
        if (schema)
        {
            schema->push_back({.name = name, .minimum = minimum, .maximum = maximum, .count = N});
            result.fill(minimum);
        }
        else
        {
            assert(values.size() >= N);
            std::ranges::copy(values.first(N), result.begin());
            values = values.subspan(N);
        }
        return result;
    }

    // Neigong doubling changes magnitudes only, leaving intervals and triggers alone.
    int magnitude(GameplayEffectParameter parameter)
    {
        const int value = field(parameter);
        if (!doubleMagnitudes) return value;
        return std::clamp(value * 2, parameter.minimum, parameter.maximum);
    }

    std::string_view parameterError() const { return {}; }
    std::string describeWithGlossary(EffectDescriptionContext) const { return {}; }
};

template<class T>
class NamedEffect final : public GameplayEffectDefinition
{
public:
    explicit NamedEffect(std::span<const int> values) : values_(values.begin(), values.end()) {}

    std::string_view typeName() const override { return T::Name; }
    std::vector<EffectRule> buildRules() const override { return read().buildRules(); }
    std::vector<EffectRule> doubledRules() const override { return read(true).buildRules(); }
    std::string_view parameterError() const override { return read().parameterError(); }
    std::string describe(EffectDescriptionContext context) const override { return read().describe(context); }
    std::string describeWithGlossary(EffectDescriptionContext context) const override
    {
        return read().describeWithGlossary(context);
    }

private:
    T read(bool doubleMagnitudes = false) const
    {
        T result{EffectFields{.values = values_, .doubleMagnitudes = doubleMagnitudes}};
        assert(result.values.empty());
        return result;
    }

    std::vector<int> values_;
};

template<class T>
GameplayEffectRegistration registration()
{
    GameplayEffectRegistration entry{T::Name};
    // Construct the effect once so its field initializers populate the schema.
    static_cast<void>(T{EffectFields{.schema = &entry.parameters}});
    entry.create = [](std::span<const int> values) { return std::make_shared<NamedEffect<T>>(values); };
    return entry;
}

inline ApplyStatusAction stackingStatus(BattleStatusKind status, int stacks, int limit,
    std::shared_ptr<const StatusBehaviorDefinition> behavior)
{
    return {.status = status, .stacks = stacks, .stack = EffectStackPolicy::AddStack,
        .stackLimit = limit, .behavior = std::move(behavior)};
}

inline std::vector<EffectAction> berserkActions(
    int criticalPercent, int attackSpeedPercent, int lifestealPercent, int frames, bool appliedBeforeStatusTick = false)
{
    auto behavior = statusBehavior({{
        .event = EffectEvent::DamageResolved,
        .observation = EffectObservationScope::StatusHolderEventSource,
        .selector = {EffectSelectorKind::StatusHolder},
        .conditions = {EffectCheck::OwnerDealtDamage, EffectCheck::AttackDamage},
        .actions = {ChangeResourceAction{
            .amount = {.base = EffectNumberBase::FinalHpDamage, .percent = lifestealPercent},
            .healKind = EffectHealKind::Lifesteal}},
    }});
    return {ChangeResourceAction{.resource = BattleResource::ActiveCooldown,
                .amount = EffectNumber{.base = EffectNumberBase::TargetCurrentCooldown, .percent = 100},
                .kind = ResourceChangeKind::Remove},
        RemoveStatusAction{.statuses = {BattleStatusKind::Stun}},
        ModifyAttributeAction{.attribute = BattleAttribute::CriticalChance,
            .amount = EffectNumber{.flat = criticalPercent},
            .operation = AttributeOperation::PercentagePointAdd,
            .durationFrames = frames},
        ModifyAttributeAction{.attribute = BattleAttribute::AttackSpeed,
            .amount = EffectNumber{.flat = attackSpeedPercent},
            .operation = AttributeOperation::PercentagePointAdd,
            .durationFrames = frames},
        ApplyStatusAction{.status = BattleStatusKind::Berserk,
            // Frame-start effects decrement status timers on the same frame; add 1 tick back so expiry matches the
            // attribute modifier.
            .durationFrames = frames + (appliedBeforeStatusTick ? 1 : 0),
            .stack = EffectStackPolicy::Refresh,
            .stackLimit = 1,
            .behavior = std::move(behavior)}};
}

inline std::string berserkDescription(EffectDescriptionContext context,
    int criticalPercent, int attackSpeedPercent, int lifestealPercent, int frames)
{
    return std::format("立即準備下次出招並解除眩暈。狂暴{}，暴擊率+{}%、攻速+{}%、攻擊吸血{}%",
        context.duration(frames), criticalPercent, attackSpeedPercent, lifestealPercent);
}

inline ChangeResourceAction recoveryAmount(BattleResource resource, int flat, int perStar, int maxHpPercent,
    EffectNumberBase hpBase = EffectNumberBase::TargetMaxHp)
{
    ChangeResourceAction action{
        .resource = resource,
        .amount = EffectNumber{ .base = hpBase, .flat = flat, .percent = maxHpPercent },
        .kind = resource == BattleResource::Hp ? ResourceChangeKind::Restore : ResourceChangeKind::Grant
    };
    if (perStar != 0)
    {
        action.additionalAmount = EffectNumber{ .base = EffectNumberBase::SourceStar, .percent = perStar * 100 };
    }
    return action;
}

inline std::string describeScaledAmount(int flat, int perStar, int maxHpPercent, auto formatAmount)
{
    std::string result;
    const auto append = [&](std::string term)
    {
        if (!result.empty()) result += "+";
        result += term;
    };
    if (flat) append(formatAmount(flat));
    if (perStar) append(std::format("{}×星級", formatAmount(perStar)));
    if (maxHpPercent) append(std::format("血上限{}%", maxHpPercent));
    if (result.empty()) return formatAmount(0);
    return result;
}

inline std::string recoveryDescription(int flat, int perStar, int maxHpPercent)
{
    return describeScaledAmount(flat, perStar, maxHpPercent, [](int amount) { return std::to_string(amount); });
}

inline std::string recoveryDurationDescription(EffectDescriptionContext context, int flatTicks, int perStarTicks)
{
    return describeScaledAmount(flatTicks, perStarTicks, 0, [&](int frames) { return context.duration(frames); });
}

inline ApplyStatusAction catalogStatus(ApplyStatusAction action, EffectNumber neutralizeRecovery = {})
{
    action.behavior = catalogStatusBehavior(action.status, neutralizeRecovery);
    return action;
}


}    // namespace KysChess::GameplayEffects

#endif // KYS_SRC_CHESS_GAMEPLAY_EFFECT_INTERNAL_H
