#include "BattleFloatingText.h"

#include "battle/BattlePresentation.h"

#include <algorithm>
#include <cassert>
#include <format>
#include <utility>

namespace
{
float damageTextImpactScale(int damage, int maxHp)
{
    if (damage <= 0 || maxHp <= 0)
    {
        return 1.0f;
    }

    float ratio = static_cast<float>(damage) / static_cast<float>(maxHp);
    return (std::max)(0.0f, (std::min)(ratio / 0.2f, 1.0f));
}

std::uint8_t damageTextAlpha(int damage, int maxHp)
{
    float impactScale = damageTextImpactScale(damage, maxHp);
    return static_cast<std::uint8_t>(192 + (255 - 192) * impactScale);
}

std::string damageNumberText(int damage, int criticalMultiplier, BattleDamageTextStyle style)
{
    assert(damage > 0);
    assert(criticalMultiplier == 0 || criticalMultiplier >= 100);
    if (style == BattleDamageTextStyle::Compact) return std::to_string(damage);
    if (criticalMultiplier == 0) return std::to_string(-damage);
    return std::format("-{} ({})", damage, KysChess::Battle::criticalMultiplierLabel(criticalMultiplier));
}
}

int battleDamageTextSize(int baseSize, int damage, int maxHp)
{
    float impactScale = damageTextImpactScale(damage, maxHp);
    float sizeScale = 0.82f + 0.18f * impactScale;
    return (std::max)(1, int(baseSize * sizeScale + 0.5f));
}

void addBattleDamageNumber(std::deque<BattleTextEffect>& texts, const BattleDamageNumber& hit, BattleDamageTextStyle style)
{
    assert(hit.amount > 0);
    // Rapid hits on the same target merge into one number without resetting lifetime, so continuous damage does not keep text stuck onscreen.
    const auto recent = std::ranges::find_if(texts, [&](const auto& text) {
        return text.FollowUnitId == hit.targetUnitId && text.DamageAmount > 0
            && text.CriticalMultiplier == hit.criticalMultiplier
            && text.Frame <= BattleDamageMergeFrames;
    });
    const int damage = hit.amount + (recent == texts.end() ? 0 : recent->DamageAmount);
    const int size = battleDamageTextSize(hit.textSize, damage, hit.maxHp)
        + (hit.criticalMultiplier > 0 ? 3 : 0);
    const auto alpha = damageTextAlpha(damage, hit.maxHp);
    if (recent != texts.end())
    {
        recent->Pos = hit.position;
        recent->DamageAmount = damage;
        recent->Text = damageNumberText(damage, hit.criticalMultiplier, style);
        recent->Size = std::max(recent->Size, size);
        recent->color.a = std::max(recent->color.a, alpha);
        return;
    }
    // Keep one slot for normal damage; heavy or critical hits allow a second slot that may overlap.
    const bool hasCritical = std::ranges::any_of(texts, [&](const auto& text) {
        return text.FollowUnitId == hit.targetUnitId && text.CriticalMultiplier > 0;
    });
    const int maximum = hit.criticalMultiplier > 0 || hasCritical || damage >= hit.maxHp / 5 ? 2 : 1;
    int active{};
    for (const auto& text : texts)
        if (text.FollowUnitId == hit.targetUnitId && text.DamageAmount > 0) ++active;
    for (; active >= maximum; --active)
    {
        // Replace normal numbers first so a follow-up normal hit does not immediately overwrite a critical callout.
        auto oldest = std::ranges::find_if(texts, [&](const auto& text) {
            return text.FollowUnitId == hit.targetUnitId && text.DamageAmount > 0
                && text.CriticalMultiplier == 0;
        });
        if (oldest == texts.end())
            oldest = std::ranges::find_if(texts, [&](const auto& text) {
                return text.FollowUnitId == hit.targetUnitId && text.DamageAmount > 0;
            });
        texts.erase(oldest);
    }

    BattleTextEffect effect;
    effect.DamageAmount = damage;
    effect.CriticalMultiplier = hit.criticalMultiplier;
    effect.Text = damageNumberText(damage, hit.criticalMultiplier, style);
    effect.color = hit.color;
    effect.Pos = hit.position;
    effect.FollowUnitId = hit.targetUnitId;
    effect.Size = size;
    effect.color.a = alpha;
    texts.push_back(std::move(effect));
}

void advanceBattleFloatingText(std::deque<BattleTextEffect>& texts)
{
    for (auto& text : texts) ++text.Frame;
    std::erase_if(texts, [](const auto& text) { return text.Frame >= BattleTextLifetimeFrames; });
}

std::uint8_t battleTextRenderAlpha(const BattleTextEffect& effect)
{
    return static_cast<std::uint8_t>(effect.color.a
        * std::clamp(float(BattleTextLifetimeFrames - effect.Frame) / 8.0f, 0.0f, 1.0f));
}
