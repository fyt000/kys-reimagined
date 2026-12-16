#include "BiomeKit.h"
#include "ChessBattleMapDefinition.h"
#include "ChessBattleMapCatalog.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <utility>

namespace KysChess
{

namespace
{

const std::array<std::string, 8> kTextureGroups{
    "", "kit-palace-estate", "kit-shared-nature", "kit-mountain-sect",
    "kit-snow-mountain", "kit-mountain-cave", "kit-riverside", "kit-chess-hubs"
};

constexpr int kGrid = BiomeKitScenePlan::kGridSize;
constexpr int kCells = BiomeKitScenePlan::kCellCount;

enum class GroundKind : std::uint8_t
{
    None,
    Grass,
    Dirt,
    Loam,
    Courtyard,
    Terrace,
    Carpet,
    Snow,
    CaveFloor,
    WoodPlank,
    Bluestone,
    TempleStone,
    GraniteRidge,
    RiverWater,
    RiverFord,
};

enum class StructureKind : std::uint8_t
{
    None,
    InteriorWall,
    StoneHallWall,
    Pillar,
    StoneBalustrade,
    InteriorDoorEw,
    InteriorDoorNs,
    WhiteWall,
    ShaolinWall,
    TerracottaWall,
    WoodFence,
    CaveRock,
    BambooWall,
    BambooWindowEw,
    BambooWindowNs,
    BambooDoorEw,
    BambooDoorNs,
};

int idx(int x, int y)
{
    assert(x >= 0 && x < kGrid && y >= 0 && y < kGrid);
    return y * kGrid + x;
}

int starPaving(int u, int v)
{
    using namespace ChessHubKitSprite;
    return u >= 0 && u < 8 && v >= 0 && v < 8
        ? kStarChart + u + v * 8 : kStarPaving + (u & 3) + (v & 3) * 4;
}

void placeCaveDetails(BiomeKitScenePlan& plan, CaveStyle style)
{
    // Prefer broad chambers. A narrow passage should stay in shade even if it
    // connects two openings. Resolve once so camera movement never moves a beam.
    auto clearFloor = [&](int x, int y, int side) {
        for (int j = y; j < y + side; ++j)
            for (int i = x; i < x + side; ++i)
            {
                const auto& cell = plan.at(i, j);
                if (cell.occupied || !cell.ground.valid()) return false;
            }
        return true;
    };
    if (style == CaveStyle::Observatory)
    {
        // Preserve the complete chart. A narrow cave still gets the crescent sconces.
        for (int side = 12; side >= 8; --side)
            for (int y = 0; y <= kGrid - side; ++y)
                for (int x = 0; x <= kGrid - side; ++x)
                {
                    if (!clearFloor(x, y, side)) continue;
                    const int margin = (side - 8) / 2;
                    for (int j = 0; j < kGrid; ++j)
                        for (int i = 0; i < kGrid; ++i)
                        {
                            auto& cell = plan.at(i, j);
                            if (cell.ground.valid())
                                cell.ground = {BiomeKitPack::ChessHubs, starPaving(i - x - margin, j - y - margin)};
                        }
                    return;
                }
        return;
    }
    for (int radius = 4; radius >= 2; --radius)
        for (int y = radius; y < kGrid - radius; ++y)
            for (int x = radius; x < kGrid - radius; ++x)
            {
                if (!clearFloor(x - radius, y - radius, 2 * radius + 1)) continue;
                if (std::ranges::any_of(plan.caveChambers, [&](Point p) {
                        const int dx = x - p.x, dy = y - p.y;
                        return dx * dx + dy * dy < 9 * 9;
                    })) continue;
                plan.caveChambers.push_back({x, y});
                if (plan.caveChambers.size() == 3) return;
            }
}

void placeWallBeacons(BiomeKitScenePlan& plan, const std::array<StructureKind, kCells>& structKind,
    const std::array<GroundKind, kCells>& groundKind, std::optional<CaveStyle> cave)
{
    // Light straight, exposed runs on the two rear walls. Leave foreground rims
    // clear of fighters' heads, and don't put lamps in foliage or outside a court.
    auto openFloor = [&](int x, int y) {
        const auto& cell = plan.at(x, y);
        if (cell.occupied || !cell.ground.valid()) return false;
        const auto g = groundKind[idx(x, y)];
        return cave ? g == GroundKind::CaveFloor
                    : g == GroundKind::Bluestone || g == GroundKind::TempleStone || g == GroundKind::GraniteRidge;
    };
    auto support = [&](StructureKind k) {
        return cave ? k == StructureKind::CaveRock
                    : k == StructureKind::WhiteWall || k == StructureKind::ShaolinWall || k == StructureKind::TerracottaWall;
    };
    for (Point normal : {Point{1, 0}, Point{0, 1}})
    {
        for (int row = 2; row < kGrid - 2; ++row)
        {
            auto cellAt = [&](int i) { return normal.x ? Point{row, i} : Point{i, row}; };
            int start = 0;
            for (int i = 0; i <= kGrid; ++i)
            {
                const auto p = cellAt(i);
                if (i < kGrid && support(structKind[idx(p.x, p.y)])
                    && openFloor(p.x + normal.x, p.y + normal.y)
                    && openFloor(p.x + 2 * normal.x, p.y + 2 * normal.y)) continue;
                const int length = i - start;
                if (length >= (cave ? 3 : 6))
                {
                    const int count = std::max(1, (length + 5) / 11);
                    for (int j = 0; j < count; ++j)
                    {
                        const Point lamp = cellAt(start + (2 * j + 1) * length / (2 * count));
                        const int spacing = cave == CaveStyle::Spring ? 16 : 8;
                        if (std::ranges::none_of(plan.mountedLights, [&](const auto& prev) {
                                return std::abs(prev.cell.x - lamp.x) + std::abs(prev.cell.y - lamp.y) < spacing;
                            })) plan.mountedLights.push_back({lamp, normal});
                    }
                }
                start = i + 1;
            }
        }
    }
    if (!cave) return;
    for (const auto& [cell, spill] : plan.mountedLights)
    {
        // Each mount is centered in a run of at least three exposed faces.
        // Face 1 runs along +y, face 2 along -x. The ceiling stays unlit.
        for (int i = -1; i <= 1; ++i)
        {
            auto& wall = plan.at(cell.x - i * spill.y, cell.y + i * spill.x);
            wall.caveLightEdge = spill.x ? 1 : 2;
            wall.caveLightOffset = static_cast<std::int8_t>(i);
        }
    }
}

bool isDirtTile(int tile)
{
    return tile >= 2 && tile <= 34;
}

bool isCourtyardTile(int tile)
{
    return tile == 515 || tile == 516 || tile == 565 || tile == 566;
}

bool isInteriorWallTile(int tile)
{
    switch (tile)
    {
    case 851:
    case 852:
    case 853:
    case 855:
    case 856:
    case 902:
    case 905:
    case 908:
    case 910:
    case 912:
    case 915:
    case 917:
    case 919:
    case 921:
        return true;
    default:
        return false;
    }
}

bool isStoneHallWallTile(int tile)
{
    switch (tile)
    {
    case 2121:
    case 2125:
    case 2126:
    case 2133:
    case 2134:
        return true;
    default:
        return false;
    }
}

bool isWhiteWallTile(int tile)
{
    switch (tile)
    {
    case 872:
    case 873:
    case 874:
    case 875:
    case 879:
    case 880:
    case 881:
    case 884:
        return true;
    default:
        return false;
    }
}

bool isShaolinWallTile(int tile)
{
    return tile >= 2184 && tile <= 2203;
}

bool isTerracottaWallTile(int tile)
{
    switch (tile)
    {
    case 809:
    case 810:
    case 811:
    case 817:
    case 818:
    case 819:
    case 820:
    case 830:
    case 831:
    case 832:
    case 833:
    case 834:
        return true;
    default:
        return false;
    }
}

bool isWoodFenceTile(int tile)
{
    return tile >= 1429 && tile <= 1436;
}

bool isPillarTile(int tile)
{
    return tile >= 974 && tile <= 982;
}

bool isStoneBalustradeTile(int tile)
{
    return tile >= 1412 && tile <= 1428;
}

bool isHallStructural(StructureKind kind)
{
    return kind == StructureKind::InteriorWall
        || kind == StructureKind::StoneHallWall
        || kind == StructureKind::InteriorDoorEw
        || kind == StructureKind::InteriorDoorNs;
}

template <typename Pred>
int structureMask(const std::array<StructureKind, kCells>& structKind, int x, int y, Pred&& pred)
{
    int bm = 0;
    if (y > 0 && pred(structKind[idx(x, y - 1)])) bm |= 1;
    if (x + 1 < kGrid && pred(structKind[idx(x + 1, y)])) bm |= 2;
    if (y + 1 < kGrid && pred(structKind[idx(x, y + 1)])) bm |= 4;
    if (x > 0 && pred(structKind[idx(x - 1, y)])) bm |= 8;
    return bm;
}

unsigned plantingSeed(int x, int y)
{
    return (x * 73856093u) ^ (y * 19349663u);
}

bool isBushTile(int tile)
{
    return tile >= 1143 && tile <= 1166;
}

int bushNeighbors(int x, int y, const auto& tile)
{
    auto bush = [&](int tx, int ty) {
        return isBushTile(tile(std::clamp(tx, 0, kGrid - 1), std::clamp(ty, 0, kGrid - 1)));
    };
    return bush(x - 1, y) + bush(x + 1, y) + bush(x, y - 1) + bush(x, y + 1);
}

BiomeKitSpriteRef bambooUnderstory(unsigned seed)
{
    // Break up long diagonal rows with occasional rocks and shafts of light.
    const auto roll = seed % 23;
    const int plant = roll < 10 ? 0 : roll < 18 ? 1 : roll == 18 ? 2 : 3;
    const int shade = (seed >> 8) % 5 < 3 ? 4 : 0;
    return {BiomeKitPack::SharedNature, NatureKitSprite::kUnderstoryBase + plant + shade};
}

BiomeKitSpriteRef naturalGroundDecal(int x, int y, int mapId, GroundKind ground)
{
    // Reserve full stepping stones for authored paths. Scatter only low details
    // on open terrain so an isolated decal never looks like a blocked tile.
    if (x % 2 || y % 2) return {};
    const bool grass = ground == GroundKind::Grass;
    const int roll = (x * 97 + y * 131 + mapId * 17) % 23;
    if (roll == 11) return {BiomeKitPack::SharedNature, NatureKitSprite::kDecalFallenLeaves};
    if (grass && roll == 0) return {BiomeKitPack::SharedNature, NatureKitSprite::kDecalSmallDaisies};
    if (roll == 5)
        return {BiomeKitPack::SharedNature, grass ? NatureKitSprite::kDecalDaisies : NatureKitSprite::kDecalPebbles};
    return {};
}

template <typename Pred>
BiomeKitSpriteRef soilBlobSprite(
    BiomeKitPack pack, int blobBase, int altBase, int x, int y, int selfVal, Pred&& isSoil, bool extendSouth = false)
{
    auto s = [&](int tx, int ty) -> int {
        if (extendSouth && ty == kGrid) ty = kGrid - 1;
        if (tx < 0 || tx >= kGrid || ty < 0 || ty >= kGrid)
        {
            return 0;
        }
        return isSoil(tx, ty) ? 1 : 0;
    };
    const int n = s(x, y - 1);
    const int e = s(x + 1, y);
    const int so = s(x, y + 1);
    const int w = s(x - 1, y);
    const int ne = s(x + 1, y - 1);
    const int se = s(x + 1, y + 1);
    const int sw = s(x - 1, y + 1);
    const int nw = s(x - 1, y - 1);

    auto quantize = [&](int raw) -> int {
        const int v = (selfVal == 0) ? (raw - 1) : (3 - raw);
        return v > 0 ? v : 0;
    };
    const int qNw = quantize(selfVal + n + w + nw);
    const int qNe = quantize(selfVal + n + e + ne);
    const int qSe = quantize(selfVal + so + e + se);
    const int qSw = quantize(selfVal + so + w + sw);
    const int code = qNw + qNe * 3 + qSe * 9 + qSw * 27;
    if (code == 0)
    {
        return {};
    }
    if (code == 4 && ((x + y) & 1) != 0)
    {
        return { pack, altBase + 0 };
    }
    if (code == 12 && ((x + 1 + y) & 1) != 0)
    {
        return { pack, altBase + 1 };
    }
    if (code == 36 && ((x + y + 1) & 1) != 0)
    {
        return { pack, altBase + 2 };
    }
    if (code == 28 && ((x + y) & 1) != 0)
    {
        return { pack, altBase + 3 };
    }
    return { pack, blobBase + (code - 1) };
}

void markFootprintOccupied(
    BiomeKitScenePlan& plan,
    std::array<bool, kCells>& claimed,
    int x0,
    int y0,
    int width,
    int height)
{
    for (int dy = 0; dy < height; ++dy)
    {
        for (int dx = 0; dx < width; ++dx)
        {
            const int x = x0 + dx;
            const int y = y0 + dy;
            if (x >= 0 && x < kGrid && y >= 0 && y < kGrid)
            {
                const int cell = idx(x, y);
                claimed[cell] = true;
                plan.cells[cell].occupied = true;
            }
        }
    }
}

}    // namespace

bool supportsFullMapEarthCanvas(int maxTextureSize, bool legacyBrowser)
{
    if (legacyBrowser)
    {
        return false;
    }
    return maxTextureSize <= 0
        || (maxTextureSize >= kFullMapEarthCanvasWidth && maxTextureSize >= kFullMapEarthCanvasHeight);
}

const std::string& biomeKitTextureGroup(BiomeKitPack pack)
{
    return kTextureGroups.at(static_cast<std::size_t>(pack));
}

bool isBiomeKitTextureGroup(std::string_view group)
{
    return group == "kit-palace-estate"
        || group == "kit-shared-nature"
        || group == "kit-mountain-sect"
        || group == "kit-snow-mountain"
        || group == "kit-mountain-cave"
        || group == "kit-riverside"
        || group == "kit-chess-hubs";
}

bool validateBiomeKitSchemaContent(std::string_view content)
{
    while (!content.empty()
        && (content.back() == '\n' || content.back() == '\r' || content.back() == ' ' || content.back() == '\t'))
    {
        content.remove_suffix(1);
    }
    while (!content.empty()
        && (content.front() == '\n' || content.front() == '\r' || content.front() == ' ' || content.front() == '\t'))
    {
        content.remove_prefix(1);
    }
    return content == kBiomeKitExpectedSchemaTag;
}

BiomeKitSpriteRef meadowGround(int x, int y)
{
    // Keep the first 4x4 block in place and address all four quadrants as one meadow.
    const int quadrant = (x & 7) / 4 + (y & 7) / 4 * 2;
    const int base = quadrant == 0 ? NatureKitSprite::kGroundGrassBase
                                   : NatureKitSprite::kGrassQuadrants + (quadrant - 1) * 16;
    return {BiomeKitPack::SharedNature, base + (x & 3) + (y & 3) * 4};
}

BiomeKitSpriteRef bambooGround(int x, int y)
{
    return {BiomeKitPack::SharedNature, NatureKitSprite::kBambooMossBase + (x & 7) + (y & 7) * 8};
}

static bool isBambooGround(int id)
{
    return id >= NatureKitSprite::kBambooMossBase && id < NatureKitSprite::kBambooMossBase + 64;
}

static bool isMeadowGround(int id)
{
    using namespace NatureKitSprite;
    return (id >= kGroundGrassBase && id < kGroundGrassBase + 16)
        || (id >= kGrassQuadrants && id < kGrassQuadrants + 48);
}

BiomeKitSpriteRef remapPeriodicBiomeKitGround(BiomeKitSpriteRef ref, int tx, int ty)
{
    const int periodic = ((tx % 4) + 4) % 4 + (((ty % 4) + 4) % 4) * 4;
    auto remapRange = [&](int base) -> std::optional<BiomeKitSpriteRef> {
        if (ref.spriteId >= base && ref.spriteId < base + 16)
        {
            return BiomeKitSpriteRef{ ref.pack, base + periodic };
        }
        return std::nullopt;
    };
    switch (ref.pack)
    {
    case BiomeKitPack::SharedNature:
        if (isMeadowGround(ref.spriteId)) return meadowGround(tx, ty);
        if (isBambooGround(ref.spriteId)) return bambooGround(tx, ty);
        if (auto r = remapRange(NatureKitSprite::kGroundDirtBase)) return *r;
        break;
    case BiomeKitPack::PalaceEstate:
        if (auto r = remapRange(PalaceKitSprite::kGroundCourtyardBase)) return *r;
        if (auto r = remapRange(PalaceKitSprite::kGroundTerraceBase)) return *r;
        if (auto r = remapRange(PalaceKitSprite::kGroundCarpetBase)) return *r;
        break;
    case BiomeKitPack::MountainSect:
        if (auto r = remapRange(SectKitSprite::kGroundLoamBase)) return *r;
        if (auto r = remapRange(SectKitSprite::kGroundWoodPlankBase)) return *r;
        if (auto r = remapRange(SectKitSprite::kGroundBluestoneBase)) return *r;
        if (auto r = remapRange(SectKitSprite::kGroundTempleStoneBase)) return *r;
        if (auto r = remapRange(SectKitSprite::kGroundGraniteRidgeBase)) return *r;
        break;
    case BiomeKitPack::SnowMountain:
        if (auto r = remapRange(SnowKitSprite::kGroundSnowBase)) return *r;
        break;
    case BiomeKitPack::MountainCave:
        if (auto r = remapRange(CaveKitSprite::kGroundCaveFloorBase)) return *r;
        break;
    case BiomeKitPack::Riverside:
        if (auto r = remapRange(RiversideKitSprite::kGroundRiverBase)) return *r;
        if (auto r = remapRange(RiversideKitSprite::kGroundFordBase)) return *r;
        if (auto r = remapRange(RiversideKitSprite::kSnowFieldBase)) return *r;
        if (auto r = remapRange(RiversideKitSprite::kSnowTrackBase)) return *r;
        for (int blendBase : {
                 RiversideKitSprite::kGroundBlendBase,
                 RiversideKitSprite::kSnowBlendBase,
             })
        {
            if (ref.spriteId >= blendBase && ref.spriteId < blendBase + kCells && (ty < 0 || ty >= kGrid))
            {
                // Include the full meadow period at both ends of the bank.
                const int x = (ref.spriteId - blendBase) % kGrid;
                const int period = blendBase == RiversideKitSprite::kGroundBlendBase ? 8 : 4;
                const int edgeY = (ty < 0 ? 0 : kGrid - period) + (ty & (period - 1));
                return { ref.pack, blendBase + idx(x, edgeY) };
            }
        }
        break;
    case BiomeKitPack::ChessHubs:
        if (auto r = remapRange(ChessHubKitSprite::kPeachPaving)) return *r;
        if (auto r = remapRange(ChessHubKitSprite::kStarPaving)) return *r;
        if (ref.spriteId >= ChessHubKitSprite::kRiverbankBlendBase
            && ref.spriteId < ChessHubKitSprite::kRiverbankBlendBase
                + ChessHubKitSprite::kRiverbankBlendRows * ChessHubKitSprite::kRiverbankBlendCols)
        {
            const int row = (ref.spriteId - ChessHubKitSprite::kRiverbankBlendBase)
                / ChessHubKitSprite::kRiverbankBlendCols;
            const int col = ((tx % ChessHubKitSprite::kRiverbankBlendCols)
                + ChessHubKitSprite::kRiverbankBlendCols)
                % ChessHubKitSprite::kRiverbankBlendCols;
            return { ref.pack, ChessHubKitSprite::kRiverbankBlendBase + row * ChessHubKitSprite::kRiverbankBlendCols + col };
        }
        break;
    case BiomeKitPack::None:
        break;
    }
    return ref;
}

const BiomeKitCellLayers& BiomeKitScenePlan::at(int x, int y) const
{
    return cells[idx(x, y)];
}

BiomeKitCellLayers& BiomeKitScenePlan::at(int x, int y)
{
    return cells[idx(x, y)];
}

BiomeKitSpriteRef BiomeKitScenePlan::extendedGround(int x, int y) const
{
    // Continue the repeating ground pattern without decals.
    const auto& edge = at(std::clamp(x, 0, kGridSize - 1), std::clamp(y, 0, kGridSize - 1));
    return remapPeriodicBiomeKitGround(edge.ground, x, y);
}

BiomeKitSpriteRef BiomeKitScenePlan::extendedTrail(int x, int y) const
{
    if (y < kGrid || x < 0 || x >= kGrid) return {};
    const auto& edge = at(x, kGrid - 1);
    const auto overlay = edge.groundOverlay;
    if (edge.ground.pack == BiomeKitPack::SharedNature && isBambooGround(edge.ground.spriteId)
        && overlay.pack == BiomeKitPack::SharedNature && overlay.spriteId >= NatureKitSprite::kDirtOnGrassBlobBase
        && overlay.spriteId < NatureKitSprite::kDecalSteppingStones)
        return overlay;
    return {};
}

BiomeKitSpriteRef BiomeKitScenePlan::extendedUnderstory(int x, int y) const
{
    // Carry planted banks beyond the south edge without repeating trees or closing the path.
    if (y < kGrid || x < 0 || x >= kGrid) return {};
    const auto edge = at(x, kGrid - 1).foregroundPrimary;
    if (!isBambooUnderstory(edge)) return {};
    const auto plant = at(x, kGrid - 4 + (y & 3)).foregroundPrimary;
    return isBambooUnderstory(plant) ? plant : edge;
}

namespace
{
void collectPeriodicGroundRemaps(BiomeKitSpriteRef ref, const auto& record)
{
    auto recordRange16 = [&](int base) -> bool {
        if (ref.spriteId >= base && ref.spriteId < base + 16)
        {
            for (int i = 0; i < 16; ++i) record(BiomeKitSpriteRef{ ref.pack, base + i });
            return true;
        }
        return false;
    };
    switch (ref.pack)
    {
    case BiomeKitPack::SharedNature:
        if (isMeadowGround(ref.spriteId) || isBambooGround(ref.spriteId))
        {
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) record(remapPeriodicBiomeKitGround(ref, x, y));
            return;
        }
        if (recordRange16(NatureKitSprite::kGroundDirtBase)) return;
        break;
    case BiomeKitPack::PalaceEstate:
        if (recordRange16(PalaceKitSprite::kGroundCourtyardBase)) return;
        if (recordRange16(PalaceKitSprite::kGroundTerraceBase)) return;
        if (recordRange16(PalaceKitSprite::kGroundCarpetBase)) return;
        break;
    case BiomeKitPack::MountainSect:
        if (recordRange16(SectKitSprite::kGroundLoamBase)) return;
        if (recordRange16(SectKitSprite::kGroundWoodPlankBase)) return;
        if (recordRange16(SectKitSprite::kGroundBluestoneBase)) return;
        if (recordRange16(SectKitSprite::kGroundTempleStoneBase)) return;
        if (recordRange16(SectKitSprite::kGroundGraniteRidgeBase)) return;
        break;
    case BiomeKitPack::SnowMountain:
        if (recordRange16(SnowKitSprite::kGroundSnowBase)) return;
        break;
    case BiomeKitPack::MountainCave:
        if (recordRange16(CaveKitSprite::kGroundCaveFloorBase)) return;
        break;
    case BiomeKitPack::Riverside:
        if (recordRange16(RiversideKitSprite::kGroundRiverBase)) return;
        if (recordRange16(RiversideKitSprite::kGroundFordBase)) return;
        if (recordRange16(RiversideKitSprite::kSnowFieldBase)) return;
        if (recordRange16(RiversideKitSprite::kSnowTrackBase)) return;
        for (int blendBase : {
                 RiversideKitSprite::kGroundBlendBase,
                 RiversideKitSprite::kSnowBlendBase,
             })
        {
            if (ref.spriteId >= blendBase && ref.spriteId < blendBase + kCells)
            {
                const int cell = ref.spriteId - blendBase;
                const int x = cell % kGrid;
                const int y = cell / kGrid;
                // Only boundary-row cells can be extended past the north (ty < 0) or south (ty >= kGrid) edge;
                // interior columns in the sparse Riverside archive may have uniform terrain on the outer rows.
                if (y == 0 || y == kGrid - 1)
                {
                    const int period = blendBase == RiversideKitSprite::kGroundBlendBase ? 8 : 4;
                    const int firstRow = y == 0 ? 0 : kGrid - period;
                    for (int offset = 0; offset < period; ++offset)
                    {
                        record({ ref.pack, blendBase + idx(x, firstRow + offset) });
                    }
                }
                return;
            }
        }
        break;
    case BiomeKitPack::ChessHubs:
        if (recordRange16(ChessHubKitSprite::kPeachPaving)) return;
        if (recordRange16(ChessHubKitSprite::kStarPaving)) return;
        if (ref.spriteId >= ChessHubKitSprite::kRiverbankBlendBase
            && ref.spriteId < ChessHubKitSprite::kRiverbankBlendBase
                + ChessHubKitSprite::kRiverbankBlendRows * ChessHubKitSprite::kRiverbankBlendCols)
        {
            const int row = (ref.spriteId - ChessHubKitSprite::kRiverbankBlendBase)
                / ChessHubKitSprite::kRiverbankBlendCols;
            for (int col = 0; col < ChessHubKitSprite::kRiverbankBlendCols; ++col)
            {
                record({ ref.pack, ChessHubKitSprite::kRiverbankBlendBase
                    + row * ChessHubKitSprite::kRiverbankBlendCols + col });
            }
            return;
        }
        break;
    case BiomeKitPack::None:
        break;
    }
}
}    // namespace

