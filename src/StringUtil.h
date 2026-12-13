#ifndef KYS_SRC_STRING_UTIL_H
#define KYS_SRC_STRING_UTIL_H

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string>
#include <string_view>
#include <vector>

namespace StringUtil
{

inline std::string toLowerCase(std::string_view input)
{
    std::string out(input);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return out;
}

inline void replaceAllInPlace(std::string& str, std::string_view from, std::string_view to)
{
    if (from.empty()) return;
    std::size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos)
    {
        str.replace(pos, from.size(), to);
        pos += to.size();
    }
}

inline std::string trim(std::string_view input)
{
    std::size_t start = 0;
    while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])))
    {
        ++start;
    }
    std::size_t end = input.size();
    while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])))
    {
        --end;
    }
    return std::string(input.substr(start, end - start));
}

inline std::vector<std::string> split(std::string_view input, std::string_view delimiters, bool ignoreEmpty = true)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= input.size())
    {
        const auto next = input.find_first_of(delimiters, start);
        const auto end = (next == std::string_view::npos) ? input.size() : next;
        if (!ignoreEmpty || end > start)
        {
            parts.emplace_back(input.substr(start, end - start));
        }
        if (next == std::string_view::npos) break;
        start = next + 1;
    }
    return parts;
}

template <typename T = int>
std::vector<T> findNumbers(std::string_view input)
{
    std::vector<T> numbers;
    std::size_t i = 0;
    while (i < input.size())
    {
        const bool isSign = (input[i] == '-' || input[i] == '+')
            && (i + 1 < input.size())
            && std::isdigit(static_cast<unsigned char>(input[i + 1]));
        if (std::isdigit(static_cast<unsigned char>(input[i])) || isSign)
        {
            T value{};
            const auto [ptr, ec] = std::from_chars(input.data() + i, input.data() + input.size(), value);
            if (ec == std::errc{})
            {
                numbers.push_back(value);
                i = static_cast<std::size_t>(ptr - input.data());
                continue;
            }
        }
        ++i;
    }
    return numbers;
}

}    // namespace StringUtil

#endif // KYS_SRC_STRING_UTIL_H
