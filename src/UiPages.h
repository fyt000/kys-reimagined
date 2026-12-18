#pragma once

#include <algorithm>
#include <cassert>
#include <format>
#include <string>

// A page is a half-open range into the original list. Empty lists keep page zero.
class UiPages
{
public:
    void layout(int items, int perPage = 1)
    {
        assert(items >= 0 && perPage > 0);
        items_ = items;
        size_ = perPage;
        index_ = std::min(index_, count() - 1);
    }

    int count() const { return std::max(1, (items_ + size_ - 1) / size_); }
    int index() const { return index_; }
    int first() const { return index_ * size_; }
    int end() const { return std::min(first() + size_, items_); }
    std::string caption() const { return std::format("{} / {}", index_ + 1, count()); }
    void reveal(int item)
    {
        assert(item >= 0 && item < items_);
        index_ = item / size_;
    }
    bool canTurn(int step) const { return index_ + step >= 0 && index_ + step < count(); }
    bool turn(int step)
    {
        if (!canTurn(step)) return false;
        index_ += step;
        return true;
    }

private:
    int items_{}, size_ = 1, index_{};
};
