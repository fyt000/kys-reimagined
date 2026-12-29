#ifndef KYS_SRC_APPLICATION_H
#define KYS_SRC_APPLICATION_H

#include "UiSdlDriver.h"
#include <optional>
#include <string>

class Application
{
public:
    using MainFlow = UiTask<> (*)(UiSession&);
    void start(MainFlow mainFlow, std::optional<int> fighter = {});

    bool iterate();

    void enqueueEvent(const SDL_Event& event);

    void config();

    std::string renderer_, title_;

private:
    UiSdlDriver driver_;
    UiSession session_{ driver_.driver() };

    UiTask<void> serveSystemRequests();
};

#endif // KYS_SRC_APPLICATION_H
