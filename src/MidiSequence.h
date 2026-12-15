#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace Music
{
struct Event
{
    uint64_t frame{};
    uint8_t status{}, first{}, second{};
};

// Standard MIDI files with a PPQN timebase. The last event marks the loop boundary.
std::vector<Event> sequence(std::span<const uint8_t> bytes, int rate);
}
