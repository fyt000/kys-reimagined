#include "ChineseConverter.h"

#include "Utf8Path.h"

#include <fstream>
#include <algorithm>

std::size_t ChineseConverter::utf8CharLength(unsigned char leadByte)
{
    if (leadByte < 0x80) return 1;
    if ((leadByte & 0xE0) == 0xC0) return 2;
    if ((leadByte & 0xF0) == 0xE0) return 3;
    if ((leadByte & 0xF8) == 0xF0) return 4;
    return 1;
}

void ChineseConverter::insert(std::string_view key, std::string_view value)
{
    TrieNode* node = &root_;
    std::size_t pos = 0;
    while (pos < key.size())
    {
        const std::size_t len = std::min(utf8CharLength(static_cast<unsigned char>(key[pos])), key.size() - pos);
        node = &node->children[std::string(key.substr(pos, len))];
        pos += len;
    }
    node->value = std::string(value);
}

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
                parsed.insert(key, value);
                hasEntries = true;
            }
        }
        if (!hasEntries || input.bad())
        {
            return false;
        }
    }
    root_ = std::move(parsed.root_);
    return !files.empty();
}

std::string ChineseConverter::convert(std::string_view src) const
{
    if (root_.children.empty() || src.empty())
    {
        return std::string(src);
    }

    std::string dst;
    dst.reserve(src.size());
    std::size_t pos = 0;
    while (pos < src.size())
    {
        const TrieNode* node = &root_;
        std::size_t cursor = pos;
        std::size_t bestLen = 0;
        const std::string* bestVal = nullptr;

        while (cursor < src.size())
        {
            const std::size_t len = std::min(
                utf8CharLength(static_cast<unsigned char>(src[cursor])),
                src.size() - cursor);
            const auto it = node->children.find(std::string(src.substr(cursor, len)));
            if (it == node->children.end())
            {
                break;
            }
            cursor += len;
            node = &it->second;
            if (!node->value.empty())
            {
                bestLen = cursor - pos;
                bestVal = &node->value;
            }
        }

        if (bestVal != nullptr)
        {
            dst.append(*bestVal);
            pos += bestLen;
        }
        else
        {
            const std::size_t len = std::min(
                utf8CharLength(static_cast<unsigned char>(src[pos])),
                src.size() - pos);
            dst.append(src.substr(pos, len));
            pos += len;
        }
    }
    return dst;
}
