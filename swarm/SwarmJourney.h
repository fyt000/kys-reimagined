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
struct FormInfo { const char* name; const char* summary; const char* effect; const char* mastery; };
inline constexpr int FormRank = 3;
inline constexpr Table<Art, std::array<FormInfo,3>> Forms{{
    {{{"穿石", "第三拳擊飛首敵，沿途撞傷一列", "第三拳改把首敵打飛，沿途撞傷一列。強敵原地震出貫穿拳勁，身旁不再起震波", "首敵身後的拳勁折返，沿原路再撞一次"},
      {"伏虎", percentageText<"第三拳消耗 #% 護盾，再震一次", Balance::FistShieldCost>.data(),
       percentageText<"第三拳不再擊退。消耗 #% 護盾，將卸下的盾量化為第二次震擊。無盾時仍有原本的重拳", Balance::FistShieldCost>.data(),
       "卸盾震擊命中強敵或至少三人，收回這次消耗的護盾"},
      {"百步", "第三拳引爆前兩拳留下的拳印", "頭兩拳各留一道拳印。第三拳放棄身邊震波，讓兩印之間的敵人受傷。雙印落在同一人則連震兩次", "兩印間的餘勁從中點打回自己身前，清出退路"}}},
    {{{"連環", "劍氣合一，追斬首名強敵", "所有劍氣合成一劍。每多一道便多一段追斬，集中於首名強敵，至多六段。無強敵時追斬首敵", "巨劍回程時從最後命中處倒著追斬，沒遇到第二人便回斬首敵"},
      {"雙燕", "與上次出劍的殘影夾擊，製造破綻", "你與上次出劍的殘影平分劍氣，共擊同一目標。兩路都命中的敵人露出破綻，下一擊必定會心", "兩路劍氣各自飛回對方的起點，形成第二個交點"},
      {"劍陣", "積劍繞身，護體或還招時齊射", "每次只射一劍，其餘繞身。護體或還招時全數射出。至多存八劍，溢出時放走最早的一劍", "齊射的劍氣回到身旁結陣，替你各擋一枚飛矢後消散"}}},
    {{{"斷水", "刀圈外緣引爆剩餘流血", "橫斬先引爆刀圈外緣的剩餘流血，清空層數，再添一層。內圈仍能掛血，但只造成輕傷", "第二圈從外收回，沿路替剛失去流血的敵人重新掛血"},
      {"疊浪", "催發流血並保留層數", "取消擊退。每次橫斬讓圈內原已流血的人多流一次血，保留層數，直接刀傷降低", "第二圈將圈內最高的流血層數複製給其他敵人，仍受層數上限限制"},
      {"影刀", "舊處留刀，輕功補斬流血者", "刀圈留在上次出刀處，本人只斬前方。輕功沿途的流血敵人會被刀影補斬一次", "起步與落地各留一圈，下次出刀時同時收刀"}}},
    {{{"蛇盤", "守住同一座毒池，第三掌引爆餘毒", "只留一座毒池。池中有敵便往原處出掌，第三掌引爆餘毒。空池改投別處，重新計掌", "引爆前先把池邊敵人拉回毒心，爆後在原處重開一池"},
      {"纏身", "毒霧隨身，每走四丈催毒一次", "捨去遠投，毒霧隨身。每移動四丈，身旁中毒者立即多毒發一次。輕功也計入路程", "催毒時沿剛走過的路留下短暫毒痕，去程染毒，回程催發"},
      {"百蠱", "鎖定宿主，每三次直擊放出一蠱", "不留毒池，反覆掌擊同一宿主施毒。每三次武學直擊飛出一蠱，撲向鄰敵。無人可傳便反噬宿主", "宿主倒下時把蠱與尚未湊滿的擊數一起轉給最近的強敵，無強敵則傳給近敵"}}},
    {{{"一線", "沿線留下破綻，讓其他武學會心", "捨去彈射，指力穿成一線，沿途留下破綻。首個命中的其他武學必定會心，並收去破綻", "分出一路專找未有破綻的強敵，仍不彈射"},
      {"開屏", "分擊敵人，命中越多人回彈越多", "指力優先分給不同敵人。同一輪每多命中一人，末指便多彈回首敵一次，最多三次", "散指各分一次，優先射向漏網者，回擊仍限三次"},
      {"迴瀾", "去程標記，回程分裂", "去程只穿透並標記，不造成傷害。指力折返追向你，穿過標記者時才分裂，分出的指力不再分裂", "回程分出的細指自動追擊最遠的標記者，無其他標記則再擊原敵"}}},
    {{{"護心", "持盾時金鈴接觸新敵便震響", "鈴圈收緊。持盾時金鈴每碰到一名新敵人便敲響一次震波。盾破時鈴聲中斷，金鈴仍可撞敵", "逆旋外鈴每圈可替你擋下一枚飛矢，補回少量護盾"},
      {"疏影", "外圈撥敵，三鈴連擊迸出音刃", "鈴圈外移，內圈留空。金鈴命中時將小兵沿切線推往下一鈴，連中三枚便迸出音刃", "外圈逆轉，把被推離的敵人送回原圈。兩圈都碰到的強敵也能觸發音刃"},
      {"斷弦", "碰到流血者，金鈴脫弦追擊", "鈴擊流血者便脫弦，穿過人群後折返。離身期間少一鈴護體。若無人流血，每轉滿一圈自行射出一鈴", "一圈斷弦，另一圈便向內收緊。脫弦的鈴回來時各帶回一道刀影"}}},
    {{{"薄霜", "留霜封路，踏出霜地時傳霜", "不再射冰屑。寒潮在地上留霜，敵人踏入時緩速、禁療。踏出時把霜帶給未染霜的近敵", "霜地上第二次受寒潮的敵人被定身，離開後仍能傳霜"},
      {"裂冰", "再擊緩速者，碎霜引爆冰屑", "寒掌先覆霜。再擊緩速者時移去緩速，引爆冰屑。單掌不會在同一敵人身上連續引爆", "碎冰後留下冰核，短暫延遲後再凍住附近小兵"},
      {"霜華", "冰屑會心，在目標腳下開花", "捨去身邊寒潮。冰屑首次會心時，改在目標腳下綻開霜花。沒有會心則在冰屑飛盡處開花", "花心先冰封，外圈稍後綻開。被定住的目標會再受一次寒潮"}}},
    {{{"擒龍", "拉來小兵擋住飛矢", "掌風改拉近敵人。拉到身前的小兵短暫擋住飛矢，強敵只受掌傷，無法充當肉盾", "第二掌將身前小兵沿原路推出，撞到強敵時再震一次"},
      {"排山", "推出小兵，撞敵震開一圈", "掌風只向外推。被推動的小兵撞到敵人時震開一圈，每人每掌限一次。孤敵無人可撞", "第二掌穿過前排，從最遠一次碰撞處向回打，無碰撞則從掌風盡頭打回"},
      {"雙遊", "左右合掌，交點落下重擊", "取消正面掌浪。雙掌從左右向內夾，兩掌交會時落下重擊。起手後交點固定", "第二對掌浪沿交點前後合擊，讓強敵連吃兩次交鋒"}}},
    {{{"回春", "牽引近敵，溢出治療化為護盾", percentageText<"維持牽引。這一招的溢出治療改成護盾，最多存到生命上限的 #%", Balance::StarsShieldCap>.data(), "收勢時若仍有盾，震波從外向內收，將小兵留在你身旁"},
      {"逆流", "推退小兵並定在圈沿", "取消吸血與牽引。震退近敵並將小兵定在圈沿。推不動的強敵腳下會再震一次", "回震在圈沿發生，清掉飛矢，並把小兵再往外送一程"},
      {"吞月", "吞矢回血，吸滿三枚借得返星", "不再從敵人身上吸血。吞矢可回血，吸到三枚便借得返星。吸三名敵人也抵一矢", "還招時把已吸進的飛矢一併射出，無須再吸一次"}}},
    {{{"流火", "雙刃交會成火線，引敵帶火移動", "只向前揮出一對弧刃。兩刃交會處燃起一道火線，穿線者短暫帶火，移動時灼傷近敵", "火線延長到兩刃的起點，回走時可引敵穿第二次"},
      {"燒雲", "首擊種火，毒發或再中刀引爆", "刀刃不再穿透。首擊種火，下次毒發或再中一刀便引爆，不會清除原有的毒", "爆開處留下火海，只能引燃既有火種，不會再種火"},
      {"火蓮", "貼身掃敵蓄花瓣，護體時齊射", "刀刃改為貼身橫掃，蓄一層花瓣，最多三層。護體時全數射出，蓄滿再出刀只放一層", "開花後沿花瓣去路留下短火徑，中心留空"}}},
    {{{"長風", "跳打遠敵，連中三人後折返", "優先跳向最遠的新敵人。擊中三人後，末棒沿原路回到第一人。只有一名敵人便無回程", percentageText<"去程連擊段數增加 #%，回程只在首尾各震一次", Balance::StaffExtraSteps>.data()},
      {"點穴", "點穴兩人，孤敵承受重擊", "只在最近兩人間來回點穴，定住小兵。孤敵承受一次重擊，每剩一段便加重一分，最多計六段", "末擊在受點穴的兩人間劃出一道震線，若只剩一人則在原地爆開"},
      {"崩山", "餘下段數存為棒勢，會心時震地", "最多連打三人。餘下段數存為棒勢，至多六層。下一次武學會心消耗棒勢，在命中處震地", "消耗棒勢時把餘震傳回自己腳下，開出一條退路"}}},
    {{{"引雷", "借小兵引雷，越跳越強", "取消圓形衝擊波。落雷從小兵逐個跳向強敵，每多跳一人便加重末擊，最多四跳。無小兵時直擊", "三道雷各取不同的起點，最後在強敵身上會合。沒有強敵便各自尋找近敵"},
      {"天罰", "敵人身上的異常引來追雷", "落雷只擊一人。流血、中毒、緩速各能引來一道追雷，最多兩道。追雷本身不添異常", "三道雷依次查驗同一敵人，每道各能引來一次追雷，途中補上的異常也算"},
      {"震澤", "護體蓄雷，盾破或收勢時震雷", "捨去遠雷。平時在身邊落雷，護體時將下一雷蓄在盾上，盾破或護體結束才向外震雷", "盾上蓄雷向外擴成三圈，完美化勁時三圈立即齊發"}}},
    {{{"雲手", "移動撥敵，每三人抵一矢", "拳圈隨身。圈邊掃過敵人時將其撥向身後，每撥過三名不同敵人算化去一矢。站定時停止撥人", "收勢的反震沿走過的弧線倒行。每道拳圈只結算一次回血"},
      {"抱圓", "留在圈內，收勢時反震", "拳圈固定，站在圈內才會反震。敵人跨入圈沿便被拖向圈心，收勢時每留住三人算化去一矢", "收勢後原地再留一道只擋飛矢的空圈，讓你能守到下一輪"},
      {"無極", "收勢蓄勁，還招或下次收勢釋放", "收勢改為存下一記反震。還招或下次收勢時放出。化去三矢可借得返星，已有借招時不會取代", "還招放出的反震順著還招方向前進，經過敵人時震暈小兵"}}},
    {{{"開陽", "貫穿三人或連中強敵三次蓄滿", "不再站定蓄力。單指貫穿三人就使下一指蓄滿。連續三指命中同一強敵也可蓄滿", "蓄滿後在前三名命中者身上各爆一次，沒有用完的爆點留在首名強敵身上"},
      {"凝神", "站定半秒，連發滿指", "移動時扣住一指，不再射出弱指。站定半秒後釋出蓄滿的一指，繼續站定便能連射滿指", "站定不動時，三處爆點留在指路上，下一指沿原路可重新點燃一次"},
      {"背日", "輕功留影，下次從影子射出滿指", "不再站定蓄力。輕功在起步處留影，下一指蓄滿，從影子穿過你向前射出。其餘仍是普通一指", "三處爆點改落在影子、自己與指路盡頭，沿著逃生路線清出空間"}}},
    {{{"破軍", percentageText<"耗血出刀，生命低於 #% 時立下血契", Balance::LowLife>.data(),
       percentageText<"每刀消耗生命上限的 #%，最低留 #%。生命低於 #% 後，本局治療最多補至 #%，餘量化作短盾",
           Balance::BloodCost, Balance::BloodLifeFloor, Balance::LowLife, Balance::BloodHealCap>.data(),
       percentageText<"刀刀吸血。血契的短盾最多存到生命上限的 #%", Balance::BloodShieldCap>.data()},
      {"斬絕", percentageText<"治療蓄勢，專斬生命低於 #% 的敵人", Balance::LowLife>.data(),
       percentageText<"失去殘血增傷。治療與溢療存成刀勢。下一刀只對生命低於 #% 的敵人消耗刀勢", Balance::LowLife>.data(),
       percentageText<"斬殺返還 #% 刀勢，每刀只回收一次", Balance::BloodRefund>.data()},
      {"回馬", "留下血記，輕功穿敵回身補斬", "正面一刀改為留下血記。輕功穿過有記者時回身重斬，目標已流血便再斬一次，每人限一次", "回身時才吸血。沿路每多取一枚血記便多回少量生命，至多三枚"}}},
    {{{"圍城", "棋子連線，截殺越線者", "取消定時引爆。兩子連成棋路，落子命中或敵人越線時截殺。只留最近三子", "自己成為能走動的第四子，移動時拖出的棋路也可截殺"},
      {"快手", "落子後由下一次武學會心引爆", "只留一子，落下時先打一次。下一次武學會心令它立即截殺，換子前仍未引爆便作廢", "再於自己腳下布一子，兩子一齊截殺，但截殺本身不能觸發下一局"},
      {"八方", "借附近敵人為子，向棋心出劍", "放棄十字截殺。落子時取附近最多八人為棋子，稍後由各子向棋心出劍。孤敵只出一劍", "敵我各佈一局。兩局共用棋子，每子只出一劍，沿兩個棋心連成的直線折射一次"}}},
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
constexpr const char* masteryEffect(Art art, Form form)
{
    return form == Form::None ? "隨三重招式而變，詳見各式絕學" : formInfo(art,form).mastery;
}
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
