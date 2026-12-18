#ifndef KYS_SRC_BATTLE_BATTLE_TYPES_H
#define KYS_SRC_BATTLE_BATTLE_TYPES_H

#include "BattleUnitValues.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace KysChess::Battle
{

enum class CombatStyle
{
    Melee,
    Ranged,
};

struct BattleMovementConfig
{
    double tileWidth{};
    int reservationHorizonFrames = 12;
    int dashFrames = 5;
    int dashCooldownFrames = 18;
    int slotSwitchCooldownFrames = 12;
    double bodyRadius{};
    double engagementDeadband{};
    double engagementArriveDistance{};
    double meleeAttackReach{};
    double meleeLocalTargetRadius{};
    double maxDashDistance{};
    double maxRangedReach{};
    double movementDashDistanceMultiplier{};
    float gravity = -4.0f;
    float friction = 0.1f;
    int postDashSpreadFrames{};
};

struct BattleTerrainCell
{
    Pointf position;
    bool walkable = true;
};

struct BattleTerrainGrid
{
    int coordCount = 0;
    std::vector<BattleTerrainCell> cells;
    bool hasCellPositions = false;

    bool empty() const { return cells.empty(); }

    bool hasPositions() const { return hasCellPositions && !cells.empty(); }

    void resize(int count, bool defaultWalkable = true)
    {
        assert(count >= 0);
        coordCount = count;
        hasCellPositions = false;
        cells.assign(
            static_cast<std::size_t>(count) * static_cast<std::size_t>(count),
            BattleTerrainCell{ {}, defaultWalkable });
    }

    bool inBounds(int x, int y) const
    {
        return x >= 0 && y >= 0 && x < coordCount && y < coordCount;
    }

    std::size_t index(int x, int y) const
    {
        assert(inBounds(x, y));
        return static_cast<std::size_t>(x) * static_cast<std::size_t>(coordCount)
            + static_cast<std::size_t>(y);
    }

    const BattleTerrainCell& cell(int x, int y) const
    {
        return cells[index(x, y)];
    }

    BattleTerrainCell& cell(int x, int y)
    {
        return cells[index(x, y)];
    }

    void setCell(int x, int y, Pointf position, bool walkable)
    {
        hasCellPositions = true;
        cells[index(x, y)] = { position, walkable };
    }

    bool isWalkable(int x, int y) const
    {
        return inBounds(x, y) && cell(x, y).walkable;
    }

    void setWalkable(int x, int y, bool walkable)
    {
        cell(x, y).walkable = walkable;
    }
};

struct BattleMovementReservation
{
    Pointf position;
    int frame{};
};

struct BattleMovementYieldRequest
{
    int requesterUnitId = -1;
    Pointf requesterPosition;
    int expiresFrame{};
};

struct BattleMovementPhysicsState : BattleUnitMotion
{
    int movementDashFrames = 0;
    int movementDashCooldown = 0;
    int movementDashSpreadFrames = 0;
    Pointf actionDashVelocity;
    int actionDashFrames = 0;
    Pointf postDashRetreatVelocity;
    int postDashRetreatFrames = 0;
    int postDashChaosFrames = 0;
    int knockbackFrames = 0;
    int knockbackControlFrames = 0;
    bool knockbackIgnoresUnitCollision = false;

    void clearImpulses()
    {
        const BattleUnitMotion pose = *this;
        *this = {pose};
    }
};

struct BattleMovementAgentState
{
    int targetId = -1;
    int assignedSlot = 0;
    int slotSwitchCooldownRemaining = 0;
    std::optional<BattleMovementReservation> reservation;
    std::optional<BattleMovementYieldRequest> yieldRequest;
    int detourSide{};
    int detourExpiresFrame{};
};

struct BattleMovementPathState
{
    using FirstCells = std::array<int, 4>;
    std::vector<int> costs;
    std::vector<int> previous;
    std::vector<std::pair<int, int>> frontier;
    std::unordered_map<std::uint64_t, FirstCells> firstCellsByEndpoints;
};

struct BattleMovementState
{
    int frame{};
    BattleMovementConfig config;
    BattleTerrainGrid terrain;
    BattleMovementPathState pathState;
};

}  // namespace KysChess::Battle

#endif // KYS_SRC_BATTLE_BATTLE_TYPES_H
