#include "SwarmWorld.h"

#include <algorithm>
#include <cassert>
#include <limits>

namespace KysChess::Swarm
{
namespace
{
constexpr float WallThickness = 12;
constexpr std::array RandomSites{Source::Chest, Source::Stele, Source::Spring, Source::Forge,
    Source::Drum, Source::Sword, Source::Bell, Source::Arsenal, Source::Stele, Source::Forge, Source::Arsenal};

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
    return int(wall(x,y-1)) | (int(wall(x+1,y)) << 1) | (int(wall(x,y+1)) << 2) | (int(wall(x-1,y)) << 3);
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
    const float x = p.x / 72, y = p.y * (.76f / 36);
    return std::max(std::abs(y+x) - halfX, std::abs(y-x) - halfY);
}

Point World::grid(Pointf position)
{
    const float x = position.x / 72, y = position.y * (.76f / 36);
    return {int(std::round(y+x)), int(std::round(y-x))};
}

World::World(const Expedition& expedition) : surfaces_(Tiles * Tiles), walls_(Across * Across),
    navigation_(NavWidth * NavWidth), distances_(Local * Local), stage_(expedition.stage),
    seed_(expedition.seed), paths_(Width * Width)
{
    ChessRunRandom random(ChessRunRandom::rank(expedition.seed, id(expedition.stage)));
    auto roll = [&](int limit) { return random.nextInt(ChessRngStream::MapSelection, limit); };
    // The first set of encounters is always within a few seconds of the starting point.
    sites_ = {{{384, 132}, Source::Chest}, {{-468, -168}, Source::Stele},
        {{-208, 780}, Source::Spring}, {{288, -792}, Source::Drum}, {{928, -300}, Source::Forge},
        {{-914, 420}, Source::Sword}, {{928.f + roll(160), 634}, Source::Bell}};
    map_ = int(sites_.size());
    sites_.push_back({tile(-2,-9), Source::Map});
    post_ = int(sites_.size());
    sites_.push_back({tile(-23,-4), Source::Courier});
    sites_.push_back({tile(19,10), Source::Arsenal});
    const int firstRemote = int(sites_.size());
    for (int y = -6; y <= 6; ++y)
        for (int x = -6; x <= 6; ++x)
        {
            if (!x && !y) continue;
            Pointf position{float(x * 1540 + roll(721) - 360), float(y * 1540 + roll(721) - 360)};
            if (lengthSquared(nearest(position)->position - position) < 640 * 640) continue;
            const auto type = RandomSites[roll(int(RandomSites.size()))];
            sites_.push_back({position, type});
        }

    // Hide one manuscript far enough away to reward following the first stele's clue.
    const auto bearing = polar(float(ChessRunRandom::rank(expedition.seed, 19 + id(expedition.stage)) % 6283) / 1000);
    scroll_ = int(nearest(bearing * 3020) - sites_.data());
    sites_[scroll_].source = Source::Scroll;
    // The shrine has an ordinary physical hall. Its altar stays silent until
    // the local legend is fulfilled, even if the player stumbles into it.
    const auto aim = perpendicular(bearing)*1820;
    const auto altar = std::min_element(sites_.begin()+firstRemote, sites_.end(), [&](const auto& a, const auto& b) {
        const auto distance = [&](const auto& site) {
            return site.source == Source::Scroll ? std::numeric_limits<float>::max() : lengthSquared(site.position-aim);
        };
        return distance(a) < distance(b);
    });
    shrine_ = int(altar-sites_.begin());
    altar->source = Source::Shrine;

    // A trail from every site to a nearer one creates a connected network back to the spawn.
    // Store only coverage. Scrolling the camera never generates a new path or consumes a combat draw.
    for (const auto& site : sites_)
    {
        Pointf parent;
        auto distance = lengthSquared(site.position);
        for (const auto& other : sites_)
        {
            if (lengthSquared(other.position) >= lengthSquared(site.position)) continue;
            const float d = lengthSquared(site.position - other.position);
            if (d >= distance) continue;
            parent = other.position;
            distance = d;
        }
        connect(parent, site.position, (roll(251) - 125.f) * std::min(std::sqrt(distance) / 1250, 1.f));
    }

    // Rooms have two entrances. Lead the roads up to both sills, leaving alternate routes
    // around each house. Keep the challenge courts open for dodging in all directions.
    for (int i = 0; i < int(sites_.size()); ++i)
    {
        auto& site = sites_[i];
        site.variation = static_cast<std::uint32_t>(random.nextRaw(ChessRngStream::MapSelection));
        // Arsenals and forges supply the closest training court, so nearby
        // encounters have the same uniforms regardless of the approach.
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
        if (i > 6 && site.source == Source::Chest && site.variation % 4 == 0) continue;
        auto c = grid(site.position);
        if (i == 0) c = {8, -2};
        if (i == 1) c = {-10, 2};
        const auto house = building(stage_, site.source, site.variation);
        const bool left = i > 1 && (house == House::Cottage || house == House::Pavilion ||
            house == House::Smithy || house == House::Library || house == House::Herbs);
        const int extra = i > 6 ? (site.variation >> 4) & 1 : 0;
        site.room = int(rooms_.size());
        addRoom({tile(c.x,c.y), house, 3 + (left ? 0 : extra), 3 + (left ? extra : 0), left, i});
    }
    for (const auto& site : sites_)
    {
        if (site.source != Source::Spring && site.variation % 3 == 0 && !isChallenge(site.source))
            pond(site.position + polar(float(site.variation % 628) * .01f) * 502, site.variation);
    }
    pond({-82, 412}, seed_);
    for (int i = 0; i < 205; ++i)
        pond({float(roll(19000)-9500), float(roll(19000)-9500)}, roll(65536));

    // Roads can slice a pool into single diamonds. Keep only water that belongs to a
    // complete two-by-two patch. Such patches survive the pass in any traversal order.
    for (int y = 1; y < Tiles-1; ++y)
        for (int x = 1; x < Tiles-1; ++x)
        {
            const auto index = y * Tiles + x;
            if (surfaces_[index] != Surface::Pond) continue;
            const auto block = [&](int a, int b) {
                return surfaces_[index+a] == Surface::Pond && surfaces_[index+b] == Surface::Pond
                    && surfaces_[index+a+b] == Surface::Pond;
            };
            if (!(block(-1, -Tiles) || block(-1, Tiles) || block(1, -Tiles) || block(1, Tiles)))
                surfaces_[index] = Surface::Land;
        }

    scenery_.reserve(Across * Across);
    for (int y = 0; y < Across; ++y)
        for (int x = 0; x < Across; ++x)
        {
            Pointf position{float(x * Spacing - Extent + 60 + roll(200)),
                float(y * Spacing - Extent + 60 + roll(200))};
            const auto variant = static_cast<std::uint32_t>(random.nextRaw(ChessRngStream::MapSelection));
            // Keep approaches to each landmark clear, including the combat area around the drum.
            // Even an undiscovered shrine or manuscript must have an unobstructed entrance.
            const auto closest = std::ranges::min_element(sites_, {}, [&](const Landmark& site) {
                return lengthSquared(position - site.position);
            });
            // Keep enough room for a boss to round an outside corner between the wall and a trunk.
            const float clear = isChallenge(closest->source) ? 322.f : closest->room >= 0 ? 418.f : 164.f;
            const bool solid = variant % 5 < 4 && lengthSquared(position) > 220 * 220 && trail(position) < .55f
                && surfaceAt(position) == Surface::Land && lengthSquared(closest->position - position) > clear * clear;
            scenery_.push_back({position, variant, solid ? 22.f : 0.f});
        }
    // Owning the map changes only its collectible, never the seeded layout.
    sites_[map_].visited = expedition.legacy.owns(Artifact::Map);
    frontier_.reserve(Local * Local);
}

void World::court(const Landmark& site)
{
    const auto c = grid(site.position);
    const auto put = [&](int x,int y,Surface kind) { surfaces_[tileIndex(c.x+x,c.y+y)] = kind; };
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
            surfaces_[tileIndex(origin.x+x,origin.y+y)] = room.floor();
        }
    room.eachWall([&](Point a, Point b) {
        addWall(room.center + tile(a.x,a.y), room.center + tile(b.x,b.y));
    });
    for (int side : {-1, 1})
    {
        const auto threshold = room.door(side);
        const auto step = direction(threshold - room.center);
        connect(threshold, threshold + step * 169, 0);
        const auto outside = grid(threshold + step * 43);
        for (int i = -1; i <= 1; ++i)
            surfaces_[tileIndex(outside.x + (room.sideDoor ? i : 0),outside.y + (room.sideDoor ? 0 : i))]
                = room.floor() == Surface::Slate ? Surface::Temple : Surface::Slate;
    }
}

