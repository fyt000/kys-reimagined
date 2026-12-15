#include "ChessBattleMapCatalog.h"
#include "BattlefieldData.h"
#include "BiomeKit.h"
#include "ChessMapGrid.h"
#include "ChessSessionTypes.h"
#include "Utf8Path.h"
#include "yaml-cpp/yaml.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <string_view>

namespace KysChess
{

namespace
{

constexpr int gridSize = BattlefieldData::CoordinateCount;
constexpr std::string_view kBinaryFilename = "chess_maps.bin";
constexpr std::array<std::uint8_t, 4> kBinaryMagic{'K', 'M', 'A', 'P'};
constexpr std::uint32_t kBinaryVersion = 1;
constexpr std::size_t kBinaryHeaderSize = 16;
constexpr std::size_t kMaxUncompressedBytes = 64u * 1024u * 1024u;

class BinaryReader
{
public:
    explicit BinaryReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::uint8_t readU8()
    {
        require(1);
        return bytes_[offset_++];
    }

    std::uint16_t readU16()
    {
        require(2);
        const auto v = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(bytes_[offset_])
            | (static_cast<std::uint16_t>(bytes_[offset_ + 1]) << 8));
        offset_ += 2;
        return v;
    }

    std::int16_t readI16()
    {
        return static_cast<std::int16_t>(readU16());
    }

    std::uint32_t readU32()
    {
        require(4);
        const auto v = static_cast<std::uint32_t>(bytes_[offset_])
            | (static_cast<std::uint32_t>(bytes_[offset_ + 1]) << 8)
            | (static_cast<std::uint32_t>(bytes_[offset_ + 2]) << 16)
            | (static_cast<std::uint32_t>(bytes_[offset_ + 3]) << 24);
        offset_ += 4;
        return v;
    }

    std::int32_t readI32()
    {
        return static_cast<std::int32_t>(readU32());
    }

    std::string readString(std::size_t length)
    {
        require(length);
        std::string result(reinterpret_cast<const char*>(bytes_.data() + offset_), length);
        offset_ += length;
        return result;
    }

    bool atEnd() const
    {
        return offset_ == bytes_.size();
    }

private:
    void require(std::size_t count) const
    {
        if (count > bytes_.size() - offset_)
            throw std::runtime_error("二進位戰場資料不完整");
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{};
};

std::vector<std::uint8_t> readBinaryFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) throw std::runtime_error("無法開啟檔案");
    const auto endPos = stream.tellg();
    if (endPos < 0) throw std::runtime_error("無法讀取檔案大小");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(endPos));
    stream.seekg(0, std::ios::beg);
    if (!bytes.empty() && !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("讀取檔案內容失敗");
    return bytes;
}

std::vector<std::uint8_t> decompressBinaryPayload(std::span<const std::uint8_t> fileBytes)
{
    if (fileBytes.size() < kBinaryHeaderSize)
        throw std::runtime_error("二進位戰場檔頭不完整");
    if (!std::equal(kBinaryMagic.begin(), kBinaryMagic.end(), fileBytes.begin()))
        throw std::runtime_error("二進位戰場檔案格式標記無效");

    BinaryReader header(fileBytes.subspan(4, kBinaryHeaderSize - 4));
    const auto version = header.readU32();
    if (version != kBinaryVersion)
        throw std::runtime_error(std::format("不支援的二進位戰場版本 {}", version));
    const auto uncompressedSize = header.readU32();
    const auto compressedSize = header.readU32();
    if (compressedSize != fileBytes.size() - kBinaryHeaderSize)
        throw std::runtime_error("二進位戰場壓縮長度不符");
    if (uncompressedSize == 0 || uncompressedSize > kMaxUncompressedBytes)
        throw std::runtime_error("二進位戰場解壓縮長度無效");

    std::vector<std::uint8_t> payload(uncompressedSize);
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(fileBytes.data() + kBinaryHeaderSize);
    stream.avail_in = static_cast<uInt>(compressedSize);
    stream.next_out = payload.data();
    stream.avail_out = static_cast<uInt>(uncompressedSize);
    if (inflateInit(&stream) != Z_OK)
        throw std::runtime_error("無法初始化戰場資料解壓縮器");
    struct InflateGuard
    {
        z_stream* target;
        ~InflateGuard() { inflateEnd(target); }
    } guard{&stream};

    const int status = inflate(&stream, Z_FINISH);
    if (status != Z_STREAM_END || stream.avail_in != 0 || stream.avail_out != 0
        || stream.total_out != uncompressedSize)
        throw std::runtime_error("二進位戰場資料解壓縮失敗或已損毀");
    return payload;
}

