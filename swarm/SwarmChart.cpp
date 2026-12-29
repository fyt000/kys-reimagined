#include "SwarmChart.h"

#include "Button.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;

// A single fighter has a bright center and a dark rim. Overlapping centers
// blend into a continuous front without obscuring gaps between groups.
Color pressureTint(unsigned value)
{
    if (value < 9) return {};
    if (value < 65) return {74, 20, 18, std::uint8_t(std::min(208u, value*5))};
    if (value < 120) return {std::uint8_t(93+(value-65)*3), 44, 31, 238};
    if (value < 240) return {255, std::uint8_t(80+(value-120)/2), 83, 255};
    return {255, std::uint8_t(std::min(173u, 68+value/9)), 60, 230};
}

UiRect badgeBox(UiPoint center, int size)
{
    return {int(std::round(center.x)) - size/2, int(std::round(center.y)) - size/2, size, size};
}

// Keep the heading legible when walking up to a marker. Never displace a pin
// across the player to the other side of the map.
UiPoint spaced(UiRect frame, UiPoint point, float clearance)
{
    const auto delta = point - frame.center();
    const float distance = point.distanceTo(frame.center());
    if (distance >= clearance) return point;
    if (distance < .01f) return {point.x, point.y-clearance};
    return frame.center() + UiPoint{delta.x*clearance/distance, delta.y*clearance/distance};
}

class RouteMap final : public UiScreen<const Landmark*>
{
public:
    RouteMap(Chart& chart, const Game& game)
        : UiScreen(UiLayer::Dialog), chart_(chart), fight_(game.fight())
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(chart.pinned()));
        onShortcut(SDLK_M, resultAction(chart.pinned()));
        onShortcut(SDL_GAMEPAD_BUTTON_BACK, resultAction(chart.pinned()));
        const auto next = fight_.expedition.legacy.nextArtifact();
        if (next != Artifact::Count && !game.owns(next)) hint_ = artifactHint(game);
        const auto player = fight_.player.position;
        const float fit = chart_.routeScale(Map);
        scale_ = std::max(fit, .13f);
        otherScale_ = scale_ == fit ? (fit < .32f ? .39f : .18f) : fit;
        zoom_ = addChild<UiRegion>(UiRect{703, 56, 141, 41});
        zoom_->onClick([this] {
            std::swap(scale_, otherScale_);
            placeIcons();
        });
        for (const auto& site : fight_.world.sites())
        {
            if (!chart_.discovered(site)) continue;
            auto* dot = addChild<UiRegion>();
            dot->onClick(resultAction(&site));
            icons_.push_back({dot, &site});
            auto& row = rows_[id(site.source)];
            if (!row.site || lengthSquared(site.position-player) < lengthSquared(row.site->position-player))
                row.site = &site;
        }
        int line{};
        for (int i = 1; i < id(Source::Count); ++i)
        {
            if (Source(i) == Source::Map) continue;
            auto& row = rows_[i];
            row.control = addChild<UiRegion>(UiRect{879, 134 + line++*41, 301, 38});
            row.control->setEnabled(row.site);
            if (row.site) row.control->onClick(resultAction(row.site));
        }
        placeIcons();
        auto* remove = addChild<Button>("取消標記", UiRect{880, 604, 144, 48}, 17, false, Icon::Close);
        remove->setEnabled(chart.pinned());
        remove->onClick(resultAction(nullptr));
        auto* back = addChild<Button>("返回", UiRect{1036, 604, 144, 48}, 18, true, Icon::Left);
        back->onClick(resultAction(chart.pinned()));
        back->focus();
    }

