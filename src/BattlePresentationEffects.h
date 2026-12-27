#ifndef KYS_SRC_BATTLE_PRESENTATION_EFFECTS_H
#define KYS_SRC_BATTLE_PRESENTATION_EFFECTS_H

#include "Engine.h"
#include "BattleWugongVfx.h"
#include "BattleFogOfWar.h"
#include "ChessVfxIds.h"
#include "Point.h"
#include "TextureManager.h"
#include "battle/BattleVisualEvent.h"
#include "battle/BattleWaveGeometry.h"

#include <algorithm>
#include <boost/circular_buffer.hpp>
#include <boost/container/static_vector.hpp>
#include <cassert>
#include <deque>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

struct BattleAreaEffectSnapshot
{
    // Uses the same simulation frames as area lifetimes; does not advance during death hitstop or slow-motion scene ticks.
    int frame{ };
    std::vector<KysChess::Battle::BattleAreaPresentation> areas;
};

struct BattleProjectileTrailSample
{
    Pointf position;
    int age{ };
    Pointf direction;
    float reveal = 1.0f;
};

inline constexpr float ROLE_STATUS_VFX_Z_OFFSET = 42.0f;
inline constexpr int BattleProjectileTrailFrames = 6;
inline constexpr int BattleImpactLightFrames = 8;
inline constexpr int BattleTextLifetimeFrames = 30;
inline constexpr int BattleDamageMergeFrames = 10;
inline constexpr float BattleQiHeight = 78.0f;
inline constexpr float BattleQiHandReach = 40.0f;
inline constexpr int BattleMeleeStrikeFrames = 14;
inline constexpr int BattleMeleeFadeFrames = 6;
inline constexpr int BattleMaxTrailSamples = 2;
inline constexpr int BattleConductionFadeFrames = 6;
inline constexpr int BattleLionRoarFrames = 50;
inline constexpr float BattleChainHeight = BattleQiHeight - 18;
inline constexpr float BattleQiBodyLength = 150.0f;

enum class BattleSwordCue { None, Departure, Arrival, FallingLeaf, Disarm, Miss, Intercept, Parry };

struct BattleAttackEffect
{
    Pointf Pos;
    Pointf Velocity;
    Pointf RenderDirection;
    Color Tint{ 255, 255, 255, 255 };
    KysChess::Battle::BattleRoleEffectType RoleEffectType = KysChess::Battle::BattleRoleEffectType::Standard;
    int Frame = 0;
    int TotalFrame = 1;
    int TotalEffectFrame = 1;
    std::optional<BattleCommonVfx> CommonVfx;
    int FollowUnitId = -1;
    int VisualAttackId = -1;
    int VisualEffectId = -1;
    int VisualTeam = -1;
    int Through = 0;
    int SourceUnitId = -1;
    int TargetUnitId = -1;
    std::optional<BattleVfxProfile> WugongVfx;
    BattleVfxPhase WugongPhase = BattleVfxPhase::Flight;
    bool HasLaunchPose{ };
    bool UltimateCast{};
    KysChess::Battle::BattleAttackForm AttackForm{};
    float FanSlope = KysChess::Battle::BattleAttackTagConfig{}.fan.slope;
    Pointf TravelOrigin;
    Pointf TravelTarget;
    Pointf LaunchMuzzle;
    boost::circular_buffer<BattleProjectileTrailSample> Trail{BattleMaxTrailSamples};
    Pointf ImpactPosition;
    // Resolve on the first displayed frame, once the camera and exact sprite
    // bank are known. The physical event and projectile path stay intact.
    std::optional<Pointf> ContactOffset;
    std::optional<Pointf> CrossCutDirection;
    bool TautCord{};
    bool ReturnWind{};
    bool TransferTrail{};
    BattleSwordCue SwordCue{};
    int WeaponType{};
    int ImpactFrames{ };
    bool HoldPiercingContact{};

    int renderTeam() const
    {
        return VisualTeam;
    }
};

struct BattleTextEffect
{
    Pointf Pos;
    std::string Text;
    int Size = 15;
    int Frame = 0;
    int FollowUnitId = -1;
    Color color;
    int Type = 0;
    int DamageAmount{};
    int CriticalMultiplier{};
};