std::map<BiomeKitPack, std::set<int>> BiomeKitScenePlan::collectReferencedSprites() const
{
    std::map<BiomeKitPack, std::set<int>> sprites;
    auto record = [&](BiomeKitSpriteRef ref) {
        if (ref.valid()) sprites[ref.pack].insert(ref.spriteId);
    };
    for (const auto& cell : cells)
    {
        // One traversal per ground family covers every phase used by Paper's extended terrain.
        if (cell.ground.valid() && sprites[cell.ground.pack].insert(cell.ground.spriteId).second)
        {
            collectPeriodicGroundRemaps(cell.ground, record);
        }
        record(cell.groundOverlay);
        record(cell.groundSecondaryOverlay);
        record(cell.foregroundPrimary);
        record(cell.foregroundSecondary);
        record(cell.paperRail);
        record(cell.paperWallSide);
        record(cell.paperWallCap);
        record(cell.paperWallCapProp);
        record(cell.paperWallEastOverlay);
        record(cell.decoration);
    }
    for (const auto& anim : groundAnimations)
        record(anim.sprite);
    if (!mountedLights.empty())
        record(mountedLightSprite);
    return sprites;
}

bool hasBiomeKitBattlefield(int battlefieldId)
{
    switch (battlefieldId)
    {
    case 0:
    case 4:
    case 5:
    case 8:
    case 10:
    case 16:
    case 20:
    case 21:
    case 23:
    case 24:
    case ChessRiversideMap::BattlefieldId:
        return true;
    default:
        return false;
    }
}

