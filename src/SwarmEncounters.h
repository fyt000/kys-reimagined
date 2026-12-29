#pragma once

#include "Point.h"
#include "SwarmBuild.h"

#include <span>
#include <vector>

namespace KysChess::Swarm
{
enum class Kind { Foot, Runner, Guard, Archer, Rider, Elite, Boss, Echo, Keeper, Champion, Duelist };
constexpr bool isStrong(Kind kind)
{
    return kind == Kind::Boss || kind == Kind::Elite || kind == Kind::Keeper ||
        kind == Kind::Champion || kind == Kind::Duelist;
}

enum class Sect : std::uint8_t
{
    Venoms, Stars, Dragon,
    Peach, Valley, Seven,
    Song, Hua, Wudang,
    Blood, Snow, Four,
    Tantra, Ming, Persia,
    SunMoon, Palace, Manor,
    Count
};
enum class Formation { Serpent, Fan, Wedge, Pincer, Wall, Cross, Count };
enum class ChampionStyle { Sword, Needles, Palm, Count };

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
    int head;
};

struct SectInfo
{
    const char* name;
    Formation formation;
    // Keep the captain distinct from the line and skirmishers in the same squad.
    std::array<int, 3> ranks;
    Officer elite;
    Officer champion;
    ChampionStyle style;
    int guard = ranks.front();
    const FormationInfo& drill() const { return Formations[id(formation)]; }
};

inline constexpr Table<Sect, SectInfo> Sects{{
    {"五毒教", Formation::Serpent, {201,212,176}, {"金蛇使者",83}, {"百毒鳳使",25}, ChampionStyle::Needles},
    {"星宿派", Formation::Fan, {206,206,48}, {"紫衣毒使",47}, {"星宿老怪",46}, ChampionStyle::Palm},
    {"神龍教", Formation::Pincer, {203,203,107}, {"白龍使者",87}, {"神龍劍影",71}, ChampionStyle::Sword},

    {"桃花島", Formation::Fan, {56,56,55}, {"白骨爪影",78}, {"落英針使",63}, ChampionStyle::Needles},
    {"桃谷六仙", Formation::Pincer, {146,143,147}, {"桃實仙影",148}, {"裂石掌影",145}, ChampionStyle::Palm},
    {"江南七怪", Formation::Wedge, {133,131,135}, {"飛天蝠影",130}, {"越女劍影",136}, ChampionStyle::Sword},

    {"五嶽劍盟", Formation::Wedge, {198,199,197}, {"泰山劍使",23}, {"恆山劍影",21}, ChampionStyle::Sword},
    {"華山派", Formation::Cross, {195,183,182}, {"劍宗宿老",142}, {"辟邪針影",36}, ChampionStyle::Needles},
    {"武當派", Formation::Wall, {190,231,609}, {"真武護法",230}, {"綿掌道長",171}, ChampionStyle::Palm},

    {"血刀門", Formation::Wedge, {205,205,179}, {"狂風刀使",29}, {"連城刀影",37}, ChampionStyle::Sword},
    {"雪山派", Formation::Pincer, {204,215,589}, {"凌霄劍使",43}, {"雪嶺掌影",38}, ChampionStyle::Palm, 213},
    {"南四奇", Formation::Fan, {94,94,95}, {"冷月劍影",96}, {"中平槍影",52}, ChampionStyle::Needles},

    {"密宗", Formation::Wall, {205,157,84}, {"大力金剛",160}, {"火焰掌影",103}, ChampionStyle::Palm},
    {"明教", Formation::Wedge, {194,10,123}, {"白眉鷹影",124}, {"青翼蝠影",125}, ChampionStyle::Sword},
    {"波斯總教", Formation::Cross, {174,174,175}, {"妙風聖使",173}, {"金花針影",15}, ChampionStyle::Needles},

    {"日月神教", Formation::Cross, {202,89,88}, {"黑木令使",73}, {"吸星掌影",26}, ChampionStyle::Palm},
    {"大內侍衛", Formation::Wall, {208,208,150}, {"御前統領",80}, {"禁苑劍使",605}, ChampionStyle::Sword},
    {"梅莊四友", Formation::Fan, {31,31,32}, {"玄天琴使",34}, {"黑白棋影",33}, ChampionStyle::Needles}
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
    {Sect::SunMoon, Sect::Palace, Sect::Manor}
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

// Keep a separate shuffled deck for the late, unaligned swarm. An incomplete
// art pack can substitute another local fighter before dipping into that deck.
class Roster
{
public:
    Roster(Stage stage, std::span<const int> heads);
    int draw(Sect sect, Kind kind, ChessRunRandom& random, bool captain = false);

private:
    std::vector<int> heads_;
    std::size_t left_{};
    Table<Sect, std::array<int, 5>> uniforms_{};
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