inline bool usesOrdinaryRangedArt(const BattleAttackEffect& effect)
{
    return effect.AttackForm == KysChess::Battle::BattleAttackForm::Ranged && effect.WugongVfx
        && !effect.WugongVfx->signature;
}

inline bool isBattleConductionLink(const BattleAttackEffect& effect)
{
    return effect.AttackForm == KysChess::Battle::BattleAttackForm::Chain && effect.WugongPhase == BattleVfxPhase::Flight;
}

inline bool hasBattleChainBurst(const BattleAttackEffect& effect)
{
    return effect.AttackForm == KysChess::Battle::BattleAttackForm::Chain
        && effect.WugongVfx && effect.WugongVfx->chainImpactFrames > 0;
}

inline int battleLinkFadeFrames(const BattleAttackEffect& effect)
{
    // Keep the previous two hops visible while their material bursts disperse.
    return hasBattleChainBurst(effect) ? 14 : BattleConductionFadeFrames;
}

inline int battleLinkContactFrames(const BattleAttackEffect& effect)
{
    return std::max(BattleImpactLightFrames, battleLinkFadeFrames(effect));
}

inline int battleConductionAfterglow(const BattleAttackEffect& effect)
{
    return effect.ImpactFrames ? battleLinkContactFrames(effect) - effect.ImpactFrames : 0;
}

inline float battleLinkFade(const BattleAttackEffect& effect)
{
    return float(battleConductionAfterglow(effect)) / battleLinkFadeFrames(effect);
}

inline bool isBattleLionCast(const BattleAttackEffect& effect)
{
    return effect.AttackForm == KysChess::Battle::BattleAttackForm::Ring
        && effect.WugongPhase == BattleVfxPhase::Cast && effect.VisualEffectId == KysChess::VFX_LION_ROAR;
}

inline float battleAttackHeight(const BattleAttackEffect& effect)
{
    if (isBattleLionCast(effect))
    {
        const float reach = std::clamp((effect.Frame - 4) / 22.f, 0.f, 1.f);
        return 33 + 24 * (1 - reach) * (1 - reach);
    }
    if (effect.WugongPhase == BattleVfxPhase::Impact && hasBattleChainBurst(effect)) return BattleChainHeight;
    return BattleQiHeight;
}

inline std::uint8_t battleAttackRenderAlpha(const BattleAttackEffect& effect)
{
    if (effect.FollowUnitId >= 0) return effect.Tint.a;
    assert(effect.TotalFrame > 0);
    if (effect.WugongPhase == BattleVfxPhase::Strike)
        return static_cast<std::uint8_t>(effect.Tint.a
            * std::clamp(float(BattleMeleeStrikeFrames - effect.Frame) / BattleMeleeFadeFrames, 0.0f, 1.0f));
    // Ranged impacts play through the martial art's own frames before fading at the end; Six-Meridian keeps its original fade cadence.
    const bool rangedContact = effect.AttackForm == KysChess::Battle::BattleAttackForm::Ranged
        && effect.WugongPhase == BattleVfxPhase::Impact
        && (!effect.WugongVfx || effect.WugongVfx->id != KysChess::VFX_MERIDIAN_PROJECTILE);
    int fadeFrames = rangedContact ? 3 : 8;
    if (isBattleConductionLink(effect))
    {
        const float remaining = 1.f - battleLinkFade(effect);
        return static_cast<std::uint8_t>(effect.Tint.a * std::max(0.f, remaining));
    }
    if (usesOrdinaryRangedArt(effect))
    {
        // Flight reveals by clipping ahead of the hand plane; impact holds a bright core for the first four frames, then fades across the rest.
        if (effect.WugongPhase == BattleVfxPhase::Flight)
        {
            // Hand single-target projectiles off to the impact animation on contact so the tip does not poke through the target.
            if (!effect.Through && effect.ImpactFrames > 0) return 0;
            fadeFrames = 3;
        }
        if (effect.WugongPhase == BattleVfxPhase::Impact) fadeFrames = std::max(1, effect.TotalFrame - 4);
    }
    fadeFrames = std::min(fadeFrames, effect.TotalFrame);
    return static_cast<std::uint8_t>(effect.Tint.a
        * std::clamp(float(effect.TotalFrame - effect.Frame) / fadeFrames, 0.0f, 1.0f));
}

