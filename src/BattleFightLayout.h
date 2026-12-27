#ifndef KYS_SRC_BATTLE_FIGHT_LAYOUT_H
#define KYS_SRC_BATTLE_FIGHT_LAYOUT_H

#include <array>
#include <stdexcept>
#include <string_view>

// A pack keeps its strips in style order even when its standing pose uses a later strip.
struct BattleFightLayout
{
    static constexpr int StyleCount = 5;
    std::array<int, StyleCount> counts{};
    int idleStyle = -1;

    void readIdleStyle(std::string_view text)
    {
        constexpr std::string_view space = " \t\r\n";
        const auto start = text.find_first_not_of(space);
        if (start == std::string_view::npos)
        {
            idleStyle = -1;
            return;
        }
        const int style = text[start] - '0';
        if (text.find_last_not_of(space) != start || style < 0 || style >= StyleCount || counts[style] == 0)
            throw std::invalid_argument("idle-style.txt must name an available fighter strip");
        idleStyle = style;
    }

    int resolve(int style) const
    {
        static constexpr int fallbacks[StyleCount][StyleCount - 1] = {
            { 1, 2, 3, 4 },
            { 4, 2, 3, 0 },
            { 3, 1, 4, 0 },
            { 2, 1, 4, 0 },
            { 1, 2, 3, 0 },
        };
        if (style >= 0 && style < StyleCount)
        {
            if (counts[style] > 0) return style;
            for (int fallback : fallbacks[style])
                if (counts[fallback] > 0) return fallback;
        }
        if (idleStyle >= 0) return idleStyle;
        for (int i = 0; i < StyleCount; ++i)
            if (counts[i] > 0) return i;
        return -1;
    }
};

#endif
