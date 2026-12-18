#pragma once

#include "BattleRuntimeUnitRecord.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <functional>
#include <limits>
#include <ranges>
#include <vector>

namespace KysChess::Battle
{

class BattleRuntimeUnits
{
    static constexpr std::size_t MissingRecordIndex = std::numeric_limits<std::size_t>::max();

    std::vector<BattleRuntimeUnitRecord> records_;
    std::vector<std::size_t> recordIndexById_;

public:
    void reserve(std::size_t count);
    void append(BattleRuntimeUnitRecord record);
    const BattleRuntimeUnit* castTarget(const BattleRuntimeUnit& source, int preferredId = -1) const;

    decltype(auto) require(this auto& self, int unitId)
    {
        assert(unitId >= 0 && static_cast<std::size_t>(unitId) < self.recordIndexById_.size());
        const auto index = self.recordIndexById_[unitId];
        assert(index < self.records_.size() && self.records_[index].id == unitId);
        return (self.records_[index]);
    }

    void setPosition(int unitId, Pointf position, const BattleGridTransform& gridTransform)
    {
        auto& unit = require(unitId);
        unit.motion.position = position;
        unit.grid = gridTransform.toGrid(position);
    }

    std::size_t size() const { return records_.size(); }

    bool empty() const { return records_.empty(); }

    std::size_t pendingCastCount() const
    {
        return std::ranges::count_if(records_, [](const auto& unit) { return unit.pendingCast.has_value(); });
    }

    auto all(this auto& self)
    {
        return self.records_ | std::views::all;
    }

    // Effect observers and guard recovery use stable unit ID order even for a
    // sparse or unsorted roster. Movement and attacks keep the simulation order.
    auto inIdOrder(this auto& self)
    {
        return self.recordIndexById_
            | std::views::filter([](auto index) { return index != MissingRecordIndex; })
            | std::views::transform([&self](auto index) -> auto& { return self.records_[index]; });
    }

    auto enemiesOf(int team) const
    {
        return all() | std::views::filter([team](const auto& unit) { return unit.alive && unit.team != team; });
    }

    auto live(this auto& self)
    {
        return self.records_ | std::views::filter(&BattleRuntimeUnit::alive);
    }

    auto dead(this auto& self)
    {
        return self.records_ | std::views::filter(std::not_fn(&BattleRuntimeUnit::alive));
    }
};

}
