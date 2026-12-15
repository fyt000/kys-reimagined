#pragma once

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

    std::uint8_t readU8()
    {
        require(1);
        return bytes_[offset_++];
    }

    std::uint16_t readU16()
    {
        require(2);
        const auto v = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(bytes_[offset_])
            | (static_cast<std::uint16_t>(bytes_[offset_ + 1]) << 8));
        offset_ += 2;
        return v;
    }

    std::int16_t readI16()
    {
        return static_cast<std::int16_t>(readU16());
    }

    std::uint32_t readU32()
    {
        require(4);
        const auto v = static_cast<std::uint32_t>(bytes_[offset_])
            | (static_cast<std::uint32_t>(bytes_[offset_ + 1]) << 8)
            | (static_cast<std::uint32_t>(bytes_[offset_ + 2]) << 16)
            | (static_cast<std::uint32_t>(bytes_[offset_ + 3]) << 24);
        offset_ += 4;
        return v;
    }

    std::int32_t readI32()
    {
        return static_cast<std::int32_t>(readU32());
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
    const auto version = header.readU32();
    if (version != kBinaryVersion)
        throw std::runtime_error(std::format("不支援的二進位目錄版本 {}", version));
    const auto uncompressedSize = header.readU32();
    const auto compressedSize = header.readU32();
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
    struct InflateGuard
    {
        z_stream* target;
        ~InflateGuard() { inflateEnd(target); }
    } guard{&stream};

    const int status = inflate(&stream, Z_FINISH);
    if (status != Z_STREAM_END || stream.avail_in != 0 || stream.avail_out != 0
        || stream.total_out != uncompressedSize)
        throw std::runtime_error("二進位目錄資料解壓縮失敗或已損毀");
    return payload;
}

}