std::vector<ChessBattleMapPosition> readBinaryPositions(
    BinaryReader& reader, int battleId, const char* key, bool optional = false)
{
    const auto count = reader.readU16();
    if (!optional && count == 0)
        throw std::runtime_error(std::format("戰場 {} 缺少「{}」座標", battleId, key));
    std::vector<ChessBattleMapPosition> result;
    result.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i)
    {
        const int x = reader.readU8();
        const int y = reader.readU8();
        if (x >= gridSize || y >= gridSize)
            throw std::runtime_error(std::format("戰場 {}「{}」座標 [{}, {}] 超出地圖", battleId, key, x, y));
        result.push_back({x, y});
    }
    return result;
}

void loadBinaryCatalog(const std::filesystem::path& path, ChessGameContentData& data)
{
    const auto fileBytes = readBinaryFile(path);
    const auto payload = decompressBinaryPayload(fileBytes);
    BinaryReader reader(payload);

    const auto storedGridSize = reader.readU16();
    if (storedGridSize != gridSize)
        throw std::runtime_error(std::format("二進位戰場格線尺寸 {} 與預期 {} 不符", storedGridSize, gridSize));
    const auto fieldCount = reader.readU32();
    const auto battleCount = reader.readU32();
    if (fieldCount == 0 || battleCount == 0)
        throw std::runtime_error("二進位戰場目錄不得為空");

    constexpr std::size_t cellsPerField = 2u * gridSize * gridSize;
    for (std::uint32_t i = 0; i < fieldCount; ++i)
    {
        ChessBattlefieldDefinition field;
        field.id = reader.readI32();
        field.layers.resize(cellsPerField);
        for (std::size_t cell = 0; cell < cellsPerField; ++cell)
        {
            const std::int16_t value = reader.readI16();
            if (value < 0 || (value & 1) != 0)
                throw std::runtime_error(std::format("地形 {} 的圖塊值 {} 無效", field.id, value));
            field.layers[cell] = value;
        }
        if (field.id < 0 || field.id == ChessRiversideMap::BattlefieldId
            || !data.battlefields.emplace(field.id, std::move(field)).second)
            throw std::runtime_error(std::format("地形 ID {} 無效或重複", field.id));
    }

    for (std::uint32_t i = 0; i < battleCount; ++i)
    {
        ChessBattleMapDefinition map;
        map.id = reader.readI32();
        map.battlefieldId = reader.readI32();
        map.musicId = reader.readI32();
        const auto flags = reader.readU8();
        if ((flags & ~1u) != 0)
            throw std::runtime_error(std::format("戰場 {} 的旗標 0x{:x} 無效", map.id, flags));
        map.inRotation = (flags & 1u) != 0;
        const auto nameLen = reader.readU16();
        map.name = reader.readString(nameLen);
        map.teammatePositions = readBinaryPositions(reader, map.id, "我方站位");
        map.enemyPositions = readBinaryPositions(reader, map.id, "敵方站位");
        map.allyClonePositions = readBinaryPositions(reader, map.id, "我方分身", true);
        map.enemyClonePositions = readBinaryPositions(reader, map.id, "敵方分身", true);
        if (map.id < 0 || map.id == ChessRiversideMap::BattleId
            || !data.battleMaps.emplace(map.id, std::move(map)).second)
            throw std::runtime_error(std::format("戰場 ID {} 無效或重複", map.id));
    }

    if (!reader.atEnd())
        throw std::runtime_error("二進位戰場資料結尾有多餘位元組");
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

void validateFormation(const ChessBattleMapDefinition& map, const Regions& regions, std::size_t enemySlots)
{
    if (map.teammatePositions.size() < kChessFormationSlotCount || map.enemyPositions.size() < enemySlots)
        throw std::runtime_error(std::format("戰場 {} 站位不足，我方至少需要 {} 格，敵方至少需要 {} 格",
            map.id, kChessFormationSlotCount, enemySlots));
    const auto first = map.teammatePositions.front();
    const int start = regions[first.y * gridSize + first.x];
    std::set<ChessBattleMapPosition> used;
    for (const auto* group : {&map.teammatePositions, &map.enemyPositions, &map.allyClonePositions, &map.enemyClonePositions})
    {
        for (const auto& p : *group)
        {
            if (!used.insert(p).second)
                throw std::runtime_error(std::format("戰場 {} 站位 [{}, {}] 重複", map.id, p.x, p.y));
            if (!start || regions[p.y * gridSize + p.x] != start)
                throw std::runtime_error(std::format("戰場 {} 站位 [{}, {}] 無法通行或與隊伍隔絕", map.id, p.x, p.y));
        }
    }
}

void validateLoadedCatalog(ChessGameContentData& data)
{
    std::map<int, Regions> regions;
    const auto enemySlots = requiredEnemySlots(data.balance);
    for (const auto& [id, map] : data.battleMaps)
    {
        const auto field = data.battlefields.find(map.battlefieldId);
        if (field == data.battlefields.end())
            throw std::runtime_error(std::format("戰場 {} 缺少地形 {}", map.id, map.battlefieldId));
        if (hasBiomeKitBattlefield(field->second))
        {
            auto [area, inserted] = regions.try_emplace(map.battlefieldId);
            if (inserted) area->second = walkableRegions(field->second);
            validateFormation(map, area->second, enemySlots);
        }
        else if (map.inRotation)
            throw std::runtime_error(std::format("輪替戰場 {} 缺少場景模組", map.id));
    }
    ChessRiversideMap::addTo(data);
    validateFormation(data.battleMaps.at(ChessRiversideMap::BattleId),
        walkableRegions(data.battlefields.at(ChessRiversideMap::BattlefieldId)), enemySlots);
}

YAML::Node loadList(const std::filesystem::path& path, const char* key)
{
    const auto root = YAML::LoadFile(pathToUtf8(path));
    const auto list = root[key];
    if (!list.IsSequence() || list.size() == 0)
        throw YAML::Exception(root.Mark(), std::format("缺少「{}」資料", key));
    return list;
}

void loadYamlCatalog(
    const std::filesystem::path& configRoot,
    std::filesystem::path& activePath,
    ChessGameContentData& data)
{
    activePath = configRoot / "chess_battlefields.yaml";
    for (const auto& entry : loadList(activePath, "地形列表"))
    {
        ChessBattlefieldDefinition field;
        field.id = entry["地形ID"].as<int>();
        field.layers.reserve(2 * gridSize * gridSize);
        appendMapGrid(field.layers, entry, field.id, "地面", gridSize);
        appendMapGrid(field.layers, entry, field.id, "建築", gridSize);
        if (field.id < 0 || field.id == ChessRiversideMap::BattlefieldId
            || !data.battlefields.emplace(field.id, std::move(field)).second)
            throw YAML::Exception(entry.Mark(), std::format("地形 ID {} 無效或重複", field.id));
    }

    activePath = configRoot / "chess_battle_maps.yaml";
    for (const auto& entry : loadList(activePath, "戰場列表"))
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
        if (map.id < 0 || map.id == ChessRiversideMap::BattleId
            || !data.battleMaps.emplace(map.id, std::move(map)).second)
            throw YAML::Exception(entry.Mark(), std::format("戰場 ID {} 無效或重複", map.id));
    }
}