void World::addWall(Pointf a, Pointf b)
{
    const Wall wall{a, b-a, 1.f / lengthSquared(b-a)};
    const float x0 = std::min(a.x,b.x) - 90, y0 = std::min(a.y,b.y) - 90;
    const float x1 = std::max(a.x,b.x) + 90, y1 = std::max(a.y,b.y) + 90;
    for (int y = cell(y0); y <= cell(y1); ++y)
        for (int x = cell(x0); x <= cell(x1); ++x) walls_[y*Across+x].push_back(wall);
    // Mark solid walls and a narrow steering band. The shared field only overrides direct
    // pursuit near architecture. Foot soldiers and the largest bosses use the same doors.
    for (int y = int(y0+Extent)/NavStep; y <= int(y1+Extent)/NavStep; ++y)
        for (int x = int(x0+Extent)/NavStep; x <= int(x1+Extent)/NavStep; ++x)
        {
            const Pointf p{float(x*NavStep - Extent + NavStep/2), float(y*NavStep - Extent + NavStep/2)};
            const float d = lengthSquared(p - wall.closest(p));
            auto& value = navigation_[y*NavWidth+x];
            if (d < 43*43) value = 2;
            else if (d < 88*88 && !value) value = 1;
        }
}

Surface World::surface(int x, int y) const
{
    if (std::abs(x) >= Tiles/2 || std::abs(y) >= Tiles/2) return Surface::Land;
    return surfaces_[tileIndex(x,y)];
}

