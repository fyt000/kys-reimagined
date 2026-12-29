#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <format>
#include <string>

// A page is a half-open range into the original list. Empty lists keep page zero.
class UiPages
{
public:
    enum class Fill { Sequential, Balanced };

    void layout(int items, int perPage = 1, Fill fill = Fill::Sequential)
    {
        assert(items >= 0 && perPage > 0);
        items_ = items;
        size_ = perPage;
        fill_ = fill;
        index_ = std::min(index_, count() - 1);
    }

    int count() const { return std::max(1, (items_ + size_ - 1) / size_); }
    int index() const { return index_; }
    int first() const { return offset(index_); }
    int end() const { return offset(index_ + 1); }
    int largestPageSize() const { return offset(1); }
    std::string caption() const { return std::format("{} / {}", index_ + 1, count()); }
    void reveal(int item) { index_ = pageOf(item); }
    int pageTarget(int item, int step) const
    {
        const int from = pageOf(item), to = from + step;
        if (to < 0) return 0;
        if (to >= count()) return items_ - 1;
        return std::min(offset(to) + (item - offset(from)), offset(to + 1) - 1);
    }
    bool canTurn(int step) const { return index_ + step >= 0 && index_ + step < count(); }
    bool turn(int step)
    {
        if (!canTurn(step)) return false;
        index_ += step;
        return true;
    }

private:
    int pageOf(int item) const
    {
        assert(item >= 0 && item < items_);
        return fill_ == Fill::Balanced ? int(std::int64_t(item) * count() / items_) : item / size_;
    }

    int offset(int page) const
    {
        if (fill_ == Fill::Sequential) return std::min(page * size_, items_);
        // Round boundaries up so that pageOf() can map each item back with floor division.
        return int((std::int64_t(page) * items_ + count() - 1) / count());
    }

    int items_{}, size_ = 1, index_{};
    Fill fill_{};
};
