#include "MidiSequence.h"

#include <boost/endian/conversion.hpp>
#include <algorithm>
#include <stdexcept>

namespace Music
{
namespace
{
struct Reader
{
    std::span<const uint8_t> data;

    Reader take(size_t count)
    {
        if (count > data.size()) throw std::runtime_error("Truncated MIDI");
        Reader result{data.first(count)};
        data = data.subspan(count);
        return result;
    }

    uint8_t byte() { return take(1).data.front(); }

    template<size_t Bytes>
    uint32_t number()
    {
        return boost::endian::endian_load<uint32_t, Bytes, boost::endian::order::big>(take(Bytes).data.data());
    }

    uint32_t delta()
    {
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i)
        {
            auto b = byte();
            value = (value << 7) | (b & 127);
            if (b < 128) return value;
        }
        throw std::runtime_error("Invalid MIDI length");
    }

    Reader chunk(const char* tag)
    {
        if (!std::equal(tag, tag + 4, take(4).data.begin())) throw std::runtime_error("Invalid MIDI chunk");
        return take(number<4>());
    }
};

struct Timed
{
    uint64_t tick;
    Event event;
    uint32_t tempo{};
};

void track(Reader in, std::vector<Timed>& events)
{
    uint64_t tick = 0;
    uint8_t running = 0;
    while (!in.data.empty())
    {
        tick += in.delta();
        if (in.data.empty()) throw std::runtime_error("Missing MIDI event");
        uint8_t status = in.data.front();
        if (status >= 128) running = in.byte();
        else if (!running) throw std::runtime_error("Missing MIDI status");
        status = running;
        if (status == 0xff)
        {
            auto type = in.byte();
            auto meta = in.take(in.delta());
            if (type == 0x2f) break;
            if (type == 0x51)
            {
                auto tempo = meta.number<3>();
                if (!tempo) throw std::runtime_error("Invalid MIDI tempo");
                events.push_back({tick, {}, tempo});
            }
            running = 0;
        }
        else if (status == 0xf0 || status == 0xf7)
        {
            auto payload = in.take(in.delta()).data;
            // The other shipped SysEx is master volume at full scale.
            constexpr uint8_t gmReset[]{0x7e, 0x7f, 9, 1, 0xf7};
            if (std::ranges::equal(payload, gmReset)) events.push_back({tick, {0, 0xf0}});
            running = 0;
        }
        else
        {
            if (status >= 0xf0) throw std::runtime_error("Invalid MIDI status");
            // Five shipped scores contain out-of-range data bytes. Match the bank packer's clipping.
            auto parameter = [&] { return std::min<uint8_t>(in.byte(), 127); };
            Event e{0, status, parameter()};
            if ((status & 0xe0) != 0xc0) e.second = parameter();
            events.push_back({tick, e});
        }
    }
    events.push_back({tick, {}});
}
}

std::vector<Event> sequence(std::span<const uint8_t> bytes, int rate)
{
    Reader file{bytes};
    auto header = file.chunk("MThd");
    auto format = header.number<2>(), count = header.number<2>(), division = header.number<2>();
    if (format > 1 || !division || division >= 0x8000) throw std::runtime_error("Unsupported MIDI format");
    std::vector<Timed> events;
    for (uint32_t i = 0; i < count; ++i) track(file.chunk("MTrk"), events);
    std::ranges::stable_sort(events, {}, &Timed::tick);

    std::vector<Event> result;
    uint64_t tick = 0;
    double frame = 0;
    uint32_t tempo = 500000;
    for (auto& item : events)
    {
        frame += double(item.tick - tick) * tempo * rate / (division * 1e6);
        tick = item.tick;
        if (item.tempo) tempo = item.tempo;
        if (!item.event.status) continue;
        item.event.frame = static_cast<uint64_t>(frame + 0.5);
        result.push_back(item.event);
    }
    if (result.empty() || frame < 1) throw std::runtime_error("Empty MIDI");
    result.push_back({static_cast<uint64_t>(frame + 0.5)});
    return result;
}
}
