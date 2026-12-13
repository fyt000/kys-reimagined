#include "ChessBattleMapCatalog.h"
#include "BattleSetupFactory.h"
#include "ChessPvp.h"

#include <algorithm>
#include <array>
#include <cassert>

namespace KysChess
{

namespace
{

const std::array<Point, 15> kRiversideEnemyPositions{{
    {24, 22}, {25, 35}, {24, 23}, {25, 38},
    {22, 22}, {23, 34}, {22, 24}, {23, 37},
    {20, 26}, {20, 29}, {21, 39}, {20, 21}, {20, 24}, {21, 35}, {20, 38},
}};

}

void ChessRiversideMap::addTo(ChessGameContentData& data)
{
    constexpr int grid = BattlefieldData::CoordinateCount;
    constexpr int cells = grid * grid;
    constexpr int grass = 35;
    constexpr int packedEarth = 2;
    constexpr int timberRail = 1430;
    // The packer uses the same material grid: grass, dirt, water, ford, boards, and rail on boards.
    constexpr std::string_view groundLayout =
#include "ChessRiversideTerrain.inc"
        ;
    static_assert(groundLayout.size() == grid * (grid + 1));
    ChessBattlefieldDefinition field{ .id = BattlefieldId, .layers = std::vector<std::int16_t>(2 * cells) };

    for (int y = 0; y < grid; ++y)
    {
        for (int x = 0; x < grid; ++x)
        {
            const int cell = x + y * grid;
            switch (groundLayout[x + y * (grid + 1)])
            {
            case 'R':
                field.layers[cells + cell] = timberRail * 2;
                [[fallthrough]];
            case 'B': field.layers[cell] = BridgeTile * 2; break;
            case 'F': field.layers[cell] = FordTile * 2; break;
            case 'W': field.layers[cell] = WaterTile * 2; break;
            case 'D': field.layers[cell] = packedEarth * 2; break;
            case 'G': field.layers[cell] = grass * 2; break;
            default: assert(false && "Invalid riverside terrain character"); break;
            }
        }
    }

    // Keep the crossings, diverging roads, and spawn approaches free of scenery.
    struct Prop { Point cell; int tile; };
    constexpr int tree = 1400;
    constexpr int ginkgo = 1404;
    constexpr int reeds = 1143;
    constexpr int cattails = ShorePropTileBase;
    constexpr int riverStones = ShorePropTileBase + 1;
    constexpr int mooringStake = ShorePropTileBase + 2;
    constexpr int seedGrass = ShorePropTileBase + 3;
    static const std::array props{
        // Upstream bank accents
        Prop{{25, 19}, reeds}, Prop{{37, 19}, mooringStake}, Prop{{25, 20}, seedGrass},
        // Mid-bend reedbeds and smooth water-worn stones framing the tapering river between bridge and shoal
        Prop{{25, 26}, reeds}, Prop{{26, 29}, riverStones}, Prop{{27, 32}, cattails}, Prop{{25, 31}, seedGrass},
        Prop{{36, 26}, cattails}, Prop{{35, 29}, reeds}, Prop{{34, 32}, seedGrass}, Prop{{36, 31}, riverStones},
        // Downstream shoal shore accents
        Prop{{26, 41}, cattails}, Prop{{25, 43}, reeds},
        Prop{{34, 41}, seedGrass}, Prop{{34, 43}, reeds},
        // Perimeter tree framing kept clear of all spawn silhouettes
        Prop{{22, 16}, ginkgo}, Prop{{18, 17}, tree}, Prop{{24, 12}, tree}, Prop{{19, 13}, ginkgo},
        Prop{{40, 17}, ginkgo}, Prop{{43, 19}, tree}, Prop{{38, 14}, tree}, Prop{{46, 20}, ginkgo},
        Prop{{14, 34}, ginkgo}, Prop{{16, 43}, tree},
        Prop{{22, 46}, ginkgo}, Prop{{24, 49}, tree},
        Prop{{38, 46}, tree}, Prop{{42, 48}, ginkgo},
        Prop{{49, 31}, ginkgo}, Prop{{51, 35}, tree}, Prop{{48, 45}, tree},
    };
    for (const auto& prop : props)
    {
        const int cell = prop.cell.x + prop.cell.y * grid;
        assert(field.layers[cell] != WaterTile * 2 && field.layers[cells + cell] == 0);
        field.layers[cells + cell] = static_cast<std::int16_t>(prop.tile * 2);
    }

    const auto& formation = *ChessBattleMapCatalog::find(BattleId);
    ChessBattleMapDefinition map{ .id = BattleId, .battlefieldId = BattlefieldId, .musicId = 7,
        .name = std::string(formation.name) };
    for (const auto& point : formation.teammatePositions)
    {
        map.teammateX.push_back(point.x);
        map.teammateY.push_back(point.y);
    }
    for (const auto& point : kRiversideEnemyPositions)
    {
        map.enemyX.push_back(point.x);
        map.enemyY.push_back(point.y);
    }
    assert(!data.battleMaps.contains(BattleId) && !data.battlefields.contains(BattlefieldId));
    data.battleMaps.emplace(map.id, std::move(map));
    data.battlefields.emplace(field.id, std::move(field));
}

const std::vector<ChessBattleMapCatalogEntry>& ChessBattleMapCatalog::entries()
{
    static const std::vector<ChessBattleMapCatalogEntry> maps{
        {
            6,
            10,
            {{30, 39}, {32, 37}, {32, 34}, {28, 32}, {22, 21}, {22, 18},
             {32, 36}, {32, 35}, {22, 20}, {22, 19}, {32, 38}},
            {{31, 39}, {31, 38}, {31, 37}},
            "迷洞巷戰",
            {{23, 35}, {24, 35}, {24, 37}},
        },
        // Disabled from rotation: enemies surround the player on all sides, making the opening too punishing.
        // {
        //     13,
        //     20,
        //     {{25, 27}, {24, 27}, {25, 28}, {24, 28}, {25, 25}, {24, 25},
        //      {25, 26}, {24, 26}, {25, 29}, {24, 29}},
        //     {{26, 25}, {26, 26}, {26, 27}},
        //     "Ambush from All Sides",
        // },
        {
            17,
            13,
            {{29, 20}, {31, 23}, {33, 26}, {32, 20}, {34, 23}, {35, 20},
             {34, 20}, {33, 23}, {33, 20}, {32, 23}, {31, 20}},
            {{35, 21}, {34, 21}, {35, 22}},
            "雙線迎擊",
            {{19, 33}, {20, 33}, {20, 35}},
        },
        {
            21,
            10,
            {{33, 27}, {34, 25}, {34, 30}, {35, 27}, {35, 29}, {35, 24},
             {35, 25}, {34, 27}, {35, 30}, {35, 28}, {34, 26}},
            {{36, 26}, {36, 27}, {34, 28}},
            "庭院圍戰",
            {{28, 26}, {28, 28}, {28, 30}},
        },
        {
            24,
            11,
            {{35, 32}, {35, 28}, {35, 26}, {35, 34}, {35, 36}, {35, 24},
             {35, 35}, {35, 33}, {35, 27}, {35, 25}, {35, 30}},
            {{36, 32}, {36, 31}, {36, 28}},
            "長廊固守",
            {{23, 26}, {23, 30}, {23, 34}},
        },
        {
            26,
            11,
            {{30, 29}, {33, 28}, {32, 33}, {34, 31}, {36, 28}, {36, 35},
             {35, 28}, {34, 28}, {37, 35}, {37, 28}, {33, 32}},
            {{35, 29}, {35, 30}, {35, 31}},
            "側殿突圍",
            {{24, 23}, {25, 24}, {26, 23}},
        },
        {
            54,
            15,
            {{24, 27}, {24, 29}, {24, 25}, {24, 31}, {24, 23}, {24, 33},
             {24, 32}, {24, 30}, {24, 28}, {24, 26}, {24, 24}},
            {{25, 27}, {25, 29}, {25, 31}},
            "長廊夾擊",
            {{14, 26}, {14, 27}, {14, 28}},
        },
        {
            56,
            20,
            {{17, 29}, {18, 29}, {19, 29}, {20, 29}, {21, 29}, {22, 29},
             {23, 29}, {16, 29}, {22, 30}, {22, 28}, {23, 30}},
            {{19, 30}, {20, 30}, {21, 30}},
            "山門死戰",
            {{11, 28}, {12, 28}, {13, 28}},
        },
        {
            60,
            10,
            {{32, 20}, {36, 17}, {35, 20}, {36, 24}, {38, 20}, {41, 20},
             {40, 20}, {39, 20}, {37, 20}, {36, 20}, {36, 22}},
            {{33, 20}, {34, 20}, {36, 21}},
            "散陣遭遇",
            {{17, 22}, {17, 23}, {17, 25}},
        },
        {
            80,
            14,
            {{32, 34}, {32, 31}, {32, 28}, {32, 25}, {32, 22}, {32, 19},
             {32, 33}, {32, 32}, {32, 30}, {32, 29}, {32, 27}},
            {{31, 32}, {31, 31}, {31, 30}},
            "狹道拒守",
            {{20, 32}, {21, 35}, {22, 32}},
        },
        {
            ChessRiversideMap::BattleId,
            static_cast<int>(kRiversideEnemyPositions.size()),
            // Alternate the long bridge and wide shoal approaches before filling the road-fork reserve.
            {{37, 22}, {35, 35}, {37, 23}, {35, 38}, {39, 22}, {37, 34},
             {39, 24}, {37, 37}, {41, 26}, {41, 30}, {39, 39}},
            {{40, 23}, {42, 29}, {40, 36}},
            "蘆灣雙渡",
            {{18, 23}, {19, 31}, {19, 37}},
        },
    };
    return maps;
}

const ChessBattleMapCatalogEntry* ChessBattleMapCatalog::find(int battleId)
{
    const auto& maps = entries();
    const auto found = std::ranges::find(maps, battleId, &ChessBattleMapCatalogEntry::battleId);
    return found == maps.end() ? nullptr : &*found;
}

std::vector<int> ChessBattleMapCatalog::fittingMapIds(
    const ChessGameContent& content,
    int allyCount,
    int enemyCount)
{
    std::vector<int> result;
    for (const auto& map : entries())
    {
        if (BattleSetupFactory::mapCanFit(content, map.battleId, allyCount, enemyCount))
            result.push_back(map.battleId);
    }
    return result;
}

std::string_view ChessBattleMapCatalog::displayName(int battleId)
{
    if (battleId == ChessPvpMapLayout::BattleId)
    {
        return ChessPvpMapLayout::DisplayName;
    }
    const auto* map = find(battleId);
    return map ? map->name : std::string_view{};
}

}  // namespace KysChess
