#pragma once

#include "BattleFogOfWar.h"
#include "SwarmWorld.h"

namespace KysChess::Swarm
{
// A camera-local battle light grid shares wall occlusion with sight. Exploration survives
// grid changes, in world coordinates. Neither map drawing nor weather consumes gameplay RNG.
class Sight
{
public:
    static constexpr int Pitch = 32;
    static constexpr int Width = World::Extent * 2 / Pitch;
    static constexpr int Radius = 720;
    void update(const World& world, Pointf eye, const Climate& weather, bool enabled);
    Pointf local(Pointf point) const { return point - origin_; }
    float strength(Pointf world) const { return enabled_ ? fog_.visibility(local(world)) : 1.f; }
    bool visible(Pointf world) const { return !enabled_ || fog_.visible(local(world)); }
    bool known(Pointf world) const { return !enabled_ || memory(world) > .06f || visible(world); }
    float memory(Pointf world) const;
    bool enabled() const { return enabled_; }
    int revision() const { return revision_; }
    Pointf exploredReach(Pointf center) const;
    void setLights(std::span<const BattleFogLight> lights) { fog_.setLights(lights); }
    const BattleFogOfWar& field() const { return fog_; }

private:
    BattleFogOfWar fog_;
    Pointf origin_, low_, high_;
    std::vector<std::uint8_t> explored_;
    int revision_{};
    bool enabled_{};
};
} // namespace KysChess::Swarm