private:
    Chart& chart_;
    const Combat& fight_;
    const char* hint_ = "在圖中點選圖示，即可在戰場上追蹤方位。";
    static constexpr UiRect Map{98, 109, 748, 483};
    float scale_{}, otherScale_{};
    UiRegion* zoom_{};
    struct Target { UiRegion* control{}; const Landmark* site{}; };
    std::vector<Target> icons_;
    Table<Source, Target> rows_{};

    void placeIcons()
    {
        for (auto [control, site] : icons_)
        {
            const auto p = Chart::project(Map, scale_, site->position-fight_.player.position);
            const bool inside = UiGeometry::inset(Map, 17).contains(p);
            control->setEnabled(inside);
            control->setFrame(inside ? badgeBox(spaced(Map,p,34),32) : UiRect{});
        }
    }

    void draw() override
    {
        popupSurface({70, 37, 1140, 643});
        const auto player = fight_.player.position;
        const auto weather = fight_.world.climate(fight_.frame, player);
        label(Stages[id(fight_.expedition.stage)].name, 28, 99, 62, gold);
        label(std::format("{}   ·   {}     {}", Tiers[id(fight_.expedition.tier)].name,
            weatherName(weather.sky), duration(fight_.record.seconds)), 18, 252, 70, ink);
        symbol(Icon::Map, {881, 65, 25, 25});
        label("尋訪奇遇", 22, 919, 67, gold);
        label("標記已探明的最近一處", 16, 881, 104, muted);
        controlButton(zoom_->bounds(), scale_ > otherScale_ ? "眺望" : "近覽", 17, zoom_->interaction(), Icon::Search, gold, 19);
        chart_.draw(Map, scale_, true);
        for (int i = 1; i < id(Source::Count); ++i)
        {
            const auto [control, site] = rows_[i];
            if (!control) continue;
            const Source type = Source(i);
            const auto& style = siteStyle(type);
            const auto box = control->bounds();
            auto state = control->interaction();
            state.selected = site && chart_.pinned() == site;
            controlSurface(box, state);
            symbol(style.icon, {box.x+14, box.y+7, 23, 23}, site ? style.tint : muted);
            label(siteName(type), 17, box.x+54, box.y+11, site ? ink : muted);
            if (site)
            {
                label(std::format("{} 丈", distanceTo(site->position, player)), 17, box.x+183, box.y+11, style.tint);
                symbol(state.selected ? Icon::Flag : Icon::Right, {box.x+262, box.y+10, 19, 19}, muted);
            }
            else
            {
                const bool visited = (type == Source::Scroll && fight_.world.scroll().visited) ||
                    (type == Source::Shrine && fight_.world.shrine().visited) ||
                    (type == Source::Courier && fight_.world.post().visited);
                label(visited ? "已尋訪" : type == Source::Scroll || type == Source::Shrine ? "尚無線索" : "尚未探明",
                    16, box.x+182, box.y+11, muted);
            }
        }
        for (const auto& [control, site] : icons_)
        {
            if (!control->enabled()) continue;
            const auto& row = rows_[id(site->source)];
            const bool hot = inspecting(control->interaction()) || (row.site == site && inspecting(row.control->interaction()));
            siteBadge(site->source, control->bounds(), hot || site == chart_.pinned());
        }
        symbol(Icon::Flag, {99, 617, 24, 24});
        if (const auto* pin = chart_.pinned())
        {
            label(std::format("已標記   {}    {} 丈", siteName(pin->source), distanceTo(pin->position, player)),
                18, 135, 620, siteStyle(pin->source).tint);
            if (pin->sect != Sect::Count)
            {
                const auto& sect = Sects[id(pin->sect)];
                label(std::format("{}   ·   {}", sect.name, sect.drill().name), 17, 403, 621, ink);
            }
        }
        else label(hint_, 18, 135, 620, ink, 569);
        label("開圖時暫停計時", 16, 721, 623, muted);
    }

    void drawTopmostOverlay() override
    {
        for (const auto& entry : icons_)
            if (inspecting(entry.control->interaction()))
                return previewSite(*entry.site, entry.control->bounds(), fight_.player.position);
        for (const auto& entry : rows_)
            if (entry.site && inspecting(entry.control->interaction()))
                return previewSite(*entry.site, entry.control->bounds(), fight_.player.position);
    }
};
} // namespace

Chart::Chart(const Game& game, const Sight& sight) : game_(game), sight_(sight)
{
}

float Chart::routeScale(UiRect frame) const
{
    const auto& f = game_.fight();
    const auto player = f.player.position;
    auto reach = sight_.exploredReach(player);
    // A manuscript clue is useful even before the player has walked there.
    for (const auto& site : f.world.sites())
    {
        if (!discovered(site)) continue;
        reach.x = std::max(reach.x, std::abs(site.position.x-player.x)+42);
        reach.y = std::max(reach.y, std::abs(site.position.y-player.y)+42);
    }
    return std::min({.39f, (frame.w*.5f-24)/reach.x, (frame.h*.5f-24)/(.76f*reach.y)});
}

