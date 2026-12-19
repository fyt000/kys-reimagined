#include "Engine.h"
#include "SystemSettings.h"

#include <catch2/catch_test_macros.hpp>
#include <glaze/json.hpp>

TEST_CASE("Settings preserve defaults in older saves and round-trip edited preferences", "[chess][settings]")
{
    SystemSettingsData settings;
    REQUIRE_FALSE(glz::read_json(settings, R"({"musicVolume":37})"));
    CHECK(settings.battleFogOfWar);
    CHECK(settings.ringRendering == RingRendering::Preload);
    CHECK(settings.positionSwapEnabled);
    CHECK_FALSE(settings.preBattleTapAnywhere);
    CHECK_FALSE(settings.borderlessFullscreen);
    CHECK_FALSE(settings.preparationGuideSeen);
    CHECK_FALSE(settings.preparationSingleClick);
    for (bool enabled : {true, false})
    {
        settings.battleFogOfWar = settings.positionSwapEnabled = enabled;
        settings.ringRendering = enabled ? RingRendering::Native : RingRendering::Preload;
        settings.preBattleTapAnywhere = settings.borderlessFullscreen = enabled;
        settings.preparationGuideSeen = settings.preparationSingleClick = enabled;
        std::string payload;
        REQUIRE_FALSE(glz::write_json(settings, payload));
        SystemSettingsData restored;
        REQUIRE_FALSE(glz::read_json(restored, payload));
        CHECK(restored == settings);
        CHECK(restored.musicVolume == 37);
    }
}

TEST_CASE("FullscreenHotkey_ConsumesBothEdgesAndIgnoresModifiedKeys", "[ui][fullscreen]")
{
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.key = SDLK_F10;
    CHECK(Engine::isFullscreenHotkey(event) == Engine::supportsDesktopFullscreen());

    event.key.repeat = true;
    CHECK(Engine::isFullscreenHotkey(event) == Engine::supportsDesktopFullscreen());
    event.type = SDL_EVENT_KEY_UP;
    CHECK(Engine::isFullscreenHotkey(event) == Engine::supportsDesktopFullscreen());

    for (const auto mod : {SDL_KMOD_SHIFT, SDL_KMOD_CTRL, SDL_KMOD_ALT, SDL_KMOD_GUI})
    {
        event.key.mod = mod;
        CHECK_FALSE(Engine::isFullscreenHotkey(event));
    }
    event.key.mod = SDL_KMOD_CAPS | SDL_KMOD_NUM;
    CHECK(Engine::isFullscreenHotkey(event) == Engine::supportsDesktopFullscreen());
    event.key.mod = 0;
    event.key.key = SDLK_F1;
    CHECK_FALSE(Engine::isFullscreenHotkey(event));
    event.key.key = SDLK_F10;
    event.type = SDL_EVENT_FIRST;
    CHECK_FALSE(Engine::isFullscreenHotkey(event));
}
