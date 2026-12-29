#pragma once

#include "GameUtil.h"
#include "UIRenderer.h"
#include "UiFlow.h"
#include "UiTestDriver.h"
#include <filesystem>
#include <stdexcept>

namespace UiTests
{
// Record real screen drawing without a display. Font needs the tracked conversion dictionaries.
struct UiTestDrawing
{
    std::string oldPath = std::exchange(GameUtil::PATH(), std::filesystem::exists("assets/cc") ? "assets/"
        : (std::filesystem::path(__FILE__).parent_path().parent_path() / "assets").generic_string() + "/");
    UIRenderer::Drawing drawing;
    UIRenderer::Recording recording = UIRenderer::getInstance()->record(drawing);

    ~UiTestDrawing() { GameUtil::PATH() = std::move(oldPath); }
};

inline UiTask<> idle()
{
    UiSignal never;
    co_await never.wait();
}

struct MemoryUi
{
    int frames{}, dismissals{}, resets{};
    std::vector<std::string> drawn;
    std::function<void()> onPresent = [] {};
    std::function<void(Widget&)> onInput = [](Widget&) {};
    std::function<bool()> pending = [] { return false; };

    explicit MemoryUi(std::chrono::steady_clock::duration interval = std::chrono::milliseconds(1), bool fixed = true)
        : session({
            .present = [this] {
                if (++frames > 100) throw std::runtime_error("UI did not finish");
                onPresent();
            },
            .drawScrim = [this] { drawn.push_back("dim"); },
            .modalDismissed = [this] { ++dismissals; },
            .dispatchInput = [this](UiSession&, Widget* target, std::uint64_t) {
                if (target) onInput(*target);
            },
            .inputPending = [this] { return pending(); },
            .rejectHeldInput = [this] { ++resets; },
            .fixedStep = fixed,
        }, interval) {}

    UiSession session;
    UiFlow ui{session};

    void run(UiTask<> app, UiTask<> system = idle()) { runUi(session, std::move(app), std::move(system)); }

    template<class View>
    auto show(View& view, UiTask<> work = boost::cobalt::noop{})
    {
        std::optional<typename View::Decision> result;
        auto app = [&]() -> UiTask<> { result.emplace(co_await ui.run(view, std::move(work))); };
        run(app());
        return std::move(result).value();
    }
};

struct TestView : UiScreen<int>
{
    explicit TestView(MemoryUi& memory, std::string name = "view", UiLayer layer = UiLayer::Screen) :
        UiScreen(layer), memory(memory), name(std::move(name))
    {
        onClick([this] { ++confirms; complete(42); });
    }

    bool answer(int value) { return activate(resultAction(value)); }
    void draw() override { memory.drawn.push_back(name); }
    PointerResult onPointerEvent(const PointerEvent& event) override
    {
        if (event.phase != PointerPhase::Cancel) return PointerResult::Ignored;
        ++pointerCancels;
        return PointerResult::Handled;
    }

    int pointerCancels{}, confirms{};
    MemoryUi& memory;
    std::string name;
};

inline SDL_Event keyEvent(SDL_Keycode code, bool down)
{
    return {.key = {.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, .key = code, .down = down}};
}

inline void key(Widget& target, SDL_Keycode code = SDLK_RETURN, SDL_EventType type = SDL_EVENT_KEY_UP)
{
    target.dispatchInput(keyEvent(code, type == SDL_EVENT_KEY_DOWN));
}

inline void gamepad(Widget& target, SDL_GamepadButton code, bool down = false)
{
    target.dispatchInput({.gbutton = {.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP,
        .button = Uint8(code), .down = down}});
}

inline void pointer(Widget& view, PointerPhase phase, UiPoint point, Uint8 button = SDL_BUTTON_LEFT)
{
    view.dispatchPointerEvent({.phase = phase, .button = button, .uiPosition = point, .insidePresent = true});
}

inline void click(Widget& view, UiPoint point)
{
    pointer(view, PointerPhase::ButtonDown, point);
    pointer(view, PointerPhase::ButtonUp, point);
}

inline void touch(Widget& view, PointerPhase phase, UiPoint at, std::uint64_t timestamp = 0)
{
    view.dispatchPointerEvent({.phase = phase, .source = PointerSource::Touch, .pointerId = 1,
        .button = SDL_BUTTON_LEFT, .uiPosition = at, .insidePresent = true, .timestamp = timestamp});
}

inline void tap(Widget& view, UiPoint at, std::uint64_t timestamp = 0)
{
    touch(view, PointerPhase::ButtonDown, at, timestamp);
    touch(view, PointerPhase::ButtonUp, at, timestamp + 1);
}
}
