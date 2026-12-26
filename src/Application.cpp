#include "Application.h"
#include "Audio.h"
#include "BattleWugongVfx.h"
#include "Engine.h"
#include "FighterEditor.h"
#include "Font.h"
#include "GameUtil.h"
#include "Button.h"
#include "ChessUiStyle.h"
#include "SystemSettings.h"
#include "TextureManager.h"
#include "TitleScene.h"
#include "UiFlow.h"
#include "UiGeometry.h"
#include "UiLoop.h"
#include <stdexcept>

namespace
{
UiTask<void> runTitle(UiSession& session)
{
    TitleScene title;
    UiFlow ui(session);
    co_await title.run(ui);
}
}    //namespace

void Application::start(std::optional<int> fighter)
{
    config();

    auto engine = Engine::getInstance();
    engine->setUISize(1280, 720);
    if (engine->init(nullptr, 0, 0, renderer_) != 0)
        throw std::runtime_error(SDL_GetError());
    engine->setWindowTitle(title_);
    SDL_SetRenderVSync(engine->getRenderer(), 1);
#ifdef __EMSCRIPTEN__
    // SDL's main loop already yields to the browser via requestAnimationFrame; no need to suspend on present.
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0");
#endif

#ifndef __EMSCRIPTEN__
    if (fighter)
    {
        // Debug uses work/game-dev. Executable-relative discovery may select
        // build/content/game first. Both must edit the same checkout's source.
        auto root = std::filesystem::canonical(GameUtil::PATH());
        while (root != root.root_path() && !std::filesystem::exists(root / ".git")
            && !std::filesystem::is_directory(root / "assets" / "fighter-calibration"))
            root = root.parent_path();
        const auto folder = root / "assets" / "fighter-calibration";
        engine->setWindowTitle(title_ + " · 武者校準");
        session_.start(KysChess::runFighterEditor(session_, *fighter, folder), KysChess::serveEditorClose(session_));
        return;
    }
#endif
    session_.start(runTitle(session_), serveSystemRequests());
}

bool Application::iterate()
{
    return session_.iterate();
}

void Application::enqueueEvent(const SDL_Event& event)
{
    driver_.enqueueEvent(session_, event);
}

UiTask<void> Application::serveSystemRequests()
{
    UiFlow system(session_, UiPriority::System);
    for (;;)
    {
        const auto request = co_await session_.waitForCloseRequest();
        enum class Exit { Stay, Quit, Title };
        struct ExitMenu : UiScreen<Exit>
        {
            ExitMenu() : UiScreen(UiLayer::Dialog) {}
            void draw() override
            {
                auto frame = getChild(0)->bounds();
                const auto last = getChild(getChildCount() - 1)->bounds();
                frame.h = last.y + last.h - frame.y;
                KysChess::ChessUiStyle::popupSurface(UiGeometry::inset(frame, -8));
            }
        } menu;
        menu.setFocusNavigation(UiFocusDirection::Vertical);
        menu.onBack(menu.resultAction(Exit::Stay));
        const auto add = [&](const char* label, Exit action) {
            const UiRect frame{Engine::getInstance()->getUIWidth() - 184, 20 + menu.getChildCount() * 52, 164, 44};
            auto* button = menu.addChild<Button>(label, frame, 20, action == Exit::Stay);
            button->destructive = action == Exit::Quit;
            button->onClick(menu.resultAction(action));
        };
        add("我點錯了", Exit::Stay);
        add("離開遊戲", Exit::Quit);
        if (!request.expired()) add("返回開頭", Exit::Title);
        const auto choice = co_await system.run(menu);
        if (choice == Exit::Quit) session_.requestShutdown();
        if (choice == Exit::Title)
            if (auto scope = request.lock()) scope->offer(true);
    }
}

void Application::config()
{
    const auto& cfg = GameUtil::getInstance()->runtimeConfig();
    SystemSettings::getInstance()->load();
    Font::getInstance()->setStatMessage(cfg.statFont);
    TextureManager::getInstance()->setLoadFromPath(cfg.pngFromPath);
    setBattleVfxMetadataReader([](std::string_view groupPath) -> BattleVfxMetadata {
        auto* group = TextureManager::getInstance()->getTextureGroup(std::string(groupPath));
        return {group->getFileContent("vfx.json"), group->getTextureCount()};
    });

    renderer_ = cfg.renderer;
    title_ = cfg.title;
}
