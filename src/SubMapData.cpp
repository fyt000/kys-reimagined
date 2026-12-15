#include "SubMapData.h"

#include "ChessContentLoader.h"
#include "ChessMapGrid.h"
#include "Utf8Path.h"
#include "yaml-cpp/yaml.h"

#include <limits>
#include <set>

namespace
{
constexpr int gridSize = SubMapInfo::gridSize;

std::pair<int, int> position(const YAML::Node& entry)
{
    const auto pair = entry["座標"];
    if (!pair.IsSequence() || pair.size() != 2)
        throw YAML::Exception(entry.Mark(), "場景座標必須為 [x, y]");
    const int x = pair[0].as<int>();
    const int y = pair[1].as<int>();
    if (x < 0 || x >= gridSize || y < 0 || y >= gridSize)
        throw YAML::Exception(pair.Mark(), "場景座標超出地圖");
    return {x, y};
}
}    // namespace

std::map<KysChess::BiomeKitPack, std::set<int>> collectSubMapSprites(
    const KysChess::BiomeKitScenePlan& plan, const SubMapInfo* map)
{
    auto sprites = plan.collectReferencedSprites();
    if (map)
    {
        for (const auto& [position, event] : map->events)
            if (event.sprite.valid()) sprites[event.sprite.pack].insert(event.sprite.spriteId);
    }
    return sprites;
}

std::expected<SubMapInfo, std::string> loadSubMapData(const std::filesystem::path& dataRoot)
{
    const auto configPath = KysChess::chessContentRootsForDataRoot(dataRoot).configRoot / "chess_submaps.yaml";
    try
    {
        const auto root = YAML::LoadFile(KysChess::pathToUtf8(configPath));
        const auto entries = root["場景列表"];
        if (!entries.IsSequence() || entries.size() != 1)
            return std::unexpected("場景列表應只包含擂鼓山");

        const auto entry = entries[0];
        SubMapInfo map;
        map.id = entry["場景ID"].as<int>();
        if (!KysChess::hasBiomeKitSubMap(map.id))
            return std::unexpected("擂鼓山場景編號無效");
        map.name = entry["名稱"].as<std::string>();
        KysChess::appendMapGrid(map.ground, entry, map.id, "地面", gridSize);
        KysChess::appendMapGrid(map.buildings, entry, map.id, "建築", gridSize);
        KysChess::appendMapGrid(map.buildingHeights, entry, map.id, "建築高度", gridSize, 1);

        map.decorations.resize(gridSize * gridSize);
        map.decorationHeights.resize(gridSize * gridSize);
        if (!entry["裝飾"].IsSequence() || !entry["事件"].IsSequence())
            return std::unexpected("場景裝飾與事件必須為清單");
        for (const auto& item : entry["裝飾"])
        {
            const auto [x, y] = position(item);
            const int index = SubMapInfo::index(x, y);
            const int tile = item["圖塊"].as<int>();
            const int height = item["高度"].as<std::int16_t>();
            if (map.decorations[index] || tile <= 0 || tile > std::numeric_limits<std::int16_t>::max() / 2 || height < 0)
                return std::unexpected("場景裝飾無效或重複");
            map.decorations[index] = static_cast<std::int16_t>(tile * 2);
            map.decorationHeights[index] = static_cast<std::int16_t>(height);
        }

        std::set<int> ids;
        for (const auto& item : entry["事件"])
        {
            SubMapEvent event;
            event.id = item["事件ID"].as<int>();
            if (item["阻擋"]) event.blocked = item["阻擋"].as<bool>();
            if (item["互動"]) event.interact = item["互動"].as<int>();
            if (item["踏入"]) event.stepOn = item["踏入"].as<int>();
            if (item["圖塊"])
            {
                event.sprite = KysChess::resolveSubMapEventBiomeKitSprite(map.id, item["圖塊"].as<int>());
                if (!event.sprite.valid()) return std::unexpected("場景事件圖塊無效");
            }
            if (event.id < 0 || !ids.insert(event.id).second || !map.events.emplace(position(item), event).second)
                return std::unexpected("場景事件編號或座標無效或重複");
        }
        return map;
    }
    catch (const YAML::Exception& ex)
    {
        return std::unexpected(std::string("讀取場景設定檔失敗：") + ex.what());
    }
}
