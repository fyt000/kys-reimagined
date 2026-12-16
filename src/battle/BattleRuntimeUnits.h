#pragma once

#include "BattleRuntimeUnitRecord.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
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

    auto recordById(this auto& self, int unitId)
    {
        using RecordPointer = decltype(self.records_.data());
        if (unitId < 0 || static_cast<std::size_t>(unitId) >= self.recordIndexById_.size())
        {
            return RecordPointer{ };
        }
        const auto index = self.recordIndexById_[unitId];
        if (index == MissingRecordIndex)
        {
            return RecordPointer{ };
        }
        assert(index < self.records_.size());
        assert(self.records_[index].id() == unitId);
        return &self.records_[index];
    }

public:
    void reserve(std::size_t count);
    void append(BattleRuntimeUnitRecord record);

    decltype(auto) require(this auto& self, int unitId)
    {
        auto* record = self.recordById(unitId);
        assert(record != nullptr);
        return *record;
    }

    decltype(auto) requireCore(this auto& self, int unitId)
    {
        return (self.require(unitId).core);
    }

    void writeDamageUnit(const BattleDamageUnitState& source)
    {
        auto& record = require(source.id);
        auto& unit = record.core;
        unit.alive = source.alive;
        unit.feignedDeathFrames = source.feignedDeathFrames;
        unit.vitals = source.vitals;
        unit.stats.attack = source.attack;
        unit.invincible = source.invincible;
        record.setShield(source.shield);
    }

    void setPosition(int unitId, Pointf position, const BattleGridTransform& gridTransform)
    {
        auto& unit = requireCore(unitId);
        unit.motion.position = position;
        unit.grid = gridTransform.toGrid(position);
    }

    std::size_t size() const { return records_.size(); }

    bool empty() const { return records_.empty(); }

    std::size_t pendingCastCount() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            records_,
            [](const BattleRuntimeUnitRecord& record)
            {
                return record.pendingCast() != nullptr;
            }));
    }

    std::size_t ultimateCasterCount() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(
            records_,
            [](const BattleRuntimeUnitRecord& record)
            {
                return record.isUltimateCaster();
            }));
    }

    auto all(this auto& self)
    {
        return self.records_ | std::views::all;
    }

    auto cores(this auto& self)
    {
        return self.records_
            | std::views::transform(
                [](auto& record) -> decltype(auto)
                {
                    return (record.core);
                });
    }

    auto live(this auto& self)
    {
        return self.records_
            | std::views::filter([](const BattleRuntimeUnitRecord& record)
                {
                    return record.core.alive;
                });
    }

    auto dead(this auto& self)
    {
        return self.records_
            | std::views::filter([](const BattleRuntimeUnitRecord& record)
                {
                    return !record.core.alive;
                });
    }
};

}
