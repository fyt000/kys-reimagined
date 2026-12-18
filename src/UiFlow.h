#pragma once

#include "UiScreen.h"
#include "UiSession.h"
#include <boost/cobalt/join.hpp>
#include <boost/cobalt/race.hpp>

// A flow identifies which layer to open screens on and, during a game, its location.
class UiFlow
{
public:
    explicit UiFlow(UiSession& session, UiPriority priority = UiPriority::Content) :
        session_(session), priority_(priority) {}

    [[nodiscard]] UiPresentation open(Widget& view) const { return {session_, view, priority_, true}; }
    [[nodiscard]] UiPresentation openWithoutInput(Widget& view) const { return {session_, view, priority_, false}; }

    // The result listener is installed first. The race cancels and joins actions and lifetime work
    // before the presentation leaves the stack, including on shutdown or exceptions.
    template<class View>
    UiTask<typename View::Decision> run(View& view, UiTask<> work = boost::cobalt::noop{}) const
    {
        auto screen = open(view);
        auto finished = co_await boost::cobalt::left_race(view.completion_,
            boost::cobalt::join(screen.actions(*this), std::move(work)));
        co_return boost::variant2::get<0>(std::move(finished));
    }

    UiTask<> nextAnimationTick() const { return session_.loop_.nextAnimationTick(); }
    UiTask<> nextDisplayFrame() const { return session_.loop_.nextDisplayFrame(); }
    bool ownsInput(const Widget& view) const { return session_.inputOwner() == &view; }
    void requestShutdown() const { session_.requestShutdown(); }

    UiFlow gameFlow(SubScene& location) const;
    UiTask<> runGame(UiTask<int> workflow);
    void returnToTitle() const;
    SubScene* location() const { return location_; }

private:
    UiSession& session_;
    UiPriority priority_;
    SubScene* location_{};
};
