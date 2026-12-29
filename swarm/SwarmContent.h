#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace KysChess::Swarm
{
// Profile indices stay independent of the chess role, move and inventory IDs used below.
enum class Art { Fist, Swords, Blade, Venom, Meridians, Bell, Frost, Dragon, Stars, Flames, Staff, Thunder, Count };
enum class Counter { Edge, Mirror, Quake, Count };
enum class InnerSkill { Force, Haste, Reach, Insight, Volley, Tenacity, Step, Vitality, Magnet, Breath, Precision, Fortune, Count };
enum class Relic
{
    Thorn, Jade, Needle, Bow, Wine, Snow, Fire, Robe, Blade, Pearl, Drum, Gourd,
    Key, Signet, Horse, IceWine, Twins, Pill, Count
};
enum class Hero { Wanderer, Swordsman, Healer, Fox, Prince, Maiden, Beggar, Master, Count };
enum class Stage { Bamboo, Peach, Summit, Snow, Sanctum, Palace, Count };
enum class Tier { Story, Normal, Veteran, Abyss, Count };
enum class Perk { Vigor, Might, Footwork, Learning, Renewal, Destiny, Count };
enum class Feat
{
    First, Hunter, Pilgrim, Collector, Mastery, Survivor, Vanquisher, Nightmare, Scholar, Flawless,
    Explorer, Conqueror, Count
};

constexpr int id(auto key) { return static_cast<int>(key); }

template<class Key, class Value>
using Table = std::array<Value, id(Key::Count)>;

constexpr int ArtLimit = 4;
constexpr int InnerLimit = 5;
constexpr int RelicLimit = 6;
constexpr int ArtMax = 5;
constexpr int InnerMax = 3;
constexpr int PerkMax = 5;
constexpr int TickRate = 60;
constexpr int ticks(float seconds) { return static_cast<int>(seconds * TickRate + .5f); }

struct ArtInfo
{
    std::string_view magic;
    const char* description;
    InnerSkill pair;
    const char* ultimate;
    const char* bonus;
    float delay;
    int power;

    int damageAt(int rank) const { return int(power * (1 + (rank - 1) * .38f)); }
    int cooldownAt(int rank, float rate) const { return ticks(delay * (1 - (rank - 1) * .055f) / rate); }
};

inline constexpr Table<Art, ArtInfo> Arts{{
    {"野球拳", "連拳震退前方敵人，拳風穿透人群", InnerSkill::Force, "一拳破陣", "拳勁炸裂，波及四周", .52f, 25},
    {"獨孤九劍", "劍氣貫敵，出招獲得劍意護身", InnerSkill::Haste, "萬劍歸宗", "劍氣折返，再斬一次", .72f, 22},
    {"胡家刀法", "回身橫斬，擊傷時疊加流血", InnerSkill::Reach, "飛狐踏雪", "刀光連斬兩圈", 1.18f, 30},
    {"五毒神掌", "投下瘴氣，毒傷依敵人當前生命計算", InnerSkill::Insight, "萬毒歸心", "瘴氣隨身，劇毒傷害加倍", 1.24f, 12},
    {"六脈神劍", "指力扇射，分擊多個方向", InnerSkill::Volley, "六脈齊發", "每道指力分裂追擊", .85f, 21},
    {"銀索金鈴", "金鈴繞身飛舞，撞擊沿途敵人", InnerSkill::Tenacity, "玉女天羅", "外圈多一重逆旋金鈴", .23f, 17},
    {"寒冰綿掌", "寒氣擴散，減速並封住療傷", InnerSkill::Step, "冰封千里", "凝霜定身，寒氣範圍擴大", 1.72f, 22},
    {"降龍十八掌", "掌力直撲遠敵，三重起出招累積戰意", InnerSkill::Vitality, "亢龍有悔", "雙龍並行，重創強敵", 1.1f, 40},
    {"吸星大法", "牽引四周敵人，吸取生命", InnerSkill::Magnet, "星河倒轉", "吸取後震散敵人及飛矢", 2.25f, 28},
    {"火焰刀法", "向四面八方射出烈焰飛刀", InnerSkill::Breath, "燎原千里", "飛刀沿途留下火海", 1.48f, 24},
    {"打狗棒法", "棍影在近敵間連擊，逐次增傷", InnerSkill::Precision, "天下無狗", "跳躍次數翻倍，末擊爆裂", .96f, 25},
    {"雷震劍法", "落雷優先轟擊強敵，引發衝擊波", InnerSkill::Fortune, "九霄雷動", "三道落雷連環轟擊", 1.60f, 44},
}};

struct CounterInfo
{
    std::string_view magic;
    const char* name;
    const char* description;
};

inline constexpr Table<Counter, CounterInfo> Counters{{
    {Arts[id(Art::Blade)].magic, "回鋒", "借近身一擊，向前斬出刀氣。優先瞄準範圍內的強敵。"},
    {"乾坤大挪移", "返星", "借飛來的暗器，展開氣環。環上碰到的暗器會循原路反擊。"},
    {"獅子吼", "震地", "借落地的重擊，震退四周敵人。尋常敵人會短暫暈眩。"},
}};

struct RelicInfo
{
    std::string_view item;
    const char* trigger;
    const char* effect;
    const char* passive = "";
};

struct InnerInfo
{
    std::string_view magic;
    const char* description;
};

inline constexpr Table<InnerSkill, InnerInfo> InnerSkills{{
    {"九陽神功", "每重傷害 +18%"},
    {"紫霞神功", "每重出招速度 +16%"},
    {"小無相功", "每重招式範圍 +15%"},
    {"太玄神功", "每重閱歷 +18%"},
    {"羅漢伏魔功", "每重多一枚飛彈或一段連擊"},
    {"易筋神功", "每重減傷 12%，每八秒補至 6 點護盾／重"},
    {"乾坤大挪移", "每重移速 +12%，輕功回氣加快"},
    {"龍象般若功", "每重生命上限 +26，回復等量生命"},
    {"北冥神功", "每重拾取距離 +56"},
    {"神照功", "每重每 5 秒回復 3 點生命"},
    {"九陰神功", "每重會心率 +12%，會心傷害翻倍"},
    {"先天功", "每重珍寶掉落機率 +40%"},
}};

inline constexpr Table<Relic, RelicInfo> Relics{{
    {"軟蝟甲", "受傷時", "震退近敵，反震造成 100 點傷害"},
    {"千年靈芝", "拾取時", "立即回滿生命", "生命上限 +45"},
    {"冰魄銀針", "會心時", "使敵人緩速、無法療傷", "會心率 +10%"},
    {"射鵰弓", "", "飛彈與金鈴數量 +2，連擊多兩段"},
    {"梨花酒", "生命低於一半時", "傷害 +65%"},
    {"天山雪蓮", "瀕死時", "回復一半生命，每局一次"},
    {"霹靂彈", "每擊破 5 人", "引爆倒下的敵人"},
    {"烏蠶衣", "施展輕功時", "補至 90 點狀態護盾", "減傷 20%，受傷後護身延長"},
    {"血刀", "每擊破 20 人", "回復 3 點生命"},
    {"莽牯朱蛤", "每 25 秒", "吸取全場玉露", "拾取距離 +80"},
    {"屠龍刀", "攻擊精銳與首領時", "傷害 +60%"},
    {"五寶花蜜酒", "施展輕功時", "在原地留下 5 秒毒霧", "輕功回氣加快"},
    {"金鑰匙", "每探索一處奇遇", "本局多一次重選"},
    {"大燕傳國玉璽", "每擊破 40 人", "震退近敵並消去身旁飛矢"},
    {"白馬", "每拾取 40 點玉露", "輕功立即回氣"},
    {"玄冰碧火酒", "緩速或定身的敵人倒下時", "在原地燃起烈焰"},
    {"左右互搏之術", "每第 4 次施展武學", "立即連出第二招"},
    {"天王保命丹", "受傷後生命低於三成時", "回復 35 點生命，間隔 25 秒"},
}};

struct HeroInfo
{
    const char* name;
    Art start;
    const char* trait;
    Feat requirement = Feat::Count;
};

inline constexpr Table<Hero, HeroInfo> Heroes{{
    {"小蝦米", Art::Fist, "初闖江湖 · 閱歷 +20%，多一次重選"},
    {"令狐沖", Art::Swords, "劍隨心走 · 出招速度 +18%，移速 +8%"},
    {"程靈素", Art::Venom, "妙手回春 · 每五秒回復 5 點生命", Feat::First},
    {"胡斐", Art::Blade, "雪地飛鴻 · 範圍 +25%，輕功回氣加快", Feat::Hunter},
    {"段譽", Art::Meridians, "凌波微步 · 飛彈與連擊 +1，拾取距離 +45", Feat::Pilgrim},
    {"小龍女", Art::Bell, "古墓清心 · 會心率 +22%，移速 +12%", Feat::Collector},
    {"喬峰", Art::Dragon, "豪氣干雲 · 生命上限 +40，傷害 +18%", Feat::Vanquisher},
    {"張三丰", Art::Stars, "以柔克剛 · 受傷減少 25%，範圍 +20%", Feat::Conqueror},
}};

struct StageInfo
{
    const char* name;
    int strip;
    int seconds;
    std::string_view bossRole;
    const char* boss;
    const char* story;
    const char* danger;
};

inline constexpr Table<Stage, StageInfo> Stages{{
    {"聽雨竹林", 0, 180, "歐陽鋒", "白駝蛇影", "竹葉背面滲出墨跡。有人抄走了群俠的招式，也抄走了他們的魂。", "蛇影成群，留意紅圈毒陣"},
    {"落英深谷", 6, 195, "黃藥師", "碧海簫魂", "桃花深處傳來斷續的簫聲。每落一瓣花，便多一個執劍的影子。", "暗器手出沒，簫音化為彈幕"},
    {"嵩山古道", 2, 210, "左冷禪", "嵩嶽劍魄", "石階上的劍痕直指山巔。殘卷在風中翻頁，百派弟子同時拔劍。", "劍客結隊突進，避開衝鋒路線"},
    {"雪嶺孤關", 3, 225, "血刀老祖", "血刀殘識", "雪下埋著一行血字。若要走出書中江湖，先斬斷纏身的刀光。", "快刀客夾擊，雪地連環落刃"},
    {"地火幽窟", 5, 240, "金輪法王", "金輪魔相", "地底的火光映出倒寫的殘卷。墨影在此鍛成，守爐人已有千面。", "重甲護衛，地火週期爆發"},
    {"無明禁苑", 4, 255, "東方不敗", "葵花夢主", "最後一頁空無一字。你提劍作筆，要替四散的群俠寫一個歸處。", "各派合圍，針雨與衝鋒交替"},
}};

struct TierInfo
{
    const char* name;
    const char* description;
    float density;
    float health;
    float speed;
    float damage;
    int reward;
};

struct PageInfo
{
    const char* name;
    const char* passage;
    const char* technique;
};

inline constexpr Table<Stage, PageInfo> Pages{{
    {"踏葉回風", "一葉只容半足。借那半足之力，轉身便是千山。", "輕功落地時放出劍氣，震退周圍敵人。"},
    {"落英飛袖", "她將笛中末一聲藏進花枝，春來時，滿谷皆是回音。", "每 6 秒向四周射出十二道穿透指勁。"},
    {"穿雲劍意", "石階盡頭沒有劍，只有一道從山腳劃上來的白痕。", "飛彈多穿透 3 人，對強敵增傷 15%。"},
    {"寒江凝雪", "雪落無聲。刀鋒將及眉睫之際，江水停了一息。", "受傷時凍結附近小兵 1 秒，消去近身飛矢。"},
    {"地火不熄", "爐中藏著一盞未熄的燈。守爐人說，那是回家的路。", "生命低於一半時，每 3 秒回復 4 點並放出火環。"},
    {"無字訣", "你把名字留在空白處。紙上千百道墨影，終於各自散去。", "武學只需四重，配合對應內功即可悟出絕學。"},
}};

inline constexpr Table<Tier, TierInfo> Tiers{{
    {"入門", "影少勢緩，適合初次歷練", .78f, .76f, .88f, .66f, 100},
    {"江湖", "群俠合圍，悟性獎勵 125%", 1.f, 1.f, 1.f, 1.f, 125},
    {"宗師", "截路陣封鎖前方，悟性獎勵 160%", 1.28f, 1.24f, 1.11f, 1.26f, 160},
    {"煉獄", "截路陣前後夾擊，悟性獎勵 210%", 1.62f, 1.52f, 1.22f, 1.5f, 210},
}};

struct PerkInfo
{
    const char* name;
    std::string_view icon;
    const char* description;
};

inline constexpr Table<Perk, PerkInfo> Perks{{
    {"強身", "千年人參", "每重生命上限 +8"},
    {"剛勁", "玄鐵劍", "每重傷害 +4%"},
    {"踏風", "貂裘", "每重移速 +3%"},
    {"悟道", "臘八粥", "每重閱歷 +4%"},
    {"回春", "九花玉露丸", "每重每 5 秒回復 1 點生命"},
    {"機緣", "翡翠杯", "每局多一次重選"},
}};

struct FeatInfo
{
    const char* name;
    const char* description;
    int goal;
};

inline constexpr Table<Feat, FeatInfo> Feats{{
    {"初試鋒芒", "累計擊破 100 道墨影", 100},
    {"千軍辟易", "單局擊破 500 道墨影", 500},
    {"踏遍山河", "累計探索 12 處奇遇", 12},
    {"琳瑯滿目", "單局取得 4 件珍寶", 4},
    {"融會貫通", "單局悟出 2 門絕學", 2},
    {"險中求生", "單局生存 2 分鐘", 120},
    {"破卷而出", "擊敗任意一位夢主", 1},
    {"逆天改命", "在煉獄難度破卷", 1},
    {"博採眾長", "單局達到 25 級", 25},
    {"片葉不沾", "連續 60 秒未受傷", 60},
    {"破陣揚名", "單局完成 2 次試煉", 2},
    {"江湖歸夢", "六處秘境全部破卷", id(Stage::Count)},
}};

constexpr Hero heroReward(Feat feat)
{
    for (int i = 0; i < id(Hero::Count); ++i)
        if (Heroes[i].requirement == feat) return Hero(i);
    return Hero::Count;
}
} // namespace KysChess::Swarm
