#ifndef KYS_SRC_CHINESE_CONVERTER_H
#define KYS_SRC_CHINESE_CONVERTER_H

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Project-owned UTF-8 phrase/character dictionary converter for OpenCC-format TSV tables.
class ChineseConverter
{
public:
    bool init(const std::vector<std::string>& files);
    std::string convert(std::string_view src) const;

private:
    struct TrieNode
    {
        std::string value;
        std::unordered_map<std::string, TrieNode> children;
    };

    void insert(std::string_view key, std::string_view value);
    static std::size_t utf8CharLength(unsigned char leadByte);

    TrieNode root_;
};

#endif // KYS_SRC_CHINESE_CONVERTER_H
