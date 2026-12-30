#pragma once

#include "UiTask.h"
#include "SwarmPerformance.h"
#include "BattlePieceInspector.h"

namespace KysChess::Swarm
{
class Assets;
class Game;

struct HudBadges
{
    static constexpr int Gap = 3, OverflowWidth = 33;
    struct Item { BattlePieceBadge badge; int width; };
    std::vector<Item> items;
    int hidden{};

    void layout(const Battle::BattleRuntimeUnitRecord& unit, int width, auto measure, int sinceWound = -1)
    {
        items.clear();
        hidden = 0;
        // Taking a hit already flashes the hero. Keep the bar steady for those brief immunity frames.
        const bool hurt = sinceWound >= 0 && unit.invincible + sinceWound == unit.damage.hurtInvincFrames;
        int remaining = width;
        forEachBattleBadge(unit, [&](BattlePieceBadge badge) {
            if (badge.amount == 1 && !badge.counter.empty()) badge.amount = 0;
            const int size = badge.amount ? 32 + measure(badge.amount) : 28;
            if (hidden || size > remaining)
            {
                ++hidden;
                return;
            }
            items.push_back({badge, size});
            remaining -= size + Gap;
        }, !hurt);
        // Only reserve a count once a badge actually overflows. Keep a contiguous prefix.
        while (hidden && remaining < OverflowWidth && !items.empty())
        {
            remaining += items.back().width + Gap;
            items.pop_back();
            ++hidden;
        }
    }
};

[[nodiscard]] UiTask<> play(UiFlow& ui, Game& game, const Assets& assets, FrameBudget& budget);
}
