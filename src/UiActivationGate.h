#pragma once

#include "UiNavigation.h"
#include <map>

// One physical press belongs to the screen that received it. Only held navigation buttons repeat.
class UiActivationGate
{
    struct Press
    {
        Uint32 down, device, code;
        auto operator<=>(const Press&) const = default;
    };

    std::map<Press, bool> held_;
    std::optional<SDL_Event> repeat_;
    Uint64 due_{};

public:
    void rejectHeld()
    {
        for (auto& [key, accepted] : held_) accepted = false;
        repeat_.reset();
    }

    void reset() { held_.clear(); repeat_.reset(); }

    void removeGamepad(SDL_JoystickID device)
    {
        std::erase_if(held_, [device](const auto& item) {
            return item.first.down == SDL_EVENT_GAMEPAD_BUTTON_DOWN && item.first.device == device;
        });
        if (repeat_ && repeat_->gbutton.which == device) repeat_.reset();
    }

    bool observe(const SDL_Event& event, bool eligible, Uint64 now)
    {
        Press press{};
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            press = {SDL_EVENT_KEY_DOWN, event.key.which, event.key.key};
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            press = {SDL_EVENT_MOUSE_BUTTON_DOWN, event.button.which, event.button.button};
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            press = {SDL_EVENT_GAMEPAD_BUTTON_DOWN, event.gbutton.which, event.gbutton.button};
            if (repeat_ && repeat_->gbutton.which == press.device && repeat_->gbutton.button == press.code)
                repeat_.reset();
            break;
        default:
            return eligible;
        }
        if (event.type != press.down)
        {
            auto key = held_.extract(press);
            return eligible && key && key.mapped();
        }
        auto& accepted = held_.try_emplace(press, eligible).first->second;
        accepted &= eligible;
        if (accepted && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && uiNavigation(event))
        {
            repeat_ = event;
            due_ = now + 250;
        }
        return accepted;
    }

    std::optional<SDL_Event> repeat(Uint64 now)
    {
        if (!repeat_ || now < due_) return {};
        due_ = now + 100;
        return repeat_;
    }
};
