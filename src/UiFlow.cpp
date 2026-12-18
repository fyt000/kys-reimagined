#include "UiFlow.h"

UiFlow UiFlow::gameFlow(SubScene& location) const
{
    assert(priority_ == UiPriority::Content && !location_);
    auto game = *this;
    game.location_ = &location;
    return game;
}

UiTask<> UiFlow::runGame(UiTask<int> workflow)
{
    assert(location_ && session_.game_.expired());
    // A close prompt may outlive this particular game. It must never dismiss the next one.
    auto back = std::make_shared<UiInput<bool>>();
    session_.game_ = back;
    co_await boost::cobalt::left_race(*back, std::move(workflow));
}

void UiFlow::returnToTitle() const
{
    assert(location_);
    session_.game_.lock()->offer(true);
}
