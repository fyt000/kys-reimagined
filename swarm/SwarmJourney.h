#pragma once

#include "SwarmContent.h"

#include <algorithm>
#include <utility>

namespace KysChess::Swarm
{
// A relic is spent with the current painting. A returned piece can be worn by
// any hero. Within a set the three item IDs are always weapon, coat, ornament.
enum class Slot { Weapon, Coat, Charm, Count };
enum class Suit { Wind, Iron, Venom, Snow, Count };
enum class Gear
{
    Rainbow, Silk, Flute, Pestle, Crocodile, Seal, Snake, Mercy, Needles, Moon, Fur, Ring, Count
};
constexpr int GearMax = 3;
constexpr Slot slotOf(Gear gear) { return Slot(id(gear) % id(Slot::Count)); }
constexpr Suit suitOf(Gear gear) { return Suit(id(gear) / id(Slot::Count)); }
constexpr Gear pieceOf(Suit suit, Slot slot) { return Gear(id(suit)*id(Slot::Count) + id(slot)); }
static_assert(id(Gear::Count) == id(Suit::Count)*id(Slot::Count));

struct Piece
{
    Gear gear = Gear::Count;
    int rank{};
    explicit operator bool() const { return gear != Gear::Count; }
    bool operator==(const Piece&) const = default;
};

inline constexpr Table<Slot, const char*> SlotNames{"兵器", "衣甲", "信物"};
inline constexpr std::array GradeNames{"無", "良品", "奇品", "絕品"};
struct GearInfo
{
    std::string_view item;
    const char* effect;
    int base, step;
    const char* unit;
    constexpr int value(int rank) const { return base + (rank-1)*step; }
};
inline constexpr Table<Gear,GearInfo> Equipment{{
    {"白虹劍", "飛彈多穿透敵人", 1, 1, "人"},
    {"金絲甲", "移速提升", 8, 4, "%"},
    {"碧海玉簫", "輕功落地射出穿透指勁", 5, 2, "道"},
    {"伏魔杵", "對強敵增傷", 18, 9, "%"},
    {"南海鱷甲", "生命上限增加", 22, 11, "點"},
    {"聖火令", "受傷時以火環反擊，威力", 42, 21, ""},
    {"金蛇劍", "武學會心施毒三秒，每半秒扣除當前生命", 2, 1, "%"},
    {"佛心甲", "每五秒回復生命", 2, 1, "點"},
    {"金針囊", "會心率提升", 7, 4, "%"},
    {"冷月寶刀", "對緩速或冰凍的敵人增傷", 24, 12, "%"},
    {"貂裘", "受傷時定住近身小兵", 24, 12, "秒"},
    {"七寶指環", "招式範圍增加", 10, 5, "%"}
}};

struct SuitInfo { const char* name; const char* pair; const char* full; };
inline constexpr Table<Suit, SuitInfo> Suits{{
    {"流雲", "輕功回氣縮短半秒", "輕功落地時消去近身飛矢，笛音再響一輪"},
    {"鎮嶽", "受傷減少 10%、格擋 +3，護體回氣縮短 0.6 秒", "反擊火環加倍，並在腳下留下火海"},
    {"百花", "會心率再加 8%", "中毒敵人倒下時向四周散出毒霧"},
    {"寒江", "會心使敵人緩速、無法療傷", "每四秒引發一次冰震，凍住近身小兵"}
}};

// Each piece has one partner from a different set. With three slots the
// wearer can combine one such pair with a standard two-piece set bonus.
enum class Pairing { Rain, Rime, Venom, Brawl, Blaze, Focus, Count };
struct PairingInfo
{
    Gear first, second;
    int required;
    const char* name;
    const char* effect;
    constexpr Gear partner(Gear gear) const { return gear == first ? second : first; }
    constexpr bool unlocked(int collected) const { return collected >= required; }
};
inline constexpr Table<Pairing, PairingInfo> Pairings{{
    {Gear::Rainbow, Gear::Needles, 2, "驟雨", "飛彈、金鈴與連擊 +2，傷害 −18%"},
    {Gear::Moon, Gear::Flute, 2, "霜笛", "輕功落地凍住近身小兵一秒，回氣多半秒"},
    {Gear::Snake, Gear::Crocodile, 4, "蛇噬", "傷害 −10%，擊中中毒敵人時再增傷 40%"},
    {Gear::Pestle, Gear::Fur, 4, "貼身", "招式範圍 −15%，擊中四丈內的敵人時增傷 35%"},
    {Gear::Silk, Gear::Seal, 6, "踏火", "移速 −10%，施展輕功時在原地留下兩秒火海"},
    {Gear::Mercy, Gear::Ring, 6, "化氣", "佛心甲不再回血，每點回復量改為出招速度 +5%"}
}};
constexpr Pairing pairingOf(Gear gear)
{
    for (int i = 0; i < id(Pairing::Count); ++i)
        if (Pairings[i].first == gear || Pairings[i].second == gear) return Pairing(i);
    std::unreachable();
}
inline Pairing activePairing(int collected, const auto& equipped)
{
    const auto wearing = [&](Gear gear) { return equipped(slotOf(gear)).gear == gear; };
    for (int i = 0; i < id(Pairing::Count); ++i)
    {
        const auto& pair = Pairings[i];
        if (pair.unlocked(collected) && wearing(pair.first) && wearing(pair.second)) return Pairing(i);
    }
    return Pairing::Count;
}

enum class Artifact { Map, Seal, Compass, Count };
struct ArtifactInfo { const char* name; std::string_view icon; const char* clue; const char* effect; int variant = -1; };
inline constexpr Table<Artifact, ArtifactInfo> Artifacts{{
    {"山河圖", "闖王藏寶圖", "同一卷中，在武學碑拓下山紋、到蓮池取水，再回繪師的書案。", "開啟小地圖與尋路標記", 225},
    {"歸雁令", "賞善罰惡令", "帶山河圖出發，穿戴一件奇品或絕品，從起點往西北尋訪歸雁驛。", "每局可從行裝寄回一件裝備，落敗仍能帶回"},
    {"尋龍羅盤", "羅盤", "帶歸雁令出發，在同一卷中通過破陣鼓與鎮魂鐘，先後不限。", "顯示近處未探明的藏兵閣與歸雁驛"}
}};

enum class Form { None, First, Second, Hidden };
struct FormInfo { const char* name; const char* effect; };
inline constexpr int FormRank = 3;
inline constexpr Table<Art, std::array<FormInfo,3>> Forms{{
    {{{"穿石", percentageText<"拳路延長 #%，擊退加倍", Balance::FistReach>.data()}, {"伏虎", percentageText<"拳風加寬 #%，威力增加 #%", Balance::FistWidth, Balance::FistDamage>.data()}, {"百步", "每拳在目標身後再震出一道拳浪"}}},
    {{{"連環", percentageText<"多射兩劍，劍路收窄，每劍威力降低 #%", Balance::SwordPenalty>.data()}, {"雙燕", "身後另發三道劍氣，掩護退路"}, {"劍陣", "每次出劍另向八方散出劍氣"}}},
    {{{"斷水", percentageText<"橫斬範圍加大 #%，擊退加倍", Balance::BladeReach>.data()}, {"疊浪", percentageText<"首刀後再斬一次，追加 #% 傷害", Balance::BladeEcho>.data()}, {"影刀", "追至目標身旁的刀影再斬一圈"}}},
    {{{"蛇盤", percentageText<"毒霧範圍增加 #%，持續時間縮短一秒", Balance::VenomRadius>.data()}, {"纏身", percentageText<"捨去遠處毒霧，毒瘴隨身，威力增加 #%", Balance::VenomDamage>.data()}, {"百蠱", "向目標兩側再投兩團毒霧"}}},
    {{{"一線", "指力集中成束，多穿透四人"}, {"開屏", "多射三道指力，扇面擴大"}, {"迴瀾", "指力飛抵遠處後折返，再傷沿途敵人"}}},
    {{{"護心", percentageText<"鈴圈收緊，威力增加 #%", Balance::BellDamage>.data()}, {"疏影", "鈴圈向外展開，每圈多兩鈴"}, {"斷弦", "每隔兩秒，金鈴向四周放出一輪音刃"}}},
    {{{"薄霜", percentageText<"寒氣出招加快 #%，範圍縮小 #%", Balance::FrostRate, Balance::FrostRadiusPenalty>.data()}, {"裂冰", "再擊緩速中的敵人時傷害加倍"}, {"霜華", "寒氣擴散後，在遠處再落一道冰震"}}},
    {{{"擒龍", percentageText<"掌風牽引敵人，對強敵增傷 #%", Balance::DragonStrongDamage>.data()}, {"排山", percentageText<"掌風加寬 #%，擊退加倍", Balance::DragonWidth>.data()}, {"雙遊", "左右夾擊，另從兩側各發一掌"}}},
    {{{"回春", "每次吸取最多回復九點生命"}, {"逆流", percentageText<"改為震退敵人，吸取威力增加 #%", Balance::StarsDamage>.data()}, {"吞月", "每次吸取也會消去範圍內的敵方飛矢"}}},
    {{{"流火", percentageText<"飛刀減速 #%，穿透人數加倍", Balance::FlameSlow>.data()}, {"燒雲", percentageText<"多出四刀，每刀威力降低 #%", Balance::FlamePenalty>.data()}, {"火蓮", "出刀時在腳下留下一片火海"}}},
    {{{"長風", "連擊可跳至更遠的敵人，多兩段連擊"}, {"點穴", "每擊使小兵定身半秒，逐段增傷翻倍"}, {"崩山", "每逢第四擊震傷落點附近的敵人"}}},
    {{{"引雷", percentageText<"落雷範圍增加 #%", Balance::ThunderRadius>.data()}, {"天罰", percentageText<"對強敵威力加倍，落雷範圍縮小 #%", Balance::ThunderRadiusPenalty>.data()}, {"震澤", "遠雷落下時，身畔也響起一道護身雷"}}},
    {{{"雲手", "拳圈隨身移動，收勢時在身旁反震"}, {"抱圓", percentageText<"拳圈半徑增加 #%", Balance::TaijiRadius>.data()}, {"無極", "反震時令圈內小兵暈眩一秒"}}},
    {{{"開陽", "指勁寬度加倍"}, {"凝神", "站定 0.3 秒即可蓄滿指勁"}, {"背日", "指勁同時貫穿身後的追兵"}}},
    {{{"破軍", percentageText<"刀鋒所及距離增加 #%", Balance::BloodReach>.data()}, {"斬絕", percentageText<"敵人生命不足 #% 時，刀傷翻倍", Balance::BloodExecute>.data()}, {"回馬", "出刀時一併斬向身後"}}},
    {{{"圍城", "十字棋路寬度加倍"}, {"快手", "布子後僅需四分之一秒便可截殺"}, {"八方", "縱橫之外，再沿兩道斜線截殺"}}}
}};
constexpr std::array<Art, 2> secretArts(Stage stage)
{
    constexpr Table<Stage, std::array<Art, 2>> pages{{
        {Art::Fist, Art::Frost}, {Art::Swords, Art::Dragon}, {Art::Blade, Art::Stars},
        {Art::Venom, Art::Flames}, {Art::Meridians, Art::Staff}, {Art::Bell, Art::Thunder},
        {Art::Blood, Art::Board}, {Art::Taiji, Art::Sun}
    }};
    return pages[id(stage)];
}
constexpr Stage secretFor(Art art)
{
    for (int i = 0; i < id(Stage::Count); ++i)
        if (std::ranges::contains(secretArts(Stage(i)), art)) return Stage(i);
    std::unreachable();
}
constexpr const FormInfo& formInfo(Art art, Form form) { return Forms[id(art)][id(form)-1]; }
struct SecretInfo { const char* name; const char* rumor; const char* answer; };
inline constexpr Table<Stage, SecretInfo> Secrets{{
    {"雨落無聲", "聽雨莫急行，入水靜候兩息。", "雨中在水面站定兩秒"},
    {"一曲桃花", "鐘聲三響，不可讓花瓣染血。", "不受傷完成鎮魂鐘試煉"},
    {"立地成劍", "三劍當前，莫借輕功。", "全程不用輕功完成試劍石試煉"},
    {"踏雪無痕", "雪中連踏三回，莫留血印。", "同一場雪中連用三次輕功，期間不受傷"},
    {"心火未熄", percentageText<"氣血不足 #% 時，仍在鼓下聽三息。", Balance::LowLife>.data(), percentageText<"守鼓時在圈內以不足 #% 生命累計守住三秒", Balance::LowLife>.data()},
    {"無字有書", "取回此卷，再讓兩門武學臻於化境。", "同局尋回殘卷並悟出兩門絕學"},
    {"關山聞鐘", "關前還三招，關後鳴一鐘。", "還招三次後通過鎮魂鐘"},
    {"三門歸一", "鼓息，劍折，鐘鳴。三門同開，方見本心。", "同一局通過三處門派試煉"}
}};

// Each column has three starting traits and two taught by completed stories.
enum class Trait
{
    Swift, Still, Student, Pilgrim, Smith,
    Hawk, Guard, Ambush, Duelist, Resolve,
    Volley, Fury, Flow, Scholar, Echo, Count
};
constexpr int TraitPool = 5;
inline constexpr std::array TraitLevels{4, 9, 15};
inline constexpr std::array TraitGroups{"根骨", "心性", "境界"};
static_assert(id(Trait::Count) == TraitPool * TraitLevels.size());
struct TraitInfo { const char* name; std::string_view magic; const char* effect; };
inline constexpr Table<Trait,TraitInfo> Traits{{
    {"身輕如燕", "逍遙遊", "移速 +14%，生命上限 −12"},
    {"靜水流深", "空明拳", "站定一秒後傷害 +42%，移動即止"},
    {"過目不忘", "青囊奇術", "閱歷 +28%，傷害 −10%"},
    {"四海為家", "雲霧十三式", "拾取距離 +75，探索奇遇時吸取全場玉露並回復 8 點生命"},
    {"百鍊成鋼", "玄鐵劍法", "每件穿戴中的裝備增加 16 點生命上限，成套兩件另加 20% 範圍"},
    {"鷹眼", "龍爪手", "會心率 +16%"},
    {"不動如山", "大金剛掌", "受傷減少 14%、格擋 +4，護體回氣縮短 1 秒，移速 −6%"},
    {"先發制人", "彈指神通", "命中滿血敵人時傷害 +75%"},
    {"以戰養戰", "降龍十八掌", "對強敵傷害 +45%，擊敗強敵時回復 12 點生命"},
    {"絕處逢生", "神照功", "受傷後消去近身飛矢，輕功立即回氣"},
    {"一心多用", "鴛鴦刀法", "飛彈、金鈴與連擊 +1，傷害 −12%"},
    {"破釜沉舟", "七傷拳", percentageText<"生命低於 #% 時，會心率增加 40%，會心傷害變為三倍", Balance::LowLife>.data()},
    {"行雲流水", "乾坤大挪移", "輕功落地時所有武學立即出招"},
    {"兼收並蓄", "太玄神功", "每門已領悟的絕學增加 12% 傷害"},
    {"餘音繞梁", "持瑤琴", "每施展五次武學，向八方放出穿透音刃"}
}};

enum class Quest { Travel, Forge, Hunt, Guard, Study, Mystery, Count };
enum class Goal
{
    Map, Sites, Scrolls, Find, Send, Suit, Champions, Sword, Veteran, Unhurt,
    Drum, Victory, Forms, Evolved, Level, Bell, Shrine, Secrets
};
struct Objective { Goal goal; int target; bool cumulative; const char* text; };
struct QuestInfo { const char* name; Trait teaches; std::array<Objective,3> tasks; };
inline constexpr Table<Quest,QuestInfo> Quests{{
    {"行腳繪師", Trait::Pilgrim, {{{Goal::Map,1,false,"取回繪師的山河圖"}, {Goal::Sites,10,true,"累計探索十處奇遇"}, {Goal::Scrolls,2,true,"擊敗兩位守卷人"}}}},
    {"鑄劍世家", Trait::Smith, {{{Goal::Find,1,false,"從藏兵閣或強敵取得裝備"}, {Goal::Send,2,true,"寄回兩件裝備"}, {Goal::Suit,3,false,"同時穿上同一套的三件裝備"}}}},
    {"劍膽琴心", Trait::Duelist, {{{Goal::Champions,2,true,"擊敗兩名強敵"}, {Goal::Sword,1,false,"限時通過試劍石"}, {Goal::Veteran,1,false,"在宗師或煉獄難度破卷"}}}},
    {"守山之誓", Trait::Resolve, {{{Goal::Unhurt,30,false,"連續三十秒未受傷"}, {Goal::Drum,1,false,"完成一次破陣鼓試煉"}, {Goal::Victory,1,false,"不曾復生並擊敗夢主"}}}},
    {"百家爭鳴", Trait::Scholar, {{{Goal::Forms,1,false,"選定一門武學的招式分支"}, {Goal::Evolved,2,false,"單局悟出兩門絕學"}, {Goal::Level,25,false,"單局升至二十五級"}}}},
    {"聽風客", Trait::Echo, {{{Goal::Bell,1,false,"依序踏過三道鐘印"}, {Goal::Shrine,1,false,"找到一處無名祠"}, {Goal::Secrets,3,false,"解開任意三境的隱聞"}}}}
}};
constexpr int Chapters = 3;
inline constexpr std::array ChapterRewards{15,25,40};

struct Chapter
{
    int step{};
    int progress{};
    bool complete() const { return step == Chapters; }
};

// These deeds are separate from chapter objectives. Only a clue is visible
// until the player earns the associated treasure for future expeditions.
enum class Deed { SwiftPage, Trials, Courier, Elements, TwinForms, Rebirth, Count };
struct DeedInfo { const char* name; const char* hint; const char* condition; Relic treasure; };
inline constexpr Table<Deed, DeedInfo> Deeds{{
    {"捷足先登", "守卷人怕有人趕在第一位強敵之前。", "開局四十五秒內尋回殘卷", Relic::Key},
    {"三關得意", "鐘聲、鼓聲與劍鳴，能否在同一卷中聽遍？", "單局通過鼓、劍、鐘三種試煉", Relic::Signet},
    {"雁過留聲", "驛使說，半途折返的人等不到第二封回信。", "單局寄回兩件裝備後破卷", Relic::Horse},
    {"冰火同源", "寒氣與烈焰練到極處，原是同門。", "單局悟出冰封千里與燎原千里", Relic::IceWine},
    {"兼擅兩家", "無名祠的兩位前輩，從未見過彼此的絕招。", "單局選定兩門武學的祕傳", Relic::Twins},
    {"劫後餘生", "雪蓮續命之後，夢主還在等你。", "復生後擊敗夢主", Relic::Pill}
}};
inline constexpr int DeedReward = 35;

// The snapshot travels with the seed. A retry starts with the newly settled
// collection, while the previous run and its battle statistics stay immutable.
struct Legacy
{
    int artifacts{};
    int secrets{};
    int deeds{};
    Table<Gear, int> ranks{};
    Table<Slot, int> worn{-1, -1, -1};
    Table<Quest, Chapter> stories{};
    int tracked{};
    bool owns(Artifact item) const { return artifacts & (1 << id(item)); }
    Artifact nextArtifact() const
    {
        for (int i = 0; i < id(Artifact::Count); ++i)
            if (!owns(Artifact(i))) return Artifact(i);
        return Artifact::Count;
    }
    bool knows(Stage stage) const { return secrets & (1 << id(stage)); }
    bool achieved(Deed deed) const { return deeds & (1 << id(deed)); }
    bool unlocked(Relic relic) const;
    bool knows(Trait trait) const;
    int collected() const { return int(std::ranges::count_if(ranks, [](int rank) { return rank > 0; })); }
    Piece equipped(Slot slot) const;
    bool equip(Gear gear);
    bool valid() const;
};

struct Finds
{
    int artifacts{};
    bool shrine{};
    bool extraDelivery{};
    Table<Gear, int> shipped{};
    Piece trophy;
    int acquired{};
    int largestSet{};
    int forms{};
    int hiddenForms{};
    bool earlyPage{}, elements{};
    bool wonSword{}, wonDrum{}, wonBell{}, revived{};
    int shipments() const { return int(std::ranges::count_if(shipped, [](int n) { return n > 0; })); }
};

struct JourneyReward
{
    int artifacts{};
    bool secret{};
    int deeds{};
    Table<Quest, bool> advanced{};
    Table<Gear, int> returned{};
    int insight{};
};

struct Record;
enum class Outcome;
struct Expedition;
int objectiveProgress(const Expedition& run, const Record& record, Quest quest, Outcome outcome);
JourneyReward finishJourney(Legacy& legacy, const Expedition& run, const Record& record, Outcome outcome);
} // namespace KysChess::Swarm