inline float battleProjectileReveal(const BattleAttackEffect& effect, Pointf head)
{
    if (effect.AttackForm != KysChess::Battle::BattleAttackForm::Ranged) return 1;
    const bool ray = effect.WugongVfx.has_value() || effect.VisualEffectId == KysChess::VFX_QI_PROJECTILE
        || effect.VisualEffectId == KysChess::VFX_MERIDIAN_PROJECTILE;
    if (!effect.HasLaunchPose || !ray) return 1.0f;
    auto direction = effect.RenderDirection;
    direction.normXYTo(1.0f);
    // Reveal only the portion past the shared hand plane, using forward-projected distance for flanking angles.
    const auto offset = head - effect.LaunchMuzzle;
    const float distance = offset.x * direction.x + offset.y * direction.y;
    const float bodyLength = effect.WugongVfx ? battleWugongBodyLength(*effect.WugongVfx)
        : effect.VisualEffectId == KysChess::VFX_MERIDIAN_PROJECTILE ? 180.0f : BattleQiBodyLength;
    if (bodyLength <= 0.0f) return 1.0f;
    return std::clamp(distance / bodyLength, 0.0f, 1.0f);
}

inline void recordBattleProjectilePosition(BattleAttackEffect& effect, Pointf position)
{
    if (effect.AttackForm != KysChess::Battle::BattleAttackForm::Ranged) return;
    if (effect.WugongPhase == BattleVfxPhase::Strike) return;
    // New assets already include a short tail so only the actual projectile is drawn; legacy assets still use positional afterimages.
    if (effect.WugongVfx) return;
    if (effect.HasLaunchPose && effect.Frame < 4) return;
    if ((position - effect.Pos).norm() > 0.5f)
    {
        const auto head = effect.Pos;
        effect.Trail.push_front({head, {}, effect.RenderDirection, battleProjectileReveal(effect, head)});
    }
}

struct BattleAttackSpriteSample
{
    Pointf position;
    std::uint8_t alpha{ };
    bool trail{ };
    Pointf direction;
    float reveal = 1.0f;
    int frameLag{};
};

inline bool battleAttackUsesDirectionalSprite(const BattleAttackEffect& effect)
{
    return effect.AttackForm != KysChess::Battle::BattleAttackForm::Ranged
        || effect.WugongVfx.has_value() || effect.VisualEffectId == KysChess::VFX_QI_PROJECTILE
        || effect.VisualEffectId == KysChess::VFX_PALM_PROJECTILE
        || effect.VisualEffectId == KysChess::VFX_MERIDIAN_PROJECTILE;
}

inline Color battleAttackLightColor(const BattleAttackEffect& effect)
{
    if (effect.WugongVfx)
    {
        const auto c = effect.WugongVfx->color;
        return {c.r, c.g, c.b, 255};
    }
    if (effect.RoleEffectType == KysChess::Battle::BattleRoleEffectType::FireCue) return {255, 152, 64, 255};
    if (effect.VisualEffectId == KysChess::VFX_MERIDIAN_PROJECTILE) return {184, 255, 222, 255};
    return battleAttackUsesDirectionalSprite(effect) ? Color{255, 222, 160, 255} : Color{160, 212, 255, 255};
}

// The package samples its ink as well as the luminous core. Use the hue of
// that sample at emission brightness when the projectile is in flight.
inline Color battleProjectileLightColor(Color ink)
{
    const float gain = 244.f / std::max({ink.r, ink.g, ink.b, uint8_t{1}});
    const auto channel = [gain](uint8_t value) { return static_cast<uint8_t>(value * gain); };
    return {channel(ink.r), channel(ink.g), channel(ink.b), 255};
}

inline BattleFogLight battleProjectileLight(Pointf position, float radius, Color ink, float emission)
{
    return {position, radius, battleProjectileLightColor(ink), emission * 1.07f, emission * 1.14f};
}

struct BattleProjectileShadow
{
    Pointf center, along, across;
    float opacity{};
};

