#include "GameSave.h"
#include "ChessApplicationSessionHost.h"
#include "ChessContentLoader.h"
#include "ChessGameContent.h"
#include "ChessUiCommon.h"
#include "GameUtil.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "UiFlow.h"

namespace
{
UiTask<void> prepareRules(KysChess::Difficulty difficulty, ScenePreloader::LoadQueue& loads)
{
    auto& host = KysChess::ChessApplicationSessionHost::instance();
    co_await UiLoop::current().nextDisplayFrame();
    try
    {
        auto preparation = host.prepareContent(difficulty);
        std::size_t completed{};
        for (const auto& step : preparation.steps())
        {
            co_await ScenePreloader::LoadQueue::checkpoint();
            if (!step()) co_return;
            loads.report(++completed, preparation.steps().size() + 1);
        }
        co_await ScenePreloader::LoadQueue::checkpoint();
        if (auto content = preparation.finish()) host.cacheContent(std::move(*content));
    }
    catch (const boost::system::system_error&)
    {
        throw; // Preserve coroutine cancellation.
    }
    catch (const std::runtime_error& error)
    {
        LOG("初始化棋局資料失敗：{}\n", error.what());
    }
}
}

void enqueueGameRules(ScenePreloader::LoadQueue& loads, const KysChess::ChessContentRoots& roots,
    KysChess::Difficulty difficulty)
{
    if (KysChess::ChessApplicationSessionHost::instance().hasContentFor(difficulty)) return;
    loads.addFiles("棋局資料", KysChess::ChessContentLoader::contentFiles(roots, difficulty));
    loads.add("棋局規則", [difficulty](ScenePreloader::LoadQueue& queue) {
        return prepareRules(difficulty, queue);
    });
}

UiTask<bool> loadGame(UiFlow& ui, int slot)
{
    auto data = Save::readSlot(slot);
    bool loaded{};
    if (data)
    {
        auto& host = KysChess::ChessApplicationSessionHost::instance();
        if (const auto difficulty = host.checkpointDifficulty(data->checkpoint))
        {
            const auto roots = KysChess::chessContentRootsForDataRoot(GameUtil::PATH());
            ScenePreloader::LoadQueue loads;
            loads.addFiles("場景資料", {KysChess::ChessContentLoader::subMapFile(roots)});
            enqueueGameRules(loads, roots, *difficulty);
            co_await ScenePreloader::finishLoading(ui, loads, "正在讀取存檔…");
            loaded = host.hasContentFor(*difficulty) && Save::getInstance()->restoreSlot(std::move(*data));
        }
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
