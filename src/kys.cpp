#include "Application.h"
#include "Audio.h"
#include "ChessContentLoader.h"
#include "Engine.h"
#include "GameUtil.h"
#include "UiFlow.h"

#ifdef KYS_SWARM_APP
#include "SwarmScene.h"
#include "SwarmStartup.h"
#else
#include "TitleScene.h"
#endif

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL_main.h>

#include <charconv>
#include <filesystem>
#include <string_view>

#ifdef SDL_PLATFORM_IOS
#include "IOSPlatform.h"
#else
#ifdef _WIN32
#include <Windows.h>
#endif
#endif

#if !defined(SDL_PLATFORM_IOS) && !defined(KYS_SWARM_APP)
namespace
{

std::string gamePathText(const std::filesystem::path& path)
{
    auto result = path.generic_string();
    if (!result.ends_with('/'))
    {
        result += '/';
    }
    return result;
}

}    //namespace
#endif

static UiTask<> runGame(UiSession& session)
{
    UiFlow ui(session);
#ifdef KYS_SWARM_APP
    co_await KysChess::Swarm::run(ui);
#else
    TitleScene title;
    co_await title.run(ui);
#endif
}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[])
{
#ifdef _WIN32
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
#endif
    std::optional<int> fighter;
#ifdef SDL_PLATFORM_IOS
    // UIKit can supply launch arguments unrelated to game content.
    if (!KysIOS::initializePaths())
    {
        SDL_Log("Cannot initialize game paths: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
#elif defined(KYS_SWARM_APP)
    if (!KysChess::Swarm::initializePaths(argc > 1 ? argv[1] : nullptr))
        return SDL_APP_FAILURE;
#else
    const auto editorFlag = [&](int i) { return i < argc && std::string_view(argv[i]) == "--fighter-editor"; };
    const bool hasPath = argc >= 2 && !editorFlag(1);
    if (hasPath)
    {
        GameUtil::PATH() = gamePathText(argv[1]);
    }
#ifdef _WIN32
    else
    {
        const auto roots = KysChess::discoverChessContentRoots(KysChess::currentExecutablePath());
        std::filesystem::current_path(roots.dataRoot.parent_path());
        GameUtil::PATH() = gamePathText(roots.dataRoot.filename());
    }
#endif
#ifndef __EMSCRIPTEN__
    const int option = hasPath ? 2 : 1;
    if (editorFlag(option))
    {
        fighter = 0;
        if (argc > option + 1)
        {
            const std::string_view id(argv[option + 1]);
            auto result = std::from_chars(id.data(), id.data() + id.size(), *fighter);
            if (result.ec != std::errc{} || result.ptr != id.data() + id.size() || *fighter < 0 || *fighter > 999)
            {
                SDL_Log("--fighter-editor expects a fighter ID between 000 and 999");
                return SDL_APP_FAILURE;
            }
        }
    }
#endif
#endif
    LOG("Game path is {}\n", GameUtil::PATH());
    auto* app = new Application;
    *appstate = app;
    app->start(runGame, fighter);
#ifdef SDL_PLATFORM_IOS
    KysIOS::installBackButton(Engine::getInstance()->getWindow());
#endif
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event)
{
    static_cast<Application*>(appstate)->enqueueEvent(*event);
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* appstate)
{
    return static_cast<Application*>(appstate)->iterate() ? SDL_APP_CONTINUE : SDL_APP_SUCCESS;
}

void SDL_AppQuit(void* appstate, SDL_AppResult)
{
    if (!appstate) return; // SDL also calls this when path initialization fails.
    delete static_cast<Application*>(appstate);
    Audio::getInstance()->shutdown();
}