bool shouldLoadBinaryCatalog(
    const std::filesystem::path& binPath,
    const std::filesystem::path& fieldsYaml,
    const std::filesystem::path& mapsYaml)
{
    std::error_code ec;
    const bool hasBin = std::filesystem::is_regular_file(binPath, ec);
    const bool hasFields = std::filesystem::is_regular_file(fieldsYaml, ec);
    const bool hasMaps = std::filesystem::is_regular_file(mapsYaml, ec);
    if (!hasBin) return false;
    if (!hasFields && !hasMaps) return true;
    if (!hasFields || !hasMaps) return false;
    // Prefer the compiled catalog next to YAML sources only when it is at least as fresh as both sources.
    std::error_code binEc;
    std::error_code fieldsEc;
    std::error_code mapsEc;
    const auto binTime = std::filesystem::last_write_time(binPath, binEc);
    const auto fieldsTime = std::filesystem::last_write_time(fieldsYaml, fieldsEc);
    const auto mapsTime = std::filesystem::last_write_time(mapsYaml, mapsEc);
    if (binEc || fieldsEc || mapsEc) return false;
    return binTime >= fieldsTime && binTime >= mapsTime;
}
}

bool ChessBattleMapCatalog::load(const std::filesystem::path& configRoot, ChessGameContentData& data,
    const ChessDiagnosticSink& diagnostics)
{
    const auto binPath = configRoot / kBinaryFilename;
    const auto fieldsYaml = configRoot / "chess_battlefields.yaml";
    const auto mapsYaml = configRoot / "chess_battle_maps.yaml";
    auto path = binPath;
    try
    {
        if (shouldLoadBinaryCatalog(binPath, fieldsYaml, mapsYaml))
        {
            loadBinaryCatalog(binPath, data);
        }
        else
        {
            std::error_code ec;
            if (!std::filesystem::is_regular_file(fieldsYaml, ec)
                && !std::filesystem::is_regular_file(mapsYaml, ec))
            {
                throw std::runtime_error("找不到編譯後的戰場目錄 chess_maps.bin");
            }
            loadYamlCatalog(configRoot, path, data);
        }
        validateLoadedCatalog(data);
        return true;
    }
    catch (const std::runtime_error& error)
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

}  // namespace KysChess
