#include "ChessUiStyle.h"
#include "Engine.h"
#include "SystemSettings.h"

#include <catch2/catch_test_macros.hpp>
#include <glaze/json.hpp>

TEST_CASE("Settings preserve defaults in older saves and round-trip edited preferences", "[chess][settings]")
{
    SystemSettingsData settings;
    REQUIRE_FALSE(glz::read_json(settings, R"({"musicVolume":37})"));
    CHECK(settings.battleFogOfWar);
    CHECK(settings.swarmScreenShake);
    CHECK(settings.positionSwapEnabled);
    CHECK_FALSE(settings.preBattleTapAnywhere);
    CHECK_FALSE(settings.borderlessFullscreen);
    CHECK_FALSE(settings.preparationGuideSeen);
    CHECK_FALSE(settings.preparationSingleClick);
    CHECK(settings.acrylicPanels);
    CHECK(settings.panelBlur == 50);
    CHECK(settings.panelTransparency == 38);
    for (bool enabled : {true, false})
    {
        settings.battleFogOfWar = settings.positionSwapEnabled = enabled;
        settings.swarmScreenShake = enabled;
        settings.preBattleTapAnywhere = settings.borderlessFullscreen = enabled;
        settings.preparationGuideSeen = settings.preparationSingleClick = enabled;
        settings.acrylicPanels = enabled;
        settings.panelBlur = 73;
        settings.panelTransparency = 42;
        std::string payload;
        REQUIRE_FALSE(glz::write_json(settings, payload));
        SystemSettingsData restored;
        REQUIRE_FALSE(glz::read_json(restored, payload));
        CHECK(restored == settings);
        CHECK(restored.musicVolume == 37);
    }
}

TEST_CASE("Panel blur and tint can be tuned independently", "[chess][ui][settings]")
{
    using namespace KysChess::ChessUiStyle;
    SystemSettingsData settings;
    const auto initial = panelGlass(settings);
    CHECK(initial.top.a == 152);
    CHECK(initial.bottom.a == 166);
    for (int blur : {0, 17, 50, 85, 100})
    {
        settings.panelBlur = blur;
        const auto material = panelGlass(settings);
        CHECK(material.blurPercent == blur);
        CHECK(material.top.a == initial.top.a);
        CHECK(material.bottom.a == initial.bottom.a);
    }
    settings.panelBlur = 72;
    settings.panelTransparency = 0;
    CHECK(panelGlass(settings).top.a == 255);
    CHECK(panelGlass(settings).bottom.a == 255);
    settings.panelTransparency = 100;
    CHECK(panelGlass(settings).top.a == 0);
    CHECK(panelGlass(settings).bottom.a == 0);
    CHECK(panelGlass(settings).blurPercent == 72);
    CHECK(popupGlass.blurPercent == 100);
    CHECK(popupGlass.top.a > initial.top.a);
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
