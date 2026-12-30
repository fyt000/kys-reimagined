#include "SwarmWorld.h"

#include "BiomeKit.h"

#include <algorithm>
#include <cassert>
#include <limits>

namespace KysChess::Swarm
{
namespace
{
constexpr float WallThickness = 12;
constexpr float SceneryClearance = 86;
constexpr float WallMargin = SceneryClearance + WallThickness;
constexpr float CampRadius = 500;
Point startDistrict(const StageMap& map)
{
    for (int y = 0; y < int(map.rows.size()); ++y)
        if (const auto x = map.rows[y].find('@'); x != std::string_view::npos) return {int(x), y};
    std::unreachable();
}

int worldRadius(const StageMap& map, Point origin)
{
    if (map.fieldRadius) return map.fieldRadius;
    float reach{};
    for (int y = 0; y < int(map.rows.size()); ++y)
        for (int x = 0; x < int(map.rows[y].size()); ++x)
        {
            if (!map.occupied(x,y)) continue;
            const auto p = World::tile((x-origin.x)*map.pitch, (y-origin.y)*map.pitch);
            reach = std::max({reach, std::abs(p.x), std::abs(p.y)});
        }
    // Include the outer corners and the collision band beyond the last wall.
    return (int(reach + map.pitch*36 + WallMargin) / World::Spacing + 1) * World::Spacing;
}

Source landmark(char mark)
{
    switch (mark)
    {
    case 'c': case 'C': return Source::Chest;
    case 't': return Source::Stele;
    case 'p': return Source::Spring;
    case 'f': return Source::Forge;
    case 'D': return Source::Drum;
    case 'S': return Source::Sword;
    case 'B': return Source::Bell;
    case 'm': return Source::Map;
    case 'Y': return Source::Courier;
    case 'L': return Source::Scroll;
    case 'H': return Source::Shrine;
    case 'a': case 'A': return Source::Arsenal;
    default: std::unreachable();
    }
}

House building(Stage stage, Source source, unsigned variant)
{
    if (source == Source::Scroll) return House::Library;
    if (source == Source::Shrine) return House::Shrine;
    if (source == Source::Courier) return House::Inn;
    if (source == Source::Forge || source == Source::Arsenal) return House::Smithy;
    if (stage == Stage::Snow) return source == Source::Stele ? House::Pavilion : House::Inn;
    if (stage == Stage::Sanctum) return source == Source::Stele ? House::Tomb : House::Stupa;
    if (stage == Stage::Palace) return source == Source::Stele ? House::Library : House::Palace;
    if (stage == Stage::Pass) return source == Source::Stele ? House::Tomb : House::Inn;
    if (stage == Stage::Temple) return source == Source::Stele ? House::Pagoda : House::Stupa;
    if (source == Source::Stele)
        return std::array{House::Shrine, House::Pagoda, House::Stupa}[variant % 3];
    if (stage == Stage::Bamboo && variant % 2) return House::Cottage;
    return std::array{House::Tea, House::Cottage, House::Herbs}[variant % 3];
}
}

bool Room::wall(int x, int y) const
{
    const int a = std::abs(x), b = std::abs(y);
    if (a > halfX || b > halfY) return false;
    return (a == halfX && (sideDoor || b >= Jamb)) || (b == halfY && (!sideDoor || a >= Jamb));
}

int Room::ports(int x, int y) const
{
    return biomeKitPorts(x, y, [&](int u, int v) { return wall(u, v); });
}

Surface Room::floor() const
{
    if (house == House::Tea || house == House::Cottage || house == House::Inn || house == House::Herbs)
        return Surface::Boards;
    if (house == House::Palace || house == House::Library) return Surface::Marble;
    if (house == House::Tomb || house == House::Smithy) return Surface::Slate;
    return Surface::Temple;
}

Pointf Room::door(int side) const
{
    return center + (sideDoor ? World::tile(0, halfY * side) : World::tile(halfX * side, 0));
}

float Room::distance(Pointf position) const
{
    const auto p = position - center;
    const auto cell = Projection.coordinates(p.x, p.y);
    return std::max(std::abs(cell.x) - halfX, std::abs(cell.y) - halfY);
}

World::World(const Expedition& expedition) : stage_(expedition.stage), seed_(expedition.seed),
    origin_(startDistrict(stageMap(stage_))), extent_(worldRadius(stageMap(stage_), origin_)),
    across_(2*extent_/Spacing), terrain_(extent_/24 + 16), walls_(across_*across_),
    navigation_(extent_/NavStep), distances_(Local * Local), paths_(extent_/Sample),
    scenery_(across_*across_)
{
    layRoads();
    const auto& secret = HiddenFights[id(stage_)];
    if (secret.available(expedition))
    {
        const auto& plan = stageMap(stage_);
        assert(plan.occupied(secret.district.x, secret.district.y));
        const auto spot = (secret.district - origin_) * plan.pitch + secret.offset;
        hiddenSite_ = tile(spot.x, spot.y);
    }
    // Districts and solid footprints belong to the stage. The run seed changes
    // the weather and surface details without moving a door or blocking a route.
    std::ranges::stable_sort(sites_, {}, [](const Landmark& s) { return lengthSquared(s.position); });
    for (int i = 0; i < int(sites_.size()); ++i)
    {
        auto& site = sites_[i];
        if (site.source == Source::Map) map_ = i;
        if (site.source == Source::Courier) post_ = i;
        if (site.source == Source::Shrine) shrine_ = i;
        if (site.source == Source::Scroll) scroll_ = i;
        const auto detail = ChessRunRandom::rank(id(stage_), i);
        site.variation = std::uint32_t(ChessRunRandom::rank(seed_, detail));
        auto source = site.source;
        if (source == Source::Forge || source == Source::Arsenal)
            source = std::ranges::min_element(sites_, {}, [&](const Landmark& other) {
                return isChallenge(other.source) ? lengthSquared(other.position-site.position) :
                    std::numeric_limits<float>::max();
            })->source;
        site.sect = garrison(stage_, source);
        if (isChallenge(site.source) || site.source == Source::Spring || site.source == Source::Map)
        {
            court(site);
            continue;
        }
        const auto c = grid(site.position);
        const auto house = building(stage_, site.source, unsigned(detail));
        const auto& plan = stageMap(stage_);
        const int x = origin_.x + c.x/plan.pitch, y = origin_.y + c.y/plan.pitch;
        const bool alongX = plan.occupied(x-1,y) || plan.occupied(x+1,y);
        const bool alongY = plan.occupied(x,y-1) || plan.occupied(x,y+1);
        const bool tutorial = stage_ == Stage::Bamboo && lengthSquared(site.position) < 550*550;
        const bool side = !tutorial && alongY && (!alongX || house == House::Smithy || house == House::Library);
        const int extra = tutorial ? 0 : int(detail >> 4) & 1;
        site.room = int(rooms_.size());
        addRoom({tile(c.x,c.y), house, 3 + (side ? 0 : extra), 3 + (side ? extra : 0), side, i});
    }
    sites_[map_].visited = expedition.legacy.owns(Artifact::Map);
    if (!enclosed())
    {
        // Pond outlines are fixed too. The paths leave a dry crossing between pools.
        pond({-82, 412}, 124);
        for (int y = -extent_ + 540; y < extent_ - 280; y += 1100)
            for (int x = -extent_ + 540; x < extent_ - 280; x += 1100)
            {
                auto mark = std::uint32_t(ChessRunRandom::rank(id(stage_), (y+extent_)*across_ + x+extent_));
                if (mark % 3) pond({x + float(mark%440)-220, y + float((mark>>10)%440)-220}, mark);
            }
    }
    frontier_.reserve(Local * Local);
}

void World::layRoads()
{
    const auto& plan = stageMap(stage_);
    const int step = plan.pitch, half = step/2;
    if (stage_ == Stage::Bamboo)
    {
        sites_ = {{{-468,-168},Source::Stele}, {tile(12,16),Source::Map}};
        for (const auto& site : sites_) connect({}, site.position);
    }
    for (int y = 0; y < int(plan.rows.size()); ++y)
        for (int x = 0; x < int(plan.rows[y].size()); ++x)
        {
            if (!plan.occupied(x,y)) continue;
            const char mark = plan.rows[y][x];
            const Point center{(x-origin_.x)*step, (y-origin_.y)*step};
            const auto position = tile(center.x,center.y);
            // Each link is painted only once. A missing neighbor forms the
            // outer wall or an internal bend in the same street plan.
            if (plan.occupied(x+1,y)) connect(position, tile(center.x+step, center.y));
            if (plan.occupied(x,y+1)) connect(position, tile(center.x, center.y+step));
            if (enclosed())
                for (int side : {-1,1})
                {
                    if (!plan.occupied(x+side,y)) boundary({center.x+side*half,center.y-half}, {0,1});
                    if (!plan.occupied(x,y+side)) boundary({center.x-half,center.y+side*half}, {1,0});
                }
            if (mark >= '1' && mark <= '3')
            {
                const int i = mark-'1';
                camps_[i] = {position, Territories[id(stage_)].factions()[i], plan.camps[i]};
                for (int v = -5; v <= 5; ++v)
                    for (int u = -5; u <= 5; ++u)
                        if (std::abs(u)+std::abs(v) <= 8)
                            terrain_.write(center.x+u,center.y+v).floor =
                                std::max(std::abs(u),std::abs(v)) == 5 ? Surface::Slate :
                                std::array{Surface::Boards, Surface::Temple, Surface::Marble}[i];
            }
            else if (mark != '.' && mark != '@')
            {
                auto& site = sites_.emplace_back(position, landmark(mark));
                if (mark == 'C')
                {
                    site.treasure = plan.treasure;
                    // Twin votives at the last crossing hint at a cache without
                    // exposing the chest on the map. Leave the central lane open.
                    for (const auto dir : {Point{1,0}, Point{-1,0}, Point{0,1}, Point{0,-1}})
                    {
                        if (!plan.occupied(x+dir.x,y+dir.y)) continue;
                        const auto gate = center + dir*half;
                        const auto flank = dir.x ? tile(0,-4) : tile(4,0);
                        const auto mid = tile(gate.x,gate.y);
                        treasureGates_.push_back({mid-flank,mid+flank});
                    }
                }
                if (mark == 'A') site.specialty = plan.specialty;
                if (mark == 'a') site.specialty = Suit((id(plan.specialty)+1)%id(Suit::Count));
            }
        }
}

bool World::contains(Pointf position) const
{
    if (!enclosed()) return std::max(std::abs(position.x),std::abs(position.y)) < extent_;
    const auto& plan = stageMap(stage_);
    const auto cell = Projection.coordinates(position.x, position.y);
    return plan.occupied(origin_.x + int(std::round(cell.x/plan.pitch)),
        origin_.y + int(std::round(cell.y/plan.pitch)));
}

void World::boundary(Point start, Point step)
{
    const int n = stageMap(stage_).pitch;
    for (int i = 0; i <= n; ++i)
    {
        const auto p = start + step*i;
        auto& ports = terrain_.write(p.x,p.y).ports;
        if (i > 0) ports |= step.x ? 8 : 1;
        if (i < n) ports |= step.x ? 2 : 4;
    }
    // Subdivide the diagonal so a collision query visits only a short
    // stretch, even when a rampart spans the entire viewport.
    for (int i = 0; i < n; i += 6)
    {
        const auto a = start + step*i, b = start + step*std::min(i+6,n);
        addWall(tile(a.x,a.y), tile(b.x,b.y));
    }
}

const Scenery& World::scenery(int x, int y) const
{
    auto& prop = scenery_[y*across_+x];
    if (prop.radius >= 0) return prop;
    const auto key = ChessRunRandom::rank(id(stage_), y*across_+x);
    const Pointf p{float(x*Spacing - extent_ + 60 + int(key%200)),
        float(y*Spacing - extent_ + 60 + int((key>>16)%200))};
    prop = {p, std::uint32_t(ChessRunRandom::rank(seed_, key)), 0};
    if ((key>>32)%5 == 0 || lengthSquared(p) < 220*220 || trail(p) > .28f ||
        surfaceAt(p) != Surface::Land || wallAt(p, SceneryClearance) || !contains(p)) return prop;
    if (hiddenSite_ && lengthSquared(p-*hiddenSite_) < 150*150) return prop;
    for (const auto& site : sites_)
    {
        // A tall foreground tree can hide an open-air desk or pool from view.
        const float clear = site.room >= 0 ? 418.f : 340.f;
        if (lengthSquared(p-site.position) < clear*clear) return prop;
    }
    for (const auto& camp : camps_)
        if (lengthSquared(p-camp.position) < 360*360) return prop;
    for (const auto& gate : treasureGates_)
        for (const auto& side : gate)
            if (lengthSquared(p-side) < 340*340) return prop;
    prop.radius = 22;
    return prop;
}

void World::court(const Landmark& site)
{
    const auto c = grid(site.position);
    const auto put = [&](int x,int y,Surface kind) { terrain_.write(c.x+x,c.y+y).floor = kind; };
    if (site.source == Source::Map)
    {
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) put(x, y, Surface::Slate);
    }
    else if (site.source == Source::Spring)
    {
        // An L-shaped lotus pool surrounds the back of a stone landing. Leave both
        // forward approaches dry and keep the basin accessible from either trail.
        for (int y = -5; y <= 2; ++y)
            for (int x = -5; x <= 2; ++x)
            {
                if (x+y < -8) continue;
                if (x < -1 || y < -1) put(x,y,Surface::Pond);
                else if (x < 2 && y < 2) put(x,y,Surface::Slate);
            }
    }
    else if (site.source == Source::Bell)
    {
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                put(x-4,y-4,Surface(id(Surface::StarStart)+y*8+x));
    }
    else
    {
        const bool drum = site.source == Source::Drum;
        for (int y = -3; y <= 3; ++y)
            for (int x = -3; x <= 3; ++x)
            {
                const int d = std::abs(x)+std::abs(y);
                if (d > 5) continue;
                const bool border = std::max(std::abs(x),std::abs(y)) == 3;
                put(x,y, border ? Surface::Slate : drum ? Surface::Boards : Surface::Temple);
            }
    }
}

