#include "BattleMovement.h"
#include "BattleMovementPhysics.h"

#include "../Find.h"
#include "BattleMath.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace KysChess::Battle
{
namespace
{

constexpr int CooperativeYieldRequestFrames = 4;
constexpr int DetourCommitFrames = 8;
constexpr int SteeringDirections = 24;
constexpr double IsometricDepthScale = 0.5;
struct SkirmishTiming
{
    int cycleFrames;
    int stepFrames;
    int moveEvery;
};
constexpr SkirmishTiming MeleeSkirmish{72, 10, 1};
constexpr SkirmishTiming RangedSkirmish{56, 10, 2};

using FrameMovementReservationMap = std::pmr::map<int, Pointf>;
using FrameMovementYieldRequestMap = std::pmr::map<int, BattleMovementYieldRequest>;

double distance2dSquared(Pointf a, Pointf b)
{
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return dx * dx + dy * dy;
}

Pointf unitVector(Pointf value)
{
    const float length = value.norm();
    if (length > 0.01f)
    {
        const float scale = 1.0f / length;
        value.x *= scale;
        value.y *= scale;
        value.z *= scale;
    }
    return value;
}

double dot2d(Pointf lhs, Pointf rhs)
{
    return lhs.x * rhs.x + lhs.y * rhs.y;
}

int deterministicSide(int unitId, int slot)
{
    return ((unitId * 37 + slot * 17) & 1) == 0 ? 1 : -1;
}

double combatSlotAngle(int slot)
{
    if (slot == 0)
    {
        return 0.0;
    }
    return BattlePi / 4.0 * std::abs(slot) * (slot > 0 ? 1.0 : -1.0);
}

double movementReach(const BattleMovementConfig& config, const BattleUnitState& unit)
{
    if (unit.style == CombatStyle::Ranged)
        return unit.reach;
    return unit.reach > 0.0 ? std::min(unit.reach, config.meleeAttackReach) : config.meleeAttackReach;
}

struct NearestEnemyResult
{
    const BattleUnitState* unit{};
    double distance = std::numeric_limits<double>::max();
    double distanceSquared = std::numeric_limits<double>::max();
};

NearestEnemyResult nearestEnemy(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    const BattleUnitState* best = nullptr;
    const BattleUnitState* current = nullptr;
    double bestDistanceSquared = std::numeric_limits<double>::max();
    for (const auto& other : world.units)
    {
        if (!other.alive || other.team == unit.team)
        {
            continue;
        }
        if (other.id == unit.targetId)
            current = &other;
        const double candidateDistanceSquared = distance2dSquared(unit.position, other.position);
        if (!best
            || candidateDistanceSquared < bestDistanceSquared
            || (candidateDistanceSquared == bestDistanceSquared && other.id < best->id))
        {
            bestDistanceSquared = candidateDistanceSquared;
            best = &other;
        }
    }
    // Hold course across near ties, but always take an enemy already in melee range.
    const double reach = movementReach(world.config, unit);
    if (current && best != current && unit.style == CombatStyle::Melee && bestDistanceSquared > reach * reach)
    {
        const double currentDistance = battleDistance2d(unit.position, current->position);
        if (currentDistance <= std::sqrt(bestDistanceSquared) + world.config.engagementDeadband)
            return { current, currentDistance, currentDistance * currentDistance };
    }
    return {
        best,
        best ? std::sqrt(bestDistanceSquared) : std::numeric_limits<double>::max(),
        bestDistanceSquared,
    };
}

// The classic isometric view compresses ground depth by half. Use this fixed
// projection for spacing preferences only, independent of camera mode or zoom.
double projectedSpacingSquared(Pointf a, Pointf b)
{
    const double dx = a.x - b.x;
    const double dy = (a.y - b.y) * IsometricDepthScale;
    return dx * dx + dy * dy;
}

double comfortableSpacing(const BattleMovementConfig& config)
{
    return config.bodyRadius + config.engagementDeadband;
}

std::pmr::vector<int> movementOrder(const BattleMovementPlanInput& world)
{
    struct MovementOrderEntry
    {
        int id = -1;
        bool attackReady = false;
        double distanceSquared = std::numeric_limits<double>::max();
    };

    std::pmr::vector<MovementOrderEntry> entries(world.frameMemoryResource);
    entries.reserve(world.units.size());
    for (const auto& unit : world.units)
    {
        if (unit.alive)
        {
            const auto nearest = nearestEnemy(world, unit);
            const auto* target = nearest.unit;
            const double reach = movementReach(world.config, unit);
            entries.push_back({
                unit.id,
                target && unit.canAttack && nearest.distanceSquared <= reach * reach,
                nearest.distanceSquared,
            });
        }
    }

    std::sort(entries.begin(), entries.end(), [](const MovementOrderEntry& lhs, const MovementOrderEntry& rhs)
        {
            if (lhs.attackReady != rhs.attackReady)
            {
                return lhs.attackReady;
            }
            if (lhs.distanceSquared != rhs.distanceSquared)
            {
                return lhs.distanceSquared < rhs.distanceSquared;
            }
            return lhs.id < rhs.id;
        });

    std::pmr::vector<int> ids(world.frameMemoryResource);
    ids.reserve(entries.size());
    for (const auto& entry : entries)
    {
        ids.push_back(entry.id);
    }
    return ids;
}

void appendApproachDirections(std::pmr::vector<Pointf>& directions, Pointf direct, int side)
{
    directions.push_back(direct);
    for (int turn = 1; turn <= 3; ++turn)
    {
        const double angle = turn * side * BattlePi / 6.0;
        directions.push_back(rotateBattlePoint(direct, angle));
        directions.push_back(rotateBattlePoint(direct, -angle));
    }
}

int terrainGridCoordCount(const BattleTerrainGrid& terrain)
{
    if (terrain.coordCount > 0
        && static_cast<std::size_t>(terrain.coordCount)
            * static_cast<std::size_t>(terrain.coordCount)
            == terrain.cells.size())
    {
        return terrain.coordCount;
    }
    return 0;
}

bool closeTerrainPosition(Pointf lhs, Pointf rhs)
{
    return distance2dSquared(lhs, rhs) <= 0.01 * 0.01;
}

Pointf isometricTerrainPosition(int coordCount, double tileWidth, int x, int y)
{
    return {
        static_cast<float>((-y + x + coordCount) * tileWidth),
        static_cast<float>((y + x) * tileWidth),
        0.0f,
    };
}

Pointf cartesianTerrainPosition(Pointf origin, double tileWidth, int x, int y)
{
    return {
        static_cast<float>(origin.x + x * tileWidth),
        static_cast<float>(origin.y + y * tileWidth),
        0.0f,
    };
}

bool matchesIsometricTerrainGrid(
    const BattleTerrainGrid& terrain,
    int coordCount,
    double tileWidth)
{
    for (int x = 0; x < coordCount; ++x)
    {
        for (int y = 0; y < coordCount; ++y)
        {
            const auto& cell = terrain.cell(x, y);
            if (!closeTerrainPosition(cell.position, isometricTerrainPosition(coordCount, tileWidth, x, y)))
            {
                return false;
            }
        }
    }
    return true;
}

bool matchesCartesianTerrainGrid(
    const BattleTerrainGrid& terrain,
    int coordCount,
    double tileWidth,
    Pointf origin)
{
    for (int x = 0; x < coordCount; ++x)
    {
        for (int y = 0; y < coordCount; ++y)
        {
            const auto& cell = terrain.cell(x, y);
            if (!closeTerrainPosition(cell.position, cartesianTerrainPosition(origin, tileWidth, x, y)))
            {
                return false;
            }
        }
    }
    return true;
}

BattleMovementTerrainLayout resolveTerrainLayout(const BattleMovementPlanInput& world)
{
    if (world.terrainLayout)
    {
        return *world.terrainLayout;
    }
    return makeBattleMovementTerrainLayout(world.resolvedTerrain(), world.config.tileWidth);
}

struct BattleMovementTerrainLookup
{
    explicit BattleMovementTerrainLookup(const BattleMovementPlanInput& world)
        : world(world),
          terrainGrid(world.resolvedTerrain()),
          tileWidth(world.config.tileWidth)
    {
        const auto layout = resolveTerrainLayout(world);
        coordCount = layout.coordCount;
        type = layout.type;
        cartesianOrigin = layout.cartesianOrigin;
    }

    bool empty() const
    {
        return type == BattleMovementTerrainLayoutType::Empty;
    }

    bool allows(Pointf position) const
    {
        if (empty())
        {
            return true;
        }

        if (const auto coords = cellCoordsFor(position))
        {
            const auto& cell = terrainGrid.cell(coords->x, coords->y);
            const double maximumDistance = std::max(1.0, tileWidth * 1.5);
            if (distance2dSquared(position, cell.position) <= maximumDistance * maximumDistance)
            {
                return cell.walkable;
            }
        }

        return scanAllows(position);
    }

    bool segmentClear(Pointf from, Pointf to) const
    {
        if (empty())
        {
            return true;
        }

        auto delta = to - from;
        if (delta.norm() <= 0.01)
        {
            return allows(to);
        }

        const int steps = std::max(
            1,
            battleTravelFrames3d(from, to, std::max(1.0, world.config.engagementDeadband)));
        for (int i = 1; i <= steps; ++i)
        {
            double t = static_cast<double>(i) / steps;
            auto probe = from + delta * t;
            if (!allows(probe))
            {
                return false;
            }
        }
        return true;
    }

    bool blockedCellNear(Pointf position, double radius) const
    {
        if (empty())
        {
            return false;
        }

        if (const auto coords = cellCoordsFor(position))
        {
            const int cellRadius = std::max(
                1,
                battleTravelFrames2d(
                    {},
                    {static_cast<float>(radius), 0.0f, 0.0f},
                    std::max(1.0, tileWidth))
                    + 2);
            const int minX = std::max(0, coords->x - cellRadius);
            const int maxX = std::min(coordCount - 1, coords->x + cellRadius);
            const int minY = std::max(0, coords->y - cellRadius);
            const int maxY = std::min(coordCount - 1, coords->y + cellRadius);
            for (int x = minX; x <= maxX; ++x)
            {
                for (int y = minY; y <= maxY; ++y)
                {
                    const auto& cell = terrainGrid.cell(x, y);
                    if (!cell.walkable && distance2dSquared(position, cell.position) < radius * radius)
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        for (const auto& cell : terrainGrid.cells)
        {
            if (!cell.walkable && distance2dSquared(position, cell.position) < radius * radius)
            {
                return true;
            }
        }
        return false;
    }

    const BattleMovementPlanInput& world;
    const BattleTerrainGrid& terrainGrid;
    int coordCount{};
    double tileWidth{};
    BattleMovementTerrainLayoutType type = BattleMovementTerrainLayoutType::Scan;
    Pointf cartesianOrigin;

    std::optional<Point> cellCoordsFor(Pointf position) const
    {
        Point coords;
        switch (type)
        {
        case BattleMovementTerrainLayoutType::Isometric:
            coords = battleIsometricGridPosition(position, coordCount, tileWidth);
            break;
        case BattleMovementTerrainLayoutType::Cartesian:
            coords = battleCartesianGridPosition(position, cartesianOrigin, tileWidth);
            break;
        default:
            return std::nullopt;
        }

        if (coords.x < 0 || coords.y < 0 || coords.x >= coordCount || coords.y >= coordCount)
        {
            return std::nullopt;
        }
        return coords;
    }

private:
    bool scanAllows(Pointf position) const
    {
        const BattleTerrainCell* nearest = nullptr;
        double nearestDistanceSquared = std::numeric_limits<double>::max();
        for (const auto& cell : terrainGrid.cells)
        {
            const double distanceSquared = distance2dSquared(position, cell.position);
            if (distanceSquared < nearestDistanceSquared)
            {
                nearestDistanceSquared = distanceSquared;
                nearest = &cell;
            }
        }
        assert(nearest);
        const double maximumDistance = std::max(1.0, world.config.tileWidth * 1.5);
        if (nearestDistanceSquared > maximumDistance * maximumDistance)
        {
            return false;
        }
        return nearest->walkable;
    }
};

std::optional<int> nearestWalkableTerrainCell(const BattleMovementTerrainLookup& terrain, Pointf position)
{
    // On a regular grid the containing cell is already nearest. A desired
    // combat slot can be inside a wall, in which case search for open ground.
    const auto& grid = terrain.terrainGrid;
    if (const auto cell = terrain.cellCoordsFor(position); cell && grid.isWalkable(cell->x, cell->y))
        return static_cast<int>(grid.index(cell->x, cell->y));

    const auto& terrainCells = grid.cells;
    std::optional<int> best;
    double bestSquaredDistance = std::numeric_limits<double>::max();
    for (int i = 0; i < static_cast<int>(terrainCells.size()); ++i)
    {
        const auto& cell = terrainCells[static_cast<std::size_t>(i)];
        if (!cell.walkable)
        {
            continue;
        }

        const double dx = position.x - cell.position.x;
        const double dy = position.y - cell.position.y;
        const double squaredDistance = dx * dx + dy * dy;
        if (!best || squaredDistance < bestSquaredDistance
            || (squaredDistance == bestSquaredDistance && i < *best))
        {
            best = i;
            bestSquaredDistance = squaredDistance;
        }
    }
    return best;
}

std::uint64_t terrainPathCacheKey(int start, int goal)
{
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(start)) << 32)
        | static_cast<std::uint32_t>(goal);
}

std::optional<Pointf> nextTerrainPathWaypoint(BattleMovementPlanInput& world,
                                              const BattleMovementTerrainLookup& terrain,
                                              Pointf from,
                                              Pointf to)
{
    const auto& terrainGrid = world.resolvedTerrain();
    const auto& terrainCells = terrainGrid.cells;
    const int coordCount = terrain.coordCount;
    if (coordCount <= 0)
    {
        return std::nullopt;
    }

    const auto start = nearestWalkableTerrainCell(terrain, from);
    const auto goal = nearestWalkableTerrainCell(terrain, to);
    if (!start || !goal || *start == *goal)
    {
        return std::nullopt;
    }

    assert(world.pathState);
    auto& pathState = *world.pathState;
    // A sidestep can change the first grid edge without changing the route.
    // Look past that edge, but only cut a corner if it is clear from the unit's actual position.
    const auto visibleWaypoint = [&](const BattleMovementPathState::FirstCells& cells) -> std::optional<Pointf>
    {
        for (const int cell : cells | std::views::reverse)
        {
            if (cell < 0) continue;
            const auto position = terrainCells[cell].position;
            if (cell == cells.front() || terrain.segmentClear(from, position))
                return position;
        }
        return std::nullopt;
    };
    const auto cacheKey = terrainPathCacheKey(*start, *goal);
    if (const auto cached = pathState.firstCellsByEndpoints.find(cacheKey);
        cached != pathState.firstCellsByEndpoints.end())
    {
        return visibleWaypoint(cached->second);
    }

    const int cellCount = coordCount * coordCount;
    pathState.costs.assign(static_cast<std::size_t>(cellCount), std::numeric_limits<int>::max());
    pathState.previous.assign(static_cast<std::size_t>(cellCount), -1);
    pathState.frontier.clear();

    auto& cost = pathState.costs;
    auto& previous = pathState.previous;
    auto& frontier = pathState.frontier;
    using QueueItem = std::pair<int, int>;
    const std::greater<QueueItem> compare;

    cost[static_cast<std::size_t>(*start)] = 0;
    frontier.push_back({ 0, *start });
    std::push_heap(frontier.begin(), frontier.end(), compare);

    const int goalX = *goal / coordCount;
    const int goalY = *goal % coordCount;
    constexpr int neighborOffsets[4][2] = {
        { 1, 0 },
        { -1, 0 },
        { 0, 1 },
        { 0, -1 },
    };

    while (!frontier.empty())
    {
        std::pop_heap(frontier.begin(), frontier.end(), compare);
        const auto [_, current] = frontier.back();
        frontier.pop_back();
        if (current == *goal)
        {
            break;
        }

        const int x = current / coordCount;
        const int y = current % coordCount;
        for (const auto& [dx, dy] : neighborOffsets)
        {
            const int nx = x + dx;
            const int ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= coordCount || ny >= coordCount)
            {
                continue;
            }
            const int next = static_cast<int>(terrainGrid.index(nx, ny));
            const auto& nextCell = terrainGrid.cell(nx, ny);
            if (!nextCell.walkable)
            {
                continue;
            }

            const int nextCost = cost[static_cast<std::size_t>(current)] + 1;
            if (nextCost >= cost[static_cast<std::size_t>(next)])
            {
                continue;
            }

            cost[static_cast<std::size_t>(next)] = nextCost;
            previous[static_cast<std::size_t>(next)] = current;
            const int heuristic = std::abs(nx - goalX) + std::abs(ny - goalY);
            frontier.push_back({ nextCost + heuristic, next });
            std::push_heap(frontier.begin(), frontier.end(), compare);
        }
    }

    auto& cells = pathState.firstCellsByEndpoints[cacheKey];
    cells.fill(-1);
    if (previous[*goal] < 0) return std::nullopt;
    for (int cell = *goal; cell != *start; cell = previous[cell])
    {
        const int step = cost[cell];
        if (step <= static_cast<int>(cells.size()))
            cells[step - 1] = cell;
    }
    return visibleWaypoint(cells);
}

std::optional<Pointf> terrainPathDirection(BattleMovementPlanInput& world,
                                           const BattleMovementTerrainLookup& terrain,
                                           const BattleUnitState& unit,
                                           Pointf desired)
{
    auto waypoint = nextTerrainPathWaypoint(world, terrain, unit.position, desired);
    if (!waypoint)
    {
        return std::nullopt;
    }
    auto direction = *waypoint - unit.position;
    if (direction.norm() <= 0.01f)
    {
        return std::nullopt;
    }
    return unitVector(direction);
}

Pointf combatSlotPosition(const BattleMovementPlanInput& world,
                          const BattleUnitState& unit,
                          const BattleUnitState& target,
                          int slot)
{
    auto away = unit.position - target.position;
    if (away.norm() <= 0.01f)
    {
        double angle = (unit.id * 37 + slot * 53) * BattlePi / 180.0;
        away = battleDirection(angle);
    }
    away = unitVector(away);

    double radius = unit.style == CombatStyle::Ranged
        ? std::clamp(unit.reach - world.config.engagementDeadband, world.config.meleeAttackReach, world.config.maxRangedReach)
        : std::max(world.config.engagementArriveDistance, world.config.meleeAttackReach - world.config.engagementDeadband);
    return target.position + rotateBattlePoint(away, combatSlotAngle(slot)) * radius;
}

// Claim a point on the edge of cast range. Closer fighters plan first, so reinforcements
// see both the occupied front line and the spaces that other arrivals are heading for.
Pointf meleeApproachPosition(const BattleMovementPlanInput& world,
                             const BattleMovementTerrainLookup& terrain,
                             const BattleUnitState& unit,
                             const BattleUnitState& target,
                             std::pmr::vector<Pointf>& claims)
{
    const auto outward = unitVector(unit.position - target.position);
    const double radius = movementReach(world.config, unit) - std::min(unit.speed, world.config.engagementDeadband / 2);
    const double spacing = comfortableSpacing(world.config);
    const auto previous = world.detourRequests.find(unit.id);
    int side = deterministicSide(unit.id, target.id);
    if (previous != world.detourRequests.end())
    {
        side = previous->second.side;
    }

    Pointf best = target.position;
    double bestClearance = 0.0;
    // The far side would send the unit through the target. Re-evaluate as it rounds the flank.
    for (int i = 0; i <= 8; ++i)
    {
        const int offset = (i % 2 ? 1 : -1) * ((i + 1) / 2) * side;
        const auto position = target.position + rotateBattlePoint(outward, offset * BattlePi / 8) * radius;
        double clearance = spacing * spacing;
        for (const auto& other : world.units)
        {
            if (other.alive && other.id != unit.id)
                clearance = std::min(clearance, projectedSpacingSquared(position, other.position));
        }
        for (const auto& claim : claims)
            clearance = std::min(clearance, projectedSpacingSquared(position, claim));
        if (clearance <= bestClearance || !terrain.segmentClear(unit.position, position))
            continue;

        best = position;
        bestClearance = clearance;
        if (clearance >= spacing * spacing)
            break;
    }
    if (bestClearance > 0.0)
        claims.push_back(best);
    return best;
}

bool reservationConflicts(const BattleMovementPlanInput& world,
                          const BattleUnitState& unit,
                          Pointf nextPosition,
                          const FrameMovementReservationMap& reservations)
{
    for (const auto& [reservedBy, pos] : reservations)
    {
        if (reservedBy == unit.id)
        {
            continue;
        }
        if (battleDistance2d(nextPosition, pos) < world.config.bodyRadius)
        {
            const double currentDistance = battleDistance2d(unit.position, pos);
            const double nextDistance = battleDistance2d(nextPosition, pos);
            if (currentDistance < nextDistance)
            {
                continue;
            }
            return true;
        }
    }
    return false;
}

bool softReservationConflicts(const BattleMovementPlanInput& world,
                              const BattleUnitState& unit,
                              Pointf nextPosition)
{
    for (const auto& [reservedBy, reservation] : world.movementReservations)
    {
        if (reservedBy == unit.id || reservation.unitId == unit.id)
        {
            continue;
        }
        const double radius = reservation.radius > 0.0
            ? reservation.radius
            : world.config.bodyRadius;
        if (battleDistance2d(nextPosition, reservation.position) < radius)
        {
            const double currentDistance = battleDistance2d(unit.position, reservation.position);
            const double nextDistance = battleDistance2d(nextPosition, reservation.position);
            if (currentDistance < nextDistance)
            {
                continue;
            }
            return true;
        }
    }
    return false;
}

bool bodyConflicts(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    for (const auto& other : world.units)
    {
        if (!other.alive || other.id == unit.id)
        {
            continue;
        }
        if (battleDistance2d(unit.position, other.position) < world.config.bodyRadius)
        {
            return true;
        }
    }
    return false;
}

std::optional<Pointf> bodySeparationDirection(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    Pointf direction;
    for (const auto& other : world.units)
    {
        if (!other.alive || other.id == unit.id)
        {
            continue;
        }
        const double distance = battleDistance2d(unit.position, other.position);
        if (distance >= world.config.bodyRadius)
        {
            continue;
        }
        auto away = unit.position - other.position;
        if (away.norm() <= 0.01f)
        {
            const double angle = (unit.id * 37 + other.id * 53) * BattlePi / 180.0;
            away = battleDirection(angle);
        }
        away = unitVector(away);
        direction += away * static_cast<float>(world.config.bodyRadius - distance);
    }
    if (direction.norm() <= 0.01f)
    {
        return std::nullopt;
    }
    return unitVector(direction);
}

double crowdingCost(const BattleMovementPlanInput& world, int unitId, Pointf position)
{
    // Standing sprites and bars are taller than they are wide. Penalize their
    // projected overlap, including foes and allies fighting different targets.
    const double spacing = comfortableSpacing(world.config);
    const double height = spacing * 1.75;
    double cost = 0.0;
    for (const auto& other : world.units)
    {
        if (!other.alive || other.id == unitId || battleMovementTaXueUnstable(other))
            continue;
        const double overlapX = spacing - std::abs(position.x - other.position.x);
        const double overlapY = height - std::abs(position.y - other.position.y) * IsometricDepthScale;
        if (overlapX > 0 && overlapY > 0)
        {
            const double overlap = overlapX * overlapY / spacing;
            cost += overlap * overlap;
        }
    }
    return cost;
}

MoveProbe probeMoveInWorld(const BattleMovementPlanInput& world,
                           const BattleMovementTerrainLookup& terrain,
                           const BattleUnitState& unit,
                           Pointf nextPosition,
                           bool ignoreUnits,
                           const FrameMovementReservationMap& reservations,
                           bool ignoreReservations,
                           bool allowSoftReservations);

MovementDecision moveDecision(const BattleUnitState& unit,
                                const BattleUnitState& target,
                                Pointf direction,
                                Pointf destination)
{
    MovementDecision decision;
    decision.unitId = unit.id;
    decision.action = MovementAction::Move;
    decision.targetId = target.id;
    decision.velocity = direction * unit.speed;
    decision.destination = destination;
    decision.slot = unit.assignedSlot;
    return decision;
}

std::optional<MovementDecision> trySkirmishStep(
    const BattleMovementPlanInput& world,
    const BattleMovementTerrainLookup& terrain,
    const BattleUnitState& unit,
    const BattleUnitState& target,
    const FrameMovementReservationMap& reservations)
{
    if (!unit.canRepositionDuringCooldown || unit.canAttack || unit.taXue
        || unit.speed <= 0.0 || unit.position.z > 0.0f)
    {
        return std::nullopt;
    }

    // Briefly stagger backsteps to leave windows to close in and engage; do not reverse direction every frame within a step.
    const auto phase = static_cast<std::int64_t>(world.frame)
        + static_cast<std::int64_t>(unit.id) * 23;
    const auto timing = unit.style == CombatStyle::Ranged ? RangedSkirmish : MeleeSkirmish;
    if (phase % timing.cycleFrames >= timing.stepFrames)
    {
        return std::nullopt;
    }
    // Hold for whole windows. Alternate sides only on windows that allow movement.
    const auto cycle = static_cast<int>(phase / timing.cycleFrames);
    if ((cycle + unit.id) % timing.moveEvery != 0) return std::nullopt;
    const double distanceLimit = unit.style == CombatStyle::Melee
        ? std::min(unit.reach, world.config.meleeAttackReach) + world.config.tileWidth * 0.75
        : unit.reach;
    if (battleDistance2d(unit.position, target.position) > distanceLimit)
    {
        return std::nullopt;
    }

    auto away = unit.position - target.position;
    away.z = 0;
    away = unitVector(away);
    const int side = deterministicSide(unit.id, cycle / timing.moveEvery);
    for (const double angle : { BattlePi / 4.0, BattlePi / 2.0, -BattlePi / 2.0 })
    {
        const auto direction = rotateBattlePoint(away, angle * side);
        const auto next = unit.position + direction * unit.speed;
        if (battleDistance2d(next, target.position) > distanceLimit
            || !terrain.segmentClear(unit.position, next)
            || !probeMoveInWorld(world, terrain, unit, next, false, reservations, false, false).canMove)
        {
            continue;
        }
        return moveDecision(unit, target, direction, next);
    }
    return std::nullopt;
}

std::optional<MovementDecision> trySpacingStep(const BattleMovementPlanInput& world,
                                               const BattleMovementTerrainLookup& terrain,
                                               const BattleUnitState& unit,
                                               const BattleUnitState& target,
                                               const FrameMovementReservationMap& reservations)
{
    const double reach = movementReach(world.config, unit);
    if (!unit.canRepositionDuringCooldown || unit.speed <= 0 || unit.position.z > 0
        || battleMovementTaXueUnstable(unit))
        return std::nullopt;

    // Only move when the whole group benefits. A small threshold lets a dense
    // formation settle instead of exchanging tiny improvements every frame.
    double bestCost = crowdingCost(world, unit.id, unit.position) - unit.speed * unit.speed;
    if (bestCost <= 0)
        return std::nullopt;

    static const auto directions = []
    {
        std::array<Pointf, 16> result;
        for (int i = 0; i < static_cast<int>(result.size()); ++i)
            result[i] = battleDirection(i * BattlePi / 8);
        return result;
    }();

    std::optional<MovementDecision> best;
    for (const auto direction : directions)
    {
        const auto next = unit.position + direction * unit.speed;
        if (distance2dSquared(next, target.position) > reach * reach)
            continue;
        const double cost = crowdingCost(world, unit.id, next);
        if (cost >= bestCost || !terrain.segmentClear(unit.position, next)
            || !probeMoveInWorld(world, terrain, unit, next, false, reservations, false, false).canMove)
            continue;

        bestCost = cost;
        best = moveDecision(unit, target, direction, next);
    }
    return best;
}

std::vector<Pointf> cooperativeYieldDirections(const BattleUnitState& unit,
                                               const BattleMovementYieldRequest& request)
{
    auto awayFromRequester = unit.position - request.requesterPosition;
    awayFromRequester.z = 0;
    if (awayFromRequester.norm() <= 0.01f)
    {
        return {};
    }
    awayFromRequester = unitVector(awayFromRequester);

    Pointf side{ -awayFromRequester.y, awayFromRequester.x, 0 };
    if (deterministicSide(unit.id, request.requesterUnitId) < 0)
    {
        side = -side;
    }

    return {
        side,
        -side,
        unitVector(side + awayFromRequester * 0.35f),
        unitVector(-side + awayFromRequester * 0.35f),
    };
}

double horizontalSpeed(Pointf velocity)
{
    return EuclidDis(velocity.x, velocity.y);
}

void pruneMovementReservations(BattleMovementPlanInput& world)
{
    for (auto it = world.movementReservations.begin(); it != world.movementReservations.end();)
    {
        const auto* unit = tryFindById(world.units, it->first);
        if (!unit || !unit->alive || it->second.expiresFrame <= world.frame)
        {
            it = world.movementReservations.erase(it);
            continue;
        }
        ++it;
    }
}

void pruneMovementYieldRequests(BattleMovementPlanInput& world)
{
    for (auto it = world.yieldRequests.begin(); it != world.yieldRequests.end();)
    {
        const auto* unit = tryFindById(world.units, it->first);
        const auto* requester = tryFindById(world.units, it->second.requesterUnitId);
        if (!unit || !unit->alive || !requester || !requester->alive || it->second.expiresFrame <= world.frame)
        {
            it = world.yieldRequests.erase(it);
            continue;
        }
        ++it;
    }
}

void pruneMovementDetourRequests(BattleMovementPlanInput& world)
{
    for (auto it = world.detourRequests.begin(); it != world.detourRequests.end();)
    {
        const auto* unit = tryFindById(world.units, it->first);
        const auto* target = tryFindById(world.units, it->second.targetId);
        if (!unit || !unit->alive || !target || !target->alive || it->second.expiresFrame <= world.frame)
        {
            it = world.detourRequests.erase(it);
            continue;
        }
        ++it;
    }
}

void clearMovementReservation(BattleMovementPlanInput& world, int unitId)
{
    world.movementReservations.erase(unitId);
}

void reserveMovementDestination(BattleMovementPlanInput& world,
                                const BattleUnitState& unit,
                                Pointf destination)
{
    if (world.config.reservationHorizonFrames <= 0 || battleMovementTaXueUnstable(unit))
    {
        clearMovementReservation(world, unit.id);
        return;
    }

    world.movementReservations[unit.id] = BattleMovementReservation{
        unit.id,
        destination,
        world.config.bodyRadius,
        world.frame + world.config.reservationHorizonFrames + 1,
    };
}

void reserveSameFrameDestination(const BattleUnitState& unit,
                                 Pointf destination,
                                 FrameMovementReservationMap& reservations)
{
    if (battleMovementTaXueUnstable(unit))
    {
        reservations.erase(unit.id);
        return;
    }
    reservations[unit.id] = destination;
}

void requestMovementYield(FrameMovementYieldRequestMap& requests,
                          const BattleMovementPlanInput& world,
                          const BattleUnitState& requester,
                          const BattleUnitState& blocker,
                          Pointf desired)
{
    if (blocker.team != requester.team || blocker.style != CombatStyle::Melee)
        return;

    requests[blocker.id] = BattleMovementYieldRequest{
        blocker.id,
        requester.id,
        requester.position,
        desired,
        world.frame + CooperativeYieldRequestFrames,
    };
}

// Check for room to pass at the blocker, not just at the next step. Otherwise
// a fighter can commit to the narrow pocket between an ally and a wall.
int routeFlankSide(const BattleMovementPlanInput& world,
                   const BattleMovementTerrainLookup& terrain,
                   const BattleUnitState& unit,
                   Pointf forward,
                   FrameMovementYieldRequestMap& requests)
{
    const auto next = unit.position + forward * unit.speed;
    const int tie = deterministicSide(unit.id, unit.assignedSlot);
    const Pointf lateral{-forward.y, forward.x, 0};
    for (const auto& other : world.units)
    {
        if (!other.alive || other.id == unit.id || battleMovementTaXueUnstable(other)
            || distance2dSquared(next, other.position) >= world.config.bodyRadius * world.config.bodyRadius)
            continue;
        requestMovementYield(requests, world, unit, other, next);
        const double offset = dot2d(unit.position - other.position, lateral);
        const int side = std::abs(offset) > 0.01 ? (offset > 0 ? 1 : -1) : tie;
        const auto clearance = lateral * (side * world.config.bodyRadius);
        if (!terrain.segmentClear(unit.position, other.position + clearance)
            && terrain.segmentClear(unit.position, other.position - clearance))
            return -side;
        return side;
    }
    return tie;
}

// In a body-width gap none of the sampled headings may fit. Center on the
// bisector of the two bodies and keep moving across it until clear.
std::optional<Pointf> gapDirection(std::span<const Pointf> neighbors, Pointf forward,
                                   double speed, const BattleMovementConfig& config)
{
    const double width = config.bodyRadius * 2;
    for (std::size_t i = 0; i < neighbors.size(); ++i)
    {
        for (std::size_t j = i + 1; j < neighbors.size(); ++j)
        {
            const auto span = neighbors[j] - neighbors[i];
            const double spanLength = span.norm();
            if (spanLength < width || spanLength > width + config.engagementDeadband)
                continue;
            const auto across = unitVector(span);
            const auto middle = (neighbors[i] + neighbors[j]) * 0.5;
            const double shift = dot2d(middle, across) / speed;
            if (std::abs(shift) >= 1 || middle.norm() > config.bodyRadius)
                continue;
            Pointf through{ -across.y, across.x, 0 };
            if (dot2d(through, forward) < 0)
                through = -through;
            if (dot2d(through, forward) > 0.25)
                return through * std::sqrt(1 - shift * shift) + across * shift;
        }
    }
    return std::nullopt;
}

// Score a short fan of steps before we touch another fighter. Hard collision checks
// still run for the chosen step. The extra clearance is only a preference in tight gaps.
void steerMeleeApproach(const BattleMovementPlanInput& world,
                        const BattleMovementTerrainLookup& terrain,
                        const BattleUnitState& unit,
                        const BattleUnitState& target,
                        Pointf desired,
                        std::pmr::vector<Pointf>& directions,
                        FrameMovementYieldRequestMap& yieldRequests)
{
    const auto forward = unitVector(target.position - unit.position);
    const auto aim = unitVector(desired - unit.position);
    const bool nearWall = terrain.blockedCellNear(unit.position, world.config.bodyRadius);
    const double spacing = nearWall ? world.config.bodyRadius : comfortableSpacing(world.config);
    const double lookahead = std::max(unit.speed, world.config.bodyRadius);
    std::pmr::vector<Pointf> neighbors(world.frameMemoryResource);
    for (const auto& other : world.units)
    {
        if (!other.alive || other.id == unit.id || other.id == target.id || battleMovementTaXueUnstable(other))
            continue;
        const auto delta = other.position - unit.position;
        if (dot2d(delta, delta) > (spacing + lookahead) * (spacing + lookahead))
            continue;
        neighbors.push_back(delta);
        if (delta.norm() < world.config.bodyRadius + unit.speed * 2.0
            && battleDistance2d(other.position, target.position) <= world.config.meleeAttackReach + world.config.engagementDeadband
            && dot2d(delta, forward) > 0
            && std::abs(delta.x * forward.y - delta.y * forward.x) < world.config.bodyRadius * 0.65)
        {
            requestMovementYield(yieldRequests, world, unit, other, target.position);
        }
    }
    if (neighbors.empty())
        return;

    const auto prior = world.detourRequests.find(unit.id);
    const bool committed = prior != world.detourRequests.end();
    const bool blocked = std::ranges::any_of(neighbors, [&](Pointf delta)
    {
        const double along = dot2d(delta, forward);
        return along > 0 && (delta - forward * std::min(along, lookahead)).norm() < world.config.bodyRadius;
    });
    const Pointf tangent{ forward.y, -forward.x, 0 };
    const int side = committed ? prior->second.side
        : std::abs(dot2d(aim, tangent)) > 0.01 ? (dot2d(aim, tangent) > 0 ? 1 : -1)
        : deterministicSide(unit.id, target.id);

    struct Step
    {
        Pointf direction;
        double score;
        int order;
    };
    std::array<Step, SteeringDirections> steps;
    for (int i = 0; i < static_cast<int>(steps.size()); ++i)
    {
        const auto direction = rotateBattlePoint(forward, i * BattlePi / (SteeringDirections / 2));
        double cost = 0;
        for (const auto delta : neighbors)
        {
            const double along = std::clamp(dot2d(delta, direction), unit.speed, lookahead);
            const double clearance = (delta - direction * along).norm();
            const double deficit = std::max(0.0, spacing - clearance) / world.config.engagementDeadband;
            const double weight = delta.norm() < world.config.bodyRadius + unit.speed ? 2.0 : 1.0;
            cost = std::max(cost, deficit * deficit * weight);
        }
        const double lateral = dot2d(direction, tangent) * side;
        const double score = dot2d(direction, aim) + (committed && blocked ? 1.4 : 0.05) * lateral - cost;
        steps[i] = { direction, score, i };
    }
    std::ranges::sort(steps, [](const Step& a, const Step& b)
    {
        return a.score == b.score ? a.order < b.order : a.score > b.score;
    });
    if (const auto gap = gapDirection(neighbors, forward, unit.speed, world.config))
        directions.push_back(*gap);
    for (const auto& step : steps)
        directions.push_back(step.direction);
}

void recordMovementDecision(BattleTickResult& result, const BattleUnitState& unit, MovementDecision decision)
{
    decision.unitId = unit.id;
    if (decision.action == MovementAction::Hold)
    {
        decision.velocity = unit.velocity;
        decision.destination = unit.position;
    }
    decision.targetId = unit.targetId;
    decision.slot = unit.assignedSlot;
    decision.slotSwitchCooldownRemaining = unit.slotSwitchCooldownRemaining;
    decision.dashFramesRemaining = unit.dashFramesRemaining;
    decision.dashCooldownRemaining = unit.dashCooldownRemaining;
    decision.movementDashSpreadFramesRemaining = unit.movementDashSpreadFramesRemaining;
    decision.postDashRetreatFramesRemaining = unit.postDashRetreatFramesRemaining;
    decision.postDashChaosFramesRemaining = unit.postDashChaosFramesRemaining;
    decision.knockbackFramesRemaining = unit.knockbackFramesRemaining;
    decision.knockbackControlFramesRemaining = unit.knockbackControlFramesRemaining;
    result.decisions[unit.id] = std::move(decision);
}

MoveProbe probeMoveInWorld(const BattleMovementPlanInput& world,
                           const BattleMovementTerrainLookup& terrain,
                           const BattleUnitState& unit,
                           Pointf nextPosition,
                           bool ignoreUnits,
                           const FrameMovementReservationMap& reservations,
                           bool ignoreReservations = false,
                           bool allowSoftReservations = true)
{
    if (!terrain.allows(nextPosition))
    {
        return { false, MoveBlockReason::Wall, -1 };
    }
    if (!ignoreReservations && reservationConflicts(world, unit, nextPosition, reservations))
    {
        return { false, MoveBlockReason::Reservation, -1 };
    }
    if (!ignoreReservations && !allowSoftReservations && softReservationConflicts(world, unit, nextPosition))
    {
        return { false, MoveBlockReason::Reservation, -1 };
    }
    if (!ignoreUnits)
    {
        for (const auto& other : world.units)
        {
            if (!other.alive || other.id == unit.id)
            {
                continue;
            }
            if (battleDistance2d(nextPosition, other.position) >= world.config.bodyRadius)
            {
                continue;
            }
            const double currentDistance = battleDistance2d(unit.position, other.position);
            const double nextDistance = battleDistance2d(nextPosition, other.position);
            if (currentDistance < nextDistance)
            {
                continue;
            }
            return {
                false,
                other.team == unit.team ? MoveBlockReason::Ally : MoveBlockReason::Enemy,
                other.id,
            };
        }
    }
    return { true, MoveBlockReason::None, -1 };
}

std::optional<MovementDecision> tryCooperativeYield(const BattleMovementPlanInput& world,
                                                     const BattleMovementTerrainLookup& terrain,
                                                     const BattleUnitState& unit,
                                                     const BattleUnitState& target,
                                                     bool canCastFromHere,
                                                     const FrameMovementReservationMap& reservations)
{
    const auto request = world.yieldRequests.find(unit.id);
    const double reach = movementReach(world.config, unit);
    const bool inRange = battleDistance2d(unit.position, target.position) <= reach;
    if (request == world.yieldRequests.end() || unit.style != CombatStyle::Melee || unit.speed <= 0.0
        || canCastFromHere || (inRange && !unit.canRepositionDuringCooldown))
    {
        return std::nullopt;
    }

    for (auto direction : cooperativeYieldDirections(unit, request->second))
    {
        auto next = unit.position + direction * unit.speed;
        if (inRange && battleDistance2d(next, target.position) > reach)
            continue;
        auto probe = probeMoveInWorld(world, terrain, unit, next, false, reservations, false, false);
        if (!probe.canMove)
        {
            continue;
        }

        return moveDecision(unit, target, direction, next);
    }

    return std::nullopt;
}


std::optional<MovementDecision> chooseDash(const BattleMovementPlanInput& world,
                                           const BattleMovementTerrainLookup& terrain,
                                           const BattleUnitState& unit,
                                           const BattleUnitState& target,
                                           Pointf direction,
                                           const FrameMovementReservationMap& reservations,
                                           bool ignoreReservations,
                                           bool allowSoftReservations);

std::optional<MovementDecision> chooseDashByDistance(const BattleMovementPlanInput& world,
                                                     const BattleMovementTerrainLookup& terrain,
                                                     const BattleUnitState& unit,
                                                     const BattleUnitState& target,
                                                     Pointf direction,
                                                     double minDistance,
                                                     double maxDistance,
                                                     const FrameMovementReservationMap& reservations,
                                                     bool ignoreReservations,
                                                     bool allowSoftReservations)
{
    if (unit.dashCooldownRemaining > 0 || direction.norm() <= 0.01f)
    {
        return std::nullopt;
    }
    direction = unitVector(direction);

    if (maxDistance <= world.config.engagementDeadband)
    {
        return std::nullopt;
    }
    minDistance = std::min(minDistance, maxDistance);

    for (double dashDistance = maxDistance; dashDistance >= minDistance; dashDistance -= world.config.engagementDeadband)
    {
        auto landing = unit.position + direction * dashDistance;
        if (!terrain.segmentClear(unit.position, landing))
        {
            continue;
        }
        auto probe = probeMoveInWorld(
            world,
            terrain,
            unit,
            landing,
            unit.taXue,
            reservations,
            ignoreReservations,
            allowSoftReservations);
        if (probe.canMove)
        {
            MovementDecision decision;
            decision.unitId = unit.id;
            decision.action = MovementAction::Dash;
            decision.targetId = target.id;
            decision.velocity = direction * (dashDistance / std::max(1, world.config.dashFrames));
            decision.destination = landing;
            decision.dashDistance = dashDistance;
            decision.slot = unit.assignedSlot;
            return decision;
        }
    }
    return std::nullopt;
}

double normalDashDistanceFor(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    return std::max(
        unit.speed * world.config.dashFrames,
        unit.speed * world.config.dashFrames * world.config.movementDashDistanceMultiplier);
}

double minimumDashDistanceFor(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    return unit.taXue
        ? std::max(world.config.tileWidth * 2.0, unit.speed * world.config.dashFrames)
        : unit.speed * world.config.dashFrames;
}

double allowedDashDistanceFor(const BattleMovementPlanInput& world, const BattleUnitState& unit)
{
    const double normalDashDistance = normalDashDistanceFor(world, unit);
    return unit.taXue
        ? world.config.maxDashDistance
        : std::min(world.config.maxDashDistance, normalDashDistance);
}

std::optional<MovementDecision> chooseDash(const BattleMovementPlanInput& world,
                                           const BattleMovementTerrainLookup& terrain,
                                           const BattleUnitState& unit,
                                           const BattleUnitState& target,
                                           Pointf direction,
                                           const FrameMovementReservationMap& reservations,
                                           bool ignoreReservations,
                                           bool allowSoftReservations)
{

    const double targetDistance = battleDistance2d(unit.position, target.position);
    const double usefulGap = targetDistance - movementReach(world.config, unit) + world.config.engagementDeadband;
    double minDistance = minimumDashDistanceFor(world, unit);
    double allowedDashDistance = allowedDashDistanceFor(world, unit);
    double maxDistance = std::min(allowedDashDistance, usefulGap);
    return chooseDashByDistance(
        world,
        terrain,
        unit,
        target,
        direction,
        minDistance,
        maxDistance,
        reservations,
        ignoreReservations,
        allowSoftReservations);
}

std::optional<MovementDecision> chooseRetreatDash(const BattleMovementPlanInput& world,
                                                  const BattleMovementTerrainLookup& terrain,
                                                  const BattleUnitState& unit,
                                                  const BattleUnitState& target,
                                                  Pointf direction,
                                                  const FrameMovementReservationMap& reservations,
                                                  bool ignoreReservations,
                                                  bool allowSoftReservations)
{
    return chooseDashByDistance(
        world,
        terrain,
        unit,
        target,
        direction,
        minimumDashDistanceFor(world, unit),
        allowedDashDistanceFor(world, unit),
        reservations,
        ignoreReservations,
        allowSoftReservations);
}

std::optional<MovementDecision> chooseDashWithSoftFallback(const BattleMovementPlanInput& world,
                                                           const BattleMovementTerrainLookup& terrain,
                                                           const BattleUnitState& unit,
                                                           const BattleUnitState& target,
                                                           Pointf direction,
                                                           const FrameMovementReservationMap& reservations,
                                                           bool ignoreReservations)
{
    if (ignoreReservations)
    {
        return chooseDash(world, terrain, unit, target, direction, reservations, true, true);
    }
    if (auto dash = chooseDash(world, terrain, unit, target, direction, reservations, false, false))
    {
        return dash;
    }
    return chooseDash(world, terrain, unit, target, direction, reservations, false, true);
}

std::optional<MovementDecision> chooseRetreatDashWithSoftFallback(const BattleMovementPlanInput& world,
                                                                  const BattleMovementTerrainLookup& terrain,
                                                                  const BattleUnitState& unit,
                                                                  const BattleUnitState& target,
                                                                  Pointf direction,
                                                                  const FrameMovementReservationMap& reservations,
                                                                  bool ignoreReservations)
{
    if (ignoreReservations)
    {
        return chooseRetreatDash(world, terrain, unit, target, direction, reservations, true, true);
    }
    if (auto dash = chooseRetreatDash(world, terrain, unit, target, direction, reservations, false, false))
    {
        return dash;
    }
    return chooseRetreatDash(world, terrain, unit, target, direction, reservations, false, true);
}

Pointf meleeChaosDesiredPosition(const BattleMovementPlanInput& world,
                                 const BattleUnitState& unit,
                                 const BattleUnitState& target)
{
    auto away = unit.position - target.position;
    if (away.norm() <= 0.01f)
    {
        away = { 1.0f, 0.0f, 0.0f };
    }
    away = unitVector(away);
    Pointf side{ -away.y, away.x, 0 };
    side = side * static_cast<float>(deterministicSide(unit.id, unit.assignedSlot));
    return unit.position
        + side * static_cast<float>(world.config.tileWidth * 2.0)
        + away * static_cast<float>(world.config.tileWidth * 1.5);
}

Pointf rangedPeelDashDirection(const BattleMovementPlanInput& world,
                               const BattleUnitState& unit,
                               const BattleUnitState& target)
{
    auto away = unit.position - target.position;
    if (away.norm() <= 0.01f)
    {
        away = { static_cast<float>(deterministicSide(unit.id, unit.assignedSlot + world.frame)), 0.0f, 0.0f };
    }
    away = unitVector(away);
    Pointf side{ -away.y, away.x, 0 };
    side = side * static_cast<float>(0.35 * deterministicSide(unit.id, world.frame + unit.assignedSlot));
    return unitVector(away + side);
}

void recordEvent(std::pmr::vector<BattleEvent>& events,
                 BattleEventType type,
                 const BattleUnitState& unit,
                 const MovementDecision& decision)
{
    BattleEvent event;
    event.type = type;
    event.unitId = unit.id;
    event.targetId = decision.targetId;
    event.blockerId = decision.blockerId;
    event.slot = decision.slot;
    event.from = unit.position;
    event.to = decision.destination;
    event.value = decision.dashDistance;
    events.push_back(event);
}

void applyPlannedMove(BattleMovementPlanInput& world,
                      BattleTickResult& result,
                      BattleUnitState& unit,
                      FrameMovementReservationMap& reservations,
                      MovementDecision planned,
                      MovementDecision& decision)
{
    assert(planned.action == MovementAction::Move);
    decision = std::move(planned);
    unit.position = decision.destination;
    unit.velocity = decision.velocity;
    reserveSameFrameDestination(unit, decision.destination, reservations);
    reserveMovementDestination(world, unit, decision.destination);
    recordEvent(result.events, BattleEventType::Movement, unit, decision);
}

}  // namespace

BattleMovementTerrainLayout makeBattleMovementTerrainLayout(
    const BattleTerrainGrid& terrain,
    double tileWidth)
{
    BattleMovementTerrainLayout layout;
    layout.coordCount = terrainGridCoordCount(terrain);
    if (terrain.empty() || (layout.coordCount > 0 && !terrain.hasPositions()))
    {
        layout.type = BattleMovementTerrainLayoutType::Empty;
        return layout;
    }
    if (layout.coordCount <= 0 || tileWidth <= 0.0)
    {
        layout.type = BattleMovementTerrainLayoutType::Scan;
        return layout;
    }

    layout.cartesianOrigin = terrain.cell(0, 0).position;
    if (matchesIsometricTerrainGrid(terrain, layout.coordCount, tileWidth))
    {
        layout.type = BattleMovementTerrainLayoutType::Isometric;
    }
    else if (matchesCartesianTerrainGrid(
                 terrain,
                 layout.coordCount,
                 tileWidth,
                 layout.cartesianOrigin))
    {
        layout.type = BattleMovementTerrainLayoutType::Cartesian;
    }
    else
    {
        layout.type = BattleMovementTerrainLayoutType::Scan;
    }
    return layout;
}


bool battleMovementTaXueUnstable(const BattleUnitState& unit)
{
    constexpr double StopThreshold = 0.1;
    return unit.taXue
        && (unit.dashFramesRemaining > 0
            || unit.movementDashSpreadFramesRemaining > 0
            || unit.postDashRetreatFramesRemaining > 0
            || unit.postDashChaosFramesRemaining > 0
            || horizontalSpeed(unit.velocity) > StopThreshold);
}

bool battleMovementTaXueUnstable(bool taXue, const BattleMovementPhysicsState& physics)
{
    constexpr double StopThreshold = 0.1;
    return taXue
        && (physics.movementDashFrames > 0
            || physics.movementDashSpreadFrames > 0
            || physics.postDashRetreatFrames > 0
            || physics.postDashChaosFrames > 0
            || horizontalSpeed(physics.velocity) > StopThreshold);
}


BattleMovementPlanner::BattleMovementPlanner(BattleMovementPlanInput world)
    : world_(std::move(world))
{
    if (!world_.pathState)
    {
        world_.pathState = &localPathState_;
    }
}


MoveProbe BattleMovementPlanner::probeMove(const BattleUnitState& unit,
                                           Pointf nextPosition,
                                           bool ignoreUnits,
                                           const std::map<int, Pointf>& reservations) const
{
    const BattleMovementTerrainLookup terrain(world_);
    FrameMovementReservationMap frameReservations(world_.frameMemoryResource);
    frameReservations.insert(reservations.begin(), reservations.end());
    return probeMoveInWorld(world_, terrain, unit, nextPosition, ignoreUnits, frameReservations);
}

BattleTickResult BattleMovementPlanner::tick()
{
    assert(world_.config.tileWidth > 0.0);
    assert(world_.config.reservationHorizonFrames >= 0);
    assert(world_.config.dashFrames > 0);
    assert(world_.config.dashCooldownFrames >= 0);
    assert(world_.config.slotSwitchCooldownFrames >= 0);
    assert(world_.config.bodyRadius > 0.0);
    assert(world_.config.engagementDeadband > 0.0);
    assert(world_.config.engagementArriveDistance > 0.0);
    assert(world_.config.meleeAttackReach > 0.0);
    assert(world_.config.meleeLocalTargetRadius > 0.0);
    assert(world_.config.maxDashDistance > 0.0);
    assert(world_.config.maxRangedReach > 0.0);
    assert(world_.config.movementDashDistanceMultiplier > 0.0);

    BattleTickResult result(world_.frameMemoryResource);
    result.frame = world_.frame;
    pruneMovementReservations(world_);
    pruneMovementYieldRequests(world_);
    pruneMovementDetourRequests(world_);
    const BattleMovementTerrainLookup terrain(world_);
    FrameMovementReservationMap reservations(world_.frameMemoryResource);
    FrameMovementYieldRequestMap pendingYieldRequests(world_.frameMemoryResource);
    std::pmr::vector<Pointf> approachClaims(world_.frameMemoryResource);
    approachClaims.reserve(world_.units.size());

    std::pmr::map<int, int> livingTeamSizes(world_.frameMemoryResource);
    for (const auto& unit : world_.units)
    {
        if (unit.alive)
        {
            ++livingTeamSizes[unit.team];
        }
    }
    const bool skirmish = livingTeamSizes.size() == 2
        && std::ranges::any_of(livingTeamSizes, [](const auto& entry) { return entry.second == 1; });

    for (int unitId : movementOrder(world_))
    {
        auto* unit = &requireById(world_.units, unitId);
        if (!unit->alive)
        {
            clearMovementReservation(world_, unit->id);
            continue;
        }

        MovementDecision decision;
        decision.unitId = unit->id;
        decision.slot = unit->assignedSlot;

        if (unit->postDashRetreatFramesRemaining > 0)
        {
            clearMovementReservation(world_, unit->id);
            decision.destination = unit->position;
            recordMovementDecision(result, *unit, decision);
            continue;
        }

        if (unit->knockbackFramesRemaining > 0 || unit->knockbackControlFramesRemaining > 0)
        {
            clearMovementReservation(world_, unit->id);
            decision.destination = unit->position;
            recordMovementDecision(result, *unit, decision);
            continue;
        }

        if (unit->slotSwitchCooldownRemaining > 0)
        {
            unit->slotSwitchCooldownRemaining--;
        }

        if (unit->physicsStep == MovementPhysicsStep::Pending && unit->dashCooldownRemaining > 0)
            --unit->dashCooldownRemaining;

        // The runtime already integrated this dash, including its final step.
        // Standalone plans integrate below when there is no physics snapshot.
        if (unit->physicsStep == MovementPhysicsStep::MovementDash)
        {
            decision.action = MovementAction::Dash;
            decision.destination = unit->position;
            if (unit->dashFramesRemaining > 0)
                decision.velocity = unit->velocity;
            else
                recordEvent(result.events, BattleEventType::DashEnd, *unit, decision);
            recordMovementDecision(result, *unit, decision);
            continue;
        }
        if (unit->dashFramesRemaining > 0)
        {
            auto next = unit->position + unit->velocity;
            auto probe = terrain.segmentClear(unit->position, next)
                ? probeMoveInWorld(world_, terrain, *unit, next, true, reservations, true, true)
                : MoveProbe{ false, MoveBlockReason::Wall, -1 };
            if (probe.canMove)
            {
                decision.action = MovementAction::Dash;
                decision.velocity = unit->velocity;
                decision.destination = next;
                recordEvent(result.events, BattleEventType::Movement, *unit, decision);
                unit->position = next;
                unit->dashFramesRemaining--;
            }
            else
            {
                unit->velocity = {};
                unit->dashFramesRemaining = 0;
                decision.blockReason = probe.reason;
                decision.blockerId = probe.blockerId;
                if (probe.reason == MoveBlockReason::Wall)
                {
                    recordEvent(result.events, BattleEventType::BlockedByWall, *unit, decision);
                }
            }
            if (probe.canMove && unit->dashFramesRemaining <= 0)
            {
                decision.velocity = {};
                recordEvent(result.events, BattleEventType::DashEnd, *unit, decision);
            }
            recordMovementDecision(result, *unit, decision);
            continue;
        }

        const auto nearest = nearestEnemy(world_, *unit);
        const auto* target = nearest.unit;
        if (!target)
        {
            clearMovementReservation(world_, unit->id);
            recordMovementDecision(result, *unit, decision);
            continue;
        }

        if (unit->targetId != target->id)
        {
            // The committed flank is relative to the previous opponent.
            world_.detourRequests.erase(unit->id);
            unit->targetId = target->id;
        }
        decision.targetId = target->id;
        double targetDistance = nearest.distance;
        const bool bodyConflict = bodyConflicts(world_, *unit);
        const bool meleeChaosActive = unit->style == CombatStyle::Melee
            && unit->postDashChaosFramesRemaining > 0;
        const auto commitPlannedDash = [&](const MovementDecision& dash,
                                           int dashCooldownFrames,
                                           bool clearChaos = false)
        {
            decision = dash;
            unit->velocity = decision.velocity;
            unit->dashFramesRemaining = world_.config.dashFrames;
            unit->dashCooldownRemaining = dashCooldownFrames;
            if (clearChaos)
            {
                unit->postDashChaosFramesRemaining = 0;
            }
            reserveSameFrameDestination(*unit, decision.destination, reservations);
            reserveMovementDestination(world_, *unit, decision.destination);
            recordEvent(result.events, BattleEventType::DashStart, *unit, decision);
            // The landing is reserved now. Velocity covers the distance over the next dashFrames ticks.
            decision.destination = unit->position;
        };

        if (unit->taXue
            && unit->style == CombatStyle::Ranged
            && unit->canAttack
            && unit->dashCooldownRemaining <= 0
            && unit->reach > 0.0
            && targetDistance <= unit->reach * 0.65)
        {
            auto dash = chooseRetreatDashWithSoftFallback(
                world_,
                terrain,
                *unit,
                *target,
                rangedPeelDashDirection(world_, *unit, *target),
                reservations,
                true);
            if (dash)
            {
                commitPlannedDash(*dash, world_.config.dashCooldownFrames);
                recordMovementDecision(result, *unit, decision);
                continue;
            }
        }

        if (unit->taXue
            && meleeChaosActive
            && unit->dashCooldownRemaining <= 0)
        {
            auto dash = chooseRetreatDashWithSoftFallback(
                world_,
                terrain,
                *unit,
                *target,
                meleeChaosDesiredPosition(world_, *unit, *target) - unit->position,
                reservations,
                true);
            if (dash)
            {
                commitPlannedDash(*dash, world_.config.dashCooldownFrames, true);
                recordMovementDecision(result, *unit, decision);
                continue;
            }
        }

        const bool inRange = targetDistance <= movementReach(world_.config, *unit);
        const bool canCastFromHere = unit->canAttack && inRange;
        if (meleeChaosActive)
        {
            --unit->postDashChaosFramesRemaining;
        }
        if (!meleeChaosActive && !bodyConflict)
        {
            auto step = tryCooperativeYield(world_, terrain, *unit, *target, canCastFromHere, reservations);
            if (!step && !canCastFromHere && inRange)
                step = trySpacingStep(world_, terrain, *unit, *target, reservations);
            if (!step && skirmish)
                step = trySkirmishStep(world_, terrain, *unit, *target, reservations);
            if (step)
            {
                applyPlannedMove(world_, result, *unit, reservations, *step, decision);
                recordMovementDecision(result, *unit, decision);
                continue;
            }
            if (inRange)
            {
                decision.action = MovementAction::AttackReady;
                decision.destination = unit->position;
                unit->velocity = {};
                clearMovementReservation(world_, unit->id);
                recordEvent(result.events, BattleEventType::AttackReady, *unit, decision);
                recordMovementDecision(result, *unit, decision);
                continue;
            }
        }

        const bool unstable = battleMovementTaXueUnstable(*unit);
        const bool approaching = unit->speed > 0 && !meleeChaosActive && !bodyConflict && !unstable && !inRange;
        Pointf desired = target->position;
        if (meleeChaosActive)
            desired = meleeChaosDesiredPosition(world_, *unit, *target);
        else if (unit->style == CombatStyle::Ranged || bodyConflict)
            desired = combatSlotPosition(world_, *unit, *target, unit->assignedSlot);

        const bool directRoute = terrain.segmentClear(unit->position, desired);
        const bool meleeApproach = approaching && unit->style == CombatStyle::Melee && directRoute;
        if (meleeApproach)
            desired = meleeApproachPosition(world_, terrain, *unit, *target, approachClaims);

        // Center sidesteps and any dash on the route through walkable terrain.
        auto approach = desired - unit->position;
        if (!directRoute)
        {
            if (auto pathDirection = terrainPathDirection(world_, terrain, *unit, desired))
                approach = *pathDirection;
        }

        const bool shouldPlanDash = unit->dashCooldownRemaining <= 0
            && !meleeChaosActive
            && (unit->taXue
                ? targetDistance > world_.config.meleeAttackReach * 1.1
                : targetDistance > (unit->style == CombatStyle::Melee
                    ? world_.config.meleeLocalTargetRadius
                    : unit->reach + world_.config.tileWidth * 2.0));
        if (shouldPlanDash)
        {
            auto dash = chooseDashWithSoftFallback(
                world_,
                terrain,
                *unit,
                *target,
                approach,
                reservations,
                unit->taXue);
            if (dash)
            {
                commitPlannedDash(
                    *dash,
                    unit->taXue
                        ? std::max(world_.config.dashFrames, world_.config.dashCooldownFrames / 2)
                        : world_.config.dashCooldownFrames);
                recordMovementDecision(result, *unit, decision);
                continue;
            }
        }

        std::pmr::vector<Pointf> directions(world_.frameMemoryResource);
        directions.reserve(SteeringDirections + 1);
        if (meleeApproach)
        {
            steerMeleeApproach(world_, terrain, *unit, *target, desired, directions, pendingYieldRequests);
        }
        if (directions.empty())
        {
            const auto forward = unitVector(approach.norm() > 0.01f ? approach : target->position - unit->position);
            const int side = approaching && !meleeApproach
                ? routeFlankSide(world_, terrain, *unit, forward, pendingYieldRequests)
                : deterministicSide(unit->id, unit->assignedSlot);
            appendApproachDirections(directions, forward, side);
        }
        if (bodyConflict)
        {
            if (auto separationDirection = bodySeparationDirection(world_, *unit))
            {
                directions.insert(directions.begin(), *separationDirection);
            }
        }
        MoveProbe primaryProbe;
        const auto tryProbeDirections = [&](bool allowSoftReservations)
        {
            for (std::size_t i = 0; i < directions.size(); ++i)
            {
                const auto direction = directions[i];
                auto next = unit->position + direction * unit->speed;
                auto probe = probeMoveInWorld(
                    world_,
                    terrain,
                    *unit,
                    next,
                    unstable,
                    reservations,
                    unstable,
                    allowSoftReservations);
                // The last sidestep might hit a wall unrelated to the actual obstruction.
                if (i == 0)
                    primaryProbe = probe;
                if (!probe.canMove)
                {
                    continue;
                }
                applyPlannedMove(
                    world_,
                    result,
                    *unit,
                    reservations,
                    moveDecision(*unit, *target, direction, next),
                    decision);
                return true;
            }
            return false;
        };

        bool moved = tryProbeDirections(false) || (!unstable && tryProbeDirections(true));

        if (moved && meleeApproach)
        {
            const auto outward = unitVector(unit->position - target->position);
            const auto direction = unitVector(decision.velocity);
            const double turn = outward.x * direction.y - outward.y * direction.x;
            if (std::abs(turn) > 0.7)
            {
                auto& detour = world_.detourRequests[unit->id];
                if (detour.side == 0)
                    detour.side = turn > 0 ? 1 : -1;
                detour.targetId = target->id;
                detour.expiresFrame = world_.frame + DetourCommitFrames;
            }
        }

        if (!moved)
        {
            decision.blockReason = primaryProbe.reason;
            decision.blockerId = primaryProbe.blockerId;
            if (primaryProbe.reason == MoveBlockReason::Ally || primaryProbe.reason == MoveBlockReason::Reservation)
            {
                if (unit->slotSwitchCooldownRemaining <= 0)
                {
                    int oldSlot = unit->assignedSlot;
                    unit->assignedSlot += deterministicSide(unit->id, unit->assignedSlot);
                    unit->assignedSlot = std::clamp(unit->assignedSlot, -4, 4);
                    unit->slotSwitchCooldownRemaining = world_.config.slotSwitchCooldownFrames;
                    decision.slot = unit->assignedSlot;
                    if (unit->assignedSlot != oldSlot)
                    {
                        recordEvent(result.events, BattleEventType::SlotChanged, *unit, decision);
                    }
                }

                auto dash = chooseDashWithSoftFallback(
                    world_,
                    terrain,
                    *unit,
                    *target,
                    approach,
                    reservations,
                    unit->taXue);
                if (dash)
                {
                    commitPlannedDash(*dash, world_.config.dashCooldownFrames);
                    moved = true;
                }
                else
                {
                    recordEvent(result.events, BattleEventType::BlockedByAlly, *unit, decision);
                }
            }
            else if (primaryProbe.reason == MoveBlockReason::Wall)
            {
                recordEvent(result.events, BattleEventType::BlockedByWall, *unit, decision);
            }
        }

        if (!moved && decision.action == MovementAction::Hold)
        {
            unit->velocity = { 0, 0, 0 };
            clearMovementReservation(world_, unit->id);
        }
        recordMovementDecision(result, *unit, decision);
    }

    for (const auto& [unitId, request] : pendingYieldRequests)
    {
        world_.yieldRequests[unitId] = request;
    }

    world_.frame++;
    result.frame = world_.frame;
    result.movementReservations = std::move(world_.movementReservations);
    result.yieldRequests = std::move(world_.yieldRequests);
    result.detourRequests = std::move(world_.detourRequests);
    return result;
}

}  // namespace KysChess::Battle
