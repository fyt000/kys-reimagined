#ifndef KYS_SRC_FILE_UTIL_H
#define KYS_SRC_FILE_UTIL_H

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "Utf8Path.h"

namespace FileUtil
{

std::string normalizeAssetPath(std::string path);
std::vector<int> findIntegers(std::string_view text);
bool fileExist(std::string_view path);
std::vector<char> readFile(std::string_view path);
std::string readFileToString(std::string_view path);
int writeStringToFile(std::string_view content, std::string_view path);
bool makePath(std::string_view path);
std::string getParentPath(std::string_view path);
std::string getFileExt(std::string_view path);
std::string getFileMainNameWithoutPath(std::string_view path);
std::string getFileTime(std::string_view path);

template <typename T>
void readFileToVector(std::string_view path, std::vector<T>& out)
{
    out.clear();
    std::ifstream input(KysChess::pathFromUtf8(path), std::ios::binary | std::ios::ate);
    if (!input)
    {
        return;
    }
    const auto size = input.tellg();
    if (size <= 0)
    {
        return;
    }
    const auto count = static_cast<std::size_t>(size) / sizeof(T);
    out.resize(count);
    input.seekg(0, std::ios::beg);
    input.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(count * sizeof(T)));
}

}    // namespace FileUtil

#endif // KYS_SRC_FILE_UTIL_H
