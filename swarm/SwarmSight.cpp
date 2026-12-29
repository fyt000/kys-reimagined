#include "SwarmSight.h"

#include <algorithm>
#include <cmath>

namespace KysChess::Swarm
{
namespace
{
constexpr int Step = 20;
constexpr int Cells = 112;
constexpr int Span = Cells*Step;
constexpr int Margin = 880;
constexpr int Reach = Sight::Radius/Sight::Pitch + 1;

int pixel(float position)
{
    return int(std::floor(position/Sight::Pitch));
}
}

void Sight::update(const World& world, Pointf eye, const Climate& weather, bool enabled)
{
    const auto cursor = local(eye);
    const bool refresh = !revision_ || cursor.x < Margin || cursor.y < Margin ||
        cursor.x > Span-Margin || cursor.y > Span-Margin;
    if (refresh)
    {
        // Rebase on whole cells so neither the occluders nor the visibility boundary jump.
        origin_ = {std::round(eye.x/Step)*Step - Span/2, std::round(eye.y/Step)*Step - Span/2};
        std::vector<std::uint8_t> walls((Cells+1)*(Cells+1));
        for (int y = 0; y <= Cells; ++y)
            for (int x = 0; x <= Cells; ++x)
                walls[y*(Cells+1)+x] = world.wallAt(origin_+Pointf{float(x*Step),float(y*Step)}, 1);
        fog_.reset(Cells, Step, std::move(walls));
    }
    const bool toggled = enabled != enabled_;
    enabled_ = enabled;
    if (!enabled)
    {
        if (refresh || toggled) ++revision_;
        return;
    }
    const float haze = weather.weight[id(Weather::Mist)] + weather.weight[id(Weather::Snow)]*.75f
        + weather.weight[id(Weather::Dust)]*.8f + weather.weight[id(Weather::Rain)]*.5f;
    const float radius = std::round((Radius - 120*weather.night - 76*haze)/4)*4;
    const std::array origin{local(eye)};
    if (!fog_.updateVisibility(origin, radius, 4.f) && !toggled) return;
    ++revision_;
    if (explored_.empty())
    {
        explored_ = SwarmGrid<std::uint8_t>(world.extent()/Pitch + Reach);
        low_ = high_ = eye;
    }
    low_.x = std::min(eye.x, low_.x);
    low_.y = std::min(eye.y, low_.y);
    high_.x = std::max(eye.x, high_.x);
    high_.y = std::max(eye.y, high_.y);
    const int cx = pixel(eye.x), cy = pixel(eye.y);
    for (int y = cy-Reach; y <= cy+Reach; ++y)
        for (int x = cx-Reach; x <= cx+Reach; ++x)
        {
            auto& seen = explored_.write(x,y);
            if (seen == 255) continue;
            const Pointf p{float(x*Pitch+Pitch/2), float(y*Pitch+Pitch/2)};
            const auto light = fog_.visibility(local(p));
            seen = std::max(seen, std::uint8_t(255 * light));
        }
    // A doorway may reveal the object while the center of its coarse memory cell is
    // still behind the jamb. Do not lose that discovery when the light grid moves on.
    for (const auto& site : world.sites())
    {
        if (lengthSquared(site.position-eye) > Radius*Radius || !visible(site.position)) continue;
        explored_.write(pixel(site.position.x),pixel(site.position.y)) = 255;
    }
}

Pointf Sight::exploredReach(Pointf center) const
{
    return {std::max(center.x-low_.x, high_.x-center.x) + Radius,
        std::max(center.y-low_.y, high_.y-center.y) + Radius};
}

float Sight::memory(Pointf world) const
{
    if (!enabled_) return 1;
    return explored_.sample(world.x/Pitch-.5f, world.y/Pitch-.5f);
}
} // namespace KysChess::Swarm
