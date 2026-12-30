#include "GameSave.h"
#include "ChessApplicationSessionHost.h"
#include "ChessContentLoader.h"
#include "ChessGameContent.h"
#include "ChessModHook.h"
#include "ChessUiCommon.h"
#include "GameUtil.h"
#include "Utf8Path.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "UiFlow.h"

namespace
{
UiTask<void> prepareRules(KysChess::Difficulty difficulty, ScenePreloader::LoadQueue& loads, std::string& detail)
{
    auto& host = KysChess::ChessApplicationSessionHost::instance();
    co_await UiLoop::current().nextDisplayFrame();
    try
    {
        auto preparation = host.prepareContent(difficulty, detail);
        std::size_t completed{};
        for (const auto& step : preparation.steps())
        {
            co_await loads.checkpoint();
            if (!step()) co_return;
            loads.report(++completed, preparation.steps().size() + 1);
        }
        co_await loads.checkpoint();
        if (auto content = preparation.finish()) host.cacheContent(std::move(*content));
    }
    catch (const boost::system::system_error&)
    {
        throw; // Preserve coroutine cancellation.
    }
    catch (const std::runtime_error& error)
    {
        if (detail.empty()) detail = error.what();
        LOG("初始化棋局資料失敗：{}\n", error.what());
    }
}
}

void enqueueGameRules(ScenePreloader::LoadQueue& loads, const KysChess::ChessContentRoots& roots,
    KysChess::Difficulty difficulty, std::string& detail)
{
    if (KysChess::ChessApplicationSessionHost::instance().hasContentFor(difficulty)) return;
    loads.addFiles("棋局資料", KysChess::ChessContentLoader::contentFiles(roots, difficulty));
    loads.add("棋局規則", [difficulty, &detail](ScenePreloader::LoadQueue& queue) {
        return prepareRules(difficulty, queue, detail);
    });
}

namespace
{
UiTask<bool> restoreGame(UiFlow& ui, KysChess::ParsedChessSavePayload& data, [[maybe_unused]] int slot, std::string& detail)
{
    detail.clear();
    auto& host = KysChess::ChessApplicationSessionHost::instance();
    const auto difficulty = host.checkpointDifficulty(data.checkpoint);
    if (!difficulty) co_return false;
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.kysSaves.remember(UTF8ToString($0)); }, Save::getInstance()->getFilename(slot).c_str());
#endif
    const auto roots = KysChess::chessContentRootsForDataRoot(KysChess::pathFromUtf8(GameUtil::PATH()));
    ScenePreloader::LoadQueue loads;
    loads.addFiles("場景資料", {KysChess::ChessContentLoader::subMapFile(roots)});
    enqueueGameRules(loads, roots, *difficulty, detail);
    co_await ScenePreloader::finishLoading(ui, loads, "正在讀取存檔…");
    co_return host.hasContentFor(*difficulty) && Save::getInstance()->restoreSlot(std::move(data), detail);
}
}

UiTask<bool> loadGame(UiFlow& ui, int slot, bool includeRecovery)
{
    auto* save = Save::getInstance();
    auto data = save->checkSaveFileExist(slot) ? Save::readSlot(slot) : std::nullopt;
    std::optional<KysChess::ParsedChessSavePayload> fallback;
    int other = Save::RecoverySlot;
    if (includeRecovery)
    {
        assert(slot == Save::AutoSlot);
        if (save->checkSaveFileExist(other)) fallback = Save::readSlot(other);
        if (fallback && (!data || fallback->checkpoint.saveRevision > data->checkpoint.saveRevision))
        {
            data.swap(fallback);
            std::swap(slot, other);
        }
    }
    std::string detail;
    bool loaded = data && (co_await restoreGame(ui, *data, slot, detail));
    if (!loaded && fallback) loaded = co_await restoreGame(ui, *fallback, other, detail);
    if (!loaded)
    {
        co_await KysChess::showChessMessage(ui, contentLoadError("存檔讀取失敗", detail), 20);
        co_return false;
    }
    if (auto* location = ui.location())
    {
        location->restoreFromSave();
        co_await location->preloadAssets(ui);
    }
    co_return true;
}

KysChess::ChessSaveSlotData captureGame(UiFlow& ui)
{
    auto* location = ui.location();
    assert(location);
    auto* save = Save::getInstance();
    location->getManPosition(save->scene.subMapX, save->scene.subMapY);
    save->scene.inSubMap = location->getMapId();
    save->scene.faceTowards = location->getTowards();
    return {.scene = save->scene, .checkpoint = KysChess::ChessModHook::exportCheckpoint().toData()};
}

bool saveGame(UiFlow& ui, int slot)
{
    if (!KysChess::ChessModHook::canSaveCheckpoint()) return false;
    return Save::writeSlot(slot, captureGame(ui));
}