void World::addRoom(Room room)
{
    rooms_.push_back(room);
    const auto origin = grid(room.center);
    for (int y = -room.halfY; y <= room.halfY; ++y)
        for (int x = -room.halfX; x <= room.halfX; ++x)
        {
            terrain_.write(origin.x+x,origin.y+y).floor = room.floor();
        }
    room.eachWall([&](Point a, Point b) {
        addWall(room.center + tile(a.x,a.y), room.center + tile(b.x,b.y));
    });
    for (int side : {-1, 1})
    {
        const auto threshold = room.door(side);
        const auto step = direction(threshold - room.center);
        connect(threshold, threshold + step * 169);
        const auto outside = grid(threshold + step * 43);
        for (int i = -1; i <= 1; ++i)
            terrain_.write(outside.x + (room.sideDoor ? i : 0),outside.y + (room.sideDoor ? 0 : i)).floor
                = room.floor() == Surface::Slate ? Surface::Temple : Surface::Slate;
    }
}

void World::addWall(Pointf a, Pointf b)
{
    const Wall wall{a, b-a, 1.f / lengthSquared(b-a)};
    const float x0 = std::min(a.x,b.x) - WallMargin, y0 = std::min(a.y,b.y) - WallMargin;
    const float x1 = std::max(a.x,b.x) + WallMargin, y1 = std::max(a.y,b.y) + WallMargin;
    for (int y = cell(y0); y <= cell(y1); ++y)
        for (int x = cell(x0); x <= cell(x1); ++x) walls_[y*across_+x].push_back(wall);
    // Mark solid walls and a narrow steering band. The shared field only overrides direct
    // pursuit near architecture. Foot soldiers and the largest bosses use the same doors.
    for (int y = int(std::floor(y0/NavStep)); y <= int(std::floor(y1/NavStep)); ++y)
        for (int x = int(std::floor(x0/NavStep)); x <= int(std::floor(x1/NavStep)); ++x)
        {
            const Pointf p{float(x*NavStep + NavStep/2), float(y*NavStep + NavStep/2)};
            const float d = lengthSquared(p - wall.closest(p));
            if (d >= 88*88) continue;
            auto& value = navigation_.write(x,y);
            if (d < 43*43) value = 2;
            else if (!value) value = 1;
        }
}

