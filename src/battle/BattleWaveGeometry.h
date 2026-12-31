#ifndef KYS_SRC_BATTLE_BATTLE_WAVE_GEOMETRY_H
#define KYS_SRC_BATTLE_BATTLE_WAVE_GEOMETRY_H

#include "BattleAttackDelivery.h"
#include "../Point.h"

#include <cmath>
#include <numbers>
#include <optional>

namespace KysChess::Battle
{
// Intersect both motions at the same time within a tick. A fast shot can cross
// the entire ring even if both endpoints are outside it.
inline std::optional<Pointf> battleRingIntercept(Pointf origin, double fromRadius, double toRadius,
    Pointf from, Pointf to)
{
    const auto p = from - origin;
    const auto v = to - from;
    const double dr = toRadius - fromRadius;
    const double a = double(v.x) * v.x + double(v.y) * v.y - dr * dr;
    const double b = double(p.x) * v.x + double(p.y) * v.y - fromRadius * dr;
    const double c = double(p.x) * p.x + double(p.y) * p.y - fromRadius * fromRadius;
    if (c == 0) return from;
    const double discriminant = b * b - a * c;
    if (discriminant < 0) return std::nullopt;
    // Use the larger numerator and the product of the roots to avoid cancellation.
    const double q = -b - std::copysign(std::sqrt(discriminant), b);
    double time = 2;
    if (a != 0 && q / a >= 0) time = q / a;
    if (q != 0 && c / q >= 0 && c / q < time) time = c / q;
    if (time > 1) return std::nullopt;
    return from + v * static_cast<float>(time);
}

// Hit detection, textured mesh, and lighting share the same nominal wave front; bodyRadius is the unit body contact tolerance.
inline Pointf battleWaveFrontDirection(BattleAttackForm style, Pointf forward, float fraction, float fanSlope)
{
    const float angle = style == BattleAttackForm::Ring
        ? fraction * 2 * std::numbers::pi_v<float>
        : std::atan2(forward.y, forward.x) + (fraction * 2 - 1) * std::atan(fanSlope);
    return {std::cos(angle), std::sin(angle)};
}

inline Pointf battleWaveFrontPoint(BattleAttackForm style, Pointf origin,
    Pointf forward, float radius, float fraction, float fanSlope)
{
    const auto direction = battleWaveFrontDirection(style, forward, fraction, fanSlope);
    return origin + Pointf{direction.x * radius, direction.y * radius};
}

inline bool battleWaveContacts(BattleAttackForm style, Pointf origin, Pointf forward,
    float previousRadius, float radius, float bodyRadius, Pointf target, float fanSlope, float launchOffset = 0)
{
    const auto relative = target - origin;
    if (style == BattleAttackForm::Fan)
    {
        forward.normXYTo(1);
        const float along = relative.x * forward.x + relative.y * forward.y;
        const float across = std::abs(relative.x * forward.y - relative.y * forward.x);
        // Sweep the gap from the release pose to the fan apex once, before the caster can retreat.
        if (along < 0)
            return previousRadius == 0 && along >= -launchOffset
                && across * across + relative.z * relative.z <= bodyRadius * bodyRadius;
        if (across > along * fanSlope + bodyRadius) return false;
    }
    const float distance = relative.norm();
    return distance >= previousRadius - bodyRadius && distance <= radius + bodyRadius;
}
}

#endif // KYS_SRC_BATTLE_BATTLE_WAVE_GEOMETRY_H
