#include "SwarmStartup.h"

#include "FileUtil.h"
#include "GameUtil.h"
#include "Utf8Path.h"

#include <SDL3/SDL.h>
#include <vector>

namespace KysChess::Swarm
{
namespace fs = std::filesystem;

std::optional<fs::path> resolveDataRoot(const fs::path& executableDirectory, const fs::path& requested)
{
    std::error_code error;
    auto root = requested;
    if (root.empty() && fs::is_directory(executableDirectory / "game", error))
        root = executableDirectory / "game";
    if (root.empty())
    {
        // MSBuild and CMake place the executable at different depths under build/.
        auto dir = fs::canonical(executableDirectory, error);
        while (dir != dir.root_path() && dir.filename() != "build" && !fs::exists(dir / ".git", error))
            dir = dir.parent_path();
        if (dir == dir.root_path()) return std::nullopt;
        root = dir.filename() == "build" ? dir / "swarm/game" : dir / "build/swarm/game";
    }

    root = fs::canonical(root, error);
    if (error) return std::nullopt;
    for (const auto* file : {"config/swarm_effects.yaml", "resource/fight/swarm.zip",
             "resource/swarm/0.webp", "resource/swarm/effects.zip", "resource/swarm/kit-world.zip"})
    {
        if (!fs::is_regular_file(root / file, error)) return std::nullopt;
    }
    return root;
}

bool initializePaths(const char* requested)
{
#ifdef __EMSCRIPTEN__
    // The private manifest has already registered the virtual /game tree.
    const auto root = resolveDataRoot({}, GameUtil::PATH());
#else
    const auto* base = SDL_GetBasePath();
    const auto root = resolveDataRoot(pathFromUtf8(base ? base : ""), pathFromUtf8(requested ? requested : ""));
#endif
    if (!root)
    {
        constexpr auto message = "找不到完整的群俠劫資料。\n請解壓縮整個遊戲包，確認執行檔旁有 game 資料夾。";
        SDL_Log("%s", message);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "群俠劫 SWARM", message, nullptr);
        return false;
    }

#ifndef __EMSCRIPTEN__
    fs::current_path(root->parent_path());
    GameUtil::PATH() = pathToUtf8(root->filename()) + "/";
#endif
    return true;
}

ChangelogData loadChangelog(const fs::path& dataRoot)
{
    std::vector<fs::path> candidates;
    if (!dataRoot.empty())
    {
        candidates.push_back(dataRoot / "config/swarm_changelog.md");
    }
    else
    {
        candidates.push_back(pathFromUtf8(GameUtil::PATH()) / "config/swarm_changelog.md");
        candidates.push_back("swarm/changelog.md");
        candidates.push_back("../swarm/changelog.md");
    }
    for (const auto& path : candidates)
    {
        std::error_code error;
        if (!fs::is_regular_file(path, error)) continue;
        if (auto content = FileUtil::readFileToString(pathToUtf8(path)); !content.empty())
            return parseChangelog(content);
    }
    return {.error = "找不到更新日誌。"};
}
}
