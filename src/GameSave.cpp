#include "GameSave.h"
#include "ChessUiCommon.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "UiFlow.h"

UiTask<bool> loadGame(UiFlow& ui, int slot)
{
    bool loaded{};
    {
        ScenePreloader::Loading loading(ui, "讀取中...");
        co_await loading.presented();
        loaded = Save::getInstance()->load(slot);
    }
    if (!loaded)
    {
        co_await KysChess::showChessMessage(ui, "存檔讀取失敗！");
        co_return false;
    }
    if (auto* location = ui.location())
    {
        location->restoreFromSave();
        co_await location->preloadAssets(ui);
    }
    co_return true;
}

void saveGame(UiFlow& ui, int slot)
{
    auto* location = ui.location();
    assert(location);
    auto* save = Save::getInstance();
    location->getManPosition(save->scene.subMapX, save->scene.subMapY);
    save->scene.inSubMap = location->getMapId();
    save->scene.faceTowards = location->getTowards();
    save->save(slot);
}