bool hasBiomeKitBattlefield(const ChessBattlefieldDefinition& battlefield)
{
    if (battlefield.biomeArchetype != ChessBattlefieldBiomeArchetype::Auto)
    {
        return true;
    }
    return hasBiomeKitBattlefield(battlefield.id);
}

std::vector<BiomeKitPack> requiredBiomeKitPacksForBattlefield(int battlefieldId)
{
    switch (battlefieldId)
    {
    case 0:
        return { BiomeKitPack::SnowMountain };
    case 4:
    case 24:
        return { BiomeKitPack::SharedNature, BiomeKitPack::MountainSect };
    case 5:
    case 8:
    case 10:
    case 20:
        return { BiomeKitPack::PalaceEstate, BiomeKitPack::SharedNature, BiomeKitPack::MountainSect };
    case 16:
        return { BiomeKitPack::MountainCave };
    case 21:
        return { BiomeKitPack::PalaceEstate, BiomeKitPack::MountainSect };
    case 23:
        return { BiomeKitPack::PalaceEstate, BiomeKitPack::SharedNature };
    case ChessRiversideMap::BattlefieldId:
        return { BiomeKitPack::Riverside, BiomeKitPack::SharedNature, BiomeKitPack::MountainSect };
    default:
        return {};
    }
}

std::vector<BiomeKitPack> requiredBiomeKitPacksForBattlefield(const ChessBattlefieldDefinition& battlefield)
{
    switch (battlefield.biomeArchetype)
    {
    case ChessBattlefieldBiomeArchetype::PalaceCourtyard:
        return { BiomeKitPack::PalaceEstate, BiomeKitPack::SharedNature };
    case ChessBattlefieldBiomeArchetype::MountainCave:
        return { BiomeKitPack::MountainCave, BiomeKitPack::SharedNature };
    case ChessBattlefieldBiomeArchetype::Auto:
        return requiredBiomeKitPacksForBattlefield(battlefield.id);
    }
    return {};
}

bool hasBiomeKitSubMap(int submapId)
{
    return submapId == 53;
}

std::vector<BiomeKitPack> requiredBiomeKitPacksForSubMap(int submapId)
{
    if (submapId == 53)
    {
        return { BiomeKitPack::PalaceEstate, BiomeKitPack::SharedNature, BiomeKitPack::MountainSect, BiomeKitPack::ChessHubs };
    }
    return {};
}

BiomeKitSpriteRef resolveSubMapEventBiomeKitSprite(int submapId, int eventPicTile)
{
    if (submapId != 53)
    {
        return {};
    }
    switch (eventPicTile)
    {
    case 3170:
        return { BiomeKitPack::MountainSect, SectKitSprite::kSuXinghe };
    case 1233:
        return { BiomeKitPack::MountainSect, SectKitSprite::kCottageCabinetClosed };
    case 1234:
        return { BiomeKitPack::MountainSect, SectKitSprite::kCottageCabinetOpen };
    default:
        return {};
    }
}