Color Chart::terrainColor(Pointf p) const
{
    if (std::max(std::abs(p.x),std::abs(p.y)) >= World::Extent) return {10, 16, 22, 255};
    const auto& world = game_.fight().world;
    const auto tile = World::grid(p);
    const auto kind = world.surface(tile.x, tile.y);
    if (kind == Surface::Pond)
    {
        // Draw a narrow bank on the actual water edge instead of coloring an entire tile.
        const auto delta = p-World::tile(tile.x,tile.y);
        const float u = delta.x/72, v = delta.y*(.76f/36);
        if ((std::abs(v+u) > .31f && world.surface(tile.x+(v+u>0 ? 1 : -1),tile.y) != kind)
            || (std::abs(v-u) > .31f && world.surface(tile.x,tile.y+(v-u>0 ? 1 : -1)) != kind))
            return {85, 156, 161, 255};
        return {35, 95, 120, 255};
    }
    if (kind != Surface::Land)
    {
        if (world.wallAt(p, 0)) return {206, 178, 120, 255};
        return kind == Surface::Boards ? Color{122, 81, 51, 255} : Color{103, 108, 101, 255};
    }
    const unsigned hash = unsigned(tile.x)*73856093u ^ unsigned(tile.y)*19349663u;
    const int shade = int(hash%9);
    const auto road = std::clamp((world.trail(p)-.55f)*2.1f, 0.f, 1.f);
    const auto channel = [&](int base, int path) { return std::uint8_t(std::lerp(float(base+shade),float(path),road)); };
    return {channel(34,132), channel(64,111), channel(59,80), 255};
}

bool Chart::Raster::prepare(int width, int height, SDL_BlendMode mode)
{
    if (texture) return true;
    texture.reset(SDL_CreateTexture(Engine::getInstance()->getRenderer(), SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING, width, height));
    if (!texture) return false;
    image.tex[0] = texture.get();
    image.w = width;
    image.h = height;
    image.hasImage = image.loaded = true;
    SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(texture.get(), mode);
    return true;
}

void Chart::Raster::paint(auto sample)
{
    void* pixels{};
    int pitch{};
    if (!SDL_LockTexture(texture.get(), nullptr, &pixels, &pitch)) return;
    for (int y = 0; y < image.h; ++y)
    {
        auto* row = reinterpret_cast<Color*>(static_cast<std::uint8_t*>(pixels) + y*pitch);
        for (int x = 0; x < image.w; ++x) row[x] = sample(x,y);
    }
    SDL_UnlockTexture(texture.get());
}

