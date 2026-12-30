#pragma once

#include "Point.h"
#include "SwarmBuild.h"

#include <algorithm>
#include <vector>

namespace KysChess::Swarm
{
enum class Kind { Foot, Runner, Guard, Archer, Rider, Elite, Boss, Echo, Keeper, Champion, Duelist, FengGuard, HiddenBoss, Star };
constexpr bool hiddenOpponent(Kind kind) { return kind == Kind::FengGuard || kind == Kind::HiddenBoss; }
constexpr bool isStrong(Kind kind)
{
    return kind == Kind::Boss || kind == Kind::Elite || kind == Kind::Keeper ||
        kind == Kind::Champion || kind == Kind::Duelist || hiddenOpponent(kind);
}

enum class Sect : std::uint8_t
{
    Venoms, Stars, Dragon,
    Peach, Valley, Seven,
    Song, Hua, Wudang,
    Blood, Snow, Four,
    Tantra, Ming, Persia,
    SunMoon, Palace, Manor,
    Beggars, Murong, Outlaws,
    Shaolin, Quanzhen, Xiaoyao,
    Count
};
enum class Formation { Serpent, Fan, Wedge, Pincer, Wall, Cross, Count };
enum class ChampionStyle { Sword, Needles, Palm, Count };

// The Foshan doormen look like ordinary footmen, even on the boss bar.
inline constexpr Sect FengUniform = Sect::Palace;
inline constexpr int FengChargePower = 150;
inline bool canMeetFengGuards(const Expedition& run)
{
    return run.hero == Hero::Fox && run.stage == Stage::Peach;
}

struct FormationInfo
{
    const char* name;
    Kind point;
    Kind escort;
    const char* tactic;
    const char* eliteMove;
};

inline constexpr Table<Formation, FormationInfo> Formations{{
    {"長蛇陣", Kind::Runner, Kind::Runner, "蛇隊左右游移，從側面截斷蛇頭。", "毒陣沿行進方向蔓延，向側面避開。"},
    {"雁行陣", Kind::Archer, Kind::Archer, "兩翼先至，穿過中央直取暗器手。", "飛針散成扇面，拉遠後穿過針隙。"},
    {"鋒矢陣", Kind::Rider, Kind::Runner, "前鋒直衝，側閃後回身破陣。", "兩翼先受襲，等前鋒蓄勢再側閃。"},
    {"雙鉗陣", Kind::Runner, Kind::Runner, "兩隊從左右合攏，趁早穿過中路。", "兩側先後落刀，走中路避開流血。"},
    {"鐵壁陣", Kind::Guard, Kind::Guard, "護衛橫列擋路，繞過兩端攻擊後排。", "護盾擋招，掌印先外後內落下，從缺口離陣。"},
    {"斜月陣", Kind::Archer, Kind::Rider, "斜列掩護暗器手，繞到隊尾切入。", "飛針與突進交替，閃過飛針後留意刀路。"}
}};

inline constexpr Table<ChampionStyle, const char*> ChampionHints{
    "兩側封路，蓄勢突進時側閃反擊。", "針雨迴旋，從缺口穿過。", "掌印逐圈收攏，趁隙離陣。"
};

struct Officer
{
    const char* name;
    std::string_view role;
};

struct SectInfo
{
    const char* name;
    Formation formation;
    // Chess role names for the line, skirmishers and captain.
    std::array<std::string_view, 3> ranks;
    Officer elite;
    Officer champion;
    ChampionStyle style;
    std::string_view guard = ranks.front();
    const FormationInfo& drill() const { return Formations[id(formation)]; }
};

inline constexpr Table<Sect, SectInfo> Sects{{
    {"五毒教", Formation::Serpent, {"五毒教徒","毒蛇","何紅藥"}, {"金蛇使者","何鐵手"}, {"百毒鳳使","藍鳳凰"}, ChampionStyle::Needles},
    {"星宿派", Formation::Fan, {"星宿門人","星宿門人","游坦之"}, {"紫衣毒使","阿紫"}, {"星宿老怪","丁春秋"}, ChampionStyle::Palm},
    {"神龍教", Formation::Pincer, {"神龍教徒","神龍教徒","矮老者"}, {"白龍使者","蘇荃"}, {"神龍劍影","洪教主"}, ChampionStyle::Sword},

    {"桃花島", Formation::Fan, {"黃蓉","黃蓉","郭靖"}, {"白骨爪影","梅超風"}, {"落英針使","程英"}, ChampionStyle::Needles},
    {"桃谷六仙", Formation::Pincer, {"桃葉仙","桃根仙","桃花仙"}, {"桃實仙影","桃實仙"}, {"裂石掌影","桃枝仙"}, ChampionStyle::Palm},
    {"江南七怪", Formation::Wedge, {"南希仁","朱聰","全金發"}, {"飛天蝠影","柯鎮惡"}, {"越女劍影","韓小瑩"}, ChampionStyle::Sword},

    {"五嶽劍盟", Formation::Wedge, {"嵩山弟子","泰山弟子","恆山弟子"}, {"泰山劍使","天門"}, {"恆山劍影","定閒"}, ChampionStyle::Sword},
    {"華山派", Formation::Cross, {"華山弟子","梅劍和","劉培生"}, {"劍宗宿老","封不平"}, {"辟邪針影","林平之"}, ChampionStyle::Needles},
    {"武當派", Formation::Wall, {"武當弟子","宋青書","俞蓮舟"}, {"真武護法","莫聲谷"}, {"綿掌道長","宋遠橋"}, ChampionStyle::Palm},

    {"血刀門", Formation::Wedge, {"番僧","番僧","閻基"}, {"狂風刀使","田伯光"}, {"連城刀影","狄雲"}, ChampionStyle::Sword},
    {"雪山派", Formation::Pincer, {"雪山弟子","彩雪蛛","胡一刀"}, {"凌霄劍使","白萬劍"}, {"雪嶺掌影","石破天"}, ChampionStyle::Palm, "大雪怪"},
    {"南四奇", Formation::Fan, {"陸天抒","陸天抒","劉乘風"}, {"冷月劍影","水岱"}, {"中平槍影","花鐵幹"}, ChampionStyle::Needles},

    {"密宗", Formation::Wall, {"番僧","瀟湘子","霍都"}, {"大力金剛","達爾巴"}, {"火焰掌影","鳩摩智"}, ChampionStyle::Palm},
    {"明教", Formation::Wedge, {"明教弟子","范遙","楊逍"}, {"白眉鷹影","殷天正"}, {"青翼蝠影","韋一笑"}, ChampionStyle::Sword},
    {"波斯總教", Formation::Cross, {"流雲使","流雲使","輝月使"}, {"妙風聖使","妙風使"}, {"金花針影","金花婆婆"}, ChampionStyle::Needles},

    {"日月神教", Formation::Cross, {"日月教徒","人廚子","祖千秋"}, {"黑木令使","任盈盈"}, {"吸星掌影","任我行"}, ChampionStyle::Palm},
    {"大內侍衛", Formation::Wall, {"鐵掌幫眾","鐵掌幫眾","馮錫范"}, {"御前統領","張召重"}, {"禁苑劍使","趙敏"}, ChampionStyle::Sword},
    {"梅莊四友", Formation::Fan, {"丹青生","丹青生","禿筆翁"}, {"玄天琴使","黃鐘公"}, {"黑白棋影","黑白子"}, ChampionStyle::Needles},

    {"丐幫", Formation::Wedge, {"丐幫弟子","丐幫弟子","黃蓉"}, {"降龍幫主","喬峰"}, {"北丐掌影","洪七公"}, ChampionStyle::Palm},
    {"姑蘇慕容", Formation::Cross, {"阿碧","阿碧","阿朱"}, {"琅嬛仙影","王語嫣"}, {"燕子劍影","慕容復"}, ChampionStyle::Sword},
    {"四大惡人", Formation::Pincer, {"岳老三","岳老三","雲中鶴"}, {"無惡不作","葉二娘"}, {"惡貫滿盈","段延慶"}, ChampionStyle::Needles},

    {"少林寺", Formation::Wall, {"少林弟子","少林弟子","空性"}, {"達摩院首座","空聞"}, {"羅漢掌影","玄慈"}, ChampionStyle::Palm},
    {"全真教", Formation::Wedge, {"全真教徒","郝大通","丘處機"}, {"丹陽真人","馬鈺"}, {"重陽劍影","王重陽"}, ChampionStyle::Sword},
    {"逍遙派", Formation::Fan, {"蘇星河","蘇星河","虛竹"}, {"白虹掌影","李秋水"}, {"天山符影","天山童姥"}, ChampionStyle::Needles}
}};

// District coordinates follow the atlas. Offsets are in ground tiles, away
// from the centerline of a road. These places never enter the landmark index.
struct HiddenFight
{
    Point district, offset;
    Officer foe;
    Feat feat = Feat::Count;
    Tier minimumTier{};
    int phases{};
    const char* hint{};

