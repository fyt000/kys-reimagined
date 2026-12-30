#ifndef KYS_SRC_SAVE_H
#define KYS_SRC_SAVE_H

#include "ChessSessionCheckpoint.h"
#include "SubMapData.h"
#include <set>
#include <string>

class Save
{
public:
    static constexpr int AutoSlot = 4;
    static constexpr int RecoverySlot = 5;
#ifdef __EMSCRIPTEN__
    static constexpr bool UseRecovery = true;
#else
    static constexpr bool UseRecovery = false;
#endif

    KysChess::ChessSaveSceneState scene;

    static std::optional<KysChess::ParsedChessSavePayload> readSlot(int num);
    bool restoreSlot(KysChess::ParsedChessSavePayload&& slot, std::string& detail);
    static bool writeSlot(int num, const KysChess::ChessSaveSlotData& data);
    bool exportSlotJson(int num, std::string& payload);
    bool importSlotJson(int num, const std::string& payload);
    bool prepareChessMode(std::string& detail);
    bool prepareChessMode(SubMapInfo preloadedLeiguMap);

    const std::set<int>& chessFavorites() const
    {
        static const std::set<int> empty;
        return scene.favoriteRoleIds ? *scene.favoriteRoleIds : empty;
    }
    bool toggleChessFavorite(int roleId);

    static Save* getInstance()
    {
        static Save s;
        return &s;
    }

    std::string getFilename(int slot);
    bool checkSaveFileExist(int num);

    const SubMapInfo& leiguMap() const { return leiguMap_; }

private:
    SubMapInfo leiguMap_;
};

#endif // KYS_SRC_SAVE_H
