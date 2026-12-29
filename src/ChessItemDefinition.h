#pragma once

#include <compare>
#include <string>

namespace KysChess
{

struct ChessItemDefinition
{
    int id = -1;
    int magicId = -1;
    int equipType = -1;
    int itemType = -1;
    std::string name;
    int iconId = -1;

    auto operator<=>(const ChessItemDefinition&) const = default;
};

}
