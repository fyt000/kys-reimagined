#include "GameVersion.h"

#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/trim.hpp>
#include <fstream>
#include <string_view>

namespace KysChess
{

std::string loadGameVersion(const std::filesystem::path& dataRoot)
{
    const auto trim = [](std::string_view text) {
        return boost::trim_copy_if(text, boost::is_any_of(" \t\r\n"));
    };
    std::ifstream input(dataRoot / "config" / "release.ini", std::ios::binary);
    std::string line;
    bool releaseSection = false;
    while (std::getline(input, line))
    {
        const auto value = trim(line);
        if (value.empty() || value.starts_with(';') || value.starts_with('#'))
        {
            continue;
        }
        if (value.front() == '[' && value.back() == ']')
        {
            releaseSection = trim(value.substr(1, value.size() - 2)) == "release";
            continue;
        }
        if (!releaseSection)
        {
            continue;
        }
        const auto separator = value.find('=');
        if (separator == std::string_view::npos || trim(value.substr(0, separator)) != "version")
        {
            continue;
        }
        const auto version = trim(value.substr(separator + 1));
        return version.empty() ? "dev" : std::string(version);
    }
    return "dev";
}

bool chessGameVersionsCompatible(std::string_view savedVersion, std::string_view currentVersion)
{
    // Release compatibility must be expanded explicitly after verifying older replays, never inferred automatically from version numbers.
    return savedVersion == currentVersion
        || savedVersion == "dev"
        || currentVersion == "dev"
        || (savedVersion == "0.2.21" && currentVersion == "0.2.22");
}

}
