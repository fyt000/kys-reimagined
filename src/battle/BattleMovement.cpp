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

struct MovementFrame
{
    BattleMovementState& state;
    std::span<BattleMovementUnit> units;
    std::pmr::memory_resource* memory;
    const BattleMovementConfig& config = state.config;
    const BattleTerrainGrid& grid = state.terrain;
    const int frame = state.frame;

    bool empty() const
    {
        return grid.empty() || (grid.coordCount > 0 && !grid.hasPositions());
    }

    std::optional<Point> cellCoordsFor(Pointf position) const
    {
        if (grid.coordCount <= 0) return std::nullopt;
        const auto cell = battleIsometricGridPosition(position, grid.coordCount, config.tileWidth);
        if (!grid.inBounds(cell.x, cell.y)) return std::nullopt;
        return cell;
    }

    bool allows(Pointf position) const
    {
        if (empty()) return true;
        const double limit = std::max(1.0, config.tileWidth * 1.5);
        if (const auto coords = cellCoordsFor(position))
        {
            const auto& cell = grid.cell(coords->x, coords->y);
            if (distance2dSquared(position, cell.position) <= limit * limit)
                return cell.walkable;
        }
        // Outside the board projection the closest edge cell can still be within reach.
        const BattleTerrainCell* nearest = nullptr;
        double nearestDistance = std::numeric_limits<double>::max();
        for (const auto& cell : grid.cells)
        {
            const auto distance = distance2dSquared(position, cell.position);
            if (distance < nearestDistance)
            {
                nearest = &cell;
                nearestDistance = distance;
            }
        }
        return nearestDistance <= limit * limit && nearest->walkable;
    }

    bool segmentClear(Pointf from, Pointf to) const
    {
        if (empty()) return true;
        const auto delta = to - from;
        if (delta.norm() <= 0.01) return allows(to);
        const int steps = std::max(1, battleTravelFrames3d(from, to, std::max(1.0, config.engagementDeadband)));
        for (int step = 1; step <= steps; ++step)
            if (!allows(from + delta * (static_cast<double>(step) / steps))) return false;
        return true;
    }

    bool blockedCellNear(Pointf position, double radius) const
    {
        if (empty()) return false;
        const auto nearWall = [&](const BattleTerrainCell& cell)
        {
            return !cell.walkable && distance2dSquared(position, cell.position) < radius * radius;
        };
        const auto coords = cellCoordsFor(position);
        if (!coords) return std::ranges::any_of(grid.cells, nearWall);
        const int reach = battleTravelFrames2d({}, {static_cast<float>(radius), 0}, std::max(1.0, config.tileWidth)) + 2;
        const int maxX = std::min(grid.coordCount - 1, coords->x + reach);
        const int maxY = std::min(grid.coordCount - 1, coords->y + reach);
        for (int x = std::max(0, coords->x - reach); x <= maxX; ++x)
            for (int y = std::max(0, coords->y - reach); y <= maxY; ++y)
                if (nearWall(grid.cell(x, y))) return true;
        return false;
    }
};

bool unstable(const BattleMovementUnit& unit)
{
    return battleMovementTaXueUnstable(unit.taXue, unit.motion);
}

double movementReach(const BattleMovementConfig& config, const BattleMovementUnit& unit)
{
    if (unit.style == CombatStyle::Ranged)
        return unit.reach;
    return unit.reach > 0.0 ? std::min(unit.reach, config.meleeAttackReach) : config.meleeAttackReach;
}

struct NearestEnemyResult
{
    const BattleMovementUnit* unit{};
    double distance = std::numeric_limits<double>::max();
    double distanceSquared = std::numeric_limits<double>::max();
};

