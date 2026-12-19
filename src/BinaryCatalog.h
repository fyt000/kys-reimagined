#pragma once

#include <boost/endian/conversion.hpp>
#include <boost/scope/scope_exit.hpp>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace KysChess::BinaryCatalog
{
constexpr std::uint32_t kBinaryVersion = 1;
constexpr std::size_t kBinaryHeaderSize = 16;
constexpr std::size_t kMaxUncompressedBytes = 64u * 1024u * 1024u;

class BinaryReader
{
public:
    explicit BinaryReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    template<class T>
    T read()
    {
        require(sizeof(T));
        const auto value = boost::endian::endian_load<T, sizeof(T), boost::endian::order::little>(
            bytes_.data() + offset_);
        offset_ += sizeof(T);
        return value;
    }

    std::string readString(std::size_t length)
    {
        require(length);
        std::string result(reinterpret_cast<const char*>(bytes_.data() + offset_), length);
        offset_ += length;
        return result;
    }

    bool atEnd() const
    {
        return offset_ == bytes_.size();
    }

private:
    void require(std::size_t count) const
    {
        if (count > bytes_.size() - offset_)
            throw std::runtime_error("二進位目錄資料不完整");
    }

    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{};
};

inline std::vector<std::uint8_t> readBinaryFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) throw std::runtime_error("無法開啟檔案");
    const auto endPos = stream.tellg();
    if (endPos < 0) throw std::runtime_error("無法讀取檔案大小");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(endPos));
    stream.seekg(0, std::ios::beg);
    if (!bytes.empty() && !stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("讀取檔案內容失敗");
    return bytes;
}

inline std::vector<std::uint8_t> readCatalog(const std::filesystem::path& path, std::array<std::uint8_t, 4> magic)
{
    const auto bytes = readBinaryFile(path);
    const std::span<const std::uint8_t> fileBytes(bytes);
    if (fileBytes.size() < kBinaryHeaderSize)
        throw std::runtime_error("二進位目錄檔頭不完整");
    if (!std::equal(magic.begin(), magic.end(), fileBytes.begin()))
        throw std::runtime_error("二進位目錄檔案格式標記無效");

    BinaryReader header(fileBytes.subspan(4, kBinaryHeaderSize - 4));
    const auto version = header.read<std::uint32_t>();
    if (version != kBinaryVersion)
        throw std::runtime_error(std::format("不支援的二進位目錄版本 {}", version));
    const auto uncompressedSize = header.read<std::uint32_t>();
    const auto compressedSize = header.read<std::uint32_t>();
    if (compressedSize != fileBytes.size() - kBinaryHeaderSize)
        throw std::runtime_error("二進位目錄壓縮長度不符");
    if (uncompressedSize == 0 || uncompressedSize > kMaxUncompressedBytes)
        throw std::runtime_error("二進位目錄解壓縮長度無效");

    std::vector<std::uint8_t> payload(uncompressedSize);
    z_stream stream{};
    stream.next_in = const_cast<Bytef*>(fileBytes.data() + kBinaryHeaderSize);
    stream.avail_in = static_cast<uInt>(compressedSize);
    stream.next_out = payload.data();
    stream.avail_out = static_cast<uInt>(uncompressedSize);
    if (inflateInit(&stream) != Z_OK)
        throw std::runtime_error("無法初始化目錄資料解壓縮器");
    boost::scope::scope_exit cleanup([&] { inflateEnd(&stream); });

    const int status = inflate(&stream, Z_FINISH);
    if (status != Z_STREAM_END || stream.avail_in != 0 || stream.avail_out != 0
        || stream.total_out != uncompressedSize)
        throw std::runtime_error("二進位目錄資料解壓縮失敗或已損毀");
    return payload;
}

}
