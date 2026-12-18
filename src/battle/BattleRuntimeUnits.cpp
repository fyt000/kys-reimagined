#include "BattleRuntimeUnits.h"

#include "BattleMath.h"

#include <cassert>
#include <tuple>
#include <utility>

namespace KysChess::Battle
{

void BattleRuntimeUnits::reserve(std::size_t count)
{
    records_.reserve(count);
    recordIndexById_.reserve(count);
}

void BattleRuntimeUnits::append(BattleRuntimeUnitRecord record)
{
    assert(record.id >= 0);
    const auto unitId = static_cast<std::size_t>(record.id);
    if (recordIndexById_.size() <= unitId)
    {
        recordIndexById_.resize(unitId + 1, MissingRecordIndex);
    }
    assert(recordIndexById_[unitId] == MissingRecordIndex);
    records_.push_back(std::move(record));
    recordIndexById_[unitId] = records_.size() - 1;
}

const BattleRuntimeUnit* BattleRuntimeUnits::castTarget(const BattleRuntimeUnit& source, int preferredId) const
{
    if (!source.alive) return nullptr;
    if (preferredId >= 0)
    {
        const auto& target = require(preferredId);
        if (target.alive && target.team != source.team) return &target;
    }

    const BattleRuntimeUnit* nearest{};
    std::uint64_t nearestDistance{};
    for (const auto& enemy : enemiesOf(source.team))
    {
        const auto distance = battleDistanceSquared3d(enemy.motion.position, source.motion.position);
        if (!nearest || std::tie(distance, enemy.id) < std::tie(nearestDistance, nearest->id))
        {
            nearest = &enemy;
            nearestDistance = distance;
        }
    }
    return nearest;
}

}  // namespace KysChess::Battle
