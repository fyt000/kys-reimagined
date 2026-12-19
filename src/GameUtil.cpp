#include "GameUtil.h"

#include "GameVersion.h"
#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/trim.hpp>

#include <charconv>
#include <fstream>

#ifdef __EMSCRIPTEN__
EM_JS(int, prepare_asset_file, (const char* path), {
    return Module.kysLazyAssets.prepareFile(UTF8ToString(path));
});
#endif

AssetReadiness GameUtil::prepareAssetFile(const std::string& path)
{
#ifdef __EMSCRIPTEN__
    return static_cast<AssetReadiness>(prepare_asset_file(path.c_str()));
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
    // Honor optional user overrides of the typed defaults.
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
        boost::trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' || line.front() == '[')
        {
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        auto key = line.substr(0, eq);
        boost::trim_right(key);
        boost::to_lower(key);
        const auto val = boost::trim_left_copy(std::string_view(line).substr(eq + 1));
        if (key == "title" && !val.empty()) runtimeConfig_.title = val;
        else if (key == "walk_speed") runtimeConfig_.walkIntervalMs = parseInt(val, runtimeConfig_.walkIntervalMs);
        else if (key == "renderer") runtimeConfig_.renderer = val;
        else if (key == "render_message") runtimeConfig_.renderMessage = parseInt(val, 0) != 0;
        else if (key == "stat_font") runtimeConfig_.statFont = parseInt(val, 0);
        else if (key == "png_from_path") runtimeConfig_.pngFromPath = parseInt(val, 0);
    }
}
