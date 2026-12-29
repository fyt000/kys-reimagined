#ifndef KYS_SRC_BATTLE_BATTLE_FACING_H
#define KYS_SRC_BATTLE_BATTLE_FACING_H

#include "../Point.h"

#include <cassert>
#include <cmath>
#include <numbers>

namespace KysChess::Battle
{

// Capture the impact before a wall or ground friction can change the kick.
struct FallenFacing
{
    bool headOnRight{};
    int classicAngle{};
    float radians() const { return classicAngle * (std::numbers::pi_v<float> / 180.f); }

    static FallenFacing fromImpact(Pointf direction)
    {
        // The painting already lies diagonally. Turn just past level on the near side.
        const bool right = direction.x > 0;
        constexpr int nearSideTurn = 42;
        return {right, direction.y > 0 ? (right ? nearSideTurn : -nearSideTurn) : 0};
    }
};

inline int faceTowardsFromGridDelta(int deltaX, int deltaY, int fallback)
{
    if (deltaX == 0 && deltaY == 0)
    {
        return fallback;
    }
    if (std::abs(deltaY) >= std::abs(deltaX))
    {
        return deltaY < 0 ? Towards_RightUp : Towards_LeftDown;
    }
    return deltaX < 0 ? Towards_LeftUp : Towards_RightDown;
}

inline Pointf realTowardsFromFaceTowards(int faceTowards)
{
    switch (faceTowards)
    {
    case Towards_RightDown: return {1, 1, 0};
    case Towards_RightUp: return {1, -1, 0};
    case Towards_LeftDown: return {-1, 1, 0};
    case Towards_LeftUp: return {-1, -1, 0};
    default:
        assert(false);
        return {};
    }
}

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_FACING_H