inline std::optional<BattleProjectileShadow> battleProjectileShadow(const BattleAttackEffect& effect)
{
    if (!usesOrdinaryRangedArt(effect) || effect.WugongPhase != BattleVfxPhase::Flight) return {};
    // A solid shaft casts a lengthwise shadow. A cutting edge is wider across
    // the direction of travel. Leave energy, chains and impact art shadowless.
    const auto shape = effect.WugongVfx->shadow;
    if (shape == BattleVfxShadow::None) return {};
    const bool shaft = shape == BattleVfxShadow::Shaft;
    const float reveal = battleProjectileReveal(effect, effect.Pos);
    const float opacity = battleAttackRenderAlpha(effect) / 255.f * reveal * .32f;
    if (opacity == 0) return {};
    Pointf axis{effect.RenderDirection.x, effect.RenderDirection.y};
    axis.normXYTo(1);
    const float length = battleWugongBodyLength(*effect.WugongVfx) * reveal;
    const Pointf foot{effect.Pos.x, effect.Pos.y, 1};
    return BattleProjectileShadow{foot - axis * (length * (shaft ? .50f : .30f)),
        axis * (length * (shaft ? .60f : .38f)), Pointf{-axis.y, axis.x} * (shaft ? 14.f : 28.f), opacity};
}

inline Pointf battleStrikePosition(const BattleAttackEffect& effect, Pointf position)
{
    if (effect.WugongPhase == BattleVfxPhase::Impact && effect.ContactOffset) return position + *effect.ContactOffset;
    if (effect.WugongPhase != BattleVfxPhase::Strike) return position;
    // A point-blank strike can resolve on release. Its brush and light must
    // reach the contact on the same tick as the hit and damage number.
    if (effect.ImpactFrames) return effect.ImpactPosition;
    if (effect.Frame >= 4 || effect.SourceUnitId < 0) return position;
    const float t = effect.Frame / 4.0f;
    return effect.LaunchMuzzle + (position - effect.LaunchMuzzle) * t;
}

// The bolt art supplies the kinks. Its endpoints and head light share a single world-space segment.
inline BattleConductionPath battleConductionPath(const BattleAttackEffect& effect)
{
    const Pointf height{0, 0, BattleChainHeight};
    const auto from = effect.HasLaunchPose ? effect.LaunchMuzzle + Pointf{0, 0, BattleQiHeight}
                                           : effect.TravelOrigin + height;
    const auto to = (effect.ImpactFrames ? effect.ImpactPosition : effect.TravelTarget) + height;
    const float length = (effect.TravelTarget - effect.TravelOrigin).norm();
    const float head = effect.ImpactFrames || length < .01f ? 1.f
        : std::min(1.f, (effect.Pos - effect.TravelOrigin).norm() / length);
    const float fade = battleLinkFade(effect);
    const float tail = hasBattleChainBurst(effect) ? fade * fade * fade * fade : fade;
    return {from, to, head, tail, (effect.VisualAttackId & 1) != 0};
}

struct BattleWaveSample
{
    float width;
    int frame;
    float progress{};
    float rotation{};

    float sunAngle() const { return rotation - 2 * std::numbers::pi_v<float> * progress; }
};

// Curved energy arc from one fighter to another; self-transfers orbit overhead before settling.
inline Pointf battleTransferPosition(Pointf from, Pointf to, float t, float lift = 60.f)
{
    const auto span = from - to;
    if (span.x == 0 && span.y == 0 && span.z == 0)
    {
        const float wave = std::sin(std::numbers::pi_v<float> * t);
        const float angle = 2.f * std::numbers::pi_v<float> * t;
        const float radius = 44.f * wave;
        return to + Pointf{radius * std::cos(angle), radius * std::sin(angle), BattleQiHeight + lift * wave};
    }
    const float turn = 1.16f * t;
    const float r = 1 - t * t;
    return to + Pointf{
        (span.x * std::cos(turn) - span.y * std::sin(turn)) * r,
        (span.y * std::cos(turn) + span.x * std::sin(turn)) * r,
        BattleQiHeight + span.z * (1 - t) + lift * t * (1 - t)};
}

struct BattleTransferPath
{
    Pointf from, to;
    float head, tail, alpha;
    bool inheritance;

    Pointf at(float u) const
    {
        return battleTransferPosition(from, to, std::lerp(tail, head, u), inheritance ? 88.f : 60.f);
    }
};

