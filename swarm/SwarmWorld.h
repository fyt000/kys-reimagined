#pragma once

#include "BattleProjection.h"
#include "SwarmAtlas.h"
#include "SwarmEncounters.h"
#include "SwarmGrid.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace KysChess::Swarm
{
inline constexpr BattleProjection Projection{.yScale = .76f};
inline float lengthSquared(Pointf p) { return p.x * p.x + p.y * p.y; }
inline Pointf direction(Pointf p) { return p.normXYTo(1.f); }
inline Pointf polar(float angle) { return {std::cos(angle), std::sin(angle)}; }
inline Pointf perpendicular(Pointf p) { return {-p.y, p.x}; }
inline float dot(Pointf a, Pointf b) { return a.x * b.x + a.y * b.y; }

struct Landmark
{
    Pointf position;
    Source source{};
    bool visited{};
    int room = -1;
    std::uint32_t variation{};
    Sect sect = Sect::Count;
    bool alerted{};
    bool seen{};
    Suit specialty = Suit::Count;
    Relic treasure = Relic::Count;
};

struct Camp
{
    Pointf position;
    Sect sect{};
    const char* name{};
    bool alerted{};
};

enum class House { Tea, Cottage, Shrine, Pagoda, Inn, Pavilion, Smithy, Tomb, Palace, Library, Herbs, Stupa };
enum class Surface : std::uint8_t { Land, Pond, Boards, Slate, Marble, Temple, StarStart, StarEnd = StarStart+63 };

struct Room
{
    Pointf center;
    House house{};
    int halfX{}, halfY{};
    bool sideDoor{};
    int site{};

    static constexpr int Jamb = 2;
    bool wall(int x, int y) const;
    template<class Visitor>
    void eachWall(Visitor visit) const
    {
        const int w = sideDoor ? halfY : halfX, h = sideDoor ? halfX : halfY;
        const auto point = [&](int x, int y) { return sideDoor ? Point{y,x} : Point{x,y}; };
        for (int side : {-1,1})
        {
            visit(point(-w,side*h), point(w,side*h));
            visit(point(side*w,-h), point(side*w,-Jamb));
            visit(point(side*w,Jamb), point(side*w,h));
        }
    }
    int ports(int x, int y) const;
    Surface floor() const;
    Pointf door(int side) const;
    float distance(Pointf position) const;
};

enum class Weather { Clear, Rain, Mist, Snow, Dust, Embers, Count };

struct Climate
{
    Weather sky{};
    float night{};
    float wind{};
    Table<Weather, float> weight{};
};

struct Scenery
{
    Pointf position;
    std::uint32_t variation{};
    float radius = -1; // Negative until sampled, zero for decorations without a solid base.
};

// World geometry is independent of the camera. Only nearby cells participate in collision or drawing.
class World
{
public:
    static constexpr int Spacing = 320;
    static constexpr float Interaction = 64.f;
    static constexpr float RevealRange = 300.f;
    explicit World(const Expedition& expedition);
    int extent() const { return extent_; }
    bool enclosed() const { return !stageMap(stage_).fieldRadius; }
    bool contains(Pointf position) const;
    static Pointf tile(int x, int y) { return Projection.tile(x, y); }
    static Point grid(Pointf world) { return Projection.grid(world.x, world.y); }
    const std::vector<Landmark>& sites() const { return sites_; }
    const std::vector<Room>& rooms() const { return rooms_; }
    const auto& camps() const { return camps_; }
    const auto& treasureGates() const { return treasureGates_; }
    std::optional<Pointf> hiddenSite() const { return hiddenSite_; }
    const Camp* enterCamp(Pointf player);
    const Camp* localCamp(Pointf player) const;
    Surface surface(int x, int y) const { return terrain_.get(x,y).floor; }
    int barrier(int x, int y) const { return terrain_.get(x,y).ports; }
    Surface surfaceAt(Pointf p) const { const auto cell = grid(p); return surface(cell.x, cell.y); }
    int shore(int x, int y) const;
    Climate climate(int frame, Pointf camera) const;
    const Landmark& scroll() const { return sites_[scroll_]; }
    const Landmark& map() const { return sites_[map_]; }
    const Landmark& surveyTarget() const;
    int springsVisited() const { return springsVisited_; }
    const Landmark& post() const { return sites_[post_]; }
    const Landmark& shrine() const { return sites_[shrine_]; }
    bool shrineOpen() const { return shrineOpen_; }
    void openShrine() { shrineOpen_ = true; }
    bool scrollKnown() const { return scrollKnown_; }
    bool marked(const Landmark& site, bool skipChallenges) const;
    const Landmark* outpost(Pointf position, float radius) const;
    const Landmark* alert(Pointf position);
    Pointf muster(const Landmark& site, Pointf player) const;
    const Landmark* visit(Pointf position, bool skipChallenges = false, bool skipCourier = false);
    float trail(Pointf position) const;
    void resolve(Pointf& position, float radius, Pointf velocity) const;
    bool wallAt(Pointf position, float radius) const;
    const auto& wallsAt(Pointf p) const { return walls_[cell(p.y)*across_ + cell(p.x)]; }
    void routeTo(Pointf target);
    Pointf pursuit(Pointf position, Pointf target) const;
    Pointf arrival(Pointf player, Pointf proposed) const;
    bool clearView(Pointf from, Pointf to) const;

    template<class Visitor>
    void nearby(Pointf center, float halfWidth, float halfHeight, Visitor visit) const
    {
        const int right = cell(center.x + halfWidth);
        const int bottom = cell(center.y + halfHeight);
        for (int y = cell(center.y - halfHeight); y <= bottom; ++y)
            for (int x = cell(center.x - halfWidth); x <= right; ++x)
                visit(scenery(x,y));
    }

private:
    int cell(float v) const { return std::clamp(int((v + extent_) / Spacing), 0, across_ - 1); }
    static constexpr int Sample = 32;
    static constexpr int NavStep = 20;
    static constexpr int Local = 145;
    struct Tile
    {
        Surface floor{};
        std::uint8_t ports{};
    };
    struct Wall
    {
        Pointf a;
        Pointf delta;
        float reciprocal;
        Pointf closest(Pointf p) const { return a + delta * std::clamp(dot(p-a, delta) * reciprocal, 0.f, 1.f); }
    };
    Stage stage_{};
    std::uint32_t seed_{};
    Point origin_;
    int extent_{}, across_{};
    std::array<Camp, 3> camps_{};
    std::vector<std::array<Pointf, 2>> treasureGates_;
    std::optional<Pointf> hiddenSite_;
    std::vector<Room> rooms_;
    SwarmGrid<Tile> terrain_;
    std::vector<std::vector<Wall>> walls_;
    SwarmGrid<std::uint8_t> navigation_;
    std::vector<std::uint16_t> distances_;
    std::vector<int> frontier_;
    Point focus_;
    void layRoads();
    void boundary(Point start, Point step);
    void addRoom(Room room);
    void court(const Landmark& site);
    void addWall(Pointf a, Pointf b);
    void pond(Pointf center, std::uint32_t variation);
    SwarmGrid<std::uint8_t> paths_;
    void connect(Pointf from, Pointf to);
    mutable std::vector<Scenery> scenery_;
    const Scenery& scenery(int x, int y) const;
    std::vector<Landmark> sites_;
    int scroll_{};
    bool scrollKnown_{};
    int map_{}, post_{}, shrine_{};
    int springsVisited_{};
    bool rubbing_{};
    bool surveyReady() const { return rubbing_ && springsVisited_; }
    bool shrineOpen_{};
};
} // namespace KysChess::Swarm
