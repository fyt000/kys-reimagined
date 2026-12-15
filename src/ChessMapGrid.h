#ifndef KYS_SRC_CHESS_MAP_GRID_H
#define KYS_SRC_CHESS_MAP_GRID_H

#include "yaml-cpp/yaml.h"

#include <charconv>
#include <cstdint>
#include <format>
#include <limits>
#include <string_view>
#include <vector>

namespace KysChess
{

// Tile layers use doubled IDs internally. Elevation grids store their values directly.
inline void appendMapGrid(std::vector<std::int16_t>& values, const YAML::Node& entry,
    int id, const char* name, int gridSize, int scale = 2)
{
    // Plain rows keep all 4096 tile IDs editable without creating a YAML node per cell.
    const auto layer = entry[name];
    if (!layer.IsScalar()) throw YAML::Exception(entry.Mark(), std::format("地形 {} 缺少「{}」圖層", id, name));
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
            if (error != std::errc{} || tile < 0 || tile > std::numeric_limits<std::int16_t>::max() / scale
                || (next != row.data() + row.size() && *next != ' ' && *next != '\t'))
                throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」座標 [{}, {}] 的圖塊無效或缺漏", id, name, x, y));
            values.push_back(static_cast<std::int16_t>(tile * scale));
            row.remove_prefix(next - row.data());
            skipSpaces(row);
        }
        if (!row.empty())
            throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」第 {} 列過長", id, name, y + 1));
    }
    if (!block.empty())
        throw YAML::Exception(layer.Mark(), std::format("地形 {}「{}」超過 {} 列", id, name, gridSize));
}

}    // namespace KysChess

#endif // KYS_SRC_CHESS_MAP_GRID_H