// Siphon follows the contact back to its cast origin. Explicit transfers travel from donor to recipient.
inline BattleTransferPath battleTransferPath(const BattleAttackEffect& effect)
{
    const float age = float(effect.Frame) / (effect.TotalFrame - 2);
    return {effect.TransferTrail ? effect.TravelOrigin : effect.Pos,
        effect.TransferTrail ? effect.TravelTarget : effect.TravelOrigin,
        std::min(age, 1.f), std::max(0.f, age - .42f),
        std::min({1.f, age * 8, (effect.TotalFrame - effect.Frame) * .36f}),
        effect.TransferTrail && effect.UltimateCast};
}

// A travelling front animates by distance. An instant hit already covers its
// whole radius, so advance the material by lifetime without moving the ridge.
inline BattleWaveSample battleWaveSample(const BattleAttackEffect& effect, const BattleVfxClip& clip, float radius,
    std::optional<float> pulseAge = {})
{
    if (effect.AttackForm != KysChess::Battle::BattleAttackForm::Ring || !effect.WugongVfx->ring)
    {
        const int frame = pulseAge ? std::min(int(*pulseAge * clip.count), clip.count - 1)
                                   : std::max(0, effect.Frame) % clip.count;
        const float t = effect.AttackForm == KysChess::Battle::BattleAttackForm::Ring ? pulseAge.value_or(0) : 0;
        return {28 * battleFormVfxScale(effect.AttackForm), frame, t, -.6f * std::numbers::pi_v<float> * t};
    }
    const auto& ring = *effect.WugongVfx->ring;
    const float range = (effect.TravelTarget - effect.TravelOrigin).norm();
    const float t = pulseAge.value_or(range > 0 ? std::min(1.f, radius / range) : 0);
    return {ring.width, int(t * ring.cycles * clip.count) % clip.count, t,
        -2 * std::numbers::pi_v<float> * ring.turns * t};
}

