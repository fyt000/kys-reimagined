#pragma once

#include <SDL3/SDL.h>
#include <optional>

struct UiNavigation
{
    enum Action { Left, Right, Up, Down, Next, Previous, PageUp, PageDown, First, Last };
    Action action;
    bool repeated{};

    int dx() const { return action == Left ? -1 : action == Right ? 1 : 0; }
    int dy() const { return action == Up ? -1 : action == Down ? 1 : 0; }
    bool isPage() const { return action == PageUp || action == PageDown; }
    bool isScrollKey() const { return isPage() || action == First || action == Last; }
    int step(int columns = 1) const
    {
        if (dy()) return dy() * columns;
        return action == Left || action == Previous || action == PageUp || action == First ? -1 : 1;
    }
};

inline std::optional<UiNavigation> uiNavigation(const SDL_Event& event, bool wasd = false)
{
    using enum UiNavigation::Action;
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
    {
        switch (event.gbutton.button)
        {
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return UiNavigation{Previous};
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return UiNavigation{Next};
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return UiNavigation{Left};
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return UiNavigation{Right};
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return UiNavigation{Up};
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return UiNavigation{Down};
        }
    }
    if (event.type != SDL_EVENT_KEY_DOWN) return {};
    const bool repeat = event.key.repeat;
    switch (event.key.key)
    {
    case SDLK_LEFT: return UiNavigation{Left, repeat};
    case SDLK_RIGHT: return UiNavigation{Right, repeat};
    case SDLK_UP: return UiNavigation{Up, repeat};
    case SDLK_DOWN: return UiNavigation{Down, repeat};
    case SDLK_TAB: return UiNavigation{event.key.mod & SDL_KMOD_SHIFT ? Previous : Next, repeat};
    case SDLK_PAGEUP: return UiNavigation{PageUp, repeat};
    case SDLK_PAGEDOWN: return UiNavigation{PageDown, repeat};
    case SDLK_HOME: return UiNavigation{First, repeat};
    case SDLK_END: return UiNavigation{Last, repeat};
    }
    if (wasd)
    {
        switch (event.key.key)
        {
        case SDLK_A: return UiNavigation{Left, repeat};
        case SDLK_D: return UiNavigation{Right, repeat};
        case SDLK_W: return UiNavigation{Up, repeat};
        case SDLK_S: return UiNavigation{Down, repeat};
        }
    }
    return {};
}
