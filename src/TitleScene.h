#ifndef KYS_SRC_TITLE_SCENE_H
#define KYS_SRC_TITLE_SCENE_H

#include "Widget.h"
#include "UiFlow.h"

namespace ScenePreloader { class LoadQueue; }

class TitleScene : public Widget
{
public:
    TitleScene() : Widget(UiLayer::World) {}
    [[nodiscard]] UiTask<void> run(UiFlow& ui);

private:
    enum class Action
    {
        ContinueAutoSave,
        NewGame,
        LoadSave,
        Swarm,
        Changelog,
        Quit,
    };

    [[nodiscard]] UiTask<void> act(UiFlow& ui, Action action);
    [[nodiscard]] UiTask<void> runMenu(UiFlow& ui, ScenePreloader::LoadQueue& uiLoads);

    void drawBackground() override;
    void draw() override;
};

#endif // KYS_SRC_TITLE_SCENE_H
