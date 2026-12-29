#include "SwarmAtlas.h"

namespace KysChess::Swarm
{
namespace
{
// Rows run southwest, columns southeast. Orthogonal neighbors share a road.
// @ arrival, . road, 1/2/3 home/sword/bell patrols, D/S/B their trial courts.
// C signature chest, c chest, t stele, p spring, m map desk, Y courier, f forge, A/a arsenals,
// L archive, H shrine. Bamboo's @ includes a short stele and desk tutorial.
constexpr std::string_view Bamboo[] = {
    "   C",
    "  .2.S",
    "  .  .H",
    "YL.@c1D",
    "  .p .",
    " A.3.f",
    "  B  p",
};

constexpr std::string_view Peach[] = {
    "  H...3.B",
    "  .   .",
    "Y.2.p.c.L",
    "  . t .",
    " S..@..1D",
    "  . m .",
    " C.A..f",
    "   .  .",
    "  p..a.",
};

constexpr std::string_view Summit[] = {
    "L..2....S..",
    "    .   . .",
    "Y.... A.1.D",
    ".     .",
    "C.pt.@.m..f",
    "   .  .   .",
    "H.3.. c...B",
    "  .       .",
    "  p....a...",
};

constexpr std::string_view Snow[] = {
    " Y...  ..L",
    "  .1....2.",
    "  ..D  .S.",
    " .p   t  .",
    " c....@.m..",
    " .f. .p. A.",
    " . .  .  ..",
    "...a..3..C",
    ".  . ... .",
    "H... .B..p",
};

constexpr std::string_view Sanctum[] = {
    "L...c .2...S...",
    "  .   .   .   .",
    "Y.....f .a. H .",
    ".     . .   . .",
    ". A...1...D .p.",
    ". .   .   .   .",
    "... .mt@. ...c.",
    "  . .   . .",
    "c...p .3p.. .a.",
    ".     .   . . .",
    ". B...f C.... .",
    ". .   .   .   .",
    "... ..A.... ...",
};

constexpr std::string_view Palace[] = {
    "Y...p...2...L...C",
    ".   .       .   .",
    ". c.....S....f. .",
    ". .   .   .   . .",
    ". . A...1...D . .",
    "... .   .   . p..",
    "  . . tm@.c . .",
    "..f . p   . . a..",
    ". . ... B ... . .",
    ". .   . . .   . .",
    ". c...3.....p.. .",
    ".   .       .   .",
    "H...A...c...f....",
};

constexpr std::string_view Pass[] = {
    "c..p..Y..       ..a..S..c..",
    " .    .....   ..2..     .",
    " A..  .  ..   .   . .f..c",
    " ..1.D....mt.@..p...... .",
    "L..c..    .   ... .  ...3..",
    "  .  .f...c..    .  ..  . .",
    "  H.    .   ..a....p.. .B.C",
};

constexpr std::string_view Temple[] = {
    "L.... ... c...S...2...A",
    "    . . . .   ... .   .",
    "Y.f .p. ...   .   . p..",
    ". .       .a... ... .",
    ". A...1..     . . ..c..",
    ". .  ...D...... .     .",
    "... . .   .   ... ...f.",
    "  . . ...mt@...   .   .",
    "c...p .    .  .  .a....",
    ".     . c..p. .  .   .",
    ". .f... .   .3..B.   .",
    ". .   . .   ... .    ..",
    "..A...c...f .   ..H.. C",
    "  .       . .    .    .",
    "  p...c.....c....p.....",
};

constexpr Table<Stage, StageMap> Maps{{
    {Bamboo, 28, 5440, Suit::Wind, Relic::Jade, "竹林開闊，西北小徑通往歸雁驛。", {"聽雨亭", "斷竹坡", "野渡口"}},
    {Peach, 28, 8960, Suit::Venom, Relic::Gourd, "水池間有兩條環道，穿過桃林可抄近路。", {"落花渡", "彈指臺", "桃溪塢"}},
    {Summit, 32, 0, Suit::Iron, Relic::Drum, "沿山路折返，試劍坪後另有一條近路。", {"試劍坪", "回雁嶺", "峭壁棧道"}},
    {Snow, 38, 0, Suit::Snow, Relic::Snow, "三座雪寨以窄道相連，入寨後可繞行。", {"雪烽臺", "藏刀塢", "寒松陣"}},
    {Sanctum, 26, 0, Suit::Iron, Relic::Fire, "窟道狹窄多岔，循火光辨認守軍的營地。", {"煉心爐", "玄鐵窟", "赤焰壇"}},
    {Palace, 32, 0, Suit::Venom, Relic::Needle, "宮牆層層相隔，沿紅毯找偏門。", {"御前坪", "梅影廊", "繡樓門"}},
    {Pass, 40, 0, Suit::Wind, Relic::Bow, "長關橫跨兩翼，正道之外還有迂迴小徑。", {"狼煙臺", "騎射場", "斷旗營"}},
    {Temple, 36, 0, Suit::Snow, Relic::Robe, "穿過三座大院，沿長廊尋訪鐘樓。", {"羅漢堂", "達摩院", "鐘樓前庭"}}
}};
}

const StageMap& stageMap(Stage stage)
{
    return Maps[id(stage)];
}
} // namespace KysChess::Swarm