void World::pond(Pointf center, std::uint32_t variation)
{
    const auto origin = grid(center);
    const float rx = 154.f + variation % 148, ry = 115.f + (variation >> 6) % 134;
    const float angle = (variation % 101) * .062f;
    bool wet[19][19]{};
    for (int y = origin.y-9; y <= origin.y+9; ++y)
        for (int x = origin.x-9; x <= origin.x+9; ++x)
        {
            const auto p = tile(x,y);
            const float u = (p.x-center.x)/rx, v = (p.y-center.y)/ry;
            if (u*u + v*v > .9f + .16f * std::sin(5*u+angle) * std::cos(4*v-angle)) continue;
            if (surface(x,y) != Surface::Land || trail(p) > .26f || lengthSquared(p) < 160*160) continue;
            const int i = x-origin.x+9, j = y-origin.y+9;
            wet[j][i] = true;
            // Paint complete patches only. A road cutting across a bank
            // must never leave a lone water diamond or a broken shoreline.
            if (i && j && wet[j-1][i] && wet[j][i-1] && wet[j-1][i-1])
                for (int v : {y-1,y})
                    for (int u : {x-1,x}) terrain_.write(u,v).floor = Surface::Pond;
        }
}

int World::shore(int x, int y) const
{
    // Match the 47 Dragon neighborhoods. The logical i,j axes in the scene bank are y,x here.
    const auto dry = [&](int i, int j) { return surface(x+j,y+i) != Surface::Pond; };
    int code = int(dry(-1,0)) | int(dry(1,0))<<1 | int(dry(0,-1))<<2 | int(dry(0,1))<<3;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j)
            if (!(code & ((1<<i) | (4<<j))) && dry(2*i-1,2*j-1)) code |= 16 << (2*i+j);
    return code;
}

