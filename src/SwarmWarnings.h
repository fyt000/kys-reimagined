#pragma once

#include "SwarmCombat.h"

#include <algorithm>
#include <array>
#include <numbers>
#include <span>

namespace KysChess::Swarm
{
// Keep the actual contact circles. Suppress ink along shared seams until
// differently timed hits need to be distinguished from one another.
struct Warning
{
    static constexpr int Segments = 64;
    static const std::array<Pointf, Segments>& directions()
    {
        static const auto axes = [] {
            std::array<Pointf, Segments> result;
            for (int i = 0; i < Segments; ++i)
                result[i] = polar(i * (2 * std::numbers::pi_v<float> / Segments));
            return result;
        }();
        return axes;
    }

    const Field* zone;
    bool glyph{};
    std::array<float, Segments> edge;

    bool coincides(const Field& other) const
    {
        return zone->affliction == other.affliction && zone->life == other.life && zone->radius == other.radius
            && lengthSquared(zone->position - other.position) < .01f;
    }

    void trace(std::span<const Warning> visible)
    {
        edge.fill(1.f);
        glyph = zone->affliction != BattleStatusKind::Count;
        for (const auto& neighbor : visible)
        {
            const auto& other = *neighbor.zone;
            if (&other == zone || other.affliction != zone->affliction) continue;
            const Pointf delta = zone->position - other.position;
            const auto distance2 = lengthSquared(delta);
            const float reach = zone->radius + other.radius;
            if (&neighbor < this && neighbor.glyph && distance2 < 3.24f * reach * reach) glyph = false;
            if (distance2 >= reach * reach) continue;
            // The first strike regains its full perimeter over the final quarter second.
            const float urgent = zone->life < other.life ? std::clamp(1.f - zone->life / 15.f, 0.f, 1.f) : 0.f;
            for (int i = 0; i < Segments; ++i)
            {
                const float outer = lengthSquared(delta + directions()[i] * zone->radius) - other.radius * other.radius;
                edge[i] = std::min(edge[i], std::clamp(1.f + outer / (12.f * other.radius), urgent, 1.f));
            }
        }
    }
};
} // namespace KysChess::Swarm
