#include "Application.h"
#include "Audio.h"
#include "ChessContentLoader.h"
#include "Engine.h"
#include "GameUtil.h"

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL_main.h>

#include <filesystem>

#ifdef SDL_PLATFORM_IOS
#include "IOSPlatform.h"
#else
#ifdef _WIN32
#include <Windows.h>
#endif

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

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[])
{
#ifdef _WIN32
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
#endif
#ifdef SDL_PLATFORM_IOS
    // UIKit can supply launch arguments unrelated to game content.
    if (!KysIOS::initializePaths())
    {
        SDL_Log("Cannot initialize game paths: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
#else
    if (argc >= 2)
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
#endif
    LOG("Game path is {}\n", GameUtil::PATH());
    auto* app = new Application;
    *appstate = app;
    app->start();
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
