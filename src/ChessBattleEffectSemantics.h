#ifndef KYS_SRC_CHESS_BATTLE_EFFECT_SEMANTICS_H
#define KYS_SRC_CHESS_BATTLE_EFFECT_SEMANTICS_H

#include "ChessBattleEffectTypes.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace KysChess
{

bool statusBehaviorsEquivalent(
    const std::shared_ptr<const StatusBehaviorDefinition>& lhs,
    const std::shared_ptr<const StatusBehaviorDefinition>& rhs);

enum class StatusQuantityModel
{
    None,
    Layers,
    SharedLayers,
    TriggerCharges,
    Marks,
    DamageBlockCharges,
    Internal,
};

enum class StatusStorageModel
{
    ProducerOwnedContributions,
    SharedLayerDebuff,
    SelectedDebuffInstance,
    SharedDurationDebuff,
    SharedDurationBuff,
};

struct StatusCatalogEntry
{
    BattleStatusKind status;
    std::string_view label;
    StatusQuantityModel quantity;
    StatusStorageModel storage = StatusStorageModel::ProducerOwnedContributions;
    std::string_view detail{};

    constexpr bool negative() const
    {
        return storage != StatusStorageModel::ProducerOwnedContributions && storage != StatusStorageModel::SharedDurationBuff;
    }
    constexpr bool control() const { return status == BattleStatusKind::Stun || status == BattleStatusKind::Ice; }
};

inline constexpr auto statusCatalog = []
{
    using enum BattleStatusKind;
    using enum StatusQuantityModel;
    using enum StatusStorageModel;
    return std::to_array<StatusCatalogEntry>({
        {Poison, "中毒", TriggerCharges, SelectedDebuffInstance},
        {Bleed, "流血", SharedLayers, SharedLayerDebuff},
        {Stun, "眩暈", None, SharedDurationDebuff},
        {MpBlocked, "封內", None, SharedDurationDebuff, "無法回復內力"},
        {ColdPoison, "無法回復生命", None, SelectedDebuffInstance, "輕功降低25%"},
        {WitheredBone, "受到的傷害+25%", None, SelectedDebuffInstance, "生命回復量-75%"},
        {SevenStarMark, "穿甲印記", Marks, SelectedDebuffInstance},
        {NeutralizeForce, "替對手回復內力", TriggerCharges, SelectedDebuffInstance, "命中時觸發"},
        {Blinded, "出招落空", TriggerCharges, SelectedDebuffInstance},
        {NextAttackMiss, "下一次受到攻擊必定落空", TriggerCharges},
        {DamageBlockLayer, "傷害抵擋", DamageBlockCharges},
        {SingleHitCapLayer, "下次承傷上限", TriggerCharges},
        {BattleSpirit, "戰意", Layers},
        {TrueQi, "真氣", Layers},
        {PoisonExplosion, "毒爆", Layers},
        {Shadowless, "無影", None},
        {SwordGuard, "劍意護身", TriggerCharges},
        {NextAttackCritical, "下一次攻擊必定暴擊", Internal},
        {Berserk, "狂暴", None},
        {Huagong, "化功", None, SelectedDebuffInstance},
        {Ice, "冰封", None, SharedDurationDebuff},
        {InternalInjury, "內傷", SharedLayers, SharedLayerDebuff, "下次出招後全部反噬"},
        {Exposed, "破綻", TriggerCharges, SelectedDebuffInstance, "下次受擊必定暴擊，每招限一次"},
        {TransmittedPower, "傳功", TriggerCharges, ProducerOwnedContributions, "下次普攻改為施放自己的絕招，不消耗內力"},
        {LifeDeathSeal, "生死符", TriggerCharges, SelectedDebuffInstance, "下次施放絕招後眩暈"},
        {HealingBlocked, "禁療", None, SelectedDebuffInstance, "無法回復生命"},
        {BladeParry, "截刃護陣", TriggerCharges, SharedDurationBuff, "招架下一擊並回復內力"},
    });
}();

static_assert(statusCatalog.size()
    == static_cast<std::size_t>(BattleStatusKind::Count));
static_assert([]
{
    for (std::size_t i = 0; i < statusCatalog.size(); ++i)
        if (static_cast<std::size_t>(statusCatalog[i].status) != i) return false;
    return true;
}());

inline constexpr const StatusCatalogEntry& statusCatalogEntry(BattleStatusKind status)
{
    const auto index = static_cast<std::size_t>(status);
    assert(index < statusCatalog.size());
    assert(statusCatalog[index].status == status);
    return statusCatalog[index];
}

inline constexpr std::string_view statusQuantityCounter(StatusQuantityModel quantity)
{
    switch (quantity)
    {
    case StatusQuantityModel::Layers: return "層";
    case StatusQuantityModel::SharedLayers: return "層";
    case StatusQuantityModel::TriggerCharges: return "次";
    case StatusQuantityModel::Marks: return "枚";
    case StatusQuantityModel::DamageBlockCharges: return "次";
    case StatusQuantityModel::None:
    case StatusQuantityModel::Internal:
        return { };
    }
    return { };
}

inline constexpr int CanonicalPoisonIntervalFrames = 30;

std::shared_ptr<const StatusBehaviorDefinition> statusBehavior(std::vector<EffectRule> rules);
std::shared_ptr<const StatusBehaviorDefinition> passiveStatus(std::vector<EffectAction> actions);
std::shared_ptr<const StatusBehaviorDefinition> incomingHitGuard(int restoreMp);
std::shared_ptr<const StatusBehaviorDefinition> poisonStatusBehavior(int damagePercent);
ApplyStatusAction poisonApplication(int ticks, int damagePercent,
    EffectStackPolicy policy = EffectStackPolicy::KeepStrongest);

EffectRule hitPoisonRule(int ticks, int damagePct, std::optional<int> chancePct = {});
EffectRule hitBleedRule(int stacks, int limit, std::optional<int> chancePct = {}, int durationFrames = 0);

int scaleEffectAmount(const EffectNumber& number, std::int64_t value, int divisor, int layers);
int passiveEffectAmount(const EffectNumber& number, int layers = 1);
std::shared_ptr<const StatusBehaviorDefinition> catalogStatusBehavior(
    BattleStatusKind status, EffectNumber neutralizeRecovery = {});
struct BattleAttributeInfo
{
    std::string_view label;
    bool percentagePoints{};
};

BattleAttributeInfo battleAttributeInfo(BattleAttribute attribute);

}    // namespace KysChess

#endif // KYS_SRC_CHESS_BATTLE_EFFECT_SEMANTICS_H