void World::pond(Pointf center, std::uint32_t variation)
{
    const auto origin = grid(center);
    const float rx = 154.f + variation % 148, ry = 115.f + (variation >> 6) % 134;
    const float angle = (variation % 101) * .062f;
    for (int y = origin.y-9; y <= origin.y+9; ++y)
        for (int x = origin.x-9; x <= origin.x+9; ++x)
        {
            const auto p = tile(x,y);
            const float u = (p.x-center.x)/rx, v = (p.y-center.y)/ry;
            if (u*u + v*v > .9f + .16f * std::sin(5*u+angle) * std::cos(4*v-angle)) continue;
            if (surface(x,y) != Surface::Land || trail(p) > .26f || lengthSquared(p) < 160*160) continue;
            surfaces_[tileIndex(x,y)] = Surface::Pond;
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

void World::connect(Pointf from, Pointf to, float bend)
{
    const Pointf delta = to - from;
    const auto side = perpendicular(direction(delta)) * bend;
    const int steps = int(delta.norm() / Sample) + 1;
    for (int i = 0; i <= steps; ++i)
    {
        const float t = float(i) / steps;
        const auto p = from + delta * t + side * (4.f * t * (1 - t));
        const int col = int(p.x + Extent) / Sample;
        const int row = int(p.y + Extent) / Sample;
        const float radius = 106 + 90 * std::abs(2 * t - 1) * std::abs(2 * t - 1);
        const int cells = int(radius / Sample) + 1;
        for (int y = row - cells; y <= row + cells; ++y)
            for (int x = col - cells; x <= col + cells; ++x)
            {
                const Pointf center{float(x * Sample - Extent), float(y * Sample - Extent)};
                const float weight = std::clamp((radius - (center - p).norm()) / 68.f, 0.f, 1.f);
                auto& old = paths_[y * Width + x];
                old = std::max(old, std::uint8_t(weight * 255));
            }
    }
}

float World::trail(Pointf position) const
{
    const float x = (position.x + Extent) / Sample, y = (position.y + Extent) / Sample;
    if (x < 0 || y < 0 || x >= Width - 1 || y >= Width - 1) return 0;
    const auto* row = &paths_[int(y) * Width + int(x)];
    const float u = x - int(x);
    return std::lerp(std::lerp(float(row[0]), float(row[1]), u),
        std::lerp(float(row[Width]), float(row[Width + 1]), u), y - int(y)) / 255.f;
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

const Landmark* World::nearest(Pointf position, bool skipChallenges) const
{
    float best = std::numeric_limits<float>::max();
    const Landmark* result{};
    for (const auto& site : sites_)
    {
        const float distance = lengthSquared(position - site.position);
        if (distance >= best) continue;
        const bool nearbyScroll = site.source == Source::Scroll && !site.visited && distance < RevealRange * RevealRange;
        if (!nearbyScroll && !marked(site, skipChallenges)) continue;
        best = distance;
        result = &site;
    }
    return result;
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

std::optional<Source> World::visit(Pointf position, bool skipChallenges, bool skipCourier)
{
    if (lengthSquared(scroll().position - position) < RevealRange * RevealRange) scrollKnown_ = true;
    for (auto& site : sites_)
    {
        if (lengthSquared(position - site.position) > Interaction * Interaction || !marked(site, skipChallenges)) continue;
        if (skipCourier && site.source == Source::Courier) continue;
        site.visited = true;
        if (site.source == Source::Stele) rubbing_ = scrollKnown_ = true;
        if (site.source == Source::Spring) ++springsVisited_;
        return site.source;
    }
    return std::nullopt;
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
    position.x = std::clamp(position.x, -Extent + radius, Extent - radius);
    position.y = std::clamp(position.y, -Extent + radius, Extent - radius);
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
    const int column = int(target.x+Extent)/NavStep, row = int(target.y+Extent)/NavStep;
    if (column == focus_.x && row == focus_.y) return;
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
                unsigned(nx) >= NavWidth || unsigned(ny) >= NavWidth || navigation_[ny*NavWidth+nx] == 2;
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

Pointf World::pursuit(Pointf position, Pointf target) const
{
    const int column = int(position.x+Extent)/NavStep, row = int(position.y+Extent)/NavStep;
    const int x = column - focus_.x + Local/2, y = row - focus_.y + Local/2;
    const auto aim = target - position;
    if (x < 3 || y < 3 || x >= Local-3 || y >= Local-3 || lengthSquared(aim) < 46*46 ||
        navigation_[row*NavWidth+column] == 0) return direction(aim);
    int best = distances_[y*Local+x];
    float bestAlignment = -1e9f;
    Pointf toward = aim;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
        {
            const int distance = distances_[(y+dy)*Local+x+dx];
            if (distance > best || distance >= 65534) continue;
            const Pointf delta{float((column+dx)*NavStep - Extent + NavStep/2) - position.x,
                float((row+dy)*NavStep - Extent + NavStep/2) - position.y};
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
