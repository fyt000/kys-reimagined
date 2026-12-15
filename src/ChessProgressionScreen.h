#ifndef KYS_SRC_CHESS_PROGRESSION_SCREEN_H
#define KYS_SRC_CHESS_PROGRESSION_SCREEN_H

#include "ChessGameSession.h"
#include "ChessProgressionPlan.h"
#include "ChessUiStyle.h"
#include "UiFlow.h"
#include "UiScreen.h"

namespace KysChess
{

struct ChessProgressionTagVisual
{
    ChessUiStyle::Icon icon;
    Color tint;
    const char* title;
    const char* summary;
};

inline constexpr Color progressionCurrentIndicatorColor()
{
    // Vivid luminous light-blue circling highlight for the active campaign stage.
    return { 118, 216, 255, 255 };
}

inline ChessProgressionTagVisual progressionRewardTagVisual(ChessProgressionRewardKind kind)
{
    using namespace ChessUiStyle;
    switch (kind)
    {
    case ChessProgressionRewardKind::Equipment:
        return { Icon::Bag, ink, "裝備獎勵", "過關後可自選一件裝備" };
    case ChessProgressionRewardKind::TalentEquipment:
        return { Icon::Spark, gold, "天賦裝備", "觸發天賦專屬的額外裝備獎勵" };
    case ChessProgressionRewardKind::Neigong:
        return { Icon::Book, positive, "內功獎勵", "過關後可習得一門內功心法" };
    case ChessProgressionRewardKind::ForcedBan:
        return { Icon::Ban, exclusive, "封禁解鎖", "過關後增加可封禁的名額" };
    case ChessProgressionRewardKind::DivineWeaponShop:
        return { Icon::Sword, gold, "神兵商店", "過關後開放傳說裝備選購" };
    }
    std::unreachable();
}

inline ChessProgressionTagVisual progressionEnemyArmedTagVisual()
{
    return { ChessUiStyle::Icon::Armor, ChessUiStyle::negative, "敵方持械", "本關敵方棋子攜帶裝備出戰" };
}

std::string progressionEnemyArmedDetail(const ChessProgressionNode& node);

UiTask<void> showChessProgressionScreen(
    UiFlow& ui,
    const ChessGameSession& session,
    int initialNodeId = -1);

}    // namespace KysChess

#endif    // KYS_SRC_CHESS_PROGRESSION_SCREEN_H
