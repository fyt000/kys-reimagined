#pragma once

#include "SwarmJourney.h"

#include <array>
#include <span>
#include <string_view>

namespace KysChess::Swarm
{
// Each character is one district on the isometric ground grid. A zero field
// radius encloses the roads and courtyards with continuous walls.
struct StageMap
{
    std::span<const std::string_view> rows;
    int pitch;
    int fieldRadius;
    Suit specialty;
    Relic treasure;
    const char* hint;
    std::array<const char*, 3> camps;

    bool occupied(int x, int y) const
    {
        return unsigned(y) < rows.size() && unsigned(x) < rows[y].size() && rows[y][x] != ' ';
    }
};

const StageMap& stageMap(Stage stage);
} // namespace KysChess::Swarm