NearestEnemyResult nearestEnemy(const MovementFrame& world, const BattleMovementUnit& unit)
{
    const BattleMovementUnit* best = nullptr;
    const BattleMovementUnit* current = nullptr;
    double bestDistanceSquared = std::numeric_limits<double>::max();
    for (const auto& other : world.units)
    {
        if (other.team == unit.team)
        {
            continue;
        }
        if (other.id == unit.agent.targetId)
            current = &other;
        const double candidateDistanceSquared = distance2dSquared(unit.motion.position, other.motion.position);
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
        const double currentDistance = battleDistance2d(unit.motion.position, current->motion.position);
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

auto movementOrder(MovementFrame& world)
{
    struct MovementOrderEntry
    {
        BattleMovementUnit* unit{};
        bool attackReady = false;
        double distanceSquared = std::numeric_limits<double>::max();
    };

    std::pmr::vector<MovementOrderEntry> entries(world.memory);
    entries.reserve(world.units.size());
    for (auto& unit : world.units)
    {
        const auto nearest = nearestEnemy(world, unit);
        const double reach = movementReach(world.config, unit);
        entries.push_back({
            &unit,
            nearest.unit && unit.canAttack && nearest.distanceSquared <= reach * reach,
            nearest.distanceSquared,
        });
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
            return lhs.unit->id < rhs.unit->id;
        });

    return entries;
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

std::optional<int> nearestWalkableTerrainCell(const MovementFrame& world, Pointf position)
{
    // On a regular grid the containing cell is already nearest. A desired
    // combat slot can be inside a wall, in which case search for open ground.
    const auto& grid = world.grid;
    if (const auto cell = world.cellCoordsFor(position); cell && grid.isWalkable(cell->x, cell->y))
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

std::optional<Pointf> nextTerrainPathWaypoint(MovementFrame& world,
                                              Pointf from,
                                              Pointf to)
{
    const auto& terrainGrid = world.grid;
    const auto& terrainCells = terrainGrid.cells;
    const int coordCount = world.grid.coordCount;
    if (coordCount <= 0)
    {
        return std::nullopt;
    }

    const auto start = nearestWalkableTerrainCell(world, from);
    const auto goal = nearestWalkableTerrainCell(world, to);
    if (!start || !goal || *start == *goal)
    {
        return std::nullopt;
    }

    auto& pathState = world.state.pathState;
    // A sidestep can change the first grid edge without changing the route.
    // Look past that edge, but only cut a corner if it is clear from the unit's actual position.
    const auto visibleWaypoint = [&](const BattleMovementPathState::FirstCells& cells) -> std::optional<Pointf>
    {
        for (const int cell : cells | std::views::reverse)
        {
            if (cell < 0) continue;
            const auto position = terrainCells[cell].position;
            if (cell == cells.front() || world.segmentClear(from, position))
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

std::optional<Pointf> terrainPathDirection(MovementFrame& world,
                                           const BattleMovementUnit& unit,
                                           Pointf desired)
{
    auto waypoint = nextTerrainPathWaypoint(world, unit.motion.position, desired);
    if (!waypoint)
    {
        return std::nullopt;
    }
    auto direction = *waypoint - unit.motion.position;
    if (direction.norm() <= 0.01f)
    {
        return std::nullopt;
    }
    return unitVector(direction);
}

Pointf combatSlotPosition(const MovementFrame& world,
                          const BattleMovementUnit& unit,
                          const BattleMovementUnit& target,
                          int slot)
{
    auto away = unit.motion.position - target.motion.position;
    if (away.norm() <= 0.01f)
    {
        double angle = (unit.id * 37 + slot * 53) * BattlePi / 180.0;
        away = battleDirection(angle);
    }
    away = unitVector(away);

    double radius = unit.style == CombatStyle::Ranged
        ? std::clamp(unit.reach - world.config.engagementDeadband, world.config.meleeAttackReach, world.config.maxRangedReach)
        : std::max(world.config.engagementArriveDistance, world.config.meleeAttackReach - world.config.engagementDeadband);
    return target.motion.position + rotateBattlePoint(away, combatSlotAngle(slot)) * radius;
}

// Claim a point on the edge of cast range. Closer fighters plan first, so reinforcements
// see both the occupied front line and the spaces that other arrivals are heading for.
Pointf meleeApproachPosition(const MovementFrame& world,
                             const BattleMovementUnit& unit,
                             const BattleMovementUnit& target,
                             std::pmr::vector<Pointf>& claims)
{
    const auto outward = unitVector(unit.motion.position - target.motion.position);
    const double radius = movementReach(world.config, unit) - std::min(unit.speed, world.config.engagementDeadband / 2);
    const double spacing = comfortableSpacing(world.config);
    int side = unit.agent.detourSide;
    if (!side) side = deterministicSide(unit.id, target.id);

    Pointf best = target.motion.position;
    double bestClearance = 0.0;
    // The far side would send the unit through the target. Re-evaluate as it rounds the flank.
    for (int i = 0; i <= 8; ++i)
    {
        const int offset = (i % 2 ? 1 : -1) * ((i + 1) / 2) * side;
        const auto position = target.motion.position + rotateBattlePoint(outward, offset * BattlePi / 8) * radius;
        double clearance = spacing * spacing;
        for (const auto& other : world.units)
        {
            if (other.id != unit.id)
                clearance = std::min(clearance, projectedSpacingSquared(position, other.motion.position));
        }
        for (const auto& claim : claims)
            clearance = std::min(clearance, projectedSpacingSquared(position, claim));
        if (clearance <= bestClearance || !world.segmentClear(unit.motion.position, position))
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

// A landing reserved earlier this frame is binding. Older claims are only
// preferences. Unstable Ta Xue movement still has to clear terrain.
enum class Avoidance { All, ThisFrame, TerrainOnly };

MoveBlockReason probeMove(const MovementFrame& world, const BattleMovementUnit& unit, Pointf next,
    Avoidance avoidance = Avoidance::All)
{
    if (!world.allows(next)) return MoveBlockReason::Wall;
    if (avoidance == Avoidance::TerrainOnly) return MoveBlockReason::None;

    const auto closesGap = [&](Pointf obstacle)
    {
        const double distance = battleDistance2d(next, obstacle);
        return distance < world.config.bodyRadius && distance <= battleDistance2d(unit.motion.position, obstacle);
    };
    for (const auto& other : world.units)
    {
        if (other.id == unit.id) continue;
        const auto& reservation = other.agent.reservation;
        if (reservation && (avoidance == Avoidance::All || reservation->frame == world.frame)
            && closesGap(reservation->position))
            return MoveBlockReason::Reservation;
    }
    for (const auto& other : world.units)
    {
        if (other.id != unit.id && closesGap(other.motion.position))
            return other.team == unit.team ? MoveBlockReason::Ally : MoveBlockReason::Enemy;
    }
    return MoveBlockReason::None;
}

void reserveDestination(const MovementFrame& world, BattleMovementUnit& unit, Pointf destination)
{
    if (unstable(unit))
        unit.agent.reservation.reset();
    else
        unit.agent.reservation = BattleMovementReservation{destination, world.frame};
}

void applyStep(const MovementFrame& world, BattleMovementUnit& unit, Pointf velocity)
{
    unit.action = MovementAction::Move;
    unit.motion.position += velocity;
    unit.motion.velocity = velocity;
    reserveDestination(world, unit, unit.motion.position);
}

bool bodyConflicts(const MovementFrame& world, const BattleMovementUnit& unit)
{
    for (const auto& other : world.units)
    {
        if (other.id == unit.id)
        {
            continue;
        }
        if (battleDistance2d(unit.motion.position, other.motion.position) < world.config.bodyRadius)
        {
            return true;
        }
    }
    return false;
}

std::optional<Pointf> bodySeparationDirection(const MovementFrame& world, const BattleMovementUnit& unit)
{
    Pointf direction;
    for (const auto& other : world.units)
    {
        if (other.id == unit.id)
        {
            continue;
        }
        const double distance = battleDistance2d(unit.motion.position, other.motion.position);
        if (distance >= world.config.bodyRadius)
        {
            continue;
        }
        auto away = unit.motion.position - other.motion.position;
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

double crowdingCost(const MovementFrame& world, int unitId, Pointf position)
{
    // Standing sprites and bars are taller than they are wide. Penalize their
    // projected overlap, including foes and allies fighting different targets.
    const double spacing = comfortableSpacing(world.config);
    const double height = spacing * 1.75;
    double cost = 0.0;
    for (const auto& other : world.units)
    {
        if (other.id == unitId || unstable(other))
            continue;
        const double overlapX = spacing - std::abs(position.x - other.motion.position.x);
        const double overlapY = height - std::abs(position.y - other.motion.position.y) * IsometricDepthScale;
        if (overlapX > 0 && overlapY > 0)
        {
            const double overlap = overlapX * overlapY / spacing;
            cost += overlap * overlap;
        }
    }
    return cost;
}

std::optional<Pointf> trySkirmishStep(
    const MovementFrame& world,
    const BattleMovementUnit& unit,
    const BattleMovementUnit& target)
{
    if (!unit.canRepositionDuringCooldown || unit.canAttack || unit.taXue
        || unit.speed <= 0.0 || unit.motion.position.z > 0.0f)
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
    if (battleDistance2d(unit.motion.position, target.motion.position) > distanceLimit)
    {
        return std::nullopt;
    }

    auto away = unit.motion.position - target.motion.position;
    away.z = 0;
    away = unitVector(away);
    const int side = deterministicSide(unit.id, cycle / timing.moveEvery);
    for (const double angle : { BattlePi / 4.0, BattlePi / 2.0, -BattlePi / 2.0 })
    {
        const auto direction = rotateBattlePoint(away, angle * side);
        const auto next = unit.motion.position + direction * unit.speed;
        if (battleDistance2d(next, target.motion.position) > distanceLimit
            || !world.segmentClear(unit.motion.position, next)
            || probeMove(world, unit, next) != MoveBlockReason::None)
        {
            continue;
        }
        return direction * unit.speed;
    }
    return std::nullopt;
}

std::optional<Pointf> trySpacingStep(const MovementFrame& world,
    const BattleMovementUnit& unit, const BattleMovementUnit& target)
{
    if (!unit.canRepositionDuringCooldown || unit.speed <= 0 || unit.motion.position.z > 0
        || unstable(unit))
        return std::nullopt;

    // Only move when the whole group benefits. A small threshold lets a dense
    // formation settle instead of exchanging tiny improvements every frame.
    double bestCost = crowdingCost(world, unit.id, unit.motion.position) - unit.speed * unit.speed;
    if (bestCost <= 0)
        return std::nullopt;

    static const auto directions = []
    {
        std::array<Pointf, 16> result;
        for (int i = 0; i < static_cast<int>(result.size()); ++i)
            result[i] = battleDirection(i * BattlePi / 8);
        return result;
    }();

    const double reach = movementReach(world.config, unit);
    const double currentDistanceSq = distance2dSquared(unit.motion.position, target.motion.position);
    std::optional<Pointf> best;
    for (const auto direction : directions)
    {
        const auto next = unit.motion.position + direction * unit.speed;
        const double nextDistanceSq = distance2dSquared(next, target.motion.position);
        // Ta Xue holds its gap during recovery, even when a slide landed on an ally.
        if (unit.taXue ? nextDistanceSq < currentDistanceSq : nextDistanceSq > reach * reach)
            continue;
        const double cost = crowdingCost(world, unit.id, next);
        if (cost >= bestCost || !world.segmentClear(unit.motion.position, next)
            || probeMove(world, unit, next) != MoveBlockReason::None)
            continue;

        bestCost = cost;
        best = direction * unit.speed;
    }
    return best;
}

std::optional<Pointf> tryCooperativeYield(const MovementFrame& world,
                                                     const BattleMovementUnit& unit,
                                                     const BattleMovementUnit& target,
                                                     bool canCastFromHere)
{
    const auto& request = unit.agent.yieldRequest;
    if (!request || unit.style != CombatStyle::Melee || unit.speed <= 0.0 || canCastFromHere)
        return std::nullopt;
    const double reach = movementReach(world.config, unit);
    const bool inRange = battleDistance2d(unit.motion.position, target.motion.position) <= reach;
    if (inRange && !unit.canRepositionDuringCooldown) return std::nullopt;

    auto away = unit.motion.position - request->requesterPosition;
    away.z = 0;
    if (away.norm() <= 0.01f) return std::nullopt;
    away = unitVector(away);
    Pointf side{-away.y, away.x, 0};
    if (deterministicSide(unit.id, request->requesterUnitId) < 0) side = -side;
    const std::array directions{side, -side, unitVector(side + away * .35f), unitVector(-side + away * .35f)};
    for (const auto direction : directions)
    {
        auto next = unit.motion.position + direction * unit.speed;
        if (inRange && battleDistance2d(next, target.motion.position) > reach)
            continue;
        if (probeMove(world, unit, next) != MoveBlockReason::None) continue;
        return direction * unit.speed;
    }

    return std::nullopt;
}

void requestMovementYield(const MovementFrame& world, const BattleMovementUnit& requester, BattleMovementUnit& blocker)
{
    if (blocker.team != requester.team || blocker.style != CombatStyle::Melee) return;
    blocker.pendingYield = BattleMovementYieldRequest{requester.id, requester.motion.position,
        world.frame + CooperativeYieldRequestFrames};
}

// Check for room to pass at the blocker, not just at the next step. Otherwise
// a fighter can commit to the narrow pocket between an ally and a wall.
int routeFlankSide(const MovementFrame& world,
                   const BattleMovementUnit& unit,
                   Pointf forward)
{
    const auto next = unit.motion.position + forward * unit.speed;
    const int tie = deterministicSide(unit.id, unit.agent.assignedSlot);
    const Pointf lateral{-forward.y, forward.x, 0};
    for (auto& other : world.units)
    {
        if (other.id == unit.id || unstable(other)
            || distance2dSquared(next, other.motion.position) >= world.config.bodyRadius * world.config.bodyRadius)
            continue;
        requestMovementYield(world, unit, other);
        const double offset = dot2d(unit.motion.position - other.motion.position, lateral);
        const int side = std::abs(offset) > 0.01 ? (offset > 0 ? 1 : -1) : tie;
        const auto clearance = lateral * (side * world.config.bodyRadius);
        if (!world.segmentClear(unit.motion.position, other.motion.position + clearance)
            && world.segmentClear(unit.motion.position, other.motion.position - clearance))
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
void steerMeleeApproach(const MovementFrame& world,
                        const BattleMovementUnit& unit,
                        const BattleMovementUnit& target,
                        Pointf desired,
                        std::pmr::vector<Pointf>& directions)
{
    const auto forward = unitVector(target.motion.position - unit.motion.position);
    const auto aim = unitVector(desired - unit.motion.position);
    const bool nearWall = world.blockedCellNear(unit.motion.position, world.config.bodyRadius);
    const double spacing = nearWall ? world.config.bodyRadius : comfortableSpacing(world.config);
    const double lookahead = std::max(unit.speed, world.config.bodyRadius);
    std::pmr::vector<Pointf> neighbors(world.memory);
    for (auto& other : world.units)
    {
        if (other.id == unit.id || other.id == target.id || unstable(other))
            continue;
        const auto delta = other.motion.position - unit.motion.position;
        if (dot2d(delta, delta) > (spacing + lookahead) * (spacing + lookahead))
            continue;
        neighbors.push_back(delta);
        if (delta.norm() < world.config.bodyRadius + unit.speed * 2.0
            && battleDistance2d(other.motion.position, target.motion.position) <= world.config.meleeAttackReach + world.config.engagementDeadband
            && dot2d(delta, forward) > 0
            && std::abs(delta.x * forward.y - delta.y * forward.x) < world.config.bodyRadius * 0.65)
        {
            requestMovementYield(world, unit, other);
        }
    }
    if (neighbors.empty())
        return;

    const bool committed = unit.agent.detourSide != 0;
    const bool blocked = std::ranges::any_of(neighbors, [&](Pointf delta)
    {
        const double along = dot2d(delta, forward);
        return along > 0 && (delta - forward * std::min(along, lookahead)).norm() < world.config.bodyRadius;
    });
    const Pointf tangent{ forward.y, -forward.x, 0 };
    const int side = committed ? unit.agent.detourSide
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

struct Dash
{
    Pointf velocity;
    Pointf landing;
};

std::optional<Dash> chooseDash(const MovementFrame& world, const BattleMovementUnit& unit,
    Pointf direction, double distanceLimit)
{
    if (unit.motion.movementDashCooldown > 0 || direction.norm() <= 0.01f) return std::nullopt;
    direction = unitVector(direction);

    const auto& config = world.config;
    const double walking = unit.speed * config.dashFrames;
    double maximum = std::min(config.maxDashDistance, distanceLimit);
    double minimum = walking;
    if (unit.taXue)
        minimum = std::max(minimum, config.tileWidth * 2.0);
    else
        maximum = std::min(maximum, std::max(walking, walking * config.movementDashDistanceMultiplier));
    if (maximum <= config.engagementDeadband) return std::nullopt;
    minimum = std::min(minimum, maximum);

    const auto tryLanding = [&](Avoidance avoidance) -> std::optional<Dash>
    {
        for (double distance = maximum; distance >= minimum; distance -= config.engagementDeadband)
        {
            const auto landing = unit.motion.position + direction * distance;
            if (world.segmentClear(unit.motion.position, landing)
                && probeMove(world, unit, landing, avoidance) == MoveBlockReason::None)
                return Dash{direction * (distance / config.dashFrames), landing};
        }
        return std::nullopt;
    };
    if (unit.taXue) return tryLanding(Avoidance::TerrainOnly);
    if (auto dash = tryLanding(Avoidance::All)) return dash;
    return tryLanding(Avoidance::ThisFrame);
}

void launchDash(const MovementFrame& world, BattleMovementUnit& unit, const Dash& dash, int cooldown)
{
    unit.action = MovementAction::Dash;
    unit.motion.velocity = dash.velocity;
    unit.motion.movementDashFrames = world.config.dashFrames;
    unit.motion.movementDashCooldown = cooldown;
    reserveDestination(world, unit, dash.landing);
}

Pointf rangedPeelDashDirection(const MovementFrame& world,
                               const BattleMovementUnit& unit,
                               const BattleMovementUnit& target)
{
    auto away = unit.motion.position - target.motion.position;
    if (away.norm() <= 0.01f)
    {
        away = { static_cast<float>(deterministicSide(unit.id, unit.agent.assignedSlot + world.frame)), 0.0f, 0.0f };
    }
    away = unitVector(away);
    Pointf side{ -away.y, away.x, 0 };
    side = side * static_cast<float>(0.35 * deterministicSide(unit.id, world.frame + unit.agent.assignedSlot));
    return unitVector(away + side);
}

std::optional<Dash> chooseReleaseSlide(const MovementFrame& world, const BattleMovementUnit& unit,
    const NearestEnemyResult& nearest)
{
    const auto& target = *nearest.unit;
    if (!unit.retreatWithin || nearest.distance <= unit.retreatWithin)
        return chooseDash(world, unit, rangedPeelDashDirection(world, unit, target), world.config.maxDashDistance);
    if (nearest.distance > unit.reach) return std::nullopt;

    // Slide along a chord around the target. A perpendicular dash would leave cast range at the edge.
    auto radial = unit.motion.position - target.motion.position;
    radial.z = 0;
    const double radius = std::min(nearest.distance, unit.reach - world.config.engagementDeadband);
    const int preferred = deterministicSide(unit.id, target.id);
    for (int side : {preferred, -preferred})
    {
        const auto step = rotateBattlePoint(unitVector(radial), side * BattlePi / 6) * radius - radial;
        if (auto dash = chooseDash(world, unit, step, step.norm());
            dash && probeMove(world, unit, dash->landing) == MoveBlockReason::None)
            return dash;
    }
    return std::nullopt;
}

bool isSkirmish(std::span<const BattleMovementUnit> units)
{
    if (units.size() < 2) return false;
    const int first = units.front().team;
    std::optional<int> second;
    std::size_t allies = 0;
    for (const auto& unit : units)
    {
        if (unit.team == first) ++allies;
        else if (!second) second = unit.team;
        else if (unit.team != *second) return false;
    }
    return allies == 1 || allies + 1 == units.size();
}

void planUnit(MovementFrame& world, BattleMovementUnit& unit, bool skirmish,
    std::pmr::vector<Pointf>& approachClaims, std::pmr::vector<Pointf>& directions)
{
    auto& agent = unit.agent;
    auto& motion = unit.motion;
    const auto& config = world.config;
    if (unit.immobilized || motion.postDashRetreatFrames || motion.knockbackFrames || motion.knockbackControlFrames)
    {
        agent.reservation.reset();
        return;
    }

    if (agent.slotSwitchCooldownRemaining > 0) --agent.slotSwitchCooldownRemaining;
    if (unit.physicsStep == MovementPhysicsStep::MovementDash)
    {
        // Physics already integrated this dash, including its last step.
        unit.action = MovementAction::Dash;
        return;
    }
    if (unit.physicsStep == MovementPhysicsStep::Pending && motion.movementDashCooldown > 0)
        --motion.movementDashCooldown;
    if (motion.movementDashFrames > 0)
    {
        const auto next = motion.position + motion.velocity;
        if (world.segmentClear(motion.position, next))
        {
            unit.action = MovementAction::Dash;
            motion.position = next;
            --motion.movementDashFrames;
        }
        else
        {
            motion.velocity = {};
            motion.movementDashFrames = 0;
            unit.blockReason = MoveBlockReason::Wall;
        }
        return;
    }

    const auto nearest = nearestEnemy(world, unit);
    if (!nearest.unit)
    {
        agent.reservation.reset();
        return;
    }
    const auto& target = *nearest.unit;
    if (agent.targetId != target.id)
    {
        agent.detourSide = 0;
        agent.targetId = target.id;
    }
    if (unit.taXue)
    {
        if (unit.retreat)
        {
            if (auto dash = chooseReleaseSlide(world, unit, nearest))
            {
                launchDash(world, unit, *dash, config.dashCooldownFrames);
                return;
            }
        }
        // A slide has no attack attached. Re-evaluate the skill and target after landing.
        const double gap = nearest.distance - unit.reach;
        if (unit.blink || gap <= 0 || (unit.closeSlide && !unit.canAttack && gap <= config.maxDashDistance))
        {
            if (!unit.canAttack && bodyConflicts(world, unit))
            {
                if (auto step = trySpacingStep(world, unit, target))
                {
                    applyStep(world, unit, *step);
                    return;
                }
            }
            motion.velocity = {};
            agent.reservation.reset();
            if (unit.canAttack && (unit.blink || gap <= 0)) unit.action = MovementAction::AttackReady;
            return;
        }
        if (unit.closeSlide && unit.canAttack && gap <= config.maxDashDistance)
        {
            const auto direction = target.motion.position - motion.position;
            if (auto dash = chooseDash(world, unit, direction, gap + config.engagementDeadband);
                dash && battleDistance2d(dash->landing, target.motion.position) <= unit.reach)
            {
                launchDash(world, unit, *dash, config.dashCooldownFrames);
                return;
            }
        }
    }
    const bool inRange = nearest.distance <= movementReach(config, unit);
    const bool bodyConflict = bodyConflicts(world, unit);
    if (!bodyConflict)
    {
        auto step = tryCooperativeYield(world, unit, target, unit.canAttack && inRange);
        if (!step && !unit.canAttack && inRange) step = trySpacingStep(world, unit, target);
        if (!step && skirmish) step = trySkirmishStep(world, unit, target);
        if (step)
        {
            applyStep(world, unit, *step);
            return;
        }
        if (inRange)
        {
            unit.action = MovementAction::AttackReady;
            motion.velocity = {};
            agent.reservation.reset();
            return;
        }
    }

    const bool ignoreBodies = unstable(unit);
    const bool approaching = unit.speed > 0 && !bodyConflict && !ignoreBodies && !inRange;
    Pointf desired = target.motion.position;
    if (unit.style == CombatStyle::Ranged || bodyConflict)
        desired = combatSlotPosition(world, unit, target, agent.assignedSlot);

    const bool directRoute = world.segmentClear(motion.position, desired);
    const bool meleeApproach = approaching && unit.style == CombatStyle::Melee && directRoute;
    if (meleeApproach) desired = meleeApproachPosition(world, unit, target, approachClaims);

    auto approach = desired - motion.position;
    if (!directRoute)
    {
        if (auto pathDirection = terrainPathDirection(world, unit, desired))
            approach = *pathDirection;
    }

    const auto approachDash = [&](int cooldown)
    {
        const double gap = battleDistance2d(motion.position, target.motion.position)
            - movementReach(config, unit) + config.engagementDeadband;
        const auto dash = chooseDash(world, unit, approach, gap);
        if (!dash) return false;
        launchDash(world, unit, *dash, cooldown);
        return true;
    };
    double dashThreshold = config.meleeLocalTargetRadius;
    if (unit.taXue) dashThreshold = config.meleeAttackReach * 1.1;
    else if (unit.style == CombatStyle::Ranged) dashThreshold = unit.reach + config.tileWidth * 2.0;
    if (!motion.movementDashCooldown && (!unit.closeSlide || nearest.distance > unit.reach + config.maxDashDistance) && nearest.distance > dashThreshold)
    {
        const int cooldown = unit.taXue ? std::max(config.dashFrames, config.dashCooldownFrames / 2)
                                       : config.dashCooldownFrames;
        if (approachDash(cooldown)) return;
    }

    directions.clear();
    if (meleeApproach)
        steerMeleeApproach(world, unit, target, desired, directions);
    if (directions.empty())
    {
        const auto forward = unitVector(approach.norm() > 0.01f ? approach : target.motion.position - motion.position);
        const int side = approaching && !meleeApproach
            ? routeFlankSide(world, unit, forward)
            : deterministicSide(unit.id, agent.assignedSlot);
        appendApproachDirections(directions, forward, side);
    }
    if (bodyConflict)
    {
        if (auto separation = bodySeparationDirection(world, unit))
            directions.insert(directions.begin(), *separation);
    }

    MoveBlockReason primary{};
    const auto tryDirections = [&](Avoidance avoidance)
    {
        for (std::size_t i = 0; i < directions.size(); ++i)
        {
            const auto velocity = directions[i] * unit.speed;
            const auto block = probeMove(world, unit, motion.position + velocity, avoidance);
            // The last sidestep may hit a wall unrelated to the original obstruction.
            if (i == 0) primary = block;
            if (block != MoveBlockReason::None) continue;
            applyStep(world, unit, velocity);
            return true;
        }
        return false;
    };
    const bool moved = ignoreBodies ? tryDirections(Avoidance::TerrainOnly)
                                    : tryDirections(Avoidance::All) || tryDirections(Avoidance::ThisFrame);
    if (moved)
    {
        unit.approachingTarget = approaching;
        if (!meleeApproach) return;
        const auto outward = unitVector(motion.position - target.motion.position);
        const auto direction = unitVector(motion.velocity);
        const double turn = outward.x * direction.y - outward.y * direction.x;
        if (std::abs(turn) > 0.7)
        {
            if (!agent.detourSide) agent.detourSide = turn > 0 ? 1 : -1;
            agent.detourExpiresFrame = world.frame + DetourCommitFrames;
        }
        return;
    }

    if (primary == MoveBlockReason::Ally || primary == MoveBlockReason::Reservation)
    {
        if (!agent.slotSwitchCooldownRemaining)
        {
            agent.assignedSlot += deterministicSide(unit.id, agent.assignedSlot);
            agent.assignedSlot = std::clamp(agent.assignedSlot, -4, 4);
            agent.slotSwitchCooldownRemaining = config.slotSwitchCooldownFrames;
        }
        if (approachDash(config.dashCooldownFrames)) return;
    }
    unit.blockReason = primary;
    motion.velocity = {};
    agent.reservation.reset();
}

}  // namespace

bool battleMovementTaXueUnstable(bool taXue, const BattleMovementPhysicsState& physics)
{
    constexpr double StopThreshold = 0.1;
    return taXue
        && (physics.movementDashFrames > 0
            || physics.movementDashSpreadFrames > 0
            || physics.postDashRetreatFrames > 0
            || EuclidDis(physics.velocity.x, physics.velocity.y) > StopThreshold);
}

void planMovement(BattleMovementState& state, std::span<BattleMovementUnit> units, std::pmr::memory_resource* memory)
{
    MovementFrame world{state, units, memory};
    assert(world.config.tileWidth > 0.0);
    assert(world.config.reservationHorizonFrames >= 0);
    assert(world.config.dashFrames > 0);
    assert(world.config.dashCooldownFrames >= 0);
    assert(world.config.slotSwitchCooldownFrames >= 0);
    assert(world.config.bodyRadius > 0.0);
    assert(world.config.engagementDeadband > 0.0);
    assert(world.config.engagementArriveDistance > 0.0);
    assert(world.config.meleeAttackReach > 0.0);
    assert(world.config.meleeLocalTargetRadius > 0.0);
    assert(world.config.maxDashDistance > 0.0);
    assert(world.config.maxRangedReach > 0.0);
    assert(world.config.movementDashDistanceMultiplier > 0.0);

    for (auto& unit : units)
    {
        unit.action = MovementAction::Hold;
        unit.blockReason = MoveBlockReason::None;
        unit.approachingTarget = false;
        unit.pendingYield.reset();
        auto& agent = unit.agent;
        if (agent.reservation && state.frame - agent.reservation->frame > state.config.reservationHorizonFrames)
            agent.reservation.reset();
        if (agent.yieldRequest && (agent.yieldRequest->expiresFrame <= state.frame
            || !tryFindById(units, agent.yieldRequest->requesterUnitId)))
            agent.yieldRequest.reset();
        if (agent.detourExpiresFrame <= state.frame || (agent.detourSide && !tryFindById(units, agent.targetId)))
            agent.detourSide = 0;
    }

    const bool skirmish = isSkirmish(units);
    std::pmr::vector<Pointf> claims(memory);
    claims.reserve(units.size());
    std::pmr::vector<Pointf> directions(memory);
    directions.reserve(SteeringDirections + 1);
    for (const auto& entry : movementOrder(world))
        planUnit(world, *entry.unit, skirmish, claims, directions);

    // Later fighters still see the incoming velocity of a dash that just ended.
    // A frontliner starts yielding on the next frame regardless of planning order.
    for (auto& unit : units)
    {
        if (unit.action == MovementAction::Dash && !unit.motion.movementDashFrames)
            unit.motion.velocity = {};
        if (unit.pendingYield) unit.agent.yieldRequest = unit.pendingYield;
    }
    ++state.frame;
}

}  // namespace KysChess::Battle
