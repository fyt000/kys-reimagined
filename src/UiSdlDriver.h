#pragma once

#include "UiActivationGate.h"
#include "UiSession.h"
#include "PointerInput.h"
#include <deque>

// The SDL queue and presses belong to one application, including during loading.
class UiSdlDriver
{
public:
    UiSession::Driver driver();
    void enqueueEvent(UiSession& session, const SDL_Event& event);

private:
    std::deque<QueuedSdlEvent> pending_;
    UiActivationGate activationGate_;

    static void present();
    void pollInput(UiSession& session, Widget* view, std::uint64_t cutoff);
    bool handleGlobalEvent(UiSession& session, const SDL_Event& event);
};
