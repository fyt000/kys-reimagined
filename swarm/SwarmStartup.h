#pragma once

#include "ChangelogData.h"

#include <filesystem>
#include <optional>

namespace KysChess::Swarm
{
std::optional<std::filesystem::path> resolveDataRoot(
    const std::filesystem::path& executableDirectory, const std::filesystem::path& requested = {});
bool initializePaths(const char* requested);
ChangelogData loadChangelog(const std::filesystem::path& dataRoot = {});
}
