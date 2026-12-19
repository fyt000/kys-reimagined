#ifndef KYS_SRC_CHINESE_CONVERTER_H
#define KYS_SRC_CHINESE_CONVERTER_H

#include <string>
#include <string_view>
#include <tsl/htrie_map.h>
#include <vector>

// Project-owned UTF-8 phrase/character dictionary converter for OpenCC-format TSV tables.
class ChineseConverter
{
public:
    bool init(const std::vector<std::string>& files);
    std::string convert(std::string_view src) const;

private:
    struct Translation
    {
        std::string text;
        std::size_t bytes{};
    };
    tsl::htrie_map<char, Translation> dictionary_;
    std::size_t longestKey_{};
};

#endif // KYS_SRC_CHINESE_CONVERTER_H
