#include "BattlePresentation.h"

#include <cassert>
#include <format>

namespace KysChess::Battle
{
std::string criticalMultiplierLabel(int criticalMultiplier)
{
    assert(criticalMultiplier >= 100);

    if (criticalMultiplier % 100 == 0)
    {
        return std::format("x{}", criticalMultiplier / 100);
    }
    if (criticalMultiplier % 10 == 0)
    {
        return std::format("x{:.1f}", criticalMultiplier / 100.0);
    }
    return std::format("x{:.2f}", criticalMultiplier / 100.0);
}
}