    bool available(const Expedition& run) const
    {
        return feat != Feat::Count && run.tier >= minimumTier &&
            (feat != Feat::SecretFoshan || canMeetFengGuards(run));
    }
};

// Two ranks of earth stars, then the heavenly stars including their leader.
inline constexpr int StarCount = 108;
constexpr int starTarget(int phase) { return std::min(36*(phase+1), StarCount-1); }
inline constexpr std::array StarStyles{ChampionStyle::Palm, ChampionStyle::Needles, ChampionStyle::Sword};

inline const Table<Stage, HiddenFight> HiddenFights{{
    {{5,6}, {12,12}, {"天魁星","小蝦米"}, Feat::SecretStars, Tier::Veteran, int(StarStyles.size()),
        "森羅萬象能借眾星絕技。先破金環星陣，再攻天魁。"},
    {{2,0}, {-12,0}, {"鳳府家丁",Sects[id(FengUniform)].ranks.front()}, Feat::SecretFoshan, Tier::Story, 1,
        "衝鋒威力高達一百五十！用回鋒擊中一人，便能削弱四人。"},
    {{10,0}, {12,-12}, {"小蝦米","小蝦米"}, Feat::SecretPassage, Tier::Veteran, 3,
        "野球拳兩拳追身，第三拳震地。留輕功閃第九拳！"},
    {},
    {{0,12}, {-9,9}, {"東方不敗","東方不敗"}, Feat::SecretTower, Tier::Abyss, 15,
        "魔塔十五層，找同色鑰匙回門取五嶽印。小心繡針！"},
    {},
    {{0,0}, {-14,-14}, {"南蠻王","達爾巴"}, Feat::SecretCaptures, Tier::Abyss, 7,
        "每擒一次，下一輪衝鋒更快。避開刀陣，留輕功過箭雨。"},
    {}
}};

struct Territory
{
    Sect home;
    Sect sword;
    Sect bell;
    std::array<Sect,3> factions() const { return {home, sword, bell}; }
    Source court(Sect sect) const { return sect == home ? Source::Drum : sect == sword ? Source::Sword : Source::Bell; }
};

inline constexpr Table<Stage, Territory> Territories{{
    {Sect::Venoms, Sect::Dragon, Sect::Stars},
    {Sect::Peach, Sect::Seven, Sect::Valley},
    {Sect::Song, Sect::Hua, Sect::Wudang},
    {Sect::Snow, Sect::Blood, Sect::Four},
    {Sect::Tantra, Sect::Ming, Sect::Persia},
    {Sect::SunMoon, Sect::Palace, Sect::Manor},
    {Sect::Beggars, Sect::Murong, Sect::Outlaws},
    {Sect::Shaolin, Sect::Quanzhen, Sect::Xiaoyao}
}};

inline constexpr int ChampionInterval = 45;
inline constexpr int ChampionCutoff = 30;
inline constexpr int FirstElite = 28;
constexpr int eliteInterval(Tier tier) { return 34 - 4 * id(tier); }
constexpr int crossover(Stage stage) { return Stages[id(stage)].seconds * 2 / 3; }
std::array<Sect,3> arrivalOrder(const Expedition& run);
Sect championSect(const Expedition& run, int second);
Sect garrison(Stage stage, Source site);
Sect reinforcements(const Expedition& run, int second, int roll);
Kind recruit(Sect sect, int roll, float progress);

class Catalog;
struct Appearance
{
    int role{};
    int head{};
    int fighter{};
    bool operator==(const Appearance&) const = default;
};

// Late waves draw one role per distinct fighter bank. Named patrols keep their own identities.
class Roster
{
public:
    explicit Roster(const Catalog& catalog);
    Appearance draw(Sect sect, Kind kind, ChessRunRandom& random, bool captain = false);

private:
    const Catalog& catalog_;
    std::vector<Appearance> deck_;
    std::size_t left_{};
};

struct Posting
{
    int captain{};
    Pointf offset;
};

// Coordinates relative to the point fighter. Positive y trails the captain.
Pointf station(Formation formation, int rank);
Pointf formationOffset(Pointf forward, Pointf station);
} // namespace KysChess::Swarm
