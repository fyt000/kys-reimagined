#include "Save.h"
#include "ChessModHook.h"
#include "ChessSubSceneCatalog.h"
#include "ChessSaveFile.h"
#include "ChessSessionCheckpoint.h"
#include "GameUtil.h"
#include "FileUtil.h"
#include "SubMapData.h"

#include <cassert>
#include <utility>

namespace SavePersistence
{

using SlotData = KysChess::ChessSaveSlotData;

std::string slotJsonFilename(int slot)
{
#ifdef __EMSCRIPTEN__
    return std::format("/persist/{}.json", slot);
#else
    return std::format("{}{}.json", GameUtil::saveDirectory(), slot);
#endif
}

SlotData captureSlotData(const Save& save)
{
    SlotData data;
    data.scene = save.scene;
    data.checkpoint = KysChess::ChessModHook::exportCheckpoint().toData();
    return data;
}

std::optional<KysChess::ChessSessionCheckpoint> parseSlotCheckpoint(
    const SlotData& data,
    std::string& error)
{
    KysChess::ChessCheckpointError checkpointError;
    auto checkpoint = KysChess::ChessSessionCheckpoint::fromData(
        data.checkpoint,
        checkpointError);
    if (!checkpoint)
    {
        error = KysChess::chessCheckpointErrorDescription(checkpointError);
    }
    return checkpoint;
}

std::string slotJsonLoadFilename(int slot)
{
    auto persistedPath = slotJsonFilename(slot);
    if (FileUtil::fileExist(persistedPath))
    {
        return persistedPath;
    }

    return {};
}

}    // namespace SavePersistence

std::string Save::getFilename(int slot)
{
    return SavePersistence::slotJsonFilename(slot);
}

bool Save::checkSaveFileExist(int num)
{
    return !SavePersistence::slotJsonLoadFilename(num).empty();
}

bool Save::prepareChessMode()
{
    auto loaded = loadSubMapData(GameUtil::PATH());
    if (!loaded)
    {
        LOG("讀取場景資料失敗：{}\n", loaded.error());
        return false;
    }
    return prepareChessMode(std::move(*loaded));
}

bool Save::prepareChessMode(SubMapInfo preloadedLeiguMap)
{
    leiguMap_ = std::move(preloadedLeiguMap);
    scene = KysChess::initialChessHubState();
    return true;
}

std::optional<KysChess::ParsedChessSavePayload> Save::readSlot(int num)
{
    auto jsonPath = SavePersistence::slotJsonLoadFilename(num);
    if (jsonPath.empty())
    {
        LOG("[存檔讀取] 槽位 {} 失敗（步驟 1/2：尋找存檔）：找不到存檔檔案\n", num);
        return std::nullopt;
    }

    auto loadedSlot = KysChess::readChessSaveSlotFile(jsonPath);
    if (!loadedSlot)
    {
        LOG(
            "[存檔讀取] 槽位 {} 失敗（步驟 1/2：讀取並解析 JSON）：{}；檔案 '{}'\n",
            num,
            loadedSlot.error(),
            jsonPath);
        return std::nullopt;
    }
    auto slotData = std::move(*loadedSlot);

    std::string error;
    auto checkpoint = SavePersistence::parseSlotCheckpoint(slotData, error);
    if (!checkpoint)
    {
        LOG(
            "[存檔讀取] 槽位 {} 失敗（步驟 2/2：解析自走棋檢查點）：{}；檔案 '{}'\n",
            num,
            error,
            jsonPath);
        return std::nullopt;
    }
    return KysChess::ParsedChessSavePayload{std::move(*checkpoint), std::move(slotData.scene)};
}

bool Save::restoreSlot(KysChess::ParsedChessSavePayload&& slot)
{
    assert(slot.scene);
    if (!KysChess::ChessModHook::importCheckpoint(slot.checkpoint, *this)) return false;
    scene = std::move(*slot.scene);
    KysChess::normalizeChessHubState(scene);

    return true;
}

