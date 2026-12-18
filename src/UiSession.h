#pragma once

#include "UiActions.h"
#include "UiLoop.h"
#include "UiTypes.h"

class Widget;
struct TextInputState;
class SubScene;
class UiSession;

enum class UiPriority { Content, System };

// Stack entry and input gate for one mounted view. Passive layers never wait for actions.
class UiPresentation
{
public:
    UiPresentation(const UiPresentation&) = delete;
    UiPresentation& operator=(const UiPresentation&) = delete;
    ~UiPresentation();
    [[nodiscard]] UiTask<> presented();

private:
    friend class UiSession;
    friend class UiFlow;
    friend class Widget;
    UiPresentation(UiSession& session, Widget& view, UiPriority priority, bool modal);
    UiTask<> actions(const UiFlow& flow);
    bool accept(const UiAction& action);

    UiSession& session_;
    Widget& view_;
    UiPriority priority_;
    bool modal_;
    bool presented_{};
    UiInput<UiAction> input_;
};

class UiSession
{
public:
    struct Driver
    {
        std::function<void()> present;
        std::function<void()> drawScrim = [] {};
        std::function<void()> modalDismissed = [] {};
        std::function<void(UiSession&, Widget*, std::uint64_t)> dispatchInput;
        std::function<bool()> inputPending = [] { return false; };
        std::function<std::uint64_t()> inputTime = [] { return std::uint64_t{}; };
        std::function<void()> rejectHeldInput = [] {};
        std::function<void(std::optional<UiRect>)> textInput = [](auto) {};
        bool fixedStep = false;
    };

    explicit UiSession(Driver driver, std::chrono::steady_clock::duration interval = UiLoop::AnimationInterval);
    ~UiSession();

    void start(UiTask<> application, UiTask<> system);
    bool iterate() { return loop_.iterate(); }
    void stop();
    void requestShutdown() { shutdown_.offer(true); }

    using Game = std::weak_ptr<UiInput<bool>>;
    void requestClose() { close_.offer(game_); }
    UiTask<Game> waitForCloseRequest() { co_return co_await close_; }
    Widget* inputOwner() const { return owner_; }

private:
    friend class Widget;
    friend class UiPresentation;
    friend class UiFlow;
    friend class UiSdlDriver;

    Driver driver_;
    UiLoop loop_;
    std::vector<UiPresentation*> stack_;
    Game game_;
    UiInput<Game> close_;
    UiInput<bool> shutdown_;
    Widget* owner_{};
    std::shared_ptr<TextInputState> editor_;
    std::optional<std::uint64_t> inputCutoff_;
    bool windowInteractive_ = true;

    UiTask<> supervise(UiTask<> application, UiTask<> system);
    UiTask<> serveInput();
    void renderFrame();
    void updateOwner();
    void inputTransition();
    bool interactive() const;
    void updateTextInput();
};
