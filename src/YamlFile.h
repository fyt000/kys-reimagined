#pragma once

#include "Utf8Path.h"
#include <yaml-cpp/yaml.h>

#include <cerrno>
#include <format>
#include <fstream>

namespace KysChess
{
inline std::string yamlFileError(const std::filesystem::path& path, const std::exception& error)
{
    return std::format("無法讀取檔案\n{}\n{}", pathToUtf8(path), error.what());
}

// Keep the native path through open. yaml-cpp's narrow LoadFile uses the Windows code page.
inline YAML::Node loadYamlFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        const int code = errno;
        const auto reason = code == ENOENT ? "找不到檔案，請確認遊戲已完整解壓縮。"
            : code == EACCES ? "存取遭拒，請檢查檔案權限或是否被其他程式占用。"
            : "無法開啟檔案，請檢查檔案與磁碟狀態。";
        throw YAML::Exception(YAML::Mark::null_mark(), std::format("{}（錯誤碼 {}）", reason, code));
    }
    auto root = YAML::Load(input);
    if (input.bad())
        throw YAML::Exception(YAML::Mark::null_mark(), "讀取檔案時發生錯誤，請檢查磁碟狀態。");
    return root;
}
}
