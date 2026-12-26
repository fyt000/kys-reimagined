#include "UiSdlDriver.h"
#include "Audio.h"
#include "ChessUiStyle.h"
#include "Engine.h"
#include "Font.h"
#include "GameUtil.h"
#include "UIRenderer.h"
#include "Widget.h"
#include <format>

UiSession::Driver UiSdlDriver::driver()
{
    return {
        .present = present,
        .drawScrim = [] { UIRenderer::getInstance()->fillColor(KysChess::ChessUiStyle::dialogScrim, 0, 0, -1, -1); },
        .modalDismissed = [] { GameUtil::lastDialogDismissTime() = Engine::getTicks(); },
        .dispatchInput = [this](UiSession& session, Widget* view, std::uint64_t cutoff) {
            pollInput(session, view, cutoff);
        },
        .inputPending = [this] { return !pending_.empty(); },
        .inputTime = [] { return SDL_GetTicksNS(); },
        .rejectHeldInput = [this] { activationGate_.rejectHeld(); },
        .textInput = [](std::optional<UiRect> area)
        {
            auto* engine = Engine::getInstance();
            engine->stopTextInput();
            if (area)
            {
                const auto frame = PointerInput::instance().presentGeometry().toWindowRect(*area);
                engine->setTextInputArea(frame.x, frame.y, frame.w, frame.h);
                engine->startTextInput();
            }
        },
    };
}

void UiSdlDriver::present()
{
    auto* engine = Engine::getInstance();
    if (GameUtil::getInstance()->runtimeConfig().renderMessage)
    {
        const auto elapsed = Engine::getTicks() - engine->presentedTicks();
        const int width = engine->getUIWidth(), height = engine->getUIHeight();
        Font::getInstance()->draw(std::format("Render one frame in {:.3f} ms", elapsed),
            20, width - 300, height - 60);
        Font::getInstance()->draw(std::format("Render texture time is {}", engine->getRenderTimes()),
            20, width - 300, height - 35);
        engine->resetRenderTimes();
    }
    engine->renderMainTextureToWindow();
    UIRenderer::getInstance()->execute();
    engine->renderPresent();
    engine->spriteAtlas().flushIdleFrame();
    engine->beginWorldFrame();
}

bool UiSdlDriver::handleGlobalEvent(UiSession& session, const SDL_Event& event)
{
    if (Engine::isFullscreenHotkey(event))
    {
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) Engine::getInstance()->toggleFullscreen();
        return true;
    }
    switch (event.type)
    {
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        PointerInput::instance().clearMouseHover();
        return true;
#ifdef SDL_PLATFORM_IOS
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
#endif
    case SDL_EVENT_WINDOW_RESIZED:
        Engine::getInstance()->commitPresentPosition(event);
        [[fallthrough]];
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        session.inputTransition();
        return true;
    case SDL_EVENT_WINDOW_HIDDEN:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
    case SDL_EVENT_WILL_ENTER_FOREGROUND:
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        activationGate_.reset();
        PointerInput::instance().clearMouseHover();
        session.windowInteractive_ = event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_DID_ENTER_FOREGROUND;
        session.inputTransition();
        PointerInput::instance().resetTouchState();
        if (event.type == SDL_EVENT_DID_ENTER_BACKGROUND) Audio::getInstance()->pauseMusic();
        if (event.type == SDL_EVENT_DID_ENTER_FOREGROUND) Audio::getInstance()->resumeMusic();
        return true;
    case SDL_EVENT_GAMEPAD_REMOVED:
        activationGate_.removeGamepad(event.gdevice.which);
        Engine::getInstance()->gamepads.disconnect(event.gdevice.which);
        return true;
    case SDL_EVENT_GAMEPAD_ADDED:
        Engine::getInstance()->gamepads.connect(event.gdevice.which);
        return true;
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        session.requestClose();
        return true;
    default:
        return false;
    }
}

void UiSdlDriver::enqueueEvent(UiSession& session, const SDL_Event& event)
{
    // Lifecycle events may arrive on another thread. The queue belongs to the UI executor.
    if (auto queued = QueuedSdlEvent::copy(event))
        boost::asio::post(session.loop_.executor(), [this, event = std::move(*queued)]() mutable {
            pending_.push_back(std::move(event));
        });
}

void UiSdlDriver::pollInput(UiSession& session, Widget* view, std::uint64_t cutoff)
{
    auto& input = PointerInput::instance();
    const auto now = Uint64(Engine::getTicks());
    if (view)
        if (auto repeat = activationGate_.repeat(now)) return view->dispatchInput(*repeat, true);
    if (pending_.empty()) return;
    auto queued = std::move(pending_.front());
    pending_.pop_front();
    auto event = queued.event();
    if (handleGlobalEvent(session, event)) return;
    const bool eligible = activationGate_.observe(event, view && event.common.timestamp >= cutoff, now);
    if (isFingerEvent(event.type) || isMouseEvent(event.type))
    {
        const auto policy = view ? view->touchPolicy() : TouchPolicy::PrimaryPointer;
        auto pointer = input.process(event, policy);
        if (!eligible)
        {
            if (isFingerEvent(event.type)) input.rejectActiveTouchContacts();
            return;
        }
        if (!pointer) return;
        if (pointer->source == PointerSource::Touch && policy == TouchPolicy::DirectTouch)
            view->onDirectTouch(*pointer);
        else
            view->dispatchPointerEvent(*pointer);
    }
    else if (eligible) view->dispatchInput(event);
}
