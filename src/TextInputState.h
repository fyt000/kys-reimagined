#pragma once

#include "DisplayText.h"
#include "UiTypes.h"
#include <SDL3/SDL_events.h>
#include <algorithm>
#include <array>

// Single-line append input. SDL preedit offsets count characters, drawing uses UTF-8 bytes.
struct TextInputState
{
    explicit TextInputState(UiRect area = {}) : area(area) {}
    const UiRect area;
    bool active{};
    std::string text, composition;
    std::size_t cursor{}, selectionEnd{};

    bool handle(const SDL_Event& event)
    {
        if (event.type == SDL_EVENT_TEXT_EDITING)
        {
            ended_ |= !composition.empty() && !*event.edit.text;
            composition = event.edit.text;
            cursor = event.edit.start < 0 ? composition.size() : byteOffset(event.edit.start);
            selectionEnd = byteOffset(event.edit.length, cursor);
            return true;
        }
        if (event.type == SDL_EVENT_TEXT_INPUT)
        {
            ended_ |= !composition.empty();
            composition.clear();
            cursor = selectionEnd = 0;
            text += event.text.text;
            return true;
        }
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) return false;
        const auto key = event.key.key;
        const auto it = std::ranges::find(keys, key);
        if (it == keys.end()) return !composition.empty();

        // An IME can swallow key-down, leaving just a release after commit or clear.
        auto& held = suppressed_[it - keys.begin()];
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        if (down && !event.key.repeat)
        {
            ended_ = false;
            held = !composition.empty();
        }
        const bool editing = held || ended_ || !composition.empty();
        if (!down) held = false;
        if (editing || key == SDLK_SPACE) return true;
        if (key != SDLK_BACKSPACE || !down) return false;
        if (!text.empty())
        {
            auto last = text.size() - 1;
            while (last && (text[last] & 0xC0) == 0x80) --last;
            text.erase(last);
        }
        return true;
    }

    void reset()
    {
        active = false;
        composition.clear();
        cursor = selectionEnd = 0;
        suppressed_ = {};
        ended_ = false;
    }

private:
    std::size_t byteOffset(int count, std::size_t offset = 0) const
    {
        while (count-- > 0 && offset < composition.size())
            offset += KysChess::utf8DisplayTextCharacterLength(static_cast<unsigned char>(composition[offset]));
        return offset;
    }

    static constexpr std::array<SDL_Keycode, 4> keys{SDLK_RETURN, SDLK_SPACE, SDLK_ESCAPE, SDLK_BACKSPACE};
    std::array<bool, keys.size()> suppressed_{};
    bool ended_{};
};