std::optional<BiomeKitScenePlan> resolveBattlefieldBiomeKit(
    const ChessBattlefieldDefinition& battlefield,
    BiomeThemeOverride theme)
{
    if (!hasBiomeKitBattlefield(battlefield))
    {
        return std::nullopt;
    }
    assert(battlefield.layers.size() >= static_cast<std::size_t>(kCells * 2));

    BiomeKitScenePlan plan;
    plan.requiredPacks = requiredBiomeKitPacksForBattlefield(battlefield);
    plan.cells.assign(kCells, BiomeKitCellLayers{});

    std::array<GroundKind, kCells> groundKind{};
    std::array<StructureKind, kCells> structKind{};
    std::array<bool, kCells> isPillarCell{};
    std::array<bool, kCells> isTallPillarCell{};
    std::array<bool, kCells> claimed{};
    const int authoredId = (battlefield.biomeArchetype == ChessBattlefieldBiomeArchetype::Auto) ? battlefield.id : -1;
    const bool riverside = (authoredId == ChessRiversideMap::BattlefieldId);
    const bool mountainCave = battlefield.biomeArchetype == ChessBattlefieldBiomeArchetype::MountainCave
        || (authoredId == 16);
    const bool snowMountain = (authoredId == 0);
    const bool hall = authoredId == 20 || authoredId == 23;

    auto earthTile = [&](int x, int y) -> int { return battlefield.layers[idx(x, y)] / 2; };
    auto bldgTile = [&](int x, int y) -> int { return battlefield.layers[kCells + idx(x, y)] / 2; };

    // 1. Classify semantic ground surfaces and architectural wall structures.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int e = earthTile(x, y);
            if (riverside && e == ChessRiversideMap::WaterTile)
            {
                groundKind[cell] = GroundKind::RiverWater;
            }
            else if (riverside && e == ChessRiversideMap::BridgeTile)
            {
                groundKind[cell] = GroundKind::WoodPlank;
            }
            else if (riverside && e == ChessRiversideMap::FordTile)
            {
                groundKind[cell] = GroundKind::RiverFord;
            }
            else if (snowMountain)
            {
                if (e > 0)
                {
                    groundKind[cell] = GroundKind::Snow;
                }
            }
            else if (mountainCave)
            {
                if (e > 0)
                {
                    groundKind[cell] = GroundKind::CaveFloor;
                }
            }
            else if (e >= 579 && e <= 587)
            {
                groundKind[cell] = GroundKind::Carpet;
            }
            else if (e == 577 || e == 578)
            {
                groundKind[cell] = GroundKind::Terrace;
            }
            else if (isCourtyardTile(e))
            {
                if (authoredId == 21)
                {
                    // Field 21 PvP Arena: warm carved tournament stage inside the marble balustrade (x=21..40, y=21..38),
                    // framed by cool bluestone paving outside.
                    const bool insideStage = (x >= 21 && x <= 40 && y >= 21 && y <= 38);
                    groundKind[cell] = insideStage ? GroundKind::TempleStone : GroundKind::Bluestone;
                }
                else
                {
                    groundKind[cell] = GroundKind::Courtyard;
                }
            }
            else if (authoredId == 5 && e > 0 && x >= 14 && x <= 43 && y >= 15 && y <= 44)
            {
                // Field 5 Kongtong Whitewall: pave the entire monastery courtyard enclosure in cool misty bluestone.
                groundKind[cell] = GroundKind::Bluestone;
            }
            else if (authoredId == 8 && e > 0 && x >= 14 && x <= 43 && y >= 15 && y <= 44 && !(x > 37 && y > 36))
            {
                // Field 8 Shaolin Temple: pave the entire courtyard inside the vermilion walls in warm temple flagstones,
                // keeping the outer front lawn outside the plaque gate (x > 37, y > 36) as grass and loam.
                groundKind[cell] = GroundKind::TempleStone;
            }
            else if (authoredId == 10 && e > 0 && x >= 19 && x <= 41 && y >= 13 && y <= 41)
            {
                // Field 10 Taishan Sect: pave the summit courtyard inside the terracotta walls in alpine granite slabs.
                groundKind[cell] = GroundKind::GraniteRidge;
            }
            else if (authoredId == 8 && e >= 37 && e <= 69)
            {
                groundKind[cell] = GroundKind::Loam;
            }
            else if (isDirtTile(e))
            {
                groundKind[cell] = GroundKind::Dirt;
            }
            else if (e > 0)
            {
                groundKind[cell] = GroundKind::Grass;
            }

            const int rawBldg = battlefield.layers[kCells + cell];
            const int b = rawBldg / 2;
            if (rawBldg > 0)
            {
                plan.cells[cell].occupied = true;
            }
            if (mountainCave)
            {
                if ((b >= 1862 && b <= 1941) || b == 1818 || (e == 0 && b == 0))
                {
                    structKind[cell] = StructureKind::CaveRock;
                    plan.cells[cell].occupied = true;
                }
                continue;
            }
            if (snowMountain)
            {
                continue;
            }

            if (isInteriorWallTile(b))
            {
                structKind[cell] = StructureKind::InteriorWall;
            }
            else if (isStoneHallWallTile(b))
            {
                structKind[cell] = StructureKind::StoneHallWall;
            }
            else if (isWhiteWallTile(b))
            {
                structKind[cell] = StructureKind::WhiteWall;
            }
            else if (isShaolinWallTile(b))
            {
                structKind[cell] = StructureKind::ShaolinWall;
            }
            else if (isTerracottaWallTile(b))
            {
                structKind[cell] = StructureKind::TerracottaWall;
            }
            else if (isWoodFenceTile(b))
            {
                structKind[cell] = StructureKind::WoodFence;
            }
            else if (isStoneBalustradeTile(b))
            {
                structKind[cell] = StructureKind::StoneBalustrade;
            }
            else if (b == 1134)
            {
                structKind[cell] = StructureKind::InteriorDoorEw;
            }
            else if (b == 1137)
            {
                structKind[cell] = StructureKind::InteriorDoorNs;
            }
            else if (isPillarTile(b))
            {
                structKind[cell] = StructureKind::Pillar;
                isPillarCell[cell] = true;
                isTallPillarCell[cell] = (b >= 976 && b <= 982);
                plan.cells[cell].foregroundSecondary = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kWallFinial };
                plan.cells[cell].paperWallCapProp = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperPillarFinial };
                claimed[cell] = true;
            }
        }
    }

    // Bind hall pillars into adjacent stone-hall walls on Field 20 or palace timber walls on Field 23.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            if (structKind[cell] != StructureKind::Pillar)
            {
                continue;
            }
            const bool touchesStoneHall =
                (y > 0 && structKind[idx(x, y - 1)] == StructureKind::StoneHallWall)
                || (x + 1 < kGrid && structKind[idx(x + 1, y)] == StructureKind::StoneHallWall)
                || (y + 1 < kGrid && structKind[idx(x, y + 1)] == StructureKind::StoneHallWall)
                || (x > 0 && structKind[idx(x - 1, y)] == StructureKind::StoneHallWall);
            structKind[cell] = touchesStoneHall ? StructureKind::StoneHallWall : StructureKind::InteriorWall;
        }
    }

    // Close missing outer 1-tile stone balustrade / wood fence corner intersections using the immutable grid.
    // A corner is closed only where two perpendicular straight runs of length >= 2 meet.
    const auto origStructKind = structKind;
    auto isOrigKind = [&](StructureKind kind, int cx, int cy) {
        return cx >= 0 && cx < kGrid && cy >= 0 && cy < kGrid && origStructKind[idx(cx, cy)] == kind;
    };
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            if (origStructKind[cell] != StructureKind::None || battlefield.layers[kCells + cell] != 0)
            {
                continue;
            }
            for (const StructureKind kind : { StructureKind::StoneBalustrade, StructureKind::WoodFence })
            {
                const bool nRun = isOrigKind(kind, x, y - 1) && isOrigKind(kind, x, y - 2);
                const bool eRun = isOrigKind(kind, x + 1, y) && isOrigKind(kind, x + 2, y);
                const bool sRun = isOrigKind(kind, x, y + 1) && isOrigKind(kind, x, y + 2);
                const bool wRun = isOrigKind(kind, x - 1, y) && isOrigKind(kind, x - 2, y);
                if ((nRun && eRun) || (eRun && sRun) || (sRun && wRun) || (wRun && nRun))
                {
                    structKind[cell] = kind;
                    plan.cells[cell].occupied = true;
                    break;
                }
            }
        }
    }

    // 2. Resolve seamless 4x4 periodic ground tiles, carpet gold borders, terrace curbs, 8-neighbor soil blends, and stairs.
    auto isDirtGround = [&](int tx, int ty) { return groundKind[idx(tx, ty)] == GroundKind::Dirt; };
    auto isLoamGround = [&](int tx, int ty) { return groundKind[idx(tx, ty)] == GroundKind::Loam; };
    const auto isDeepWater = [&](int x, int y) {
        return groundKind[idx(std::clamp(x, 0, kGrid - 1), std::clamp(y, 0, kGrid - 1))] == GroundKind::RiverWater;
    };
    const std::array<Point, 4> waterCorners{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
    const bool riversideFrozen = riverside && theme == BiomeThemeOverride::SnowPeak;
    const int riversideBlendBase = riversideFrozen
        ? RiversideKitSprite::kSnowBlendBase
        : RiversideKitSprite::kGroundBlendBase;
    auto needsRiversideTile = [&](int x, int y)
    {
        // Match the packer. The ice and shoal continue through the interior of the channel.
        const auto kind = groundKind[idx(x, y)];
        if (kind == GroundKind::RiverWater || kind == GroundKind::RiverFord) return true;
        if (kind == GroundKind::WoodPlank)
        {
            const auto isDryBank = [&](int tx, int ty) {
                const auto neighbor = groundKind[idx(tx, ty)];
                return neighbor == GroundKind::Dirt || neighbor == GroundKind::Grass;
            };
            return (x > 0 && isDryBank(x - 1, y))
                || (x + 1 < kGrid && isDryBank(x + 1, y))
                || (y > 0 && isDryBank(x, y - 1))
                || (y + 1 < kGrid && isDryBank(x, y + 1));
        }
        for (int ny = std::max(0, y - 1); ny <= std::min(kGrid - 1, y + 1); ++ny)
        {
            for (int nx = std::max(0, x - 1); nx <= std::min(kGrid - 1, x + 1); ++nx)
            {
                if (groundKind[idx(nx, ny)] != kind) return true;
            }
        }
        return false;
    };

    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int periodic = (x % 4) + (y % 4) * 4;
            if (groundKind[cell] == GroundKind::RiverWater && !riversideFrozen)
            {
                // Each edge shares corner weights with its neighbors. The shimmer vanishes at the shore.
                int mask = 0;
                for (std::size_t i = 0; i < waterCorners.size(); ++i)
                {
                    const Point offset = waterCorners[i];
                    if (isDeepWater(x + offset.x, y) && isDeepWater(x, y + offset.y)
                        && isDeepWater(x + offset.x, y + offset.y))
                    {
                        mask |= 1 << i;
                    }
                }
                plan.groundAnimations.push_back({{x, y}, {BiomeKitPack::Riverside,
                    RiversideKitSprite::kWaterMotionBase + 16 * mask + periodic}});
            }
            if (riverside && needsRiversideTile(x, y))
            {
                plan.cells[cell].ground = { BiomeKitPack::Riverside, riversideBlendBase + cell };
                continue;
            }
            switch (groundKind[cell])
            {
            case GroundKind::None:
                break;
            case GroundKind::Snow:
                plan.cells[cell].ground = { BiomeKitPack::SnowMountain, SnowKitSprite::kGroundSnowBase + periodic };
                break;
            case GroundKind::CaveFloor:
                plan.cells[cell].ground = { BiomeKitPack::MountainCave, CaveKitSprite::kGroundCaveFloorBase + periodic };
                break;
            case GroundKind::RiverWater:
            case GroundKind::RiverFord:
                std::unreachable(); // Resolved by needsRiversideTile above.
            case GroundKind::Grass:
            {
                plan.cells[cell].ground = meadowGround(x, y);
                BiomeKitSpriteRef ov;
                if (authoredId == 8)
                {
                    ov = soilBlobSprite(
                        BiomeKitPack::MountainSect,
                        SectKitSprite::kLoamOnGrassBlobBase,
                        SectKitSprite::kLoamOnGrassStraightAltBase,
                        x, y, 0, isLoamGround);
                }
                if (!ov.valid())
                {
                    ov = soilBlobSprite(
                        BiomeKitPack::SharedNature,
                        NatureKitSprite::kDirtOnGrassBlobBase,
                        NatureKitSprite::kDirtOnGrassStraightAltBase,
                        x, y, 0, isDirtGround);
                }
                if (!ov.valid() && !plan.cells[cell].occupied && structKind[cell] == StructureKind::None)
                {
                    ov = naturalGroundDecal(x, y, battlefield.id, GroundKind::Grass);
                }
                plan.cells[cell].groundOverlay = ov;
                break;
            }
            case GroundKind::Dirt:
            {
                plan.cells[cell].ground = { BiomeKitPack::SharedNature, NatureKitSprite::kGroundDirtBase + periodic };
                BiomeKitSpriteRef grassOv = soilBlobSprite(
                    BiomeKitPack::SharedNature,
                    NatureKitSprite::kGrassOnEarthBlobBase,
                    NatureKitSprite::kGrassOnEarthStraightAltBase,
                    x, y, 1, isDirtGround);
                // Both sides of the path draw soil over the same continuous meadow.
                if (grassOv.valid()) plan.cells[cell].ground = meadowGround(x, y);
                else if (!plan.cells[cell].occupied && structKind[cell] == StructureKind::None)
                {
                    grassOv = naturalGroundDecal(x, y, battlefield.id, GroundKind::Dirt);
                }
                plan.cells[cell].groundOverlay = grassOv;
                break;
            }
            case GroundKind::Loam:
            {
                plan.cells[cell].ground = { BiomeKitPack::MountainSect, SectKitSprite::kGroundLoamBase + periodic };
                // Treat adjacent paved temple stone as non-grass so Field 8's loam-to-stone borders never show a green fringe.
                auto isLoamOrPaved = [&](int tx, int ty) {
                    const GroundKind gk = groundKind[idx(tx, ty)];
                    return gk == GroundKind::Loam || gk == GroundKind::TempleStone;
                };
                plan.cells[cell].groundOverlay = soilBlobSprite(
                    BiomeKitPack::MountainSect,
                    SectKitSprite::kGrassOnLoamBlobBase,
                    SectKitSprite::kGrassOnLoamStraightAltBase,
                    x, y, 1, isLoamOrPaved);
                if (plan.cells[cell].groundOverlay.valid()) plan.cells[cell].ground = meadowGround(x, y);
                break;
            }
            case GroundKind::Bluestone:
            case GroundKind::TempleStone:
            case GroundKind::GraniteRidge:
            {
                const int baseSprite = (groundKind[cell] == GroundKind::Bluestone)
                    ? SectKitSprite::kGroundBluestoneBase
                    : ((groundKind[cell] == GroundKind::TempleStone)
                        ? SectKitSprite::kGroundTempleStoneBase
                        : SectKitSprite::kGroundGraniteRidgeBase);
                plan.cells[cell].ground = { BiomeKitPack::MountainSect, baseSprite + periodic };
                int curbMask = 0;
                auto isLower = [&](int nx, int ny) {
                    const GroundKind nk = groundKind[idx(nx, ny)];
                    return nk == GroundKind::Grass || nk == GroundKind::Dirt || nk == GroundKind::Loam
                        || (groundKind[cell] == GroundKind::TempleStone && nk == GroundKind::Bluestone);
                };
                if (y > 0 && isLower(x, y - 1)) curbMask |= 1;
                if (x + 1 < kGrid && isLower(x + 1, y)) curbMask |= 2;
                if (y + 1 < kGrid && isLower(x, y + 1)) curbMask |= 4;
                if (x > 0 && isLower(x - 1, y)) curbMask |= 8;
                if (curbMask != 0)
                {
                    plan.cells[cell].groundOverlay = {
                        BiomeKitPack::PalaceEstate,
                        PalaceKitSprite::kCurbBase + (curbMask - 1),
                    };
                }
                break;
            }
            case GroundKind::WoodPlank:
                plan.cells[cell].ground = { BiomeKitPack::MountainSect, SectKitSprite::kGroundWoodPlankBase + periodic };
                break;
            case GroundKind::Courtyard:
                plan.cells[cell].ground = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kGroundCourtyardBase + periodic };
                break;
            case GroundKind::Terrace:
            {
                plan.cells[cell].ground = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kGroundTerraceBase + periodic };
                int curbMask = 0;
                auto isLower = [&](int nx, int ny) {
                    const GroundKind nk = groundKind[idx(nx, ny)];
                    return nk == GroundKind::Grass || nk == GroundKind::Dirt
                        || nk == GroundKind::Loam || nk == GroundKind::Courtyard;
                };
                if (y > 0 && isLower(x, y - 1)) curbMask |= 1;
                if (x + 1 < kGrid && isLower(x + 1, y)) curbMask |= 2;
                if (y + 1 < kGrid && isLower(x, y + 1)) curbMask |= 4;
                if (x > 0 && isLower(x - 1, y)) curbMask |= 8;
                if (curbMask != 0)
                {
                    plan.cells[cell].groundOverlay = {
                        BiomeKitPack::PalaceEstate,
                        PalaceKitSprite::kCurbBase + (curbMask - 1),
                    };
                }
                break;
            }
            case GroundKind::Carpet:
            {
                int borderMask = 0;
                if (!isHallStructural(structKind[cell]))
                {
                    auto isCarpetEdge = [&](int nx, int ny) {
                        const int nc = idx(nx, ny);
                        return groundKind[nc] != GroundKind::Carpet || isHallStructural(structKind[nc]);
                    };
                    if (y > 0 && isCarpetEdge(x, y - 1)) borderMask |= 1;
                    if (x + 1 < kGrid && isCarpetEdge(x + 1, y)) borderMask |= 2;
                    if (y + 1 < kGrid && isCarpetEdge(x, y + 1)) borderMask |= 4;
                    if (x > 0 && isCarpetEdge(x - 1, y)) borderMask |= 8;
                }
                plan.cells[cell].ground = {
                    BiomeKitPack::PalaceEstate,
                    borderMask == 0
                        ? (PalaceKitSprite::kGroundCarpetBase + periodic)
                        : (PalaceKitSprite::kGroundCarpetBorderBase + (borderMask - 1)),
                };
                break;
            }
            }

            if (bldgTile(x, y) == 1807)
            {
                constexpr BiomeKitSpriteRef kStairsRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kStairsE };
                plan.cells[cell].groundOverlay = kStairsRef;
                claimed[cell] = true;
            }
        }
    }

    // 3. Resolve autotiled walls, fences, balustrades, and cavern cliffs.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const StructureKind st = structKind[cell];
            switch (st)
            {
            case StructureKind::None:
            case StructureKind::Pillar:
                break;
            case StructureKind::CaveRock:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) { return k == StructureKind::CaveRock; });
                const int spriteId = (bm == 15)
                    ? (CaveKitSprite::kCaveCapBase + (x % 4) + (y % 4) * 4)
                    : (CaveKitSprite::kCaveCliffBase + bm);
                // Continue the floor under the rim. A rounded corner exposes a sliver
                // of this tile even on authored void cells, which remain impassable.
                if (bm != 15)
                    plan.cells[cell].ground = {BiomeKitPack::MountainCave,
                        CaveKitSprite::kGroundCaveFloorBase + (x % 4) + (y % 4) * 4};
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainCave, spriteId };
                plan.cells[cell].paperWallSide = { BiomeKitPack::MountainCave,
                    caveStyleForTheme(theme) == CaveStyle::Volcanic
                        ? CaveKitSprite::kSanctumBasalt : CaveKitSprite::kPaperCaveCliffSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::MountainCave, CaveKitSprite::kPaperCaveCap };
                plan.cells[cell].paperWallHeight = 84.0f;
                break;
            }
            case StructureKind::InteriorWall:
            {
                const int bm = structureMask(structKind, x, y, isHallStructural);
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kIntWallBase + bm };
                plan.cells[cell].paperWallSide = {
                    BiomeKitPack::PalaceEstate,
                    isPillarCell[cell] ? PalaceKitSprite::kPaperPillarSide : PalaceKitSprite::kPaperIntWallSide,
                };
                plan.cells[cell].paperWallCap = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperIntWallCap };
                plan.cells[cell].paperWallHeight = isTallPillarCell[cell] ? 84.0f : 80.0f;
                break;
            }
            case StructureKind::StoneHallWall:
            {
                const int bm = structureMask(structKind, x, y, isHallStructural);
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kStoneHallWallBase + bm };
                plan.cells[cell].paperWallSide = isPillarCell[cell]
                    ? BiomeKitSpriteRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperPillarSide }
                    : BiomeKitSpriteRef{ BiomeKitPack::MountainSect, SectKitSprite::kPaperStoneHallWallSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::MountainSect, SectKitSprite::kPaperStoneHallWallCap };
                plan.cells[cell].paperWallHeight = isTallPillarCell[cell] ? 84.0f : 80.0f;
                break;
            }
            case StructureKind::InteriorDoorEw:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kIntDoorEw };
                plan.cells[cell].paperWallSide = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperIntDoorSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperIntWallCap };
                plan.cells[cell].paperWallHeight = 80.0f;
                break;
            case StructureKind::InteriorDoorNs:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kIntDoorNs };
                plan.cells[cell].paperWallSide = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperIntDoorSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperIntWallCap };
                plan.cells[cell].paperWallHeight = 80.0f;
                break;
            case StructureKind::WhiteWall:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) { return k == StructureKind::WhiteWall; });
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kWhiteWallBase + bm };
                plan.cells[cell].paperWallSide = { BiomeKitPack::MountainSect, SectKitSprite::kPaperWhiteWallSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::MountainSect, SectKitSprite::kPaperWhiteWallCap };
                plan.cells[cell].paperWallHeight = 80.0f;
                break;
            }
            case StructureKind::ShaolinWall:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) { return k == StructureKind::ShaolinWall; });
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kShaolinWallBase + bm };
                plan.cells[cell].paperWallSide = { BiomeKitPack::MountainSect, SectKitSprite::kPaperShaolinWallSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::MountainSect, SectKitSprite::kPaperShaolinWallCap };
                plan.cells[cell].paperWallHeight = 80.0f;
                if (bldgTile(x, y) == 2186)
                {
                    plan.cells[cell].foregroundSecondary = { BiomeKitPack::MountainSect, SectKitSprite::kShaolinPlaque };
                    plan.cells[cell].paperWallEastOverlay = { BiomeKitPack::MountainSect, SectKitSprite::kPaperShaolinPlaque };
                }
                break;
            }
            case StructureKind::TerracottaWall:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) { return k == StructureKind::TerracottaWall; });
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kTerracottaWallBase + bm };
                plan.cells[cell].paperWallSide = { BiomeKitPack::MountainSect, SectKitSprite::kPaperTerracottaWallSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::MountainSect, SectKitSprite::kPaperTerracottaWallCap };
                plan.cells[cell].paperWallHeight = 80.0f;
                break;
            }
            case StructureKind::WoodFence:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) { return k == StructureKind::WoodFence; });
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kWoodFenceBase + bm };
                if (riverside)
                {
                    assert(bm == 2 || bm == 8 || bm == 10);
                    plan.cells[cell].paperRail = { BiomeKitPack::Riverside, RiversideKitSprite::kPaperRailBase + bm };
                }
                else
                {
                    plan.cells[cell].paperWallSide = { BiomeKitPack::MountainSect, SectKitSprite::kPaperWoodFenceSide };
                    plan.cells[cell].paperWallCap = { BiomeKitPack::MountainSect, SectKitSprite::kPaperWoodFenceCap };
                    plan.cells[cell].paperWallHeight = 36.0f;
                }
                break;
            }
            case StructureKind::StoneBalustrade:
            {
                const int bm = structureMask(structKind, x, y, [](StructureKind k) {
                    return k == StructureKind::StoneBalustrade || isHallStructural(k);
                });
                int spriteId = PalaceKitSprite::kBalustradeBase + bm;
                if (bm == 5 && (y % 2 != 0))
                {
                    spriteId = PalaceKitSprite::kBalustradeNsSpan;
                }
                else if (bm == 10 && (x % 2 != 0))
                {
                    spriteId = PalaceKitSprite::kBalustradeEwSpan;
                }
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::PalaceEstate, spriteId };
                plan.cells[cell].paperWallSide = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperBalustradeSide };
                plan.cells[cell].paperWallCap = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaperBalustradeCap };
                plan.cells[cell].paperWallHeight = 36.0f;
                break;
            }
            default:
                break;
            }
        }
    }

    if (mountainCave)
    {
        const auto style = caveStyleForTheme(theme);
        if (style == CaveStyle::Observatory)
            plan.mountedLightSprite = {BiomeKitPack::ChessHubs, ChessHubKitSprite::kStarPillar};
        else if (style != CaveStyle::Spring)
            plan.mountedLightSprite = {};
        if (style == CaveStyle::Skylight || style == CaveStyle::Spring || style == CaveStyle::Observatory)
            placeCaveDetails(plan, style);
        if (style != CaveStyle::Skylight && style != CaveStyle::Volcanic)
            placeWallBeacons(plan, structKind, groundKind, style);
        if (style == CaveStyle::Observatory || (plan.mountedLightSprite.valid() && !plan.mountedLights.empty()))
            plan.requiredPacks.push_back(BiomeKitPack::ChessHubs);
    }
    if (authoredId == 16)
    {
        return plan;
    }

    // 4. Resolve cohesive multi-tile hero prefabs dynamically from classic anchor tiles.
    if (!snowMountain && !mountainCave)
    {
        for (int y = 0; y < kGrid; ++y)
        {
            for (int x = 0; x < kGrid; ++x)
            {
                const int cell = idx(x, y);
                const int b = bldgTile(x, y);
                switch (b)
                {
                case 1378:    // Imperial throne back (1x2 along Y)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kThroneBack };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1377:    // Imperial throne front (1x2 along Y)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kThroneFront };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1327:    // Emei temple hall throne back (2x1 along X, facing SW)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kThroneXBack };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1328:    // Emei temple hall throne front (2x1 along X, facing SW)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kThroneXFront };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1380:    // Royal red banquet table frontmost cell (2x2 uncut)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kBanquet2x2 };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x - 1, y - 1, 2, 2);
                    break;
                }
                case 1379:
                case 1381:
                case 1382:
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                case 1343:    // Marble-top dining table frontmost cell (2x2 uncut)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kMarbleTable2x2 };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x - 1, y - 1, 2, 2);
                    break;
                }
                case 1342:
                case 1344:
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                case 1287:    // Canopy bed aligned to y-wall (2x2 uncut, flipped)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kCanopyBed2x2Flip };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x - 1, y - 1, 2, 2);
                    break;
                }
                case 1286:
                case 1288:
                case 1289:
                case 1290:
                case 1291:
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                case 1238:    // Canopy bed aligned to x-wall (2x2 uncut)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kCanopyBed2x2 };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x - 1, y - 1, 2, 2);
                    break;
                }
                case 1235:
                case 1236:
                case 1237:
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                case 1447:    // Low study tea/Go table back (1x2 along Y)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kTeaTableBack };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1449:    // Low study tea/Go table front (1x2 along Y)
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kTeaTableFront };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1375:    // Emei hall low bench/table back (2x1 along X, facing SW)
                case 1333:
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kTeaTableXBack };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1376:    // Emei hall low bench/table front (2x1 along X, facing SW)
                case 1334:
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kTeaTableXFront };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1446:
                case 1448:
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                case 1374:    // Compact hall side stand flanking benches/throne along y=22
                case 1326:
                {
                    constexpr BiomeKitSpriteRef ref{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kStool };
                    plan.cells[cell].foregroundPrimary = ref;
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                }
                case 1805:    // Stone Paifang gate archway pair along y (1805 above 1804), or standalone gate column
                    if (y + 1 < kGrid && bldgTile(x, y + 1) == 1804 && !claimed[cell] && !claimed[idx(x, y + 1)])
                    {
                        constexpr BiomeKitSpriteRef backRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaifangBack };
                        constexpr BiomeKitSpriteRef frontRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kPaifangFront };
                        plan.cells[cell].foregroundPrimary = backRef;
                        plan.cells[idx(x, y + 1)].foregroundPrimary = frontRef;
                        markFootprintOccupied(plan, claimed, x, y, 1, 1);
                        markFootprintOccupied(plan, claimed, x, y + 1, 1, 1);
                    }
                    else if (!claimed[cell])
                    {
                        constexpr BiomeKitSpriteRef pillarRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kPillar };
                        plan.cells[cell].foregroundPrimary = pillarRef;
                        markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    }
                    break;
                case 1804:
                    if (!claimed[cell])
                    {
                        constexpr BiomeKitSpriteRef pillarRef{ BiomeKitPack::PalaceEstate, PalaceKitSprite::kPillar };
                        plan.cells[cell].foregroundPrimary = pillarRef;
                        markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    }
                    break;
                case 1390:
                case 1391:
                    // Classic 3-cell stone mill -> single carved stone courtyard water basin at 1389.
                    markFootprintOccupied(plan, claimed, x, y, 1, 1);
                    break;
                default:
                    break;
                }
            }
        }
    }

    // 5. Resolve 1x1 props, interior furniture, towering varied trees, snow evergreens, meadow grass, and boulders.
    constexpr std::array<int, 4> kTreeSprites{
        NatureKitSprite::kTreePine,
        NatureKitSprite::kTreeCypress,
        NatureKitSprite::kTreeMaple,
        NatureKitSprite::kTreeBamboo,
    };
    constexpr std::array<BiomeKitSpriteRef, 4> kForestTreeSprites{
        BiomeKitSpriteRef{ BiomeKitPack::MountainSect, SectKitSprite::kTreeBroadleaf },
        BiomeKitSpriteRef{ BiomeKitPack::MountainSect, SectKitSprite::kTreeBroadleafFlip },
        BiomeKitSpriteRef{ BiomeKitPack::SharedNature, NatureKitSprite::kTreePine },
        BiomeKitSpriteRef{ BiomeKitPack::SharedNature, NatureKitSprite::kTreeCypress },
    };

    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            if (claimed[cell] || structKind[cell] != StructureKind::None)
            {
                continue;
            }
            const int b = bldgTile(x, y);
            if (b <= 0)
            {
                continue;
            }

            BiomeKitSpriteRef ref;
            if (riverside && b >= ChessRiversideMap::ShorePropTileBase && b < ChessRiversideMap::ShorePropTileBase + 4)
            {
                using namespace RiversideKitSprite;
                const int prop = b - ChessRiversideMap::ShorePropTileBase;
                // Leave smaller tufts on the open bank and taller clumps around the inner bend.
                constexpr int clusters[] = {kShoreClusterBase, kShoreClusterBase + 1, kShorePropBase + 2, kShoreClusterBase + 2};
                const bool sheltered = (x < 30 && y >= 26 && y <= 32) || (x >= 30 && y >= 32);
                ref = {BiomeKitPack::Riverside, sheltered ? clusters[prop] : kShorePropBase + prop};
            }
            else if (snowMountain)
            {
                switch (b)
                {
                case 1787:
                    ref = { BiomeKitPack::SnowMountain,
                        ((x + y) % 2 == 0) ? SnowKitSprite::kTreeSpruce : SnowKitSprite::kTreeSpruceFlip };
                    break;
                case 1788:
                    ref = { BiomeKitPack::SnowMountain,
                        ((x + y) % 2 == 0) ? SnowKitSprite::kTreeSnowPine : SnowKitSprite::kTreeSnowPineFlip };
                    break;
                case 1789:
                    ref = { BiomeKitPack::SnowMountain,
                        ((x + y) % 2 == 0) ? SnowKitSprite::kTreeHemlock : SnowKitSprite::kTreeHemlockFlip };
                    break;
                case 1790:
                case 1792:
                case 1796:
                case 1798:
                    ref = { BiomeKitPack::SnowMountain,
                        ((x + y) % 2 == 0) ? SnowKitSprite::kBoulderLarge : SnowKitSprite::kBoulderLargeFlip };
                    break;
                case 1775:
                case 1777:
                case 1786:
                case 1791:
                case 1793:
                case 1794:
                case 1795:
                case 1797:
                case 1799:
                case 1802:
                case 1803:
                    ref = { BiomeKitPack::SnowMountain, SnowKitSprite::kBoulderMedium };
                    break;
                default:
                    ref = { BiomeKitPack::SnowMountain, SnowKitSprite::kBoulderSmall };
                    break;
                }
            }
            else if (b >= 1396 && b <= 1399)
            {
                static constexpr std::array<int, 7> kBambooVariants{
                    NatureKitSprite::kTreeBamboo,
                    NatureKitSprite::kTreeBambooArch,
                    NatureKitSprite::kTreeBambooCross,
                    NatureKitSprite::kTreeBambooBush,
                    NatureKitSprite::kTreeBambooArchFlip,
                    NatureKitSprite::kTreeBambooCrossFlip,
                    NatureKitSprite::kTreeBambooBushFlip,
                };
                const int chosen = kTreeSprites[(x * 5 + y * 7) % 4];
                ref = {
                    BiomeKitPack::SharedNature,
                    (chosen == NatureKitSprite::kTreeBamboo)
                        ? kBambooVariants[(x * 13 + y * 29) % kBambooVariants.size()]
                        : chosen,
                };
            }
            else if ((b >= 1400 && b <= 1405) || b == 1622)
            {
                if ((riverside && b == 1404)
                    || ((authoredId == 4 || authoredId == 8) && ((x * 5 + y * 7) % 3 != 0)))
                {
                    ref = {
                        BiomeKitPack::MountainSect,
                        ((x + y) % 2 == 0) ? SectKitSprite::kTreeGinkgo : SectKitSprite::kTreeGinkgoFlip,
                    };
                }
                else
                {
                    ref = kForestTreeSprites[(x * 5 + y * 7) % 4];
                }
            }
            else if (isBushTile(b))
            {
                // The old maps fill entire inaccessible gardens with bush tiles. Keep a low
                // continuous border by the playable floor and plant islands behind it.
                const unsigned seed = plantingSeed(x, y);
                const int neighbors = bushNeighbors(x, y, bldgTile);
                if (neighbors == 4)
                {
                    // Offset the planting beds within each patch so rows never line up.
                    const unsigned patch = plantingSeed(x / 5, y / 5);
                    const int dx = x % 5 - int(1 + patch % 3);
                    const int dy = y % 5 - int(1 + (patch >> 8) % 3);
                    if (dx * dx + dy * dy > 1 + int((seed >> 10) % 3) || patch % 7 == 0) continue;
                    if (dx == 0 && dy == 0)
                    {
                        if (hall && patch % 2 && x >= 3 && y >= 3
                            && isBushTile(bldgTile(x - 2, y - 2)) && isBushTile(bldgTile(x - 3, y - 3)))
                            ref = {BiomeKitPack::PalaceEstate, PalaceKitSprite::kPineDwarf};
                        else if (patch % 5 == 0)
                            ref = {BiomeKitPack::SharedNature, NatureKitSprite::kTaihuRock};
                        else if (patch % 3 == 0)
                            ref = {BiomeKitPack::SharedNature, NatureKitSprite::kBoulderGrey};
                    }
                }
                if (!ref.valid())
                {
                    if (neighbors >= 2 && seed % 4 != 0)
                        ref = bambooUnderstory(seed);
                    else
                    {
                        const int base = b >= 1154 || seed % 11 == 0 ? NatureKitSprite::kWildflowers : NatureKitSprite::kTallGrass;
                        ref = {BiomeKitPack::SharedNature, base + int((seed >> 8) & 1)};
                    }
                }
            }
            else if (b == 1487 || b == 1488)
            {
                if (authoredId == 8 && b == 1487)
                {
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kBronzeCauldron };
                }
                else
                {
                    ref = { BiomeKitPack::SharedNature, NatureKitSprite::kBoulderGrey };
                }
            }
            else if (b == 1491 || b == 1494 || b == 1389)
            {
                if (authoredId == 8 && b == 1494)
                {
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kBronzeCauldron };
                }
                else
                {
                    ref = { BiomeKitPack::SharedNature, NatureKitSprite::kBoulderBasin };
                }
            }
            else if ((b >= 1170 && b <= 1194) || (b >= 1486 && b <= 1500))
            {
                if (authoredId == 4 && (b == 1495 || b == 1500 || b == 1492))
                {
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kTrainingDummy };
                }
                else if (authoredId == 8 && b == 1182)
                {
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kBronzeCauldron };
                }
                else
                {
                    const int h = (x * 11 + y * 19) % 5;
                    ref = {
                        BiomeKitPack::SharedNature,
                        h == 0 ? NatureKitSprite::kTaihuRock
                               : (h % 2 == 0 ? NatureKitSprite::kBoulderGrey : NatureKitSprite::kBoulderBasin),
                    };
                }
            }
            else
            {
                switch (b)
                {
                case 1458:
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kMeditationCushion };
                    break;
                case 1806:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kStoneLionSe };
                    break;
                case 1302:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kWarDrum };
                    break;
                case 1292:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kBrazier };
                    break;
                case 1298:
                case 1296:
                case 1297:
                case 1472:
                    // Wooden hanging lamps belong by furniture, stone lanterns at outdoor gates.
                    ref = { BiomeKitPack::PalaceEstate, hall ? PalaceKitSprite::kFloorLamp : PalaceKitSprite::kLantern };
                    break;
                case 1295:
                case 1437:
                case 1473:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kBonsaiStand };
                    break;
                case 1222:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kScreenSe };
                    break;
                case 1329:
                case 1330:
                case 1331:
                case 1332:
                case 1335:
                case 1336:
                case 1339:
                case 1454:
                case 1455:
                case 1300:
                {
                    // Keep the rear row together at inside corners. A chair backed by
                    // the west wall faces +X, one backed by the north wall faces +Y.
                    const bool north = y > 0 && isHallStructural(structKind[idx(x, y - 1)]);
                    const bool west = x > 0 && isHallStructural(structKind[idx(x - 1, y)]);
                    const bool faceSw = north || (!west && (b == 1335 || b == 1455 || b == 1300));
                    ref = { BiomeKitPack::PalaceEstate, faceSw ? PalaceKitSprite::kArmchairSw : PalaceKitSprite::kArmchairSe };
                    break;
                }
                case 1299:
                case 1338:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kStool };
                    break;
                case 1202:
                case 1217:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kBookshelfSe };
                    break;
                case 1203:
                case 1223:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kBookshelfSw };
                    break;
                case 1225:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kWardrobeSe };
                    break;
                case 1227:
                case 1228:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kWardrobeSw };
                    break;
                case 1255:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kDeskSe };
                    break;
                case 1277:
                case 1278:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kDeskSw };
                    break;
                case 1310:
                case 1312:
                    if (authoredId == 21)
                    {
                        ref = {
                            BiomeKitPack::MountainSect,
                            ((x + y) % 2 == 0) ? SectKitSprite::kWarBanner : SectKitSprite::kWarBannerFlip,
                        };
                    }
                    else
                    {
                        ref = {
                            BiomeKitPack::PalaceEstate,
                            (b % 2 == 0) ? PalaceKitSprite::kWeaponRackSe : PalaceKitSprite::kWeaponRackSw,
                        };
                    }
                    break;
                case 1281:
                case 1282:
                case 1307:
                case 1308:
                case 1309:
                case 1311:
                    ref = {
                        BiomeKitPack::PalaceEstate,
                        (b % 2 == 0) ? PalaceKitSprite::kWeaponRackSe : PalaceKitSprite::kWeaponRackSw,
                    };
                    break;
                default:
                    break;
                }
            }

            if (ref.valid())
            {
                plan.cells[cell].foregroundPrimary = ref;
                plan.cells[cell].occupied = true;
            }
        }
    }

    const bool garden = theme == BiomeThemeOverride::PeachValley;
    const bool observatory = theme == BiomeThemeOverride::StarTerrace;
    auto addPack = [&](BiomeKitPack pack)
    {
        if (pack != BiomeKitPack::None && !std::ranges::contains(plan.requiredPacks, pack))
        {
            plan.requiredPacks.push_back(pack);
        }
    };
    if (riverside && !riversideFrozen)
    {
        // Pads collect in the lee of the point. Keep both the current and the shoal clear.
        struct Plant { int x, y, variant; };
        constexpr Plant beds[] = {
            {27, 18, 0}, {28, 18, 3}, {27, 19, 2},
            {35, 26, 1}, {34, 27, 0}, {33, 27, 3},
            {28, 30, 2}, {28, 31, 0}, {29, 31, 3}, {28, 32, 1},
            {32, 33, 2}, {31, 33, 1},
            {28, 40, 1}, {28, 41, 0}, {29, 41, 3},
            {32, 44, 2}, {32, 45, 1},
        };
        for (const auto& [x, y, variant] : beds)
        {
            assert(isDeepWater(x, y));
            plan.at(x, y).groundOverlay = {BiomeKitPack::Riverside, RiversideKitSprite::kWaterPlantBase + variant};
        }
        // Scatter small gravel onto the track at the two landings.
        for (Point p : {Point{26, 35}, {26, 38}, {34, 36}, {35, 39}, {25, 24}, {37, 21}})
        {
            plan.at(p.x, p.y).groundSecondaryOverlay = {BiomeKitPack::SharedNature, NatureKitSprite::kDecalPebbles};
        }
        // Tie up the ferry on the water side of the stake, clear of the bridge.
        addPack(BiomeKitPack::ChessHubs);
        assert(isDeepWater(34, 18));
        plan.at(34, 18).foregroundPrimary = {BiomeKitPack::ChessHubs, ChessHubKitSprite::kRiversideBoat};
    }
    // Wayfinding lights in poor visibility; ceremonial lights at dusk. Do not
    // dress sunny courtyards or replace wilderness props with arbitrary lamps.
    const bool night = observatory || theme == BiomeThemeOverride::SanctumGauntlet;
    const bool dusk = theme == BiomeThemeOverride::PalaceFinale || theme == BiomeThemeOverride::SongshanAutumn
        || (theme == BiomeThemeOverride::None && authoredId == 10);
    const bool poorVisibility = theme == BiomeThemeOverride::JiangnanRiverside || theme == BiomeThemeOverride::SnowPeak
        || (theme == BiomeThemeOverride::None && authoredId == 5);
    if (riverside && (night || poorVisibility))
    {
        // Only the four end posts of the bridge get guide lights. Leave the ford dark.
        for (int y = 1; y < kGrid - 1; ++y)
            for (int x = 0; x < kGrid; ++x)
            {
                const auto rail = plan.at(x, y).paperRail;
                if (!rail.valid() || rail.spriteId == RiversideKitSprite::kPaperRailBase + 10) continue;
                plan.mountedLights.push_back({{x, y}, {0, groundKind[idx(x, y + 1)] == GroundKind::WoodPlank ? 1 : -1}});
            }
    }
    else if ((night || dusk || poorVisibility) && (authoredId == 5 || authoredId == 8 || authoredId == 10))
        placeWallBeacons(plan, structKind, groundKind, std::nullopt);
    else if ((night || dusk) && authoredId == 21)
    {
        // A matched pair on each side of the fighting ring, between the corner drums.
        for (int x : {20, 41})
            for (int y : {25, 35})
                if (structKind[idx(x, y)] == StructureKind::StoneBalustrade)
                    plan.mountedLights.push_back({{x, y}, {x == 20 ? 1 : -1, 0}});
    }
    if (!mountainCave && !plan.mountedLights.empty()) addPack(BiomeKitPack::ChessHubs);

    if (theme != BiomeThemeOverride::None)
    {
        auto isTreeRef = [](BiomeKitSpriteRef ref) -> bool
        {
            if (ref.pack == BiomeKitPack::SharedNature)
            {
                return (ref.spriteId >= NatureKitSprite::kTreePine && ref.spriteId <= NatureKitSprite::kTreeBamboo)
                    || (ref.spriteId >= NatureKitSprite::kTreeBambooArch && ref.spriteId <= NatureKitSprite::kTreeBambooBushFlip);
            }
            if (ref.pack == BiomeKitPack::MountainSect)
            {
                return ref.spriteId == SectKitSprite::kTreeBroadleaf
                    || ref.spriteId == SectKitSprite::kTreeBroadleafFlip
                    || ref.spriteId == SectKitSprite::kTreeGinkgo
                    || ref.spriteId == SectKitSprite::kTreeGinkgoFlip;
            }
            if (ref.pack == BiomeKitPack::SnowMountain)
            {
                return ref.spriteId >= SnowKitSprite::kTreeSpruce && ref.spriteId <= SnowKitSprite::kTreeHemlockFlip;
            }
            return ref.pack == BiomeKitPack::PalaceEstate && ref.spriteId == PalaceKitSprite::kPineDwarf;
        };
        auto isBoulderRef = [](BiomeKitSpriteRef ref) -> bool
        {
            return ref.pack == BiomeKitPack::SharedNature
                && ref.spriteId >= NatureKitSprite::kBoulderGrey
                && ref.spriteId <= NatureKitSprite::kTaihuRock;
        };
        auto isSoilTransitionOverlay = [](BiomeKitSpriteRef ref) -> bool
        {
            if (ref.pack == BiomeKitPack::SharedNature)
            {
                return ref.spriteId >= NatureKitSprite::kDirtOnGrassBlobBase
                    && ref.spriteId <= NatureKitSprite::kDecalSmallDaisies;
            }
            if (ref.pack == BiomeKitPack::MountainSect)
            {
                return ref.spriteId >= SectKitSprite::kLoamOnGrassBlobBase
                    && ref.spriteId <= SectKitSprite::kGrassOnLoamStraightAltBase + 3;
            }
            return false;
        };
        auto remapProp = [&](BiomeKitSpriteRef ref, int x, int y) -> BiomeKitSpriteRef
        {
            const int h = (x * 7 + y * 13) & 7;
            if (theme != BiomeThemeOverride::SnowPeak && !observatory && ref.pack == BiomeKitPack::SnowMountain
                && ref.spriteId >= SnowKitSprite::kBoulderLarge && ref.spriteId <= SnowKitSprite::kBoulderSmall)
            {
                addPack(BiomeKitPack::SharedNature);
                return {BiomeKitPack::SharedNature, NatureKitSprite::kBoulderGrey};
            }
            if (theme == BiomeThemeOverride::SnowPeak && isBoulderRef(ref))
            {
                addPack(BiomeKitPack::SnowMountain);
                return {BiomeKitPack::SnowMountain, (x + y) % 2 == 0 ? SnowKitSprite::kBoulderLarge : SnowKitSprite::kBoulderMedium};
            }
            if (riversideFrozen)
            {
                if (ref == BiomeKitSpriteRef{BiomeKitPack::Riverside, RiversideKitSprite::kShoreClusterBase + 1}
                    || ref == BiomeKitSpriteRef{BiomeKitPack::Riverside, RiversideKitSprite::kShorePropBase + 1})
                {
                    addPack(BiomeKitPack::SnowMountain);
                    return {BiomeKitPack::SnowMountain, x < 32 ? SnowKitSprite::kBoulderMedium : SnowKitSprite::kBoulderSmall};
                }
                if (isMeadowPlant(ref))
                {
                    return {BiomeKitPack::Riverside, (x + y) % 2 == 0 ? RiversideKitSprite::kShoreClusterBase + 3
                                                                      : RiversideKitSprite::kShorePropBase + 3};
                }
            }
            if (garden || observatory)
            {
                if (mountainCave) return ref;
                using namespace ChessHubKitSprite;
                if (!hall && isPalaceLamp(ref))
                {
                    addPack(BiomeKitPack::ChessHubs);
                    return {BiomeKitPack::ChessHubs, garden ? kGardenLamp : kStarLamp};
                }
            }
            if (!isTreeRef(ref))
            {
                return ref;
            }
            switch (theme)
            {
            case BiomeThemeOverride::PeachValley:
                addPack(BiomeKitPack::ChessHubs);
                return {BiomeKitPack::ChessHubs, h < 5 ? ChessHubKitSprite::kPeachTree : ChessHubKitSprite::kPalePeachTree};
            case BiomeThemeOverride::StarTerrace:
                addPack(BiomeKitPack::ChessHubs);
                return {BiomeKitPack::ChessHubs, ChessHubKitSprite::kMoonPine};
            case BiomeThemeOverride::SpringBamboo:
                addPack(BiomeKitPack::SharedNature);
                return { BiomeKitPack::SharedNature,
                    h < 3 ? NatureKitSprite::kTreeBamboo : h < 6 ? NatureKitSprite::kTreePine : NatureKitSprite::kTreeCypress };
            case BiomeThemeOverride::JiangnanRiverside:
                if (h < 4)
                {
                    addPack(BiomeKitPack::MountainSect);
                    return { BiomeKitPack::MountainSect,
                        (h % 2 == 0) ? SectKitSprite::kTreeBroadleaf : SectKitSprite::kTreeBroadleafFlip };
                }
                addPack(BiomeKitPack::SharedNature);
                return { BiomeKitPack::SharedNature,
                    (h % 2 == 0) ? NatureKitSprite::kTreeBamboo : NatureKitSprite::kTreeCypress };
            case BiomeThemeOverride::SongshanAutumn:
                if (h < 5)
                {
                    addPack(BiomeKitPack::MountainSect);
                    return { BiomeKitPack::MountainSect,
                        (h % 2 == 0) ? SectKitSprite::kTreeGinkgo : SectKitSprite::kTreeGinkgoFlip };
                }
                addPack(BiomeKitPack::SharedNature);
                return { BiomeKitPack::SharedNature, NatureKitSprite::kTreeMaple };
            case BiomeThemeOverride::SnowPeak:
                addPack(BiomeKitPack::SnowMountain);
                switch (h % 6)
                {
                case 0: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeSpruce };
                case 1: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeSpruceFlip };
                case 2: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeSnowPine };
                case 3: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeSnowPineFlip };
                case 4: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeHemlock };
                default: return { BiomeKitPack::SnowMountain, SnowKitSprite::kTreeHemlockFlip };
                }
            case BiomeThemeOverride::PalaceFinale:
                if (h < 3)
                {
                    addPack(BiomeKitPack::SharedNature);
                    return { BiomeKitPack::SharedNature, NatureKitSprite::kTreeMaple };
                }
                if (h < 6)
                {
                    addPack(BiomeKitPack::MountainSect);
                    return { BiomeKitPack::MountainSect,
                        (h % 2 == 0) ? SectKitSprite::kTreeGinkgo : SectKitSprite::kTreeGinkgoFlip };
                }
                addPack(BiomeKitPack::SharedNature);
                return { BiomeKitPack::SharedNature, NatureKitSprite::kTreePine };
            case BiomeThemeOverride::SanctumGauntlet:
                addPack(BiomeKitPack::SharedNature);
                return { BiomeKitPack::SharedNature,
                    h < 4 ? NatureKitSprite::kTreeCypress : h < 6 ? NatureKitSprite::kTreePine : NatureKitSprite::kTreeMaple };
            case BiomeThemeOverride::None:
                return ref;
            }
            return ref;
        };

        for (int y = 0; y < kGrid; ++y)
        {
            for (int x = 0; x < kGrid; ++x)
            {
                const int cellIndex = idx(x, y);
                auto& cell = plan.cells[cellIndex];
                const auto gk = groundKind[cellIndex];
                const int periodic = (x & 3) + (y & 3) * 4;

                // Pure-visual floor reskinning: never alter water, bridges, carpets, cave rock, or cell.occupied.
                const bool isOutdoorNatural = (gk == GroundKind::Grass || gk == GroundKind::Dirt || gk == GroundKind::Loam || gk == GroundKind::Snow);
                const bool isStoneFloor = (gk == GroundKind::Courtyard || gk == GroundKind::Bluestone || gk == GroundKind::TempleStone || gk == GroundKind::GraniteRidge);
                const bool isRiversideBlend = riverside && cell.ground.pack == BiomeKitPack::Riverside;
                auto applyAutumnLeaves = [&]()
                {
                    if ((isOutdoorNatural || isStoneFloor) && !cell.occupied && !cell.groundSecondaryOverlay.valid())
                    {
                        // Leaves collect along the lee of trees and walls, not in a grid across the field.
                        if (((x > 0 && plan.at(x - 1, y).occupied) || (y > 0 && plan.at(x, y - 1).occupied))
                            && (x * 19 + y * 37) % 7 < 3)
                        {
                            addPack(BiomeKitPack::SharedNature);
                            cell.groundSecondaryOverlay = { BiomeKitPack::SharedNature, NatureKitSprite::kDecalFallenLeaves };
                        }
                    }
                };
                if (!mountainCave && !isRiversideBlend)
                {
                    // Keep the ridge's original silhouette, not white snow under a summer canopy.
                    if (gk == GroundKind::Snow && !observatory && theme != BiomeThemeOverride::SnowPeak
                        && theme != BiomeThemeOverride::SanctumGauntlet)
                    {
                        cell.ground = theme == BiomeThemeOverride::SongshanAutumn
                            ? BiomeKitSpriteRef{BiomeKitPack::MountainSect, SectKitSprite::kGroundLoamBase + periodic}
                            : meadowGround(x, y);
                        addPack(cell.ground.pack);
                    }
                    switch (theme)
                    {
                    case BiomeThemeOverride::PeachValley:
                    case BiomeThemeOverride::StarTerrace:
                        if (garden && gk == GroundKind::Loam)
                        {
                            cell.ground = meadowGround(x, y);
                            cell.groundOverlay = {};
                            addPack(cell.ground.pack);
                        }
                        else if (isStoneFloor || gk == GroundKind::Terrace)
                        {
                            const int base = garden ? ChessHubKitSprite::kPeachPaving : ChessHubKitSprite::kStarPaving;
                            cell.ground = {BiomeKitPack::ChessHubs, base + periodic};
                            // Phase the entire court to the centered inlay, not the map origin.
                            if (observatory && authoredId == 21)
                            {
                                cell.ground.spriteId = starPaving(x - 27, y - 26);
                            }
                            addPack(cell.ground.pack);
                        }
                        break;
                    case BiomeThemeOverride::SpringBamboo:
                        if (gk == GroundKind::Loam)
                        {
                            addPack(BiomeKitPack::SharedNature);
                            cell.ground = meadowGround(x, y);
                            if (isSoilTransitionOverlay(cell.groundOverlay)) cell.groundOverlay = {};
                        }
                        break;
                    case BiomeThemeOverride::SongshanAutumn:
                        applyAutumnLeaves();
                        if ((gk == GroundKind::Bluestone && authoredId != 21) || gk == GroundKind::Courtyard)
                        {
                            addPack(BiomeKitPack::MountainSect);
                            cell.ground = { BiomeKitPack::MountainSect, SectKitSprite::kGroundTempleStoneBase + periodic };
                        }
                        break;
                    case BiomeThemeOverride::SnowPeak:
                        if (isOutdoorNatural)
                        {
                            if (riversideFrozen)
                            {
                                const int base = gk == GroundKind::Dirt ? RiversideKitSprite::kSnowTrackBase
                                                                       : RiversideKitSprite::kSnowFieldBase;
                                cell.ground = {BiomeKitPack::Riverside, base + periodic};
                            }
                            else
                            {
                                addPack(BiomeKitPack::SnowMountain);
                                cell.ground = {BiomeKitPack::SnowMountain, SnowKitSprite::kGroundSnowBase + periodic};
                            }
                            if (isSoilTransitionOverlay(cell.groundOverlay)) cell.groundOverlay = {};
                            if (isSoilTransitionOverlay(cell.groundSecondaryOverlay)) cell.groundSecondaryOverlay = {};
                        }
                        break;
                    case BiomeThemeOverride::PalaceFinale:
                        // Don't replace a winding dirt path with jagged, untrimmed paving.
                        if (isStoneFloor && !(authoredId == 21 && gk == GroundKind::Bluestone))
                        {
                            addPack(BiomeKitPack::PalaceEstate);
                            cell.ground = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kGroundCourtyardBase + periodic };
                            if (isSoilTransitionOverlay(cell.groundOverlay)) cell.groundOverlay = {};
                        }
                        break;
                    case BiomeThemeOverride::SanctumGauntlet:
                        if (!riverside && (isOutdoorNatural || isStoneFloor))
                        {
                            addPack(BiomeKitPack::MountainCave);
                            cell.ground = { BiomeKitPack::MountainCave, CaveKitSprite::kGroundCaveFloorBase + periodic };
                            if (isSoilTransitionOverlay(cell.groundOverlay)) cell.groundOverlay = {};
                            if (isSoilTransitionOverlay(cell.groundSecondaryOverlay)) cell.groundSecondaryOverlay = {};
                        }
                        break;
                    case BiomeThemeOverride::JiangnanRiverside:
                    case BiomeThemeOverride::None:
                        break;
                    }
                }
                else if (riverside && theme == BiomeThemeOverride::SongshanAutumn)
                {
                    applyAutumnLeaves();
                }

                // Pure-visual tree & boulder reskinning (including Riverside banks!).
                cell.foregroundPrimary = remapProp(cell.foregroundPrimary, x, y);
                cell.foregroundSecondary = remapProp(cell.foregroundSecondary, x, y);
            }
        }
    }

    std::ranges::sort(plan.groundAnimations, {}, [](const auto& tile) { return tile.sprite.spriteId; });
    return plan;
}

