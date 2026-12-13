#include "SubMapData.h"

#include "ChessContentLoader.h"
#include "GrpIdxFile.h"
#include "Utf8Path.h"
#include "yaml-cpp/yaml.h"

#include <cstring>

namespace
{

std::filesystem::path resolveSubMapConfigPath(const std::filesystem::path& dataRoot)
{
    const auto roots = KysChess::chessContentRootsForDataRoot(dataRoot);
    const auto fromConfigRoot = roots.configRoot / "chess_submaps.yaml";
    if (std::filesystem::is_regular_file(fromConfigRoot))
    {
        return fromConfigRoot;
    }
    return dataRoot / "config" / "chess_submaps.yaml";
}

}

std::expected<std::vector<SubMapInfo>, std::string> loadSubMapData(const std::filesystem::path& dataRoot)
{
    const auto configPath = resolveSubMapConfigPath(dataRoot);
    if (!std::filesystem::is_regular_file(configPath))
    {
        return std::unexpected("找不到場景設定檔");
    }

    std::vector<SubMapInfo> maps;
    try
    {
        const auto root = YAML::LoadFile(KysChess::pathToUtf8(configPath));
        const auto entries = root["場景列表"];
        if (!entries || !entries.IsSequence())
        {
            return std::unexpected("場景設定檔格式無效");
        }
        maps.reserve(entries.size());
        for (const auto& entry : entries)
        {
            if (!entry.IsMap())
            {
                return std::unexpected("場景資料項格式無效");
            }
            const auto mainEntrance = entry["外景入口"];
            const auto entrance = entry["入口"];
            const auto exitX = entry["出口X"];
            const auto exitY = entry["出口Y"];
            const auto jump = entry["跳轉"];
            const auto jumpReturn = entry["跳轉返還"];
            if (!mainEntrance || mainEntrance.size() != 4
                || !entrance || entrance.size() != 2
                || !exitX || exitX.size() != 3
                || !exitY || exitY.size() != 3
                || !jump || jump.size() != 2
                || !jumpReturn || jumpReturn.size() != 2)
            {
                return std::unexpected("場景座標格式無效");
            }
            auto& map = maps.emplace_back();
            map.ID = entry["場景ID"].as<int>();
            if (map.ID != static_cast<int>(maps.size()) - 1)
            {
                return std::unexpected("場景編號必須由零開始連續排列");
            }
            map.Name = entry["名稱"].as<std::string>();
            map.ExitMusic = entry["出門音樂"].as<int>();
            map.EntranceMusic = entry["進門音樂"].as<int>();
            map.JumpSubMap = entry["跳轉場景"].as<int>();
            map.EntranceCondition = entry["進入條件"].as<int>();
            map.MainEntranceX1 = mainEntrance[0].as<int>();
            map.MainEntranceY1 = mainEntrance[1].as<int>();
            map.MainEntranceX2 = mainEntrance[2].as<int>();
            map.MainEntranceY2 = mainEntrance[3].as<int>();
            map.EntranceX = entrance[0].as<int>();
            map.EntranceY = entrance[1].as<int>();
            for (int index = 0; index < 3; ++index)
            {
                map.ExitX[index] = exitX[index].as<int>();
                map.ExitY[index] = exitY[index].as<int>();
            }
            map.JumpX = jump[0].as<int>();
            map.JumpY = jump[1].as<int>();
            map.JumpReturnX = jumpReturn[0].as<int>();
            map.JumpReturnY = jumpReturn[1].as<int>();
        }
    }
    catch (const YAML::Exception& ex)
    {
        return std::unexpected(std::string("讀取場景設定檔失敗：") + ex.what());
    }
    if (maps.empty())
    {
        return std::unexpected("場景設定檔沒有記錄");
    }

    static_assert(sizeof(SubMapEvent) == 11 * sizeof(MAP_INT));
    constexpr int layerBytes = sizeof(MAP_INT) * SUBMAP_LAYER_COUNT * SUBMAP_COORD_COUNT * SUBMAP_COORD_COUNT;
    constexpr int eventBytes = sizeof(SubMapEvent) * SUBMAP_EVENT_COUNT;
    const int layerTotal = static_cast<int>(maps.size()) * layerBytes;
    const int eventTotal = static_cast<int>(maps.size()) * eventBytes;
    std::vector<char> layers(layerTotal);
    std::vector<char> events(eventTotal);
    if (GrpIdxFile::readFile(KysChess::pathToUtf8(dataRoot / "save" / "allsin.grp"), layers.data(), layerTotal) != layerTotal
        || GrpIdxFile::readFile(KysChess::pathToUtf8(dataRoot / "save" / "alldef.grp"), events.data(), eventTotal) != eventTotal)
    {
        return std::unexpected("場景圖層或事件圖像資料不完整");
    }
    for (std::size_t index = 0; index < maps.size(); ++index)
    {
        std::memcpy(&maps[index].LayerData(0, 0, 0), layers.data() + index * layerBytes, layerBytes);
        std::memcpy(maps[index].Event(0), events.data() + index * eventBytes, eventBytes);
    }
    return maps;
}
