#pragma once

#include "Point.h"
#include "SwarmEncounters.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace KysChess::Swarm
{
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
    float radius{}; // Solid footprint at the base of a trunk, rock or column.
};

// World geometry is independent of the camera. Only nearby cells participate in collision or drawing.
class World
{
public:
    static constexpr int Spacing = 320;
    static constexpr int Across = 64;
    static constexpr int Extent = Spacing * Across / 2;
    static constexpr float Interaction = 64.f;
    static constexpr float RevealRange = 850.f;
    explicit World(const Expedition& expedition);
    static Pointf tile(int x, int y) { return {36.f * (x - y), (18.f / .76f) * (x + y)}; }
    static Point grid(Pointf world);
    const std::vector<Landmark>& sites() const { return sites_; }
    const std::vector<Room>& rooms() const { return rooms_; }
    Surface surface(int x, int y) const;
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
    const Landmark* nearest(Pointf position, bool skipChallenges = false) const;
    const Landmark* outpost(Pointf position, float radius) const;
    const Landmark* alert(Pointf position);
    Pointf muster(const Landmark& site, Pointf player) const;
    std::optional<Source> visit(Pointf position, bool skipChallenges = false, bool skipCourier = false);
    float trail(Pointf position) const;
    void resolve(Pointf& position, float radius, Pointf velocity) const;
    bool wallAt(Pointf position, float radius) const;
    void routeTo(Pointf target);
    Pointf pursuit(Pointf position, Pointf target) const;

    template<class Visitor>
    void nearby(Pointf center, float halfWidth, float halfHeight, Visitor visit) const
    {
        const int right = cell(center.x + halfWidth);
        const int bottom = cell(center.y + halfHeight);
        for (int y = cell(center.y - halfHeight); y <= bottom; ++y)
            for (int x = cell(center.x - halfWidth); x <= right; ++x)
                visit(scenery_[y * Across + x]);
    }

private:
    static int cell(float v) { return std::clamp(int((v + Extent) / Spacing), 0, Across - 1); }
    static constexpr int Sample = 32;
    static constexpr int Width = 2 * Extent / Sample;
    static constexpr int Tiles = 768;
    static constexpr int NavStep = 20;
    static constexpr int NavWidth = 2 * Extent / NavStep;
    static constexpr int Local = 145;
    struct Wall
    {
        Pointf a;
        Pointf delta;
        float reciprocal;
        Pointf closest(Pointf p) const { return a + delta * std::clamp(dot(p-a, delta) * reciprocal, 0.f, 1.f); }
    };
    std::vector<Room> rooms_;
    std::vector<Surface> surfaces_;
    std::vector<std::vector<Wall>> walls_;
    std::vector<std::uint8_t> navigation_;
    std::vector<std::uint16_t> distances_;
    std::vector<int> frontier_;
    Point focus_{-1, -1};
    Stage stage_{};
    std::uint32_t seed_{};
    void addRoom(Room room);
    void court(const Landmark& site);
    void addWall(Pointf a, Pointf b);
    void pond(Pointf center, std::uint32_t variation);
    static int tileIndex(int x, int y) { return (y + Tiles/2) * Tiles + x + Tiles/2; }
    const auto& wallsAt(Pointf p) const { return walls_[cell(p.y)*Across + cell(p.x)]; }
    std::vector<std::uint8_t> paths_;
    void connect(Pointf from, Pointf to, float bend);
    std::vector<Scenery> scenery_;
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
