#include "ChineseConverter.h"

#include "Utf8Path.h"
#include "Utf8Text.h"

#include <fstream>
#include <algorithm>

bool ChineseConverter::init(const std::vector<std::string>& files)
{
    ChineseConverter parsed;
    for (const auto& file : files)
    {
        std::ifstream input(KysChess::pathFromUtf8(file), std::ios::binary);
        if (!input)
        {
            return false;
        }
        bool hasEntries = false;
        std::string line;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            const auto tabPos = line.find('\t');
            if (tabPos == std::string::npos || tabPos == 0)
            {
                continue;
            }
            std::string_view key(line.data(), tabPos);
            std::string_view value(line.data() + tabPos + 1, line.size() - tabPos - 1);
            if (const auto spacePos = value.find(' '); spacePos != std::string_view::npos)
            {
                value = value.substr(0, spacePos);
            }
            if (!value.empty())
            {
                parsed.dictionary_[key] = {std::string(value), key.size()};
                parsed.longestKey_ = std::max(parsed.longestKey_, key.size());
                hasEntries = true;
            }
        }
        if (!hasEntries || input.bad())
        {
            return false;
        }
    }
    if (files.empty()) return false;
    *this = std::move(parsed);
    return true;
}

std::string ChineseConverter::convert(std::string_view src) const
{
    if (dictionary_.empty()) return std::string(src);
    std::string dst;
    dst.reserve(src.size());
    for (std::size_t pos = 0; pos < src.size();)
    {
        // Bound the suffix hashed by HAT-trie even for long passages.
        const auto match = dictionary_.longest_prefix(src.substr(pos, longestKey_));
        if (match == dictionary_.end())
        {
            dst.append(KysChess::nextDisplayGlyph(src, pos));
        }
        else
        {
            dst.append(match.value().text);
            pos += match.value().bytes;
        }
    }
    return dst;
}