inline void appendBattleAttackLights(std::vector<BattleFogLight>& lights, const BattleAttackEffect& effect, Pointf position)
{
    using KysChess::Battle::BattleAttackForm;
    if (effect.ReturnWind || effect.SwordCue != BattleSwordCue::None) return;
    const auto color = battleAttackLightColor(effect);
    if (effect.TransferTrail)
    {
        const auto path = battleTransferPath(effect);
        if (path.alpha > 0)
        {
            const float radius = path.inheritance ? 135.f : 110.f;
            const float energy = path.alpha * (path.inheritance ? 1.15f : .90f);
            lights.push_back({path.at(1), radius, battleProjectileLightColor(color), energy, energy});
        }
        return;
    }
    const float alpha = battleAttackRenderAlpha(effect) / 255.0f * battleFormVfxScale(effect.AttackForm);
    if (alpha == 0) return;
    if (KysChess::Battle::isBattleWave(effect.AttackForm) && effect.WugongPhase == BattleVfxPhase::Flight)
    {
        const float radius = (position - effect.TravelOrigin).norm();
        if (effect.AttackForm == BattleAttackForm::Ring && effect.WugongVfx && effect.WugongVfx->ring
            && effect.VisualEffectId == KysChess::VFX_NINE_SUNS)
        {
            const float angle = battleWaveSample(effect, *effect.WugongVfx->wave, radius).sunAngle();
            lights.push_back({effect.TravelOrigin + Pointf{radius * std::cos(angle), radius * std::sin(angle), 12},
                95, color, alpha * .8f, alpha});
        }
        const int steps = effect.AttackForm == BattleAttackForm::Ring ? 12 : 4;
        const int samples = effect.AttackForm == BattleAttackForm::Ring ? steps : steps + 1;
        for (int i = 0; i < samples; ++i)
        {
            const auto point = KysChess::Battle::battleWaveFrontPoint(effect.AttackForm,
                effect.TravelOrigin, effect.RenderDirection, radius, float(i) / steps, effect.FanSlope);
            lights.push_back({point + Pointf{0, 0, 24},
                125, color, alpha * .30f, alpha * .75f});
        }
        return;
    }
    if (isBattleConductionLink(effect))
    {
        const auto path = battleConductionPath(effect);
        if (effect.ImpactFrames && hasBattleChainBurst(effect)) return;
        if (path.head > 0 && battleConductionAfterglow(effect) < 3)
        {
            const bool hit = effect.ImpactFrames > 0;
            const float energy = alpha * (hit ? 1.32f : .80f);
            lights.push_back({path.at(path.head), hit ? 130.f : 106.f, battleProjectileLightColor(color), energy, energy});
        }
        return;
    }
    const bool directional = battleAttackUsesDirectionalSprite(effect);
    const bool melee = effect.WugongPhase == BattleVfxPhase::Strike;
    position = battleStrikePosition(effect, position);
    const bool impact = effect.WugongPhase == BattleVfxPhase::Impact;
    const bool transient = effect.FollowUnitId >= 0 || melee || impact;
    const float age = std::min(1.0f, float(effect.Frame) / (melee ? BattleMeleeStrikeFrames : effect.TotalFrame));
    const float strength = transient ? (1 - age) * (1 - age) : .8f;
    if (impact && effect.ImpactFrames > 0)
    {
        // Contact flash stays anchored at the impact point and decays separately from body-height local lighting.
        const float fade = float(effect.ImpactFrames) / BattleImpactLightFrames;
        const float radius = effect.AttackForm == BattleAttackForm::Chain ? 68.0f
            : usesOrdinaryRangedArt(effect) ? 80.0f : 100.0f;
        const float flash = effect.UltimateCast ? .90f : .56f;
        lights.push_back({effect.ImpactPosition + effect.ContactOffset.value_or(Pointf{}), radius, color, flash * fade * fade, 0});
    }
    if (directional) position.z += effect.AttackForm == BattleAttackForm::Fan && !impact ? 24 : battleAttackHeight(effect);
    const float release = effect.HasLaunchPose ? std::min(1.0f, (effect.Frame + 1) / 3.0f) : 1.0f;
    if (effect.AttackForm == BattleAttackForm::Ranged && effect.WugongVfx && effect.WugongPhase == BattleVfxPhase::Flight)
    {
        // Account for the distance down to the receiver. Keep the pool under
        // the moving head and leave wall occlusion and overlap to the fog grid.
        const float emission = alpha * release * (effect.UltimateCast ? 1.18f : 1.f);
        lights.push_back(battleProjectileLight(position, effect.UltimateCast ? 160.f : 142.f, color, emission));
        return;
    }
    const float intensity = strength * alpha * (transient && effect.WugongVfx ? .68f : 1.0f);
    lights.push_back({position, effect.UltimateCast ? 175.0f : 150.0f, color,
        impact ? 0.0f : intensity * (effect.UltimateCast ? .65f : .40f),
        directional ? .95f * intensity * release : .25f * intensity});
}

inline auto battleAttackSpriteSamples(const BattleAttackEffect& effect, Pointf position)
{
    const bool fadeIn = effect.HasLaunchPose && !usesOrdinaryRangedArt(effect);
    const auto alpha = static_cast<std::uint8_t>(battleAttackRenderAlpha(effect)
        * (fadeIn ? std::min(1.0f, (effect.Frame + 1) / 4.0f) : 1.0f));
    boost::container::static_vector<BattleAttackSpriteSample, BattleMaxTrailSamples + 1> samples;
    const auto head = battleStrikePosition(effect, position);
    if (effect.WugongPhase == BattleVfxPhase::Strike)
    {
        // Immediate contacts have no flight history. Leave one earlier pose between the hand and the tip.
        constexpr int lag = 2;
        constexpr int trailEnd = 10;
        if (effect.SourceUnitId >= 0 && effect.Frame >= lag && effect.Frame < trailEnd
            && !(effect.WugongVfx && effect.WugongVfx->strikeSubject))
        {
            auto axis = effect.RenderDirection;
            axis.normXYTo(1);
            const auto reach = head - effect.LaunchMuzzle;
            const float offset = std::min(22.f, .5f * (reach.x * axis.x + reach.y * axis.y));
            if (offset > 1.f)
                samples.push_back({head - axis * offset,
                    static_cast<std::uint8_t>(alpha * .36f * (trailEnd - effect.Frame) / (trailEnd - lag)),
                    true, axis, 1.f, lag});
        }
    }
    else if (!effect.WugongVfx)
    {
        // Use actual positions so a bouncing projectile never trails through a wall.
        for (const auto& trail : effect.Trail)
            samples.push_back({trail.position, static_cast<std::uint8_t>(alpha
                * (battleAttackUsesDirectionalSprite(effect) ? 0.045f : 0.22f)
                * (BattleProjectileTrailFrames - trail.age) / BattleProjectileTrailFrames), true, trail.direction, trail.reveal});
    }
    samples.push_back({head, alpha, false, effect.RenderDirection, battleProjectileReveal(effect, head)});
    if (battleAttackUsesDirectionalSprite(effect))
        for (auto& sample : samples) sample.position.z += battleAttackHeight(effect);
    return samples;
}