void World::connect(Pointf from, Pointf to)
{
    // Sample each cell in the segment's bounds once. Widen at junctions
    // and feather the shoulders so roads merge without a hard seam.
    constexpr float endRadius = 196;
    const Pointf delta = to - from;
    const float inverse = 1.f / lengthSquared(delta);
    const int left = int(std::ceil((std::min(from.x,to.x)-endRadius)/Sample));
    const int right = int(std::floor((std::max(from.x,to.x)+endRadius)/Sample));
    const int top = int(std::ceil((std::min(from.y,to.y)-endRadius)/Sample));
    const int bottom = int(std::floor((std::max(from.y,to.y)+endRadius)/Sample));
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
        {
            const auto offset = Pointf{float(x*Sample),float(y*Sample)} - from;
            const float t = std::clamp(dot(offset,delta)*inverse, 0.f, 1.f);
            const float radius = endRadius - 360*t*(1-t);
            const float d2 = lengthSquared(offset - delta*t);
            if (d2 >= radius*radius) continue;
            const float weight = std::min((radius-std::sqrt(d2))/68.f, 1.f);
            auto& old = paths_.write(x,y);
            old = std::max(old, std::uint8_t(weight * 255));
        }
}

float World::trail(Pointf position) const
{
    return paths_.sample(position.x / Sample, position.y / Sample);
}