std::optional<BiomeKitScenePlan> resolveSubMapBiomeKit(
    int submapId,
    std::span<const std::int16_t> earthLayer,
    std::span<const std::int16_t> buildingLayer,
    std::span<const std::int16_t> decorationLayer)
{
    if (!hasBiomeKitSubMap(submapId))
    {
        return std::nullopt;
    }
    assert(earthLayer.size() >= static_cast<std::size_t>(kCells));
    assert(buildingLayer.size() >= static_cast<std::size_t>(kCells));
    assert(decorationLayer.size() >= static_cast<std::size_t>(kCells));

    BiomeKitScenePlan plan;
    plan.requiredPacks = requiredBiomeKitPacksForSubMap(submapId);
    plan.cells.assign(kCells, BiomeKitCellLayers{});

    std::array<GroundKind, kCells> groundKind{};
    std::array<StructureKind, kCells> structKind{};
    std::array<bool, kCells> claimed{};

    auto earthTile = [&](int x, int y) -> int { return earthLayer[static_cast<std::size_t>(idx(x, y))] / 2; };
    auto bldgTile = [&](int x, int y) -> int { return buildingLayer[static_cast<std::size_t>(idx(x, y))] / 2; };
    auto decoTile = [&](int x, int y) -> int { return decorationLayer[static_cast<std::size_t>(idx(x, y))] / 2; };

    auto isBambooStructural = [](StructureKind k) {
        return k == StructureKind::BambooWall
            || k == StructureKind::BambooWindowEw
            || k == StructureKind::BambooWindowNs
            || k == StructureKind::BambooDoorEw
            || k == StructureKind::BambooDoorNs;
    };

    // 1. Classify ground surfaces & bamboo cottage structures.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int e = earthTile(x, y);
            if (e == 569 || e == 571)
            {
                const bool isCottageInterior = (submapId == 53)
                    && (x >= 16 && x <= 34 && y >= 15 && y <= 24);
                groundKind[cell] = isCottageInterior ? GroundKind::Bluestone : GroundKind::WoodPlank;
            }
            else if (isDirtTile(e))
            {
                groundKind[cell] = GroundKind::Dirt;
            }
            // Empty tiles outside the cottage path still need a visible ground layer.
            else
            {
                groundKind[cell] = GroundKind::Grass;
            }

            const int rawBldg = buildingLayer[static_cast<std::size_t>(cell)];
            const int b = rawBldg / 2;
            if (rawBldg > 0)
            {
                plan.cells[cell].occupied = true;
            }

            if (b == 763 || b == 764 || b == 765)
            {
                structKind[cell] = StructureKind::BambooDoorEw;
            }
            else if (b == 773 || b == 784 || b == 785)
            {
                structKind[cell] = StructureKind::BambooDoorNs;
            }
            else if (b == 754 || b == 755 || b == 756)
            {
                structKind[cell] = StructureKind::BambooWindowEw;
            }
            else if (b == 759 || b == 760 || b == 762)
            {
                structKind[cell] = StructureKind::BambooWindowNs;
            }
            else if (b >= 748 && b <= 791 && b != 772)
            {
                structKind[cell] = StructureKind::BambooWall;
            }
            else if (isWoodFenceTile(b))
            {
                structKind[cell] = StructureKind::WoodFence;
            }
        }
    }

    // 2. Lay the earthen trail over a continuous moss floor.
    auto isDirtGround = [&](int tx, int ty) { return groundKind[idx(tx, ty)] == GroundKind::Dirt; };
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int periodic = (x % 4) + (y % 4) * 4;
            switch (groundKind[cell])
            {
            case GroundKind::WoodPlank:
                plan.cells[cell].ground = { BiomeKitPack::MountainSect, SectKitSprite::kGroundWoodPlankBase + periodic };
                break;
            case GroundKind::Bluestone:
                plan.cells[cell].ground = { BiomeKitPack::MountainSect, SectKitSprite::kGroundBluestoneBase + periodic };
                break;
            case GroundKind::Grass:
            {
                plan.cells[cell].ground = bambooGround(x, y);
                plan.cells[cell].groundOverlay = soilBlobSprite(
                    BiomeKitPack::SharedNature,
                    NatureKitSprite::kDirtOnGrassBlobBase,
                    NatureKitSprite::kDirtOnGrassStraightAltBase,
                    x, y, 0, isDirtGround, true);
                break;
            }
            case GroundKind::Dirt:
            {
                plan.cells[cell].ground = { BiomeKitPack::SharedNature, NatureKitSprite::kGroundDirtBase + periodic };
                BiomeKitSpriteRef ov = soilBlobSprite(
                    BiomeKitPack::SharedNature,
                    NatureKitSprite::kGrassOnEarthBlobBase,
                    NatureKitSprite::kGrassOnEarthStraightAltBase,
                    x, y, 1, isDirtGround, true);
                if (ov.valid()) plan.cells[cell].ground = bambooGround(x, y);
                else if (!plan.cells[cell].occupied && structKind[cell] == StructureKind::None)
                {
                    ov = naturalGroundDecal(x, y, submapId, GroundKind::Dirt);
                }
                plan.cells[cell].groundOverlay = ov;
                break;
            }
            default:
                break;
            }
        }
    }

    // 3. Autotiled bamboo cottage walls, windows, doors, and porch wood fences.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            switch (structKind[cell])
            {
            case StructureKind::BambooWall:
            {
                const int bm = structureMask(structKind, x, y, isBambooStructural);
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kBambooWallBase + bm };
                break;
            }
            case StructureKind::BambooWindowEw:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kBambooWallWindowEw };
                break;
            case StructureKind::BambooWindowNs:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kBambooWallWindowNs };
                break;
            case StructureKind::BambooDoorEw:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kBambooDoorEw };
                break;
            case StructureKind::BambooDoorNs:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kBambooDoorNs };
                break;
            case StructureKind::WoodFence:
            {
                const int bm = structureMask(structKind, x, y, [&](StructureKind k) {
                    return k == StructureKind::WoodFence || isBambooStructural(k);
                });
                // A freestanding two-post rail is one painted panel. Keep both cells occupied
                // and face the carved post toward the opening between the two panels.
                if (bm == 8 && plan.at(x - 1, y).foregroundPrimary ==
                    BiomeKitSpriteRef{BiomeKitPack::MountainSect, SectKitSprite::kWoodFenceBase + 2})
                {
                    plan.at(x - 1, y).foregroundPrimary = {};
                    const bool opensRight = x + 1 < kGrid && !plan.at(x + 1, y).occupied;
                    plan.cells[cell].foregroundPrimary = {BiomeKitPack::SharedNature,
                        opensRight ? NatureKitSprite::kBambooGateLeft : NatureKitSprite::kBambooGateRight};
                    break;
                }
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kWoodFenceBase + bm };
                break;
            }
            default:
                break;
            }
        }
    }

    // 4. Multi-tile cottage furniture & stone Go table.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int b = bldgTile(x, y);
            switch (b)
            {
            case 772:
                // Empty interior doorway opening tile in classic smap.
                claimed[cell] = true;
                break;
            case 1242:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kCottageBed };
                markFootprintOccupied(plan, claimed, x - 1, y - 1, 2, 2);
                break;
            case 1239:
            case 1240:
            case 1241:
                markFootprintOccupied(plan, claimed, x, y, 1, 1);
                break;
            case 1359:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kCottageStoveBack };
                markFootprintOccupied(plan, claimed, x, y, 1, 1);
                break;
            case 1360:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kCottageStoveFront };
                markFootprintOccupied(plan, claimed, x, y, 1, 1);
                break;
            case 1773:
                plan.cells[cell].foregroundPrimary = { BiomeKitPack::MountainSect, SectKitSprite::kStoneGoTable };
                markFootprintOccupied(plan, claimed, x, y, 1, 1);
                break;
            case 1774:
                // The second legacy table tile is now the seated host's space; draw only the event there.
                markFootprintOccupied(plan, claimed, x, y, 1, 1);
                break;
            default:
                break;
            }
        }
    }

    // 5. 1x1 cottage props, bamboo forest, understory foliage, garden rocks, and decorations.
    for (int y = 0; y < kGrid; ++y)
    {
        for (int x = 0; x < kGrid; ++x)
        {
            const int cell = idx(x, y);
            const int d = decoTile(x, y);
            if (d == 2441)
            {
                plan.cells[cell].decoration = { BiomeKitPack::MountainSect, SectKitSprite::kCeladonBambooVase };
            }

            if (claimed[cell] || structKind[cell] != StructureKind::None)
            {
                continue;
            }
            const int b = bldgTile(x, y);
            if (b <= 0)
            {
                continue;
            }

            BiomeKitSpriteRef ref;
            if (b == 1813 || b == 1814 || b == 1815)
            {
                // Distribute the 7 lush high-contrast bamboo grove clumps organically across SubMap 53.
                static constexpr std::array<int, 7> kSubMapBamboo{
                    NatureKitSprite::kTreeBamboo,
                    NatureKitSprite::kTreeBambooCross,
                    NatureKitSprite::kTreeBambooArch,
                    NatureKitSprite::kTreeBambooBush,
                    NatureKitSprite::kTreeBambooCrossFlip,
                    NatureKitSprite::kTreeBambooArchFlip,
                    NatureKitSprite::kTreeBambooBushFlip,
                };
                const std::size_t pick = static_cast<std::size_t>((x * 11 + y * 23 + (b - 1813) * 3) % kSubMapBamboo.size());
                ref = { BiomeKitPack::SharedNature, kSubMapBamboo[pick] };
            }
            else if (isBushTile(b))
            {
                const unsigned seed = plantingSeed(x, y);
                // Leave small windows of moss inside the grove, keeping the trail lined.
                if (y != kGrid - 1 && seed % 5 < 2 && bushNeighbors(x, y, bldgTile) == 4) continue;
                ref = bambooUnderstory(seed);
            }
            else
            {
                switch (b)
                {
                case 1200:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kBookshelfSe };
                    break;
                case 1226:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kWardrobeSe };
                    break;
                case 1233:
                case 1246:
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kCottageCabinetClosed };
                    break;
                case 1234:
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kCottageCabinetOpen };
                    break;
                case 1247:
                    ref = { BiomeKitPack::MountainSect, SectKitSprite::kCottageWaterVat };
                    break;
                case 1337:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kArmchairSw };
                    break;
                case 1338:
                    ref = { BiomeKitPack::PalaceEstate, PalaceKitSprite::kStool };
                    break;
                case 1487:
                case 1488:
                    ref = { BiomeKitPack::SharedNature, NatureKitSprite::kBoulderGrey };
                    break;
                case 1491:
                case 1494:
                    ref = { BiomeKitPack::SharedNature, NatureKitSprite::kBoulderBasin };
                    break;
                case 1742:
                case 1743:
                case 1744:
                    if (submapId == 53 && x == 16 && y == 27)
                    {
                        // Su Xinghe's sprite on (16,28) already sits on his own carved stone stool right in front of (16,27);
                        // keep occupancy intact while suppressing the duplicate stool peeking behind his back.
                        plan.cells[cell].occupied = true;
                    }
                    else
                    {
                        ref = { BiomeKitPack::MountainSect, SectKitSprite::kStoneStool };
                    }
                    break;
                default:
                    break;
                }
            }
            if (ref.valid())
            {
                plan.cells[cell].foregroundPrimary = ref;
                plan.cells[cell].occupied = true;
            }
        }
    }

    return plan;
}

}    // namespace KysChess