void Chart::drawTerrain(Layer& layer, UiRect frame, float scale, Pointf player)
{
    // The terrain scrolls under the frame. Only crossing the overscan margin requires
    // another rasterization. Fog has its own lower-resolution, linearly filtered mask.
    constexpr int border = 12;
    const int w = frame.w + border*2, h = frame.h + border*2;
    if (!layer.terrain.prepare(w,h,SDL_BLENDMODE_NONE)) return;
    constexpr int step = 3;
    if (sight_.enabled() && !layer.mask.prepare((w+step-1)/step,(h+step-1)/step,SDL_BLENDMODE_BLEND)) return;

    const float sy = scale*.76f;
    const Pointf center{std::round(player.x*scale), std::round(player.y*sy)};
    const auto shift = layer.center-center;
    const bool redraw = layer.scale != scale || std::abs(shift.x) >= border || std::abs(shift.y) >= border;
    if (redraw)
    {
        const auto sample = [&](int x, int y) {
            return terrainColor({(center.x+x+.5f-w*.5f)/scale, (center.y+y+.5f-h*.5f)/sy});
        };
        if (&layer == &radar_)
        {
            // Streaming texture locks are write-only. Retain one small CPU
            // copy, moving the overlap in-place before painting the new edges.
            radarTerrain_.resize(w*h);
            const Rect bounds{0, 0, w, h}, moved{int(shift.x), int(shift.y), w, h};
            Rect overlap{};
            if (layer.scale == scale) SDL_GetRectIntersection(&bounds, &moved, &overlap);
            for (int i = 0; i < h; ++i)
            {
                const int y = moved.y > 0 ? h - i - 1 : i;
                auto* row = radarTerrain_.data() + y*w;
                int x = 0;
                if (y >= overlap.y && y < overlap.y + overlap.h && overlap.w > 0)
                {
                    const auto* source = radarTerrain_.data() + (y - moved.y)*w + (overlap.x - moved.x);
                    std::memmove(row + overlap.x, source, overlap.w * sizeof(Color));
                    for (; x < overlap.x; ++x) row[x] = sample(x, y);
                    x += overlap.w;
                }
                for (; x < w; ++x) row[x] = sample(x, y);
            }
            SDL_UpdateTexture(layer.terrain.texture.get(), nullptr, radarTerrain_.data(), w * sizeof(Color));
        }
        else layer.terrain.paint(sample);
        layer.center = center;
        layer.scale = scale;
    }
    const int left = frame.x-border+int(layer.center.x-center.x), top = frame.y-border+int(layer.center.y-center.y);
    auto* ui = UIRenderer::getInstance();
    ui->drawTexture(&layer.terrain.image, left, top, {}, w, h);
    if (!sight_.enabled()) return;
    if (redraw || layer.revision != sight_.revision())
    {
        const auto origin = layer.center-Pointf{w*.5f,h*.5f};
        layer.mask.paint([&](int x,int y) -> Color {
            const Pointf p{(origin.x+(x+.5f)*step)/scale, (origin.y+(y+.5f)*step)/sy};
            const auto coverage = .57f*sight_.memory(p) + .79f*sight_.strength(p);
            return {19, 29, 35, std::uint8_t(std::max(0.f, 1-coverage)*255)};
        });
        layer.revision = sight_.revision();
    }
    auto& fog = layer.mask.image;
    ui->drawTexture(&fog, left, top, {}, fog.w*step, fog.h*step);
}

void Chart::drawRooms(UiRect frame, float scale, Pointf player) const
{
    const auto& f = game_.fight();
    auto* ui = UIRenderer::getInstance();
    for (const auto& room : f.world.rooms())
    {
        const auto& site = f.world.sites()[room.site];
        if (!sight_.known(site.position)) continue;
        const auto pos = room.center-player;
        if (!UiGeometry::inset(frame, -int(300*scale)).contains(project(frame,scale,pos))) continue;
        // A discovered hall keeps its outline, including both entrances, when its
        // contents disappear back into fog. Avoid drawing a line across a threshold.
        const auto point = [&](Point p) { return project(frame,scale,pos + World::tile(p.x,p.y)); };
        const auto color = sight_.visible(site.position) ? Color{239, 217, 163, 216} : Color{186, 171, 139, 140};
        room.eachWall([&](Point a, Point b) { ui->drawLine(color,point(a),point(b)); });
    }
}

bool Chart::discovered(const Landmark& site) const
{
    const auto& world = game_.fight().world;
    if (!world.marked(site, game_.trial().remaining > 0)) return false;
    if (!game_.owns(Artifact::Map) && &site == &world.surveyTarget()) return true;
    if (site.source == Source::Courier && !game_.owns(Artifact::Seal) &&
        !game_.fight().expedition.legacy.owns(Artifact::Map)) return false;
    if (site.source == Source::Map || site.source == Source::Scroll || site.source == Source::Shrine) return true;
    const bool compass = game_.owns(Artifact::Compass) && (site.source == Source::Arsenal || site.source == Source::Courier);
    return sight_.known(site.position) || (compass && lengthSquared(site.position-game_.fight().player.position) <= 2400*2400);
}

UiPoint Chart::project(UiRect frame, float scale, Pointf offset)
{
    return frame.center() + UiPoint{offset.x*scale, offset.y*scale*.76f};
}

const Landmark* Chart::pinned() const
{
    return pin_ && game_.fight().world.marked(*pin_, game_.trial().remaining > 0) ? pin_ : nullptr;
}