const Landmark& World::surveyTarget() const
{
    // Guide beginners to the guaranteed pair near the start. Any stele or pool counts.
    if (surveyReady()) return map();
    return *std::ranges::find(sites_, rubbing_ ? Source::Spring : Source::Stele, &Landmark::source);
}

bool World::marked(const Landmark& site, bool skipChallenges) const
{
    return !site.visited && !(skipChallenges && isChallenge(site.source))
        && (site.source != Source::Map || surveyReady())
        && (site.source != Source::Shrine || shrineOpen_)
        && (site.source != Source::Scroll || scrollKnown_);
}

const Camp* World::enterCamp(Pointf player)
{
    for (auto& camp : camps_)
        if (!camp.alerted && lengthSquared(player-camp.position) < CampRadius*CampRadius)
        {
            camp.alerted = true;
            return &camp;
        }
    return nullptr;
}

const Camp* World::localCamp(Pointf player) const
{
    for (const auto& camp : camps_)
        if (camp.alerted && lengthSquared(player-camp.position) < CampRadius*CampRadius) return &camp;
    return nullptr;
}

const Landmark* World::outpost(Pointf position, float radius) const
{
    const Landmark* result{};
    float best = radius * radius;
    for (const auto& site : sites_)
    {
        if (site.sect == Sect::Count || !marked(site, false)) continue;
        const float distance = lengthSquared(site.position - position);
        if (distance >= best) continue;
        result = &site;
        best = distance;
    }
    return result;
}

