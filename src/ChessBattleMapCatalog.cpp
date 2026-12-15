#include "ChessBattleMapCatalog.h"
#include "BattleSetupFactory.h"
#include "BiomeKit.h"
#include "ChessSessionTypes.h"
#include "Utf8Path.h"
#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <string_view>

namespace KysChess
{

namespace
{

constexpr int gridSize = BattlefieldData::CoordinateCount;

void appendLayer(ChessBattlefieldDefinition& field, const YAML::Node& entry, const char* name)
{
    // Plain rows keep all 4096 tile IDs editable without creating a YAML node per cell.
    const auto layer = entry[name];
    if (!layer.IsScalar()) throw YAML::Exception(entry.Mark(), std::format("地形 {} 缺少「{}」圖層", field.id, name));
    std::string_view block = layer.Scalar();
    const auto skipSpaces = [](std::string_view& row) {
        while (!row.empty() && (row.front() == ' ' || row.front() == '\t')) row.remove_prefix(1);
    };
    for (int y = 0; y < gridSize; ++y)
    {
        const auto end = block.find('\n');
        auto row = block.substr(0, end);
        block.remove_prefix(end == std::string_view::npos ? block.size() : end + 1);
        skipSpaces(row);
        for (int x = 0; x < gridSize; ++x)
        {
            int tile{};
            const auto [next, error] = std::from_chars(row.data(), row.data() + row.size(), tile);
            if (error != std::errc{} || tile < 0 || tile > std::numeric_limits<std::int16_t>::max() / 2
                || (next != row.data() + row.size() && *next != ' ' && *next != '\t'))
                throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」座標 [{}, {}] 的圖塊無效或缺漏", field.id, name, x, y));
            field.layers.push_back(static_cast<std::int16_t>(tile * 2));
            row.remove_prefix(next - row.data());
            skipSpaces(row);
        }
        if (!row.empty())
            throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」第 {} 列過長", field.id, name, y + 1));
    }
    if (!block.empty())
        throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」超過 {} 列", field.id, name, gridSize));
}

std::vector<ChessBattleMapPosition> positions(const YAML::Node& entry, const char* key, bool optional = false)
{
    const auto nodes = entry[key];
    if (!nodes && optional) return {};
    if (!nodes.IsSequence() || (!optional && nodes.size() == 0))
        throw YAML::Exception(entry.Mark(), std::format("「{}」必須為座標清單", key));
    std::vector<ChessBattleMapPosition> result;
    result.reserve(nodes.size());
    for (const auto& pair : nodes)
    {
        if (!pair.IsSequence() || pair.size() != 2)
            throw YAML::Exception(pair.Mark(), std::format("「{}」必須使用 [x, y] 座標", key));
        const int x = pair[0].as<int>();
        const int y = pair[1].as<int>();
        if (x < 0 || x >= gridSize || y < 0 || y >= gridSize)
            throw YAML::Exception(pair.Mark(), std::format("「{}」座標 [{}, {}] 超出地圖", key, x, y));
        result.push_back({x, y});
    }
    return result;
}

// Use the movement planner's four-way connectivity, including biome scenery and water.
// Several battles can share one field, so label its walkable regions only once.
using Regions = std::array<int, gridSize * gridSize>;

Regions walkableRegions(const ChessBattlefieldDefinition& field)
{
    const BattlefieldData terrain(&field);
    Regions regions{};
    std::vector<ChessBattleMapPosition> pending;
    int region = 0;
    for (int y = 0; y < gridSize; ++y)
    {
        for (int x = 0; x < gridSize; ++x)
        {
            if (regions[y * gridSize + x] || !terrain.canWalk(x, y)) continue;
            regions[y * gridSize + x] = ++region;
            pending.push_back({x, y});
            while (!pending.empty())
            {
                const auto [px, py] = pending.back();
                pending.pop_back();
                constexpr ChessBattleMapPosition directions[] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                for (const auto [dx, dy] : directions)
                {
                    const int nx = px + dx, ny = py + dy;
                    if (!terrain.canWalk(nx, ny)) continue;
                    auto& neighbor = regions[ny * gridSize + nx];
                    if (neighbor) continue;
                    neighbor = region;
                    pending.push_back({nx, ny});
                }
            }
        }
    }
    return regions;
}

std::size_t requiredEnemySlots(const BalanceConfig& balance)
{
    std::size_t slots = kChessFormationSlotCount;
    for (const auto& enemies : balance.enemyTable) slots = std::max(slots, enemies.size());
    for (const auto& challenge : balance.challenges) slots = std::max(slots, challenge.enemies.size());
    return slots;
}

void validateFormation(const ChessBattleMapDefinition& map, const Regions& regions,
    std::size_t enemySlots, const YAML::Mark& mark)
{
    if (map.teammatePositions.size() < kChessFormationSlotCount || map.enemyPositions.size() < enemySlots)
        throw YAML::Exception(mark, std::format("戰場 {} 站位不足，我方至少需要 {} 格，敵方至少需要 {} 格",
            map.id, kChessFormationSlotCount, enemySlots));
    const auto first = map.teammatePositions.front();
    const int start = regions[first.y * gridSize + first.x];
    std::set<ChessBattleMapPosition> used;
    for (const auto* group : {&map.teammatePositions, &map.enemyPositions, &map.allyClonePositions, &map.enemyClonePositions})
    {
        for (const auto& p : *group)
        {
            if (!used.insert(p).second)
                throw YAML::Exception(mark, std::format("戰場 {} 站位 [{}, {}] 重複", map.id, p.x, p.y));
            if (!start || regions[p.y * gridSize + p.x] != start)
                throw YAML::Exception(mark, std::format("戰場 {} 站位 [{}, {}] 無法通行或與隊伍隔絕", map.id, p.x, p.y));
        }
    }
}

YAML::Node loadList(const std::filesystem::path& path, const char* key)
{
    const auto root = YAML::LoadFile(pathToUtf8(path));
    const auto list = root[key];
    if (!list.IsSequence() || list.size() == 0)
        throw YAML::Exception(root.Mark(), std::format("缺少「{}」資料", key));
    return list;
}
}

bool ChessBattleMapCatalog::load(const std::filesystem::path& configRoot, ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    auto path = configRoot / "chess_battlefields.yaml";
    try
    {
        for (const auto& entry : loadList(path, "地形列表"))
        {
            ChessBattlefieldDefinition field;
            field.id = entry["地形ID"].as<int>();
            field.layers.reserve(2 * gridSize * gridSize);
            appendLayer(field, entry, "地面");
            appendLayer(field, entry, "建築");
            if (field.id < 0 || field.id == ChessRiversideMap::BattlefieldId
                || !data.battlefields.emplace(field.id, std::move(field)).second)
                throw YAML::Exception(entry.Mark(), std::format("地形 ID {} 無效或重複", field.id));
        }

        std::map<int, Regions> regions;
        const auto enemySlots = requiredEnemySlots(data.balance);
        path = configRoot / "chess_battle_maps.yaml";
        for (const auto& entry : loadList(path, "戰場列表"))
        {
            ChessBattleMapDefinition map;
            map.id = entry["戰場ID"].as<int>();
            map.name = entry["名稱"].as<std::string>();
            map.battlefieldId = entry["地形ID"].as<int>();
            map.musicId = entry["音樂ID"].as<int>();
            if (entry["輪替"]) map.inRotation = entry["輪替"].as<bool>();
            map.teammatePositions = positions(entry, "我方站位");
            map.enemyPositions = positions(entry, "敵方站位");
            map.allyClonePositions = positions(entry, "我方分身", true);
            map.enemyClonePositions = positions(entry, "敵方分身", true);
            const auto field = data.battlefields.find(map.battlefieldId);
            if (field == data.battlefields.end())
                throw YAML::Exception(entry.Mark(), std::format("戰場 {} 缺少地形 {}", map.id, map.battlefieldId));
            if (hasBiomeKitBattlefield(field->second))
            {
                auto [area, inserted] = regions.try_emplace(map.battlefieldId);
                if (inserted) area->second = walkableRegions(field->second);
                validateFormation(map, area->second, enemySlots, entry.Mark());
            }
            else if (map.inRotation)
                throw YAML::Exception(entry.Mark(), std::format("輪替戰場 {} 缺少場景模組", map.id));
            if (map.id < 0 || map.id == ChessRiversideMap::BattleId
                || !data.battleMaps.emplace(map.id, std::move(map)).second)
                throw YAML::Exception(entry.Mark(), std::format("戰場 ID {} 無效或重複", map.id));
        }
        ChessRiversideMap::addTo(data);
        validateFormation(data.battleMaps.at(ChessRiversideMap::BattleId),
            walkableRegions(data.battlefields.at(ChessRiversideMap::BattlefieldId)), enemySlots, YAML::Mark::null_mark());
        return true;
    }
    catch (const YAML::Exception& error)
    {
        emitChessDiagnostic(diagnostics, ChessDiagnosticSeverity::Error, "戰場資料",
            std::format("無法讀取 {}，{}", pathToUtf8(path), error.what()));
        return false;
    }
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

    ChessBattleMapDefinition map{
        .id = BattleId, .battlefieldId = BattlefieldId, .musicId = 7, .name = "蘆灣雙渡", .inRotation = true,
        // Alternate the long bridge and wide shoal approaches before filling the road-fork reserve.
        .teammatePositions = {{37, 22}, {35, 35}, {37, 23}, {35, 38}, {39, 22}, {37, 34},
            {39, 24}, {37, 37}, {41, 26}, {41, 30}, {39, 39}},
        .enemyPositions = {{24, 22}, {25, 35}, {24, 23}, {25, 38}, {22, 22}, {23, 34}, {22, 24}, {23, 37},
            {20, 26}, {20, 29}, {21, 39}, {20, 21}, {20, 24}, {21, 35}, {20, 38}},
        .allyClonePositions = {{40, 23}, {42, 29}, {40, 36}},
        .enemyClonePositions = {{18, 23}, {19, 31}, {19, 37}},
    };
    assert(!data.battleMaps.contains(BattleId) && !data.battlefields.contains(BattlefieldId));
    data.battleMaps.emplace(map.id, std::move(map));
    data.battlefields.emplace(field.id, std::move(field));
}

std::vector<int> ChessBattleMapCatalog::fittingMapIds(
    const ChessGameContent& content,
    int allyCount,
    int enemyCount)
{
    std::vector<int> result;
    for (const auto& [id, map] : content.battleMaps())
    {
        if (map.inRotation && BattleSetupFactory::mapCanFit(content, id, allyCount, enemyCount))
            result.push_back(id);
    }
    return result;
}


}  // namespace KysChess
