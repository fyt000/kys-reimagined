#include "BattleRuntimeUnits.h"

#include <cassert>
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
    assert(record.id() >= 0);
    assert(recordById(record.id()) == nullptr);
    const auto unitId = static_cast<std::size_t>(record.id());
    if (recordIndexById_.size() <= unitId)
    {
        recordIndexById_.resize(unitId + 1, MissingRecordIndex);
    }
    records_.push_back(std::move(record));
    recordIndexById_[unitId] = records_.size() - 1;
}

}  // namespace KysChess::Battle