const Landmark* World::alert(Pointf position)
{
    for (auto& site : sites_)
    {
        if (site.sect == Sect::Count || site.alerted || !marked(site, false)) continue;
        if (lengthSquared(site.position - position) >= 676 * 676) continue;
        site.alerted = true;
        return &site;
    }
    return nullptr;
}

Pointf World::muster(const Landmark& site, Pointf player) const
{
    // The far gate keeps the guards out of sight until they enter the hall.
    // In an open court the guard advances across the objective instead.
    if (site.room < 0) return site.position + direction(site.position - player) * 168;
    const auto& room = rooms_[site.room];
    const int side = dot(room.door(1) - room.center, player - room.center) < 0 ? 1 : -1;
    const auto gate = room.door(side);
    return gate + direction(gate - room.center) * 65;
}

bool World::clearView(Pointf from, Pointf to) const
{
    const auto delta = to-from;
    const int steps = int(delta.norm()/WallThickness)+1;
    for (int i = 1; i < steps; ++i)
        if (wallAt(from + delta*(float(i)/steps), 0)) return false;
    return true;
}

const Landmark* World::visit(Pointf position, bool skipChallenges, bool skipCourier)
{
    // Discovery belongs to the run, independent of the render rate and fog setting.
    // A glimpse through an open door counts, a nearby room behind a wall does not.
    for (auto& site : sites_)
    {
        const float d = lengthSquared(position-site.position);
        if (site.visited || d > RevealRange*RevealRange) continue;
        if (!site.seen && clearView(position,site.position))
        {
            site.seen = true;
            if (site.source == Source::Scroll) scrollKnown_ = true;
        }
        if (!site.seen || d > Interaction*Interaction || !marked(site,skipChallenges)) continue;
        if (skipCourier && site.source == Source::Courier) continue;
        site.visited = true;
        if (site.source == Source::Stele) rubbing_ = scrollKnown_ = true;
        if (site.source == Source::Spring) ++springsVisited_;
        return &site;
    }
    return nullptr;
}

