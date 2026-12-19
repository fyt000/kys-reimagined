#include "UiSession.h"
#include "UiFlow.h"
#include "TextInputState.h"
#include <algorithm>

UiSession::UiSession(Driver driver, std::chrono::steady_clock::duration interval) :
    driver_(std::move(driver)), loop_([this] { renderFrame(); }, interval, driver_.fixedStep, std::move(driver_.inputPending)) {}

UiSession::~UiSession()
{
    stop();
    assert(stack_.empty());
}

void UiSession::start(UiTask<> application, UiTask<> system)
{
    loop_.start(supervise(std::move(application), std::move(system)));
}

UiTask<> UiSession::supervise(UiTask<> application, UiTask<> system)
{
    co_await boost::cobalt::left_race(shutdown_, std::move(system), std::move(application), serveInput());
}

void UiSession::stop()
{
    // Allow the startup flows to register their waiters even on quit before the first tick.
    boost::asio::post(loop_.executor(), [this] { requestShutdown(); });
    loop_.finish();
}

UiPresentation::UiPresentation(UiSession& session, Widget& view, UiPriority priority, bool modal) :
    session_(session), view_(view), priority_(priority), modal_(modal)
{
    assert(!Widget::dispatching_ && !view.parent_ && !view.presentation_);
    view.presentation_ = this;
    view.visible_ = true;
    // Keep system layers above content, including content opened while a system prompt is up.
    auto& stack = session.stack_;
    stack.insert(std::ranges::upper_bound(stack, priority, {}, &UiPresentation::priority_), this);
    session.updateOwner();
}

UiPresentation::~UiPresentation()
{
    assert(!Widget::dispatching_);
    const bool dismissed = session_.owner_ == &view_;
    std::erase(session_.stack_, this);
    session_.updateOwner();
    view_.presentation_ = nullptr;
    if (dismissed) session_.driver_.modalDismissed();
}

UiTask<> UiPresentation::presented()
{
    while (!presented_) co_await session_.loop_.nextDisplayFrame();
}

UiTask<> UiPresentation::actions(const UiFlow& flow)
{
    if (auto open = view_.open_action_) co_await open(flow);
    for (;;)
    {
        auto action = co_await input_;
        // A shutdown may have won the race after the action was posted.
        co_await boost::cobalt::noop{};
        assert(!Widget::dispatching_);
        co_await action(flow);
    }
}

bool UiPresentation::accept(const UiAction& action)
{
    if (session_.owner_ != &view_ || !session_.interactive()) return false;
    Widget::cancelPointerCapture();
    session_.driver_.rejectHeldInput();
    PointerInput::instance().rejectActiveTouchContacts();
    return input_.offer(action);
}

void UiSession::updateOwner()
{
    auto top = std::ranges::find_last(stack_, true, &UiPresentation::modal_);
    auto* next = top.empty() ? nullptr : &top.front()->view_;
    // Each page remembers its focused control. The input device follows the player between pages.
    if (next && owner_) next->keyboard_ = owner_->keyboard_;
    if (std::exchange(owner_, next) != next) inputTransition();
}

void UiSession::inputTransition()
{
    Widget::invalidatePointerOwnership();
    driver_.rejectHeldInput();
    inputCutoff_.reset();
    Widget::input_root_ = windowInteractive_ ? owner_ : nullptr;
    updateTextInput();
}

bool UiSession::interactive() const
{
    return windowInteractive_ && inputCutoff_ && owner_ && !owner_->actionRunning();
}

UiTask<> UiSession::serveInput()
{
    for (;;)
    {
        do
        {
            {
                assert(!Widget::dispatching_);
                Widget::dispatching_ = true;
                boost::scope::scope_exit finish([] { Widget::dispatching_ = false; });
                driver_.dispatchInput(*this, interactive() ? owner_ : nullptr, inputCutoff_.value_or(0));
            }
            updateTextInput();
            // A posted action must get a turn between two events in the same SDL batch.
            co_await boost::asio::post(boost::cobalt::use_op);
        } while (loop_.inputPending());
        co_await loop_.nextDisplayFrame();
    }
}

void UiSession::renderFrame()
{
    Widget* world = nullptr;
    auto first = stack_.begin();
    for (auto i = first; i != stack_.end(); ++i)
    {
        auto& view = (*i)->view_;
        if (!view.visible_) continue;
        if (view.layer_ == UiLayer::World) world = &view;
        if (view.layer_ == UiLayer::World || view.layer_ == UiLayer::Screen) first = i;
    }
    if (world) world->drawBackground();
    for (auto i = first; i != stack_.end(); ++i)
    {
        auto& view = (*i)->view_;
        if (!view.visible_) continue;
        view.layoutTree();
        if (view.layer_ == UiLayer::Dialog) driver_.drawScrim();
        view.drawTree();
        if (view.isInputOwner()) view.drawTopmostOverlay();
        (*i)->presented_ = true;
    }
    if (windowInteractive_ && owner_) owner_->updateHover(loop_.frameStart());
    driver_.present();
    if (!inputCutoff_ && owner_) inputCutoff_ = driver_.inputTime();
    updateTextInput();
}

void UiSession::updateTextInput()
{
    // An action may remove the focused widget. Keep just its edit state until the handoff.
    auto next = interactive() ? owner_->textInputTarget() : nullptr;
    if (editor_ == next) return;
    if (editor_) editor_->reset();
    editor_ = std::move(next);
    if (editor_) editor_->active = true;
    driver_.textInput(editor_ ? std::optional(editor_->area) : std::nullopt);
}
