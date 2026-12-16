#pragma once

#include <compare>
#include <cstdint>
#include <string>
#include <vector>

namespace KysChess
{

enum class ChessBattlefieldBiomeArchetype : std::uint8_t
{
    Auto,
    PalaceCourtyard,
    MountainCave,
};

struct ChessBattlefieldDefinition
{
    int id = -1;
    std::vector<std::int16_t> layers;
    ChessBattlefieldBiomeArchetype biomeArchetype = ChessBattlefieldBiomeArchetype::Auto;

    auto operator<=>(const ChessBattlefieldDefinition&) const = default;
};

struct ChessBattleMapPosition
{
    int x{};
    int y{};

    auto operator<=>(const ChessBattleMapPosition&) const = default;
};

struct ChessBattleMapDefinition
{
    int id = -1;
    int battlefieldId = -1;
    int musicId = -1;
    std::string name;
    bool inRotation{};
    std::vector<ChessBattleMapPosition> teammatePositions;
    std::vector<ChessBattleMapPosition> enemyPositions;
    std::vector<ChessBattleMapPosition> allyClonePositions;
    std::vector<ChessBattleMapPosition> enemyClonePositions;

    auto operator<=>(const ChessBattleMapDefinition&) const = default;
};

}
