#include "GameUtil.h"

#include "GameVersion.h"
#include "StringUtil.h"

#include <charconv>
#include <fstream>

#ifdef __EMSCRIPTEN__
EM_JS(int, prepare_asset_file, (const char* path, int retry), {
    return Module.kysLazyAssets.prepareFile(UTF8ToString(path), retry);
});
#endif

AssetReadiness GameUtil::prepareAssetFile(const std::string& path, bool retry)
{
#ifdef __EMSCRIPTEN__
    return static_cast<AssetReadiness>(prepare_asset_file(path.c_str(), retry));
#else
    return FileUtil::fileExist(path) ? AssetReadiness::Ready : AssetReadiness::Absent;
#endif
}

GameUtil::GameUtil()
{
    loadRuntimeConfig();
    versionStorage() = KysChess::loadGameVersion(GameUtil::PATH());
}

void GameUtil::loadRuntimeConfig()
{
    // Keep typed defaults ("Heroes Drift", walk delay 1, etc.) and honor optional user overrides if present.
    std::ifstream input(KysChess::pathFromUtf8(GameUtil::PATH() + "config/kysmod.ini"), std::ios::binary);
    if (!input)
    {
        return;
    }
    auto parseInt = [](std::string_view text, int fallback) {
        int value = fallback;
        std::from_chars(text.data(), text.data() + text.size(), value);
        return value;
    };
    std::string line;
    while (std::getline(input, line))
    {
        const auto trimmed = StringUtil::trim(line);
        if (trimmed.empty() || trimmed.front() == '#' || trimmed.front() == ';' || trimmed.front() == '[')
        {
            continue;
        }
        const auto eq = trimmed.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        const auto key = StringUtil::toLowerCase(StringUtil::trim(std::string_view(trimmed).substr(0, eq)));
        const auto val = StringUtil::trim(std::string_view(trimmed).substr(eq + 1));
        if (key == "title" && !val.empty()) runtimeConfig_.title = val;
        else if (key == "walk_speed") runtimeConfig_.walkSpeed = parseInt(val, runtimeConfig_.walkSpeed);
        else if (key == "renderer") runtimeConfig_.renderer = val;
        else if (key == "render_message") runtimeConfig_.renderMessage = parseInt(val, 0) != 0;
        else if (key == "stat_font") runtimeConfig_.statFont = parseInt(val, 0);
        else if (key == "png_from_path") runtimeConfig_.pngFromPath = parseInt(val, 0);
    }
}
