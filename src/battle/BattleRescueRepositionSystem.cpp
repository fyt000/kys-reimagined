#include "BattleRescueRepositionSystem.h"

#include "BattleRuntimeUnits.h"

#include <tuple>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace KysChess::Battle
{

namespace
{

constexpr int ProtectSearchRadius = 10;
constexpr int SupportRadius = 4;
int distanceCells(Point lhs, Point rhs)
{
    return std::abs(lhs.x - rhs.x) + std::abs(lhs.y - rhs.y);
}

}  // namespace

BattleRescueRepositionSystem::BattleRescueRepositionSystem(std::vector<BattleRescueCellSnapshot> cells)
    : cells_(std::move(cells))
{
}

int BattleRescueRepositionSystem::cellIndex(Point cell) const
{
    const int x = cell.x - minX_;
    const int y = cell.y - minY_;
    if (x < 0 || y < 0 || x >= width_ || y >= height_)
    {
        return -1;
    }
    return (y + 1) * (width_ + 2) + x + 1;
}

void BattleRescueRepositionSystem::prepareTerrain()
{
    if (!terrain_.empty() || cells_.empty())
    {
        return;
    }

    minX_ = cells_.front().x;
    minY_ = cells_.front().y;
    int maxX = minX_;
    int maxY = minY_;
    for (const auto& cell : cells_)
    {
        minX_ = std::min(minX_, cell.x);
        minY_ = std::min(minY_, cell.y);
        maxX = std::max(maxX, cell.x);
        maxY = std::max(maxY, cell.y);
    }
    width_ = maxX - minX_ + 1;
    height_ = maxY - minY_ + 1;
    const int stride = width_ + 2;
    terrain_.resize(stride * (height_ + 2));
    for (int i = 0; i < static_cast<int>(cells_.size()); ++i)
    {
        const auto& cell = cells_[i];
        auto& entry = terrain_[cellIndex({cell.x, cell.y})];
        assert(entry.snapshotIndex < 0);
        entry.snapshotIndex = i;
        entry.component = cell.walkable ? -1 : 0;
    }

    // Terrain is fixed; label 4-connected regions lazily on the first reposition. Keep a one-cell unwalkable border around the perimeter.
    const int neighborOffsets[] = {1, -1, stride, -stride};
    std::vector<int> frontier;
    frontier.reserve(cells_.size());
    for (int index = 0; index < static_cast<int>(terrain_.size()); ++index)
    {
        if (terrain_[index].component != -1)
        {
            continue;
        }
        const int component = ++componentCount_;
        terrain_[index].component = component;
        frontier.clear();
        frontier.push_back(index);
        for (std::size_t i = 0; i < frontier.size(); ++i)
        {
            for (const int offset : neighborOffsets)
            {
                const int next = frontier[i] + offset;
                if (terrain_[next].component == -1)
                {
                    terrain_[next].component = component;
                    frontier.push_back(next);
                }
            }
        }
    }
}

struct BattleRescueRepositionSystem::SearchSpace
{
    SearchSpace(const BattleRescueRepositionSystem& map, const BattleRuntimeUnits& units,
        const BattleRuntimeUnit& pulled)
        : map(map), pulled(pulled), occupants(map.terrain_.size(), -1), activeComponents(map.componentCount_ + 1)
    {
        for (const auto& record : units.live())
        {
            const int index = map.cellIndex(record.grid);
            if (index < 0)
            {
                continue;
            }

            occupants[index] = record.id;
            const int component = map.terrain_[index].component;
            if (component > 0 && record.id != pulled.id && record.cloneSourceUnitId < 0)
            {
                activeComponents[component] = true;
            }
        }
    }

    const BattleRescueCellSnapshot* legalDestination(Point cell) const
    {
        if (cell.x == pulled.grid.x && cell.y == pulled.grid.y)
        {
            return nullptr;
        }
        const int index = map.cellIndex(cell);
        if (index < 0)
        {
            return nullptr;
        }
        const auto& terrain = map.terrain_[index];
        if (!activeComponents[terrain.component])
        {
            return nullptr;
        }
        const auto& snapshot = map.cells_[terrain.snapshotIndex];
        const int liveOccupant = occupants[index];
        if (liveOccupant >= 0)
        {
            return liveOccupant == pulled.id ? &snapshot : nullptr;
        }
        return !snapshot.occupied || snapshot.occupantUnitId == pulled.id ? &snapshot : nullptr;
    }

    const BattleRescueCellSnapshot* executeDestination(const BattleRuntimeUnit& puller) const
    {
        const BattleRescueCellSnapshot* best = nullptr;
        int bestDistance = std::numeric_limits<int>::max();
        // Check in (x, y) order to match existing tie-breaking priority for equidistant cells.
        for (int dx = -1; dx <= 1; ++dx)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                if (dx == 0 && dy == 0)
                {
                    continue;
                }
                const Point cell{puller.grid.x + dx, puller.grid.y + dy};
                const int distance = distanceCells(cell, pulled.grid);
                if (distance < bestDistance)
                {
                    if (const auto* destination = legalDestination(cell))
                    {
                        best = destination;
                        bestDistance = distance;
                    }
                }
            }
        }
        return best;
    }

    const BattleRescueRepositionSystem& map;
    const BattleRuntimeUnit& pulled;
    std::vector<int> occupants;
    std::vector<char> activeComponents;
};

