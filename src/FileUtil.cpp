#include "FileUtil.h"

#include <ctime>
#include <sys/stat.h>

namespace FileUtil
{

bool fileExist(std::string_view path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(KysChess::pathFromUtf8(path), ec);
}

std::vector<char> readFile(std::string_view path)
{
    std::ifstream input(KysChess::pathFromUtf8(path), std::ios::binary | std::ios::ate);
    if (!input)
    {
        return {};
    }
    const auto size = input.tellg();
    if (size <= 0)
    {
        return {};
    }
    std::vector<char> buffer(static_cast<std::size_t>(size));
    input.seekg(0, std::ios::beg);
    input.read(buffer.data(), size);
    return buffer;
}

std::string readFileToString(std::string_view path)
{
    std::ifstream input(KysChess::pathFromUtf8(path), std::ios::binary | std::ios::ate);
    if (!input)
    {
        return {};
    }
    const auto size = input.tellg();
    if (size <= 0)
    {
        return {};
    }
    std::string content(static_cast<std::size_t>(size), '\0');
    input.seekg(0, std::ios::beg);
    input.read(content.data(), size);
    return content;
}

int writeStringToFile(std::string_view content, std::string_view path)
{
    std::ofstream output(KysChess::pathFromUtf8(path), std::ios::binary | std::ios::trunc);
    if (!output)
    {
        return -1;
    }
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    return output ? static_cast<int>(content.size()) : -1;
}

bool makePath(std::string_view path)
{
    if (path.empty())
    {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(KysChess::pathFromUtf8(path), ec);
    return !ec;
}

std::string getParentPath(std::string_view path)
{
    return KysChess::pathToUtf8(KysChess::pathFromUtf8(path).parent_path());
}

std::string getFileExt(std::string_view path)
{
    auto ext = KysChess::pathToUtf8(KysChess::pathFromUtf8(path).extension());
    if (!ext.empty() && ext.front() == '.')
    {
        ext.erase(ext.begin());
    }
    return ext;
}

std::string getFileMainNameWithoutPath(std::string_view path)
{
    return KysChess::pathToUtf8(KysChess::pathFromUtf8(path).stem());
}

std::string getFileTime(std::string_view path)
{
    std::tm local{};
#ifdef _WIN32
    struct _stat64 info{};
    if (_wstat64(KysChess::pathFromUtf8(path).c_str(), &info) != 0 || _localtime64_s(&local, &info.st_mtime) != 0)
#else
    struct stat info{};
    if (stat(KysChess::pathFromUtf8(path).c_str(), &info) != 0 || !localtime_r(&info.st_mtime, &local))
#endif
    {
        return {};
    }
    char result[20]{};
    std::strftime(result, sizeof(result), "%Y-%m-%d %H:%M:%S", &local);
    return result;
}

}    // namespace FileUtil
