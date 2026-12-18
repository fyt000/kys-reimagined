#include "TextInputState.h"
#include "UiTestSupport.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

using namespace UiTests;

namespace
{
SDL_Event editing(const char* text, int start = 0, int length = 0)
{
    return {.edit = {.type = SDL_EVENT_TEXT_EDITING, .text = text, .start = start, .length = length}};
}

SDL_Event commit(const char* text)
{
    return {.text = {.type = SDL_EVENT_TEXT_INPUT, .text = text}};
}
}

TEST_CASE("Backspace removes one UTF-8 code point", "[ui][text-input]")
{
    TextInputState state;
    state.text = "前Aé😀";
    for (const char* expected : {"前Aé", "前A", "前", "", ""})
    {
        CHECK(state.handle(keyEvent(SDLK_BACKSPACE, true)));
        CHECK(state.text == expected);
    }
}

TEST_CASE("SDL character offsets highlight whole UTF-8 characters without editing committed text", "[ui][text-input]")
{
    TextInputState state;
    state.text = "原文";
    state.handle(editing("ni"));
    state.handle(editing("Aé中😀", 2, 2));
    CHECK(state.composition == "Aé中😀");
    CHECK(state.cursor == 3);
    CHECK(state.selectionEnd == 10);
    CHECK(state.text == "原文");
    state.handle(editing("新", -1, -1));
    CHECK(state.cursor == 3);
    CHECK(state.selectionEnd == 3);
    for (auto event : {commit("新"), editing(""), commit(""), editing("取消"), editing("")})
        CHECK(state.handle(event));
    CHECK(state.text == "原文新");
    CHECK(state.composition.empty());
    state.handle(editing("未完成"));
    state.reset();
    CHECK(state.composition.empty());
    CHECK(state.cursor == 0);
    CHECK(state.text == "原文新");
}

TEST_CASE("IME releases never delete text or activate a dialog, even without key-down", "[ui][text-input]")
{
    auto code = GENERATE(SDLK_RETURN, SDLK_SPACE, SDLK_ESCAPE, SDLK_BACKSPACE);
    const bool downDelivered = GENERATE(true, false);
    TextInputState state;
    state.text = "保留";
    state.handle(editing("候選"));
    if (downDelivered) CHECK(state.handle(keyEvent(code, true)));
    bool confirmed = code == SDLK_RETURN || code == SDLK_SPACE;
    state.handle(confirmed ? commit("字") : editing(""));
    CHECK(state.handle(keyEvent(code, false)));
    CHECK(state.text == (confirmed ? "保留字" : "保留"));
    state.handle(keyEvent(SDLK_RETURN, true));
    CHECK_FALSE(state.handle(keyEvent(SDLK_RETURN, false)));
}

TEST_CASE_METHOD(MemoryUi, "The input dialog routes IME before buttons and resets composition on exit",
    "[ui][text-input][session]")
{
    UiScreen<std::optional<std::string>> dialog;
    auto& input = dialog.enableTextInput({40, 30, 100, 25});
    dialog.onBack(dialog.resultAction(std::nullopt));
    auto* button = dialog.addChild<Widget>();
    button->onClick([&] { dialog.complete(input.text); });
    button->focus();
    onInput = [&](Widget& view) {
        REQUIRE(input.active);
        for (auto event : {editing("ni"), keyEvent(SDLK_BACKSPACE, true), keyEvent(SDLK_ESCAPE, true),
            editing(""), keyEvent(SDLK_ESCAPE, false), editing("ni"), keyEvent(SDLK_RETURN, true),
            commit("你"), keyEvent(SDLK_RETURN, false), editing("繼續")})
            view.dispatchInput(event);
        CHECK_FALSE(view.actionRunning());
        dialog.activate(dialog.resultAction(std::nullopt));
    };
    CHECK_FALSE(show(dialog));
    CHECK_FALSE(input.active);
    CHECK(input.composition.empty());
    onInput = [](Widget& view) { key(view, SDLK_RETURN, SDL_EVENT_KEY_DOWN); key(view); };
    CHECK(show(dialog) == "你");
}