namespace
{

struct ProtectionContext
{
    int pullerTeam{};
    std::vector<const BattleRuntimeUnit*> units;
    Point allyCenter{};
    Point enemyCenter{};
    Point backrow{};
};

ProtectionContext makeProtectionContext(
    const BattleRuntimeUnits& units,
    const BattleRuntimeUnit& pulled)
{
    ProtectionContext context;
    context.pullerTeam = pulled.team;

    Point allySum;
    Point enemySum;
    int allyCount = 0;
    int enemyCount = 0;
    context.units.reserve(units.size());
    for (const auto& record : units.live())
    {
        if (record.id == pulled.id)
        {
            continue;
        }
        context.units.push_back(&record);
        if (record.team == pulled.team)
        {
            allySum.x += record.grid.x;
            allySum.y += record.grid.y;
            ++allyCount;
        }
        else
        {
            enemySum.x += record.grid.x;
            enemySum.y += record.grid.y;
            ++enemyCount;
        }
    }
    if (allyCount > 0)
    {
        context.allyCenter.x = allySum.x / allyCount;
        context.allyCenter.y = allySum.y / allyCount;
    }
    if (enemyCount > 0)
    {
        context.enemyCenter.x = enemySum.x / enemyCount;
        context.enemyCenter.y = enemySum.y / enemyCount;
    }
    context.backrow = { context.allyCenter.x - context.enemyCenter.x, context.allyCenter.y - context.enemyCenter.y };
    return context;
}

// Lower scores win. Coordinates keep equal choices deterministic.
auto protectionScore(const ProtectionContext& context, const BattleRuntimeUnit& puller, Point cell)
{
    int threat{};
    int support{};
    int nearestEnemy = std::numeric_limits<int>::max();
    for (const auto* unit : context.units)
    {
        const int distance = distanceCells(cell, unit->grid);
        if (unit->team == context.pullerTeam)
        {
            if (distance <= SupportRadius)
            {
                ++support;
            }
        }
        else
        {
            nearestEnemy = std::min(nearestEnemy, distance);
            if (distance <= SupportRadius)
            {
                ++threat;
            }
        }
    }
    const auto projection = static_cast<long long>(cell.x - context.allyCenter.x) * context.backrow.x
        + static_cast<long long>(cell.y - context.allyCenter.y) * context.backrow.y;
    return std::tuple{ threat, -nearestEnemy, -support, -projection, distanceCells(cell, puller.grid), cell.x, cell.y };
}

}  // namespace

std::optional<BattleRescueTeleportDelta> BattleRescueRepositionSystem::destination(
    const BattleRuntimeUnits& units, int pulledUnitId, BattleRescuePullMode mode,
    std::optional<int> openingPuller)
{
    const auto& pulled = units.require(pulledUnitId);
    assert(pulled.alive);
    std::vector<const BattleRuntimeUnit*> candidates;
    if (openingPuller)
    {
        candidates.push_back(&units.require(*openingPuller));
    }
    else
    {
        const bool execute = mode == BattleRescuePullMode::Execute;
        const int team = execute ? 1 - pulled.team : pulled.team;
        for (const auto& record : units.live())
        {
            if (record.team != team || record.cloneSourceUnitId >= 0) continue;
            const int remaining = execute ? record.rescue.forcePullExecuteRemaining : record.rescue.forcePullProtectRemaining;
            if (remaining > 0) candidates.push_back(&record);
        }
        if (candidates.empty()) return {};
        std::ranges::sort(candidates, {}, [&](const auto* unit)
        {
            return std::pair{ distanceCells(unit->grid, pulled.grid), unit->id };
        });
    }

    prepareTerrain();
    const SearchSpace search(*this, units, pulled);
    const auto teleport = [&](const BattleRuntimeUnit& puller, const BattleRescueCellSnapshot& cell)
    {
        return BattleRescueTeleportDelta{ pulled.id, puller.id, { cell.x, cell.y }, cell.position };
    };
    if (mode == BattleRescuePullMode::Execute)
    {
        for (const auto* puller : candidates)
            if (const auto* cell = search.executeDestination(*puller)) return teleport(*puller, *cell);
        return {};
    }

    const auto context = makeProtectionContext(units, pulled);
    std::optional<BattleRescueTeleportDelta> best;
    decltype(protectionScore(context, pulled, {})) bestScore;
    for (const auto* puller : candidates)
    {
        for (int dx = -ProtectSearchRadius; dx <= ProtectSearchRadius; ++dx)
        {
            const int limit = ProtectSearchRadius - std::abs(dx);
            for (int dy = -limit; dy <= limit; ++dy)
            {
                const Point cell{ puller->grid.x + dx, puller->grid.y + dy };
                const auto* legal = search.legalDestination(cell);
                if (!legal) continue;
                const auto score = protectionScore(context, *puller, cell);
                if (!best || score < bestScore)
                {
                    bestScore = score;
                    best = teleport(*puller, *legal);
                }
            }
        }
    }
    return best;
}

}  // namespace KysChess::Battle