const Landmark* Chart::target() const
{
    if (const auto* site = pinned()) return site;
    const auto& f = game_.fight();
    if (!game_.owns(Artifact::Map)) return &f.world.surveyTarget();
    if (f.world.shrineOpen() && !f.world.shrine().visited) return &f.world.shrine();
    if (f.world.scrollKnown() && !f.world.scroll().visited) return &f.world.scroll();
    const Landmark* nearest{};
    float best = float(World::Extent)*World::Extent*8;
    for (const auto& site : f.world.sites())
    {
        const float distance = lengthSquared(site.position-f.player.position);
        if (distance >= best || !discovered(site)) continue;
        best = distance;
        nearest = &site;
    }
    return nearest;
}

void Chart::drawEnemies(Layer& layer, UiRect frame, float scale, bool expanded, FrameSample sample)
{
    const auto& f = game_.fight();
    const auto player = sample.position(f.player);
    const int step = expanded ? 2 : 1;
    const int width = (frame.w+step-1)/step, height = (frame.h+step-1)/step;
    if (!layer.enemies.prepare(width, height, SDL_BLENDMODE_BLEND)) return;
    const auto tick = sample.tick(f.frame);
    if (layer.pressureTick != tick || layer.pressureScale != scale || layer.pressureRevision != sight_.revision())
    {
        // Accumulate in map pixels and submit one texture even for a full
        // horde. The border lets stamps straddle the clip without wrapping.
        constexpr int pad = 3;
        const int pitch = width + 2*pad;
        pressure_.assign(pitch*(height + 2*pad), 0);
        constexpr unsigned kernel[] = {208, 148, 108, 84, 53, 39, 30, 22, 16, 10, 7, 5, 3, 2, 0, 0, 0, 0, 0};
        for (const auto& enemy : f.crowd.enemies)
        {
            const auto position = sample.position(enemy);
            if (!sight_.visible(position)) continue;
            const auto p = project(frame, scale, position-player);
            if (!frame.contains(p)) continue;
            const int x = int(p.x-frame.x)/step+pad, y = int(p.y-frame.y)/step+pad;
            for (int j = -pad; j <= pad; ++j)
                for (int i = -pad; i <= pad; ++i)
                    pressure_[(y+j)*pitch+x+i] += kernel[j*j+i*i];
        }
        layer.enemies.paint([&](int x,int y) { return pressureTint(pressure_[(y+pad)*pitch+x+pad]); });
        layer.pressureTick = tick;
        layer.pressureScale = scale;
        layer.pressureRevision = sight_.revision();
    }
    UIRenderer::getInstance()->drawTexture(&layer.enemies.image, frame.x, frame.y, {}, width*step, height*step);
}

