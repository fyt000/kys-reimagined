#pragma once

#include <string_view>
#include <utf8cpp/utf8.h>

namespace KysChess
{
// Keep the original bytes for rendering and dictionary fallback, including a truncated final glyph.
inline std::string_view nextDisplayGlyph(std::string_view text, std::size_t& offset)
{
    const auto start = offset;
    auto it = text.begin() + offset;
    try
    {
        utf8::next(it, text.end());
        offset = it - text.begin();
    }
    catch (const utf8::not_enough_room&)
    {
        offset = text.size();
    }
    catch (const utf8::exception&)
    {
        ++offset;
    }
    return text.substr(start, offset - start);
}
}
