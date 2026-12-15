#ifndef KYS_SRC_SUB_MAP_DATA_H
#define KYS_SRC_SUB_MAP_DATA_H

#include "BiomeKit.h"

#include <expected>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct SubMapEvent
{
    int id{};
    bool blocked{};
    int interact{};
    int stepOn{};
    KysChess::BiomeKitSpriteRef sprite;
};

struct SubMapInfo
{
    static constexpr int gridSize = KysChess::BiomeKitScenePlan::kGridSize;
    static constexpr int index(int x, int y) { return x + y * gridSize; }

    int id{};
    std::string name;
    std::vector<std::int16_t> ground, buildings, decorations;
    std::vector<std::int16_t> buildingHeights, decorationHeights;
    std::map<std::pair<int, int>, SubMapEvent> events;

    int buildingHeight(int x, int y) const { return buildingHeights[index(x, y)]; }
    const SubMapEvent* eventAt(int x, int y) const
    {
        const auto it = events.find({x, y});
        return it == events.end() ? nullptr : &it->second;
    }
};

std::map<KysChess::BiomeKitPack, std::set<int>> collectSubMapSprites(
    const KysChess::BiomeKitScenePlan& plan, const SubMapInfo* map);

std::expected<SubMapInfo, std::string> loadSubMapData(const std::filesystem::path& dataRoot);

#endif // KYS_SRC_SUB_MAP_DATA_H