void Chart::draw(UiRect frame, float scale, bool expanded, FrameSample sample)
{
    auto* ui = UIRenderer::getInstance();
    const auto& f = game_.fight();
    const auto player = sample.position(f.player);
    const auto at = [&](Pointf p) { return project(frame, scale, p-player); };
    const auto center = frame.center();
    const auto inset = UiGeometry::inset(frame, expanded ? 17 : 12);
    ui->pushClip(frame);
    ui->fillColor({17, 19, 20, 219}, frame.x, frame.y, frame.w, frame.h);
    auto& layer = expanded ? route_ : radar_;
    drawTerrain(layer, frame, scale, player);
    int grid = 256;
    while (scale*grid < (expanded ? 86.f : 40.f)) grid *= 2;
    const Color rule{213, 213, 175, std::uint8_t(expanded ? 21 : 12)};
    for (int i = -6; i <= 6; ++i)
    {
        const auto mark = at({float((int(player.x)/grid + i)*grid),float((int(player.y)/grid+i)*grid)});
        if (mark.x >= frame.x && mark.x < frame.x+frame.w)
            ui->fillColor(rule, int(mark.x), frame.y, 1, frame.h);
        if (mark.y >= frame.y && mark.y < frame.y+frame.h)
            ui->fillColor(rule, frame.x, int(mark.y), frame.w, 1);
    }
    drawRooms(frame,scale,player);
    const auto* pin = pinned();
    const auto objective = game_.trial().destination();
    if (objective || pin)
    {
        const auto end = at(objective ? *objective : pin->position);
        const float distance = center.distanceTo(end);
        const float interval = expanded ? 12.f : 6.f;
        for (float s = interval; s < std::min(distance, float(frame.w)); s += interval)
        {
            const auto p = center + UiPoint{(end.x-center.x)*s/distance, (end.y-center.y)*s/distance};
            if (!frame.contains(p)) break;
            ui->fillColor(ink, int(p.x)-1, int(p.y)-1, 2, 2);
        }
    }
    drawEnemies(layer, frame, scale, expanded, sample);
    for (const auto& enemy : f.crowd.enemies)
    {
        if (!enemy.strong()) continue;
        const auto position = sample.position(enemy);
        if (!sight_.visible(position)) continue;
        const auto p = at(position);
        if (frame.contains(p)) symbol(Icon::Duel, badgeBox(p, expanded ? 23 : 16),
            enemy.kind == Kind::Keeper ? context : enemy.kind == Kind::Elite ? gold : Color{254, 111, 95, 255});
    }
    const auto* goal = pin ? pin :
        f.world.shrineOpen() && !f.world.shrine().visited ? &f.world.shrine() :
        f.world.scrollKnown() && !f.world.scroll().visited ? &f.world.scroll() : nullptr;
    if (!expanded)
        for (const auto& site : f.world.sites())
        {
            const auto p = at(site.position);
            if (!inset.contains(p) || !discovered(site)) continue;
            siteBadge(site.source, badgeBox(spaced(frame, p, 23), 22), pin == &site);
        }
    if (objective || goal)
    {
        const auto p = at(objective ? *objective : goal->position);
        const auto source = objective ? game_.trial().source : goal->source;
        const auto size = expanded ? 26 : 18;
        if (objective && inset.contains(p) && center.distanceTo(p) > size*.7f)
            siteBadge(source, badgeBox(spaced(frame,p,float(size)), size), true);
        if (!inset.contains(p))
        {
            const auto d = p-center;
            const auto ratio = std::max(std::abs(d.x)/(inset.w*.5f), std::abs(d.y)/(inset.h*.5f));
            const auto edge = center + UiPoint{d.x/ratio, d.y/ratio};
            siteBadge(source, badgeBox(edge, size), false);
            const auto back = direction({d.x, d.y}) * (size*.5f+6);
            heading({edge.x-back.x, edge.y-back.y}, {d.x,d.y}, expanded ? 12 : 9, siteStyle(source).tint);
        }
    }
    const auto forward = direction({f.player.heading.x, f.player.heading.y*.76f});
    const int radius = expanded ? 12 : 7;
    const auto box = badgeBox(center, radius*2);
    ui->fillRoundedRect({13, 26, 28, 255}, box.x, box.y, box.w, box.h, radius);
    outline(box, gold, radius);
    const float offset = radius + (expanded ? 6.f : 3.f);
    heading({center.x+forward.x*offset, center.y+forward.y*offset}, forward, expanded ? 12 : 8, gold);
    const auto dot = UiGeometry::inset(box, expanded ? 5 : 3);
    ui->fillRoundedRect(ink, dot.x, dot.y, dot.w, dot.h, dot.w/2);
    ui->popClip();
    outline(frame, {203, 183, 139, 104});
    const int tick = expanded ? 15 : 6;
    if (expanded)
    {
        symbol(Icon::Up, {frame.x+23, frame.y+18, 16, 16}, gold);
        label("北", 16, frame.x+23, frame.y+36, gold);
        const int units = scale > .29f ? 5 : scale > .11f ? 10 : scale > .05f ? 25 : 50;
        const int length = int(scale*units*36);
        const int x = frame.x+22, y = frame.y+frame.h-22;
        ui->fillColor(gold, x, y, length, 1);
        for (int pos : {x, x+length}) ui->fillColor(gold, pos, y-5, 1, 6);
        label(std::format("{} 丈", units), 15, x, y-26, muted);
    }
    for (const auto sign : {-1,1})
    {
        const int y = sign == -1 ? frame.y : frame.y+frame.h-1;
        const int x = sign == -1 ? frame.x : frame.x+frame.w-1;
        ui->fillColor(gold, int(center.x)-tick, y, 2*tick, 1);
        ui->fillColor(gold, x, int(center.y)-tick, 1, 2*tick);
    }
}

UiTask<> Chart::open(UiFlow& ui)
{
    RouteMap map(*this, game_);
    pin_ = co_await ui.run(map);
}
} // namespace KysChess::Swarm