bool Save::toggleChessFavorite(int roleId)
{
    if (!scene.favoriteRoleIds) scene.favoriteRoleIds.emplace();
    if (scene.favoriteRoleIds->erase(roleId))
    {
        if (scene.favoriteRoleIds->empty()) scene.favoriteRoleIds.reset();
        return false;
    }
    scene.favoriteRoleIds->insert(roleId);
    return true;
}

bool Save::save(int num)
{
    if (!KysChess::ChessModHook::canSaveCheckpoint())
    {
        LOG("[存檔寫入] 槽位 {} 失敗（步驟 1/2：檢查可存檔狀態）\n", num);
        return false;
    }
    auto slotPath = SavePersistence::slotJsonFilename(num);
    auto slotData = SavePersistence::captureSlotData(*this);
    const auto written = KysChess::writeChessSaveSlotFile(slotPath, slotData);
    if (!written)
    {
        LOG(
            "[存檔寫入] 槽位 {} 失敗（步驟 2/2：序列化並寫入 JSON）：{}；檔案 '{}'\n",
            num,
            written.error(),
            slotPath);
        return false;
    }

    GameUtil::syncPersistentStorage();
    return true;
}

bool Save::exportSlotJson(int num, std::string& payload)
{
    payload.clear();

    auto slotPath = SavePersistence::slotJsonLoadFilename(num);
    if (slotPath.empty())
    {
        LOG("[外部存檔匯出] 槽位 {} 失敗（步驟 1/3：尋找存檔）：找不到存檔檔案\n", num);
        return false;
    }

    auto loadedSlot = KysChess::readChessSaveSlotFile(slotPath);
    if (!loadedSlot)
    {
        LOG(
            "[外部存檔匯出] 槽位 {} 失敗（步驟 1/3：讀取並解析 JSON）：{}；檔案 '{}'\n",
            num,
            loadedSlot.error(),
            slotPath);
        return false;
    }
    auto slotData = std::move(*loadedSlot);
    std::string error;
    auto checkpoint = SavePersistence::parseSlotCheckpoint(slotData, error);
    if (!checkpoint
        || !KysChess::ChessModHook::isCheckpointReadable(*checkpoint, error))
    {
        LOG(
            "[外部存檔匯出] 槽位 {} 驗證失敗（步驟 2/3：檢查自走棋檢查點）：{}\n",
            num,
            error);
        return false;
    }
    KysChess::normalizeChessHubState(slotData.scene);
    auto serialized = KysChess::serializeChessSaveSlotJson(slotData);
    if (!serialized)
    {
        LOG(
            "[外部存檔匯出] 槽位 {} 失敗（步驟 3/3：序列化匯出 JSON）：{}\n",
            num,
            serialized.error());
        return false;
    }
    payload = std::move(*serialized);

    return true;
}

bool Save::importSlotJson(int num, const std::string& payload)
{
    KysChess::ChessCheckpointError checkpointError;
    auto parsed = KysChess::parseChessSavePayload(payload, checkpointError);
    if (!parsed)
    {
        LOG(
            "[外部存檔匯入] 槽位 {} 失敗（步驟 1/3：解析存檔 JSON）：{}\n",
            num,
            KysChess::chessCheckpointErrorDescription(checkpointError));
        return false;
    }

    SavePersistence::SlotData slotData;
    slotData.scene = parsed->scene.value_or(KysChess::initialChessHubState());
    KysChess::normalizeChessHubState(slotData.scene);
    slotData.checkpoint = parsed->checkpoint.toData();
    std::string error;
    if (!KysChess::ChessModHook::isCheckpointReadable(parsed->checkpoint, error))
    {
        LOG(
            "[外部存檔匯入] 槽位 {} 驗證失敗（步驟 2/3：檢查自走棋檢查點）：{}\n",
            num,
            error);
        return false;
    }

    auto slotPath = SavePersistence::slotJsonFilename(num);
    const auto written = KysChess::writeChessSaveSlotFile(slotPath, slotData);
    if (!written)
    {
        LOG(
            "[外部存檔匯入] 槽位 {} 失敗（步驟 3/3：寫入存檔）：{}；檔案 '{}'\n",
            num,
            written.error(),
            slotPath);
        return false;
    }

    GameUtil::syncPersistentStorage();
    return true;
}