void World::resolve(Pointf& position, float radius, Pointf velocity) const
{
    nearby(position, radius + 22, radius + 22, [&](const Scenery& prop) {
        if (prop.radius == 0) return;
        const float reach = prop.radius + radius;
        Pointf offset = position - prop.position;
        if (lengthSquared(offset) >= reach * reach) return;
        if (!offset.x && !offset.y) offset.x = 1;
        const auto normal = direction(offset);
        Pointf tangent = perpendicular(normal);
        if (dot(velocity, tangent) < 0) tangent = -tangent;
        // Slip around an obstacle even on a head-on approach, so pursuers cannot become pinned.
        position = prop.position + normal * reach + tangent * std::max(0.f, -dot(velocity, normal)) * .7;
    });
    const float clearance = radius + WallThickness;
    for (const auto& wall : wallsAt(position))
    {
        const auto base = wall.closest(position);
        auto offset = position - base;
        if (lengthSquared(offset) >= clearance * clearance) continue;
        if (lengthSquared(offset) < .0001f) offset = perpendicular(wall.delta);
        position = base + direction(offset) * clearance;
    }
    position.x = std::clamp(position.x, -extent_ + radius, extent_ - radius);
    position.y = std::clamp(position.y, -extent_ + radius, extent_ - radius);
}

bool World::wallAt(Pointf position, float radius) const
{
    const float reach = radius + WallThickness;
    for (const auto& wall : wallsAt(position))
        if (lengthSquared(position - wall.closest(position)) < reach * reach) return true;
    return false;
}

void World::routeTo(Pointf target)
{
    const int column = int(std::floor(target.x/NavStep)), row = int(std::floor(target.y/NavStep));
    if (!frontier_.empty() && column == focus_.x && row == focus_.y) return;
    focus_ = {column, row};
    constexpr int mid = Local/2;
    constexpr std::uint16_t Unseen = 65535;
    constexpr std::uint16_t Blocked = 65534;
    int first = -1, nearest = Local*Local;
    for (int y = 0; y < Local; ++y)
        for (int x = 0; x < Local; ++x)
        {
            const int nx = column+x-mid, ny = row+y-mid;
            const bool blocked = x == 0 || x == Local-1 || y == 0 || y == Local-1 ||
                unsigned(nx+extent_/NavStep) >= unsigned(2*extent_/NavStep) ||
                unsigned(ny+extent_/NavStep) >= unsigned(2*extent_/NavStep) || navigation_.get(nx,ny) == 2;
            distances_[y*Local+x] = blocked ? Blocked : Unseen;
            const int d = (x-mid)*(x-mid) + (y-mid)*(y-mid);
            if (!blocked && d < nearest)
            {
                first = y*Local+x;
                nearest = d;
            }
        }
    assert(first >= 0);
    // The blocked outer rim makes all four neighbors addressable. One reverse breadth-first
    // search per crossed grid cell serves the entire horde, including fighters outside a door.
    frontier_.clear();
    frontier_.push_back(first);
    distances_[first] = 0;
    for (size_t i = 0; i < frontier_.size(); ++i)
    {
        const int cell = frontier_[i];
        for (int next : {cell+1, cell-1, cell+Local, cell-Local})
            if (distances_[next] == Unseen)
            {
                distances_[next] = distances_[cell]+1;
                frontier_.push_back(next);
            }
    }
}

