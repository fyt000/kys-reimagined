#pragma once

#include "SwarmPercent.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace KysChess::Swarm
{
// Profile indices stay independent of the chess role, move and inventory IDs used below.
enum class Art
{
    Fist, Swords, Blade, Venom, Meridians, Bell, Frost, Dragon, Stars, Flames, Staff, Thunder,
    Taiji, Sun, Blood, Board, Count
};
enum class Counter { Edge, Mirror, Quake, Count };
enum class InnerSkill
{
    Force, Haste, Reach, Insight, Volley, Tenacity, Step, Vitality, Magnet, Breath, Precision, Fortune,
    Toad, SacredFire, Reversal, Count
};
enum class Relic
{
    Thorn, Jade, Needle, Bow, Wine, Snow, Fire, Robe, Blade, Pearl, Drum, Gourd,
    Key, Signet, Horse, IceWine, Twins, Pill, Count
};
enum class Hero
{
    Wanderer, Swordsman, Healer, Fox, Prince, Maiden, Beggar, Master,
    Trickster, Scholar, Imp, Monk, Invincible, Simpleton, Outcast, Swordmaiden,
    Count
};
constexpr int HeroCoreCount = 8;
enum class Stage { Bamboo, Peach, Summit, Snow, Sanctum, Palace, Pass, Temple, Count };
enum class Tier { Story, Normal, Veteran, Abyss, Count };
enum class Perk { Vigor, Might, Footwork, Learning, Renewal, Destiny, Count };
enum class FeatGroup { Trial, Heroes, Stages, Builds, Secrets, Count };
enum class Feat
{
    // Trial (0..19) — indices 0..11 match historical v1/v2/v3 saves.
    First, Hunter, Pilgrim, Collector, Mastery, Survivor, Vanquisher, Nightmare, Scholar, Flawless,
    Explorer, Conqueror,
    Slayer, GrandSlayer, CounterChain, MirrorAce, PressureMax, AbyssPressure, UntouchedBoss, AllPages,
    // Heroes (20..51) — 2 signature feats per hero across all 16 heroes.
    HeroWandererWin, HeroWandererFist,
    HeroSwordsmanWin, HeroSwordsmanCounter,
    HeroHealerWin, HeroHealerVenom,
    HeroFoxWin, HeroFoxDash,
    HeroPrinceWin, HeroPrinceBeam,
    HeroMaidenWin, HeroMaidenUntouched,
    HeroBeggarWin, HeroBeggarCrowd,
    HeroMasterWin, HeroMasterTaiji,
    HeroTricksterWin, HeroTricksterLoot,
    HeroScholarWin, HeroScholarLinks,
    HeroImpWin, HeroImpTwin,
    HeroMonkWin, HeroMonkWall,
    HeroInvincibleWin, HeroInvincibleNeedles,
    HeroSimpletonWin, HeroSimpletonPure,
    HeroOutcastWin, HeroOutcastBlood,
    HeroSwordmaidenWin, HeroSwordmaidenCrit,
    // Stages (52..67) — 2 feats per stage.
    StageBambooMaster, StageBambooMatchup,
    StagePeachMaster, StagePeachMatchup,
    StageSummitMaster, StageSummitMatchup,
    StageSnowMaster, StageSnowMatchup,
    StageSanctumMaster, StageSanctumMatchup,
    StagePalaceMaster, StagePalaceMatchup,
    StagePassMaster, StagePassMatchup,
    StageTempleMaster, StageAllCleared,
    // Builds (68..81) — 14 buildcraft & challenge feats.
    BuildQuadMastery, BuildAllHarmonies, BuildFullSuit, BuildPairingWin, BuildArsenalFull,
    BuildNoDash, BuildNoReroll, BuildSpeedLevel, BuildThunderDragon, BuildVenomFrost,
    BuildSwordBlade, BuildBoardTaiji, BuildAllSecrets, BuildAllQuests,
    // Secrets (82..107) — append only, to preserve saved progress.
    SecretFistOnly, SecretInnRare, SecretLowAptitude, SecretBlindMap, SecretThunderIsle, SecretFullHarmony,
    SecretSwimmingFish, SecretAzureDragon, SecretIronHeart, SecretGrassroots,
    SecretPoetryBlade, SecretParryTrio, SecretForgeReborn, SecretPocketCat,
    SecretZenMaster, SecretSunflower, SecretTaixuan, SecretBloodCity,
    SecretFoshan, SecretDream, SecretEscort, SecretPrequel,
    SecretStars, SecretPassage, SecretTower, SecretCaptures,
    Count
};
constexpr int LegacyFeatCount = 12;
constexpr int V4FeatCount = 100;
constexpr int V5FeatCount = 104;
static_assert(static_cast<int>(Feat::SecretFoshan) == V4FeatCount);
static_assert(static_cast<int>(Feat::SecretStars) == V5FeatCount);
constexpr float FeatXpBonusStep = .005f;
constexpr int FengGuardCount = 4;

constexpr int id(auto key) { return static_cast<int>(key); }

template<class Key, class Value>
using Table = std::array<Value, id(Key::Count)>;

constexpr int ArtLimit = 4;
constexpr int InnerLimit = 5;
constexpr int RelicLimit = 6;
constexpr int ArtMax = 5;
constexpr int InnerMax = 3;
constexpr int PerkMax = 5;
constexpr int PressureMax = 5;
constexpr int SpawnBonus = 15;
constexpr int InsightBonus = 8;
constexpr int TickRate = 60;
constexpr int ticks(float seconds) { return static_cast<int>(seconds * TickRate + .5f); }

struct ArtInfo
{
    std::string_view magic;
    const char* role;
    const char* description;
    InnerSkill pair;
    const char* ultimate;
    float delay;
    int power;

    int damageAt(int rank) const { return int(power * (1 + (rank - 1) * .38f)); }
    int cooldownAt(int rank, float rate) const { return ticks(delay * (1 - (rank - 1) * .07f) / rate); }
};

inline constexpr Table<Art, ArtInfo> Arts{{
    {"野球拳", "近戰震擊", "近身連打兩拳，第三拳震遍四周，威力翻倍", InnerSkill::Force, "一拳破陣", .56f, 31},
    {"獨孤九劍", "加速穿透", "劍氣蓄勢加速貫敵，出招獲得劍意護身", InnerSkill::Haste, "萬劍歸宗", .82f, 24},
    {"胡家刀法", "環身橫斬", "回身橫斬，擊傷時疊加流血", InnerSkill::Reach, "飛狐踏雪", 1.08f, 32},
    {"五毒神掌", "投擲毒瘴", "投出毒球落地成瘴，毒傷依敵人當前生命計算", InnerSkill::Toad, "萬毒歸心", 1.18f, 14},
    {"六脈神劍", "彈射指勁", "指力扇射並於命中後彈射鄰敵", InnerSkill::Volley, "六脈齊發", .94f, 22},
    {"銀索金鈴", "繞身護環", "金鈴繞身飛舞，撞擊沿途敵人", InnerSkill::Tenacity, "玉女天羅", .24f, 18},
    {"寒冰綿掌", "寒潮控場", "寒氣擴散並迸射冰屑，減速且封住療傷", InnerSkill::Precision, "冰封千里", 1.42f, 24},
    {"降龍十八掌", "擊退掌浪", "扇形掌浪掃退群敵，三重起出招累積戰意", InnerSkill::Vitality, "亢龍有悔", 1.22f, 46},
    {"吸星大法", "聚敵吸血", "牽引四周敵人，吸取生命", InnerSkill::Magnet, "星河倒轉", 1.72f, 32},
    {"火焰刀法", "弧刃火海", "揮出迴旋烈焰弧刃，掃過大片敵群", InnerSkill::SacredFire, "燎原千里", 1.32f, 26},
    {"打狗棒法", "彈跳連擊", "棍影在近敵間連擊，逐次增傷", InnerSkill::Precision, "天下無狗", .94f, 26},
    {"雷震劍法", "強敵天雷", "落雷優先轟擊強敵，引發衝擊波", InnerSkill::Fortune, "九霄雷動", 1.38f, 48},
    {"太極拳", "化勁反震", "拳圈牽敵，化去飛矢增強收勢時的反震", InnerSkill::Step, "陰陽相生", 1.75f, 28},
    {"一陽指", "蓄力貫穿", "指勁貫穿一線，站定 0.6 秒後威力翻倍", InnerSkill::Force, "烈陽穿雲", 1.10f, 40},
    {"血刀大法", "殘血弧斬", percentageText<"向前弧斬，每損 #% 生命，威力增加 #%", Balance::BloodLifeStep, Balance::BloodDamageStep>.data(), InnerSkill::Breath, "浴血重生", .98f, 42},
    {"棋盤招式", "佈子延爆", "在敵腳下布子，半秒後沿十字棋路截殺", InnerSkill::Insight, "天地雙劫", 1.38f, 54},
}};

enum class Combo
{
    FrostSword, FlameVenom, MeridianVenom, BladeStars, ThunderDragon,
    StaffFist, BellBlade, BoardTaiji, SunMeridian, BloodSword, Count
};

struct ComboInfo
{
    Art primary;
    Art partner;
    int rank;
    const char* name;
    const char* summary;
};

inline constexpr Table<Combo, ComboInfo> Combos{{
    ComboInfo{Art::Swords, Art::Frost, 2, "劍上霜", "出劍展開寒霜減速光環，劍氣命中緩速敵人引發冰霜爆裂"},
    ComboInfo{Art::Flames, Art::Venom, 1, "焚心蠱", "火焰刀對中毒敵人增傷 55%，命中毒敵引發毒火連爆"},
    ComboInfo{Art::Meridians, Art::Venom, 2, "百毒穿心", "六脈指勁命中施毒，擊中中毒敵人迸射兩枚追蹤毒針"},
    ComboInfo{Art::Blade, Art::Stars, 1, "雪刃回春", "胡家刀法吸血 5%，出刀牽引近敵並從流血敵人凝結護盾"},
    ComboInfo{Art::Thunder, Art::Dragon, 1, "震雷驚龍", "落雷擊暈小兵，降龍掌浪擊中強敵或重擊時引動連環天雷"},
    ComboInfo{Art::Staff, Art::Fist, 1, "借勢打穴", "打狗棒令目標破綻必暴；野球重拳迸發三道棒影，棒法末擊震爆"},
    ComboInfo{Art::Bell, Art::Blade, 2, "金鈴懸刃", "金鈴高機率疊加流血，命中流血敵人向四周旋射刀影"},
    ComboInfo{Art::Board, Art::Taiji, 1, "陰陽弈界", "棋路截殺時震散飛矢，並將周圍敵人牽向棋心"},
    ComboInfo{Art::Sun, Art::Meridians, 1, "烈陽貫脈", "蓄滿一陽指貫穿時，沿指路兩側激射四道穿透指勁"},
    ComboInfo{Art::Blood, Art::Swords, 1, "血劍修羅", "血刀弧斬同時揮出三道血色劍氣，命中流血目標凝結護盾"},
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
    {"易筋神功", "每重減傷 12%、格擋 +3，每六秒補至 10 點護盾／重，縮短護體回氣"},
    {"乾坤大挪移", "每重移速 +9%，輕功回氣加快"},
    {"龍象般若功", "每重生命上限 +28、格擋 +2，回復等量生命"},
    {"北冥神功", "每重拾取距離 +56"},
    {"神照功", "每重每 5 秒回復 4 點生命，低血量時回復加倍"},
    {"九陰神功", "每重會心率 +12%，會心傷害翻倍"},
    {"先天功", "每重珍寶掉落機率 +40%"},
    {"蛤蟆功", "每重對中毒敵人的武學傷害 +25%"},
    {"聖火神功", percentageText<"每重對生命不足 #% 的敵人增傷 18%", Balance::LowLife>.data()},
    {"逆運真經", "每重使輕功落地後兩秒內的傷害 +20%"},
}};

inline constexpr Table<Relic, RelicInfo> Relics{{
    {"軟蝟甲", "受傷時", "震退近敵，反震造成 100 點傷害"},
    {"千年靈芝", "拾取時", "立即回滿生命", "生命上限 +45"},
    {"冰魄銀針", "會心時", "使敵人緩速、無法療傷", "會心率 +10%"},
    {"射鵰弓", "", "飛彈與金鈴數量 +2，連擊多兩段"},
    {"梨花酒", percentageText<"生命低於 #% 時", Balance::LowLife>.data(), "傷害 +65%"},
    {"天山雪蓮", "瀕死時", percentageText<"回復 #% 生命，每局一次", Balance::SnowRecovery>.data()},
    {"霹靂彈", "每擊破 5 人", "引爆倒下的敵人"},
    {"烏蠶衣", "輕功或護體時", "補至 90 點狀態護盾", "減傷 20%、格擋 +3，受傷後護身延長"},
    {"血刀", "每擊破 20 人", "回復 3 點生命"},
    {"莽牯朱蛤", "每 25 秒", "吸取全場玉露", "拾取距離 +80"},
    {"屠龍刀", "攻擊精銳與首領時", "傷害 +60%"},
    {"五寶花蜜酒", "施展輕功時", "在原地留下 5 秒毒霧", "輕功回氣加快"},
    {"金鑰匙", "每探索一處奇遇", "本局多一次重選"},
    {"大燕傳國玉璽", "每擊破 40 人", "震退近敵並消去身旁飛矢"},
    {"白馬", "每拾取 40 點玉露", "輕功立即回氣"},
    {"玄冰碧火酒", "緩速或定身的敵人倒下時", "在原地燃起烈焰"},
    {"左右互搏之術", "每第 4 次施展武學", "立即連出第二招"},
    {"天王保命丹", percentageText<"受傷後生命低於 #% 時", Balance::PillThreshold>.data(), "回復 35 點生命，間隔 25 秒"},
}};

struct HeroInfo
{
    const char* name;
    Art start;
    const char* trait;
    const char* powerName;
    const char* powerDesc;
    Feat requirement = Feat::Count;
    bool hidden = false;
};

inline constexpr Table<Hero, HeroInfo> Heroes{{
    {"小蝦米", Art::Fist, "初闖江湖 · 閱歷 +20%，多一次重選",
        "十重潛力", "每逢第九拳震波威力增至三倍且範圍擴大；擊敗強敵永久提升本局全傷 3%"},
    {"令狐沖", Art::Swords, "劍隨心走 · 出招速度 +18%，移速 +8%",
        "無招勝有招", "施展斗轉星移還招時，立刻重置輕功回氣並獲 2.5 秒劍意與攻速加成"},
    {"程靈素", Art::Venom, "妙手回春 · 每五秒回復 5 點生命",
        "七心海棠", "中毒敵人倒下時傳染近敵，每五名中毒亡敵回復 2 點生命", Feat::First},
    {"胡斐", Art::Blade, "雪地飛鴻 · 範圍 +25%，輕功回氣加快",
        "飛狐刀影", "輕功起落沿途掃出雪刃，斬傷並令沿途敵人流血", Feat::Hunter},
    {"段譽", Art::Meridians, "凌波微步 · 飛彈與連擊 +1，拾取距離 +45",
        "凌波借氣", "輕功閃避借招時，立即朝近敵齊射三道指勁並短暫加速", Feat::Pilgrim},
    {"小龍女", Art::Bell, "古墓清心 · 會心率 +22%，移速 +10%",
        "玉女素心", "持續移動兩秒積滿清心，停步瞬間放出冰鈴氣環並消去近身飛矢", Feat::Collector},
    {"喬峰", Art::Dragon, "豪氣干雲 · 生命上限 +40，傷害 +18%",
        "越戰越勇", "四丈內每名敵人增傷 2%（至多 40%）；每擊破 25 人震退並短暫暈眩小兵", Feat::Vanquisher},
    {"張三丰", Art::Stars, "以柔克剛 · 受傷減少 25%，範圍 +20%",
        "太極護體", "每六秒凝結至多 18 點太極護盾；護盾破散時震退近敵並消去飛矢", Feat::Conqueror},
    {"韋小寶", Art::Staff, "神行百變 · 尋寶 +45%，多兩次重選",
        "腳底抹油", "遭受致命傷時自動煙遁疾行並護身 1.5 秒，回復四分之一生命（間隔 45 秒）", Feat::SecretInnRare, true},
    {"王語嫣", Art::Board, "琅嬛玉洞 · 閱歷 +15%，範圍 +15%",
        "武學常識", "戰訣與合招提前一重啟用；每項生效中的戰訣與絕學令全傷害 +8%", Feat::SecretSwimmingFish, true},
    {"周伯通", Art::Taiji, "赤子之心 · 移速 +9%，輕功回氣加快",
        "左右互搏", "每第三次施展武學時，自動再發一記鏡像招式（可與珍寶疊加）", Feat::SecretLowAptitude, true},
    {"掃地老僧", Art::Sun, "禪定無相 · 減傷 20%，每五秒回復 4 點生命",
        "三尺氣牆", "每兩秒震散近身飛矢並減速貼近之敵；未受傷越久威力越高（至多 +35%）", Feat::SecretZenMaster, true},
    {"東方不敗", Art::Thunder, "葵花寶典 · 出招速度 +22%，移速 +14%",
        "繡針奪魂", "施展輕功起落皆向四周射出六枚穿透繡花針，疾行連殺", Feat::SecretSunflower, true},
    {"石破天", Art::Frost, "俠客神功 · 生命上限 +35，減傷 10%",
        "太玄忘形", "未用重選時每升一級全傷 +2%；氣血變動時交替激發寒潮與炎爆", Feat::SecretTaixuan, true},
    {"狄雲", Art::Blood, "連城神照 · 生命上限 +25，會心率 +10%",
        "神照浴血", percentageText<"生命低於 #% 時移速 +20% 且血刀額外吸血；每局自帶一次神照續命", Balance::LowLife>.data(), Feat::SecretBloodCity, true},
    {"阿青", Art::Swords, percentageText<"越女青鋒 · 會心率 +30%，生命上限 -#%", Balance::SwordmaidenLife>.data(),
        "青竹劍影", "會心倍率提升至 2.6 倍；每次會心有四分之一機率追加一道青竹劍氣", Feat::SecretPoetryBlade, true},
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
    {"聽雨竹林", 0, 270, "歐陽鋒", "白駝蛇影", "竹葉背面滲出墨跡。有人抄走了群俠的招式，也抄走了他們的魂。", "蛇影成群，留意紅圈毒陣"},
    {"落英深谷", 6, 300, "黃藥師", "碧海簫魂", "桃花深處傳來斷續的簫聲。每落一瓣花，便多一個執劍的影子。", "暗器手出沒，簫音化為彈幕"},
    {"嵩山古道", 2, 330, "左冷禪", "嵩嶽劍魄", "石階上的劍痕直指山巔。殘卷在風中翻頁，百派弟子同時拔劍。", "劍客結隊突進，避開衝鋒路線"},
    {"雪嶺孤關", 3, 360, "血刀老祖", "血刀殘識", "雪下埋著一行血字。若要走出書中江湖，先斬斷纏身的刀光。", "快刀客夾擊，雪地連環落刃"},
    {"地火幽窟", 5, 390, "金輪法王", "金輪魔相", "地底的火光映出倒寫的殘卷。墨影在此鍛成，守爐人已有千面。", "重甲護衛，地火週期爆發"},
    {"無明禁苑", 4, 420, "東方不敗", "葵花夢主", "宮牆後傳來撕紙聲。繡針穿過殘頁，縫出一道關外的山脊。", "各派合圍，針雨與衝鋒交替"},
    {"雁門孤塞", 1, 450, "慕容博", "燕北殘魂", "斷旗指向關外。丐幫的竹杖上，竟刻著姑蘇慕容的家紋。", "騎陣橫穿關口，留意兩側夾擊"},
    {"少林禪院", 2, 480, "掃地老僧", "無相禪師", "藏經閣前，一僧掃葉。每掃去一葉，便少一頁自相殘殺的往事。", "鐘聲層層逼近，穿過掌印缺口"},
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
    const char* signature = "";
};

inline constexpr Table<Stage, PageInfo> Pages{{
    {"踏葉回風", "一葉只容半足。借那半足之力，轉身便是千山。", "輕功落地時放出劍氣，震退周圍敵人。"},
    {"落英飛袖", "她將笛中末一聲藏進花枝，春來時，滿谷皆是回音。", "每六秒環射十二道穿透指勁。", "南宋篇 · 遊客"},
    {"穿雲劍意", "石階盡頭沒有劍，只有一道從山腳劃上來的白痕。", "飛彈多穿透 3 人，對強敵增傷 15%。"},
    {"寒江凝雪", "雪落無聲。刀鋒將及眉睫之際，江水停了一息。", "受傷時凍結附近小兵 1 秒，消去近身飛矢。", "清朝篇 · killer-G"},
    {"地火不熄", "爐中藏著一盞未熄的燈。守爐人說，那是回家的路。", percentageText<"生命低於 #% 時，每 3 秒回復 4 點並放出火環。", Balance::LowLife>.data(), "元明篇 · 南宮夢"},
    {"無字訣", "你把名字留在空白處。紙上墨影，終於散去。", "武學只需四重，配合對應內功即可悟出絕學。"},
    {"塞外長風", "孤城一夜，雁陣三回。", "輕功落地時消去周圍飛矢。", "北宋篇 · 飛蟲王"},
    {"空山鐘響", "鐘聲歇處，塵埃落定。", "每八秒震退近敵，並令小兵暈眩一秒。"},
}};

inline constexpr Table<Tier, TierInfo> Tiers{{
    {"入門", "群影逼近，適合磨練走位與武學搭配", .92f, 1.00f, .94f, .95f, 100},
    {"江湖", "群俠合圍，須善用輕功與護體，悟性獎勵 125%", 1.15f, 1.38f, 1.06f, 1.28f, 125},
    {"宗師", "截路陣封鎖退路，強敵兇猛，悟性獎勵 165%", 1.42f, 1.85f, 1.16f, 1.62f, 165},
    {"煉獄", "十面埋伏，容錯極低，悟性獎勵 220%", 1.72f, 2.45f, 1.26f, 2.00f, 220},
}};

// A run snapshots these unlocks at departure. Nothing learned at settlement
// changes a pending card, including on the last frame of combat.
struct Requirement
{
    Hero hero = Hero::Count;
    Stage stage = Stage::Count;
};

struct Studies
{
    Table<Hero, bool> heroes{};
    Table<Stage, bool> stages{};
    bool allows(Requirement need) const
    {
        return (need.hero == Hero::Count || heroes[id(need.hero)])
            && (need.stage == Stage::Count || stages[id(need.stage)]);
    }
};

constexpr Requirement taughtBy(Art art)
{
    switch (art)
    {
    case Art::Taiji: return {.stage = Stage::Summit};
    case Art::Sun: return {.hero = Hero::Prince};
    case Art::Blood: return {.stage = Stage::Snow};
    case Art::Board: return {.stage = Stage::Palace};
    default: return {};
    }
}

struct Harmony
{
    InnerSkill inner;
    const char* name;
    const char* effect;
    Requirement need;
};

inline constexpr Table<Art, Harmony> Harmonies{{
    {InnerSkill::Vitality, "沉肩墜肘", percentageText<"重拳追加生命上限 #% 的威力", Balance::FistLifeBonus>.data(), {.hero = Hero::Healer}},
    {InnerSkill::Step, "燕返", "輕功落地時向身後斬出劍氣", {.stage = Stage::Peach}},
    {InnerSkill::Reversal, "回風刀", "輕功落地時立刻橫斬", {.hero = Hero::Fox}},
    {InnerSkill::Magnet, "引蛇出洞", "施掌時將瘴氣附近的敵人吸向毒心", {.hero = Hero::Healer}},
    {InnerSkill::Magnet, "百川歸海", "指力擊中強敵時，牽引附近小兵", {.hero = Hero::Prince}},
    {InnerSkill::Reach, "冰心鈴", "金鈴命中時凍住小兵半秒", {.hero = Hero::Maiden}},
    {InnerSkill::Step, "踏雪留痕", "輕功落地時在起步處追加冰震", {.stage = Stage::Snow}},
    {InnerSkill::Force, "龍戰於野", "掌浪命中時震暈小兵半秒", {.hero = Hero::Beggar}},
    {InnerSkill::Breath, "回天", "一次吸取六人，護盾補至八點", {.stage = Stage::Sanctum}},
    {InnerSkill::Force, "赤陽", "飛刀首次命中時點燃落處兩秒", {.stage = Stage::Sanctum}},
    {InnerSkill::Volley, "撥草尋蛇", "每逢第三擊，向落點牽引敵人", {.hero = Hero::Beggar}},
    {InnerSkill::Insight, "天雷引", "落雷後在自身與落點中途再落一雷", {.stage = Stage::Summit}},
    {InnerSkill::Tenacity, "守拙", "化去飛矢後，收勢時可借得返星", {.hero = Hero::Master}},
    {InnerSkill::Precision, "截脈", "指力命中時定住小兵一秒", {.stage = Stage::Temple}},
    {InnerSkill::Reversal, "捨身", percentageText<"生命不足 #% 時，血刀回氣加快 #%", Balance::LowLife, Balance::BloodRate>.data(), {.stage = Stage::Pass}},
    {InnerSkill::Fortune, "飛星", "截殺後在棋心引爆一次", {.stage = Stage::Temple}},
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
    {"機緣", "翡翠杯", "每局多一次重選與封禁"},
}};

inline constexpr Table<FeatGroup, const char*> FeatGroupNames{
    "試煉", "列傳", "八境", "流派", "秘錄"
};

struct FeatInfo
{
    const char* name;
    const char* description;
    int goal;
    FeatGroup group = FeatGroup::Trial;
    const char* clue = "";
    const char* flavor = "";
    bool hidden() const { return group == FeatGroup::Secrets; }
    int rewardInsight() const { return hidden() ? 35 : 25; }
};

inline constexpr Table<Feat, FeatInfo> Feats{{
    // --- Trial (0..19) ---
    {"初試鋒芒", "累計擊破 100 道墨影", 100, FeatGroup::Trial},
    {"千軍辟易", "單局擊破 500 道墨影", 500, FeatGroup::Trial},
    {"踏遍山河", "累計探索 12 處奇遇", 12, FeatGroup::Trial},
    {"琳瑯滿目", "單局取得 4 件珍寶", 4, FeatGroup::Trial},
    {"融會貫通", "單局悟出 2 門絕學", 2, FeatGroup::Trial},
    {"險中求生", "單局生存 2 分鐘", 120, FeatGroup::Trial},
    {"破卷而出", "擊敗任意一位夢主", 1, FeatGroup::Trial},
    {"逆天改命", "在煉獄難度破卷", 1, FeatGroup::Trial},
    {"博採眾長", "單局達到 25 級", 25, FeatGroup::Trial},
    {"片葉不沾", "連續 60 秒未受傷", 60, FeatGroup::Trial},
    {"破陣揚名", "單局完成 2 次試煉", 2, FeatGroup::Trial},
    {"江湖歸夢", "在六處不同秘境破卷", 6, FeatGroup::Trial},
    {"萬夫莫敵", "單局擊破 1500 道墨影", 1500, FeatGroup::Trial},
    {"橫掃千軍", "累計擊破 10000 道墨影", 10000, FeatGroup::Trial},
    {"借力打力", "單局施展 6 次斗轉星移還招", 6, FeatGroup::Trial},
    {"以彼之道", "單局以「返星」反彈 15 枚飛矢", 15, FeatGroup::Trial},
    {"群魔亂舞", "在引敵 5 重下破卷", 1, FeatGroup::Trial},
    {"煉獄獨行", "在煉獄難度且引敵 3 重以上破卷", 1, FeatGroup::Trial},
    {"全身而退", "夢主現身後不曾受傷並破卷", 1, FeatGroup::Trial},
    {"八卷歸一", "尋回全部 8 頁天書殘卷", 8, FeatGroup::Trial},

    // --- Heroes (20..51) ---
    {"蝦米初成", "以小蝦米破卷而出", 1, FeatGroup::Heroes},
    {"重拳震岳", "以小蝦米單局野球拳造成 40000 點傷害", 40000, FeatGroup::Heroes},
    {"笑傲江湖", "以令狐沖破卷而出", 1, FeatGroup::Heroes},
    {"破箭破氣", "以令狐沖單局施展 5 次還招", 5, FeatGroup::Heroes},
    {"藥王遺韻", "以程靈素破卷而出", 1, FeatGroup::Heroes},
    {"七心化瘴", "以程靈素單局擊破 250 名中毒敵人", 250, FeatGroup::Heroes},
    {"雪山飛狐", "以胡斐破卷而出", 1, FeatGroup::Heroes},
    {"踏雪連斬", "以胡斐單局施展 25 次輕功並破卷", 25, FeatGroup::Heroes},
    {"大理世子", "以段譽破卷而出", 1, FeatGroup::Heroes},
    {"六脈貫日", "以段譽悟出六脈齊發並達 25 級", 1, FeatGroup::Heroes},
    {"古墓仙姿", "以小龍女破卷而出", 1, FeatGroup::Heroes},
    {"素心不染", "以小龍女連續 90 秒未受傷", 90, FeatGroup::Heroes},
    {"北喬峰", "以喬峰破卷而出", 1, FeatGroup::Heroes},
    {"降龍伏虎", "以喬峰單局擊破 1000 道墨影", 1000, FeatGroup::Heroes},
    {"武當宗師", "以張三丰破卷而出", 1, FeatGroup::Heroes},
    {"太極化勁", "以張三丰悟出陰陽相生或星河倒轉並破卷", 1, FeatGroup::Heroes},
    {"鹿鼎奇緣", "以韋小寶破卷而出", 1, FeatGroup::Heroes},
    {"滿載而歸", "以韋小寶單局取得 6 件珍寶", 6, FeatGroup::Heroes},
    {"琅嬛傳人", "以王語嫣破卷而出", 1, FeatGroup::Heroes},
    {"指點群豪", "以王語嫣單局同時啟用 3 項戰訣", 3, FeatGroup::Heroes},
    {"老頑童", "以周伯通破卷而出", 1, FeatGroup::Heroes},
    {"雙手齊發", "以周伯通單局觸發 40 次連招互搏", 40, FeatGroup::Heroes},
    {"藏經掃葉", "以掃地老僧破卷而出", 1, FeatGroup::Heroes},
    {"佛光護體", "以掃地老僧單局氣牆消去 30 枚飛矢", 30, FeatGroup::Heroes},
    {"日出東方", "以東方不敗破卷而出", 1, FeatGroup::Heroes},
    {"繡針如雨", "以東方不敗單局以輕功射出 30 輪繡針", 30, FeatGroup::Heroes},
    {"俠客行", "以石破天破卷而出", 1, FeatGroup::Heroes},
    {"渾然天成", "以石破天全程不用重選並破卷", 1, FeatGroup::Heroes},
    {"連城訣", "以狄雲破卷而出", 1, FeatGroup::Heroes},
    {"絕境翻盤", percentageText<"以狄雲在生命低於 #% 時擊敗夢主", Balance::LowLife>.data(), 1, FeatGroup::Heroes},
    {"越女青鋒", "以阿青破卷而出", 1, FeatGroup::Heroes},
    {"一劍破甲", "以阿青單局擊出 200 次會心", 200, FeatGroup::Heroes},

    // --- Stages (52..67) ---
    {"聽雨清毒", "在聽雨竹林不曾中毒而破卷", 1, FeatGroup::Stages},
    {"毒經對決", "以程靈素在聽雨竹林擊敗白駝蛇影", 1, FeatGroup::Stages},
    {"桃花問陣", "在落英深谷於宗師或煉獄難度破卷", 1, FeatGroup::Stages},
    {"玉女聽簫", "以小龍女或段譽在落英深谷破卷", 1, FeatGroup::Stages},
    {"五嶽獨尊", "在嵩山古道通過本境三派試煉", 3, FeatGroup::Stages},
    {"華山破嵩", "以令狐沖在嵩山古道擊敗嵩嶽劍魄", 1, FeatGroup::Stages},
    {"踏雪無血", "在雪嶺孤關不曾流血而破卷", 1, FeatGroup::Stages},
    {"雪嶺恩仇", "以胡斐或狄雲在雪嶺孤關破卷", 1, FeatGroup::Stages},
    {"浴火而出", "在地火幽窟於宗師或煉獄難度破卷", 1, FeatGroup::Stages},
    {"降龍伏法", "以喬峰或石破天在地火幽窟破卷", 1, FeatGroup::Stages},
    {"禁苑破圍", "在無明禁苑於宗師或煉獄難度破卷", 1, FeatGroup::Stages},
    {"黑木決戰", "以令狐沖在無明禁苑擊敗葵花夢主", 1, FeatGroup::Stages},
    {"孤塞守關", "在雁門孤塞於宗師或煉獄難度破卷", 1, FeatGroup::Stages},
    {"雁門忠魂", "以喬峰在雁門孤塞擊敗燕北殘魂", 1, FeatGroup::Stages},
    {"禪院頓悟", "在少林禪院於宗師或煉獄難度破卷", 1, FeatGroup::Stages},
    {"八境通明", "在全部八處秘境皆破卷而出", 8, FeatGroup::Stages},

    // --- Builds (68..82) ---
    {"四象歸宗", "單局悟出 4 門絕學", 4, FeatGroup::Builds},
    {"雙脈同修", "單局同時啟用 2 項合招", 2, FeatGroup::Builds},
    {"冠絕一派", "穿齊任意一套三件絕品裝備並破卷", 1, FeatGroup::Builds},
    {"奇謀混搭", "啟動任一裝備混搭並破卷", 1, FeatGroup::Builds},
    {"神兵圖錄", "在藏兵庫收集全部 12 件裝備", 12, FeatGroup::Builds},
    {"不動如山", "全程不施展輕功並破卷", 1, FeatGroup::Builds},
    {"順其自然", "全程不使用重選並破卷", 1, FeatGroup::Builds},
    {"一日千里", "單局達到 35 級", 35, FeatGroup::Builds},
    {"雷龍齊鳴", "單局同時悟出九霄雷動與亢龍有悔", 1, FeatGroup::Builds},
    {"冰毒雙絕", "單局同時悟出萬毒歸心與冰封千里", 1, FeatGroup::Builds},
    {"刀劍合璧", "單局同時悟出萬劍歸宗與飛狐踏雪", 1, FeatGroup::Builds},
    {"弈棋論道", "單局同時悟出天地雙劫與陰陽相生", 1, FeatGroup::Builds},
    {"遍訪無名", "解開全部八境隱聞並入祠", 8, FeatGroup::Builds},
    {"義薄雲天", "完成全部六條江湖帖", 6, FeatGroup::Builds},

    // --- Secrets — Hidden Achievements & Homage Easter Eggs ---
    // 1996 金庸群俠傳 (河洛工作室)
    {"十重返璞", "以小蝦米僅憑野球拳一門武學破卷", 1, FeatGroup::Secrets,
        "初出茅廬只會一拳，不借他法，空揮千遍方成神技。",
        "當年河洛江湖，野球拳十重震古爍今，返璞方見真章。"},
    {"悅來奇貨", "持有軟蝟甲累計受擊 10 次並破卷", 1, FeatGroup::Secrets,
        "悅來客棧藏奇貨，穿刺甲硬抗群豪十擊仍能破卷。",
        "客棧巧遇韋爵爺，一件軟蝟甲便是闖蕩十大高手之陣的底氣。"},
    {"大巧若拙", "帶左右互搏之術破卷，且未修太玄神功與過目不忘", 1, FeatGroup::Secrets,
        "不求聰慧悟道，愚者反得雙手互搏之妙。",
        "資質愚鈍反合空明之理，老頑童一見便引為知己。"},
    {"河洛老客", "已持山河圖卻全程不開大圖並破卷", 1, FeatGroup::Secrets,
        "南賢指路，北丑戲言；老客何須展卷看圖？",
        "無須輿圖指引，河洛舊客憑腳步便知江湖東西。"},
    {"東海霹靂", "同局持金鑰匙與霹靂彈並引爆 20 次", 20, FeatGroup::Secrets,
        "東海孤島霹靂堂，持鑰攜彈，連震二十番。",
        "霹靂堂主慷慨相贈，鑰啟秘藏、彈震群豪。"},
    {"陰陽調和", "單局達 4 門滿重武學、5 門滿重內功且帶滿 6 件珍寶", 1, FeatGroup::Secrets,
        "四武五內六珍寶盡數圓滿，宛若天縱奇才。",
        "百脈俱通、陰陽調和，一如傳說中天賦全滿的奇俠。"},
    // 鐵血丹心論壇 (txdx.net)
    {"游魚破陣", "單局同時啟用 3 項戰訣", 3, FeatGroup::Secrets,
        "昔有游魚改寫武學經脈，令三派戰訣同時貫通。",
        "游魚啟蒙開新境，百家武學方得融匯互通。"},
    {"蒼龍逐日", "同局悟出亢龍有悔並修習九陽神功破卷", 1, FeatGroup::Secrets,
        "百日築基，降龍伴九陽，一掌逐日破殘卷。",
        "鐵血丹心百日之約，蒼龍逐日照徹一代江湖夢。"},
    {"鐵血丹心", "引敵 3 重以上單局擊破至少 517 道墨影並破卷", 1, FeatGroup::Secrets,
        "五月十七群俠聚義，引敵三層以上，手刃五百一十七影而歸。",
        "五月十七聚義成壇，廿載風雨猶有孤燈獨守丹心，薪火未絕。"},
    {"草莽江湖", "啟動裝備混搭且不穿三件套，於宗師以上破卷", 1, FeatGroup::Secrets,
        "不依名門全套，偏以混搭奇兵破卷於宗師以上。",
        "名門正派之外，草莽奇招亦能自成一座山寨江湖。"},
    // scarsty / 機器貓 / bttt / 千面馬甲
    {"詩劍墨痕", "單局施展 10 次斗轉星移還招並破卷", 1, FeatGroup::Secrets,
        "十載重鑄舊山河，單局十度借招還敵，以劍為詩。",
        "十載重鑄舊山河，一招一詩留墨痕，清吟之間化靜為動。"},
    {"見招拆招", "單局先後施展回鋒、返星、震地三種還招", 3, FeatGroup::Secrets,
        "回鋒、返星、震地，三式借招須於同一局中盡數施展。",
        "靜回合化為動招式，見招拆招之間，舊作重煥新生。"},
    {"蒼炎重鑄", "在地火幽窟於鑄兵臺淬鍊裝備 2 次並破卷", 1, FeatGroup::Secrets,
        "地火爐中守爐人素披千面馬甲，兩度淬兵，以舊鋼鑄新刃。",
        "承前人之爐火，披千面而初心不改，爐中蒼炎至今未熄。"},
    {"百寶靈囊", "攜帶殘卷出發，單局集滿 6 件珍寶與 3 件裝備並破卷", 1, FeatGroup::Secrets,
        "行囊滿載六珍寶、三行裝與一頁殘卷，如靈貓百寶，無物不備。",
        "人稱其如靈貓藏百寶、行蹤百態，一囊奇器撐起半壁金群江湖。"},
    // Legendary Hidden Hero Unlocks
    {"無相禪心", "在少林禪院（江湖以上）不曾復生並破卷", 1, FeatGroup::Secrets,
        "藏經閣前掃落葉，不曾復生續命，於禪院江湖以上破卷。",
        "塵埃落定處，一僧掃葉，三尺氣牆不染凡塵。"},
    {"葵花逐影", "在無明禁苑以返星反彈 10 枚飛矢並破卷", 1, FeatGroup::Secrets,
        "宮牆針雨如織，於禁苑以返星破針十枚而斬夢主。",
        "繡針穿過殘頁，快至極處，連影子也追不上衣袂。"},
    {"俠客無心", "太玄神功滿重且全程不用重選並破卷", 1, FeatGroup::Secrets,
        "不識字亦無所求，滿重太玄、絕不重選，自可破卷。",
        "渾然忘我之時，石壁蝌蚪盡化絕世神功。"},
    {"連城浴血", percentageText<"修習血刀大法並在生命低於 #% 時擊敗夢主", Balance::LowLife>.data(), 1, FeatGroup::Secrets,
        "握血刀而立絕境，半血未滿猶斬夢主。",
        "雪谷寒牢煉就神照，浴血方見連城真意。"},
    // 鐵血丹心 MODs
    {"佛山封神", "同局擊敗四名鳳府家丁", FengGuardCount, FeatGroup::Secrets,
        "胡斐辭祠禮，西北門釘下護體。",
        "《金庸水滸傳》首戰，勝家丁者封神。"},
    {"笑夢遊記", "尋回四朝署名的殘卷", 4, FeatGroup::Secrets,
        "雁門、落英、地火、雪嶺，卷末尋人。",
        "小小豬點名，四朝的製作人總算到齊。"},
    {"群魔亂舞", "宗師以上在嵩山古道通過鎮魂鐘並寄回兩件裝備", 1, FeatGroup::Secrets,
        "宗師登嵩山，武當鐘響，兩趟鏢。",
        "《再戰江湖》武當這趟鏢，又來了？"},
    {"前傳雙匠", "淬鍊裝備後再訪另一座蓮池", 1, FeatGroup::Secrets,
        "兵刃淬過火，第二池水好煉丹。",
        "《金庸群俠前傳》孔八拉鍛兵，林廚子煉藥。"},
    {"森羅萬象", "在聽雨竹林破一百單八星陣", 1, FeatGroup::Secrets,
        "竹林南池以南，守星三息。",
        "《金庸水滸傳》一百單八星，天魁一人盡得眾長。"},
    {"石板藏拳", "在嵩山古道勝過小蝦米的野球拳", 1, FeatGroup::Secrets,
        "嵩山日出處，踏石左、右、左。",
        "《蒼龍逐日》大功坊，羅漢拳譜換野球拳。"},
    {"笑夢魔塔", "集齊五嶽印，登上魔塔十五層擊敗東方不敗", 1, FeatGroup::Secrets,
        "地火日落處，從北順時繞卦一周。",
        "《笑夢遊記》元明篇，十五層上再會東方。"},
    {"七擒七縱", "在雁門孤塞七擒南蠻王", 1, FeatGroup::Secrets,
        "孤塞北盡，飛雁落七星。",
        "《再破菠蘿》七擒孟獲，這回可服了？"},
}};

constexpr Hero heroReward(Feat feat)
{
    for (int i = 0; i < id(Hero::Count); ++i)
        if (Heroes[i].requirement == feat) return Hero(i);
    return Hero::Count;
}
} // namespace KysChess::Swarm