inline std::uint8_t battleTextRenderAlpha(const BattleTextEffect& effect)
{
    return static_cast<std::uint8_t>(effect.color.a
        * std::clamp(float(BattleTextLifetimeFrames - effect.Frame) / 8.0f, 0.0f, 1.0f));
}

inline constexpr int BattleRoleEchoInitialAlpha = 255;
inline constexpr float BattleRoleEchoOffset = 36.0f;
inline constexpr int BattleRoleEchoLingeringFrames = 4;

inline Color battleRoleEchoTint()
{
    return { 160, 225, 255, 255 };
}

struct BattleRoleEchoEffect
{
    int SourceUnitId = -1;
    int TargetUnitId = -1;
    int ActType = -1;
    int Frame{ };
    int TotalFrame = 1;
    int Alpha = BattleRoleEchoInitialAlpha;
    float Offset = BattleRoleEchoOffset;
    std::optional<Pointf> FixedOrigin;
    Pointf Facing;

    Color tint() const { return FixedOrigin ? Color{115, 255, 198, 255} : battleRoleEchoTint(); }
};

inline int battleRoleEchoRenderAlpha(const BattleRoleEchoEffect& effect)
{
    assert(effect.TotalFrame > 0);
    if (effect.TotalFrame == 1)
    {
        return effect.Alpha;
    }
    const int frame = std::clamp(effect.Frame, 0, effect.TotalFrame - 1);
    return effect.Alpha * (effect.TotalFrame - 1 - frame) / (effect.TotalFrame - 1);
}

inline void advanceBattlePresentationEffects(std::deque<BattleAttackEffect>& effects, bool battleFrameAdvanced,
    bool extraPlaybackStep = false)
{
    if (!battleFrameAdvanced)
    {
        return;
    }

    for (auto& effect : effects)
    {
        // Keep the landed melee silhouette readable when two combat steps share a display tick.
        const bool holdStrike = effect.WugongPhase == BattleVfxPhase::Strike && effect.Frame >= 4
            && effect.Frame < BattleMeleeStrikeFrames - BattleMeleeFadeFrames;
        if (extraPlaybackStep && holdStrike) continue;
        ++effect.Frame;
        // At 2x the first step's hit can be followed by another move before
        // either is drawn. Show the tip at the burst for that display tick.
        effect.HoldPiercingContact = extraPlaybackStep && effect.ImpactFrames == BattleImpactLightFrames
            && effect.Through && effect.AttackForm == KysChess::Battle::BattleAttackForm::Ranged
            && effect.WugongPhase == BattleVfxPhase::Flight;
        if (effect.ImpactFrames > 0) --effect.ImpactFrames;
        for (auto& sample : effect.Trail) ++sample.age;
        while (!effect.Trail.empty() && effect.Trail.back().age >= BattleProjectileTrailFrames)
            effect.Trail.pop_back();
    }
    std::erase_if(effects, [](const BattleAttackEffect& effect)
        {
            return effect.Frame >= effect.TotalFrame;
        });
}

inline void advanceBattleRoleEchoEffects(
    std::deque<BattleRoleEchoEffect>& effects,
    bool battleFrameAdvanced)
{
    if (!battleFrameAdvanced)
    {
        return;
    }
    for (auto& effect : effects)
    {
        ++effect.Frame;
    }
    std::erase_if(effects, [](const BattleRoleEchoEffect& effect)
        {
            return effect.Frame >= effect.TotalFrame;
        });
}

#endif // KYS_SRC_BATTLE_PRESENTATION_EFFECTS_H