Pointf World::arrival(Pointf player, Pointf proposed) const
{
    if (!enclosed()) return proposed;
    // A radial wave can land in the next cloister or beyond a cliff. The
    // crowd's existing reverse search tells which approaches actually connect.
    const auto reachable = [&](Pointf p) {
        const int x = int(std::floor(p.x/NavStep)) - focus_.x + Local/2;
        const int y = int(std::floor(p.y/NavStep)) - focus_.y + Local/2;
        return unsigned(x) < Local && unsigned(y) < Local && distances_[y*Local+x] < 65534;
    };
    if (reachable(proposed)) return proposed;
    const auto offset = proposed-player;
    for (int i = 1; i <= 12; ++i)
        for (int sign : {-1,1})
        {
            const auto p = player + Pointf(offset).rotate(sign*i*.261799388f);
            if (reachable(p)) return p;
        }
    // Deep ranks can extend beyond the search window in a narrow bend.
    // Use the nearest reachable station rather than stacking them at the hero.
    const auto point = [&](int at) {
        return Pointf{float((at%Local+focus_.x-Local/2)*NavStep + NavStep/2),
            float((at/Local+focus_.y-Local/2)*NavStep + NavStep/2)};
    };
    return point(*std::ranges::min_element(frontier_, {}, [&](int at) {
        return lengthSquared(point(at)-proposed);
    }));
}

Pointf World::pursuit(Pointf position, Pointf target) const
{
    const int column = int(std::floor(position.x/NavStep)), row = int(std::floor(position.y/NavStep));
    const int x = column - focus_.x + Local/2, y = row - focus_.y + Local/2;
    const auto aim = target - position;
    if (x < 3 || y < 3 || x >= Local-3 || y >= Local-3 || lengthSquared(aim) < 46*46 ||
        navigation_.get(column,row) == 0) return direction(aim);
    int best = distances_[y*Local+x];
    float bestAlignment = -1e9f;
    Pointf toward = aim;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int distance = distances_[(y+dy)*Local+x+dx];
            if (distance > best || distance >= 65534) continue;
            const Pointf delta{float((column+dx)*NavStep + NavStep/2) - position.x,
                float((row+dy)*NavStep + NavStep/2) - position.y};
            const float alignment = dot(aim, direction(delta));
            if (distance == best && alignment <= bestAlignment) continue;
            best = distance;
            bestAlignment = alignment;
            toward = delta;
        }
    return direction(toward);
}

Climate World::climate(int frame, Pointf camera) const
{
    // Weather is sampled from the presentation clock and stable location. It never consumes
    // a combat draw, never changes while paused, and interpolates as a front passes.
    using enum Weather;
    constexpr Table<Stage, std::array<Weather, 4>> skies{{
        {Mist, Rain, Clear, Rain}, {Clear, Mist, Rain, Clear}, {Clear, Dust, Mist, Rain},
        {Snow, Mist, Clear, Snow}, {Embers, Dust, Clear, Embers}, {Mist, Clear, Rain, Mist},
        {Dust, Clear, Dust, Mist}, {Mist, Rain, Mist, Clear}
    }};
    const float seconds = float(frame)/TickRate;
    const float phase = seconds/26.f;
    const int cycle = int(phase);
    const float t = std::clamp((phase-cycle-.7f)/.3f, 0.f, 1.f);
    const float mix = t*t*(3-2*t);
    const auto& table = skies[id(stage_)];
    const int offset = int((seed_ >> 3) & 3);
    const auto a = table[(cycle+offset) % 4], b = table[(cycle+offset+1) % 4];
    Climate result;
    result.sky = mix < .5f ? a : b;
    result.weight[id(a)] = 1-mix;
    result.weight[id(b)] += mix;
    const float local = std::sin(camera.x*.0012f + .6f) * std::cos(camera.y*.0016f);
    result.wind = std::sin(.37f*seconds) + .48f*std::cos(.12f*seconds+local);
    if (stage_ == Stage::Pass) result.wind *= 1.5f;
    if (stage_ == Stage::Sanctum)
        result.night = .63f + .18f*std::cos(seconds*.075f);
    else
        result.night = std::clamp(.34f-.62f*std::cos(.052f*seconds+(seed_%10)*.15f)
            + result.weight[id(Rain)]*.19f + .13f*local, 0.f, 1.f);
    return result;
}
} // namespace KysChess::Swarm
