#pragma once

#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <vector>

namespace KysChess::Swarm
{
// Signed world grids share an empty page. Trails, walls and explored ground
// allocate storage only where a brush, an obstacle or the player has been.
template<class T>
class SwarmGrid
{
    static constexpr int Bits = 5, Side = 1 << Bits;
    using Page = std::array<T, Side * Side>;
    int half_{};
    std::vector<std::uint16_t> index_;
    std::vector<Page> pages_{1};
    static int offset(int x, int y) { return (y & (Side-1))*Side + (x & (Side-1)); }

public:
    explicit SwarmGrid(int radius = 0) : half_((radius + Side-1) / Side), index_(4*half_*half_) {}
    bool empty() const { return index_.empty(); }

    T get(int x, int y) const
    {
        const int u = (x >> Bits) + half_, v = (y >> Bits) + half_;
        if (unsigned(u) >= unsigned(2*half_) || unsigned(v) >= unsigned(2*half_)) return {};
        return pages_[index_[v*2*half_ + u]][offset(x,y)];
    }

    T& write(int x, int y)
    {
        const int u = (x >> Bits) + half_, v = (y >> Bits) + half_;
        assert(u >= 0 && v >= 0 && u < 2*half_ && v < 2*half_);
        auto& page = index_[v*2*half_ + u];
        if (!page)
        {
            assert(pages_.size() <= UINT16_MAX);
            page = std::uint16_t(pages_.size());
            pages_.emplace_back();
        }
        return pages_[page][offset(x,y)];
    }

    float sample(float x, float y) const
    {
        const int i = int(std::floor(x)), j = int(std::floor(y));
        const auto row = [&](int v) { return std::lerp(float(get(i,v)), float(get(i+1,v)), x-i); };
        return std::lerp(row(j), row(j+1), y-j) / 255.f;
    }
};
} // namespace KysChess::Swarm
