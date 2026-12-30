#include "SwarmUi.h"

#include "ChessGlossaryUi.h"
#include "SwarmInspection.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <numeric>

namespace KysChess::Swarm
{
using namespace ChessUiStyle;

void heading(UiPoint point, Pointf direction, int size, Color color)
{
    const double angle = std::atan2(direction.y, direction.x) * (180. / std::numbers::pi);
    UIRenderer::getInstance()->drawTexture("chess-preparation", iconId(Icon::Play),
        int(std::round(point.x))-size/2, int(std::round(point.y))-size/2,
        {.c = color, .angle = angle}, size, size);
}

std::string duration(int seconds)
{
    return std::format("{:02}:{:02}", seconds / 60, seconds % 60);
}

std::array<BuildStat, 16> buildStats(const Build& build, std::optional<int> hp)
{
    const auto& s = build.stats();
    const auto pct = [](float value) { return std::format("{:.0f}%", value*100); };
    return {{
        {Icon::Cultivation, hp ? "生命" : "生命上限", hp ? std::format("{} / {}", *hp, s.life) : std::to_string(s.life),
            "目前生命與生命上限。生命耗盡時，雪蓮可護命一次。", float(s.life)},
        {Icon::Spark, "調息", std::format("{} / 5 秒", s.regeneration),
            "每五秒自動回復的生命。神照功於低血量時加倍。", float(s.regeneration)},
        {Icon::Armor, "減傷", pct(s.protection),
            "受到攻擊時抵消的傷害比例。", s.protection},
        {Icon::Seal, "格擋", std::to_string(s.armor),
            "每次受擊直接減免的固定傷害（至少受到 1 點）。對彈幕與群毆尤為關鍵。", float(s.armor)},
        {Icon::HeavyStrike, "傷害", pct(s.power),
            "武學的基礎增傷倍率。對特定敵人或在特定條件下的加成另計。", s.power},
        {Icon::LightStrike, "出招速度", pct(s.rate),
            "速度越高，兩次出招的間隔越短。", s.rate},
        {Icon::Duel, "會心率", std::format("{}%", s.critical),
            "命中敵人時，造成雙倍傷害的機率。", float(s.critical)},
        {Icon::AttackFormRing, "招式範圍", pct(s.size),
            "擴大招式的作用範圍。", s.size},
        {Icon::AttackFormFan, "飛彈與連擊", s.bonus ? std::format("{:+}", s.bonus) : "0",
            "適用的招式額外發射飛彈、增加金鈴或增加連擊段數。", float(s.bonus)},
        {Icon::Speed, "移動速度", std::format("{:.0f}", s.speed),
            "行走時的移動速度，與輕功回氣分開計算。", s.speed},
        {Icon::Refresh, "輕功回氣", std::format("{:.2f} 秒", float(s.dashDelay)/TickRate),
            "施展輕功後，再次使用需等待的時間。", float(-s.dashDelay)},
        {Icon::Armor, "護體回氣", std::format("{:.2f} 秒", float(s.guardDelay)/TickRate),
            "施展化勁護體（E 或右鍵）的間隔。開盾瞬間化勁可完美招架並反震。", float(-s.guardDelay)},
        {Icon::Formation, "拾取距離", std::format("{:.0f}", s.magnet),
            "在此範圍內自動吸取玉露。", s.magnet},
        {Icon::Book, "閱歷", pct(s.experience),
            "每次拾取玉露時，獲得閱歷的倍率。", s.experience},
        {Icon::Luck, "尋寶", pct(s.fortune),
            "尋常敵人掉落寶匣的機率倍率。", s.fortune},
        {Icon::Dice, "重選 / 封禁", std::format("{} / {}", build.rerolls(), build.banishes()),
            "獎勵介面可按 R 重選、按 B 封禁不想再出現的招式、按 X 略過。", float(build.rerolls() + build.banishes())},
    }};
}

std::string relicEffect(const RelicInfo& relic)
{
    std::string result = relic.passive;
    if (!result.empty()) result += "，";
    if (*relic.trigger) result += std::format("{}，", relic.trigger);
    return result + relic.effect;
}

std::string gearName(const Catalog& content, Piece piece)
{
    return std::format("{}  {}", GradeNames[piece.rank], content.item(Equipment[id(piece.gear)].item).name);
}

std::string gearValue(Piece piece)
{
    const auto& spec = Equipment[id(piece.gear)];
    const int value = spec.value(piece.rank);
    if (piece.gear == Gear::Fur) return std::format("{:.1f} {}", float(value)/TickRate, spec.unit);
    return std::format("{}{}{}", value, *spec.unit && *spec.unit != '%' ? " " : "", spec.unit);
}

std::string gearEffect(Piece piece)
{
    return std::format("{} {}", Equipment[id(piece.gear)].effect, gearValue(piece));
}

std::string pairingTitle(Gear gear, bool active)
{
    const auto& pair = Pairings[id(pairingOf(gear))];
    return std::format("{}    {}   ·   配{}", active ? "已啟動" : "混搭", pair.name, Equipment[id(pair.partner(gear))].item);
}

void rankMarks(int x, int y, int rank)
{
    for (int i = 0; i < GearMax; ++i)
        UIRenderer::getInstance()->fillRoundedRect(i < rank ? gradeTint(rank) : line, x+i*14, y, 11, 4, 2);
}

PanelTextTone gradeTone(int grade)
{
    using enum PanelTextTone;
    return grade == GearMax ? Heading : grade == 2 ? Exclusive : grade ? Context : Inactive;
}

Color gradeTint(int grade) { return panelTextColor(gradeTone(grade)); }

std::string setBonus(Suit suit, int pieces)
{
    const auto& set = Suits[id(suit)];
    return std::format("{}  {} / 3    {}\n{}", set.name, pieces,
        pieces == 3 ? "三件生效" : pieces == 2 ? "兩件生效" : "再一件啟動", pieces == 3 ? set.full : set.pair);
}

const char* siteName(Source source)
{
    constexpr Table<Source, const char*> names{"臨陣悟道", "藏寶匣", "武學碑", "鑄兵臺", "蓮池", "破陣鼓", "藏卷閣", "試劍石", "鎮魂鐘",
        "山河圖", "藏兵閣", "歸雁驛", "無名祠"};
    return names[id(source)];
}

const SiteStyle& siteStyle(Source source)
{
    static constexpr Table<Source, SiteStyle> styles{{
        {Icon::Spark, context, "拾取玉露，提升等級"},
        {Icon::Bag, {253, 199, 126, 255}, "開匣選取一件隨身珍寶"},
        {Icon::Book, {121, 212, 255, 255}, "參悟武學或內功，拓下藏卷線索"},
        {Icon::HeavyStrike, {255, 154, 97, 255}, "鍛造身上的裝備，或將已學武功提升至多兩重"},
        {Icon::Cultivation, {112, 236, 175, 255}, "臨水休養，回復生命或聚攏玉露"},
        {Icon::Formation, {249, 141, 134, 255}, "擂鼓開陣，在陣中守住十秒"},
        {Icon::BookmarkFilled, {150, 222, 251, 255}, "擊破守卷人，永久取回本境殘卷"},
        {Icon::Duel, {255, 131, 106, 255}, "拔劍迎戰，限時擊敗三名劍客"},
        {Icon::Seal, {119, 240, 225, 255}, "依序踏過三道鐘印，避開追身掌印"},
        {Icon::Map, {121, 226, 255, 255}, "同局訪過武學碑與蓮池，再到書案取圖，永久開啟尋路標記"},
        {Icon::TagEquipment, {207, 172, 255, 255}, "選一件裝備穿戴。同套兩件、三件各有奇效"},
        {Icon::Transfer, {126, 228, 189, 255}, "帶山河圖出發，穿戴奇品或絕品來取歸雁令。帶令出發再訪可多寄一件"},
        {Icon::Ultimate, {255, 168, 210, 255}, "解開隱聞，取回兩式祕傳與一件絕品裝備"}
    }};
    return styles[id(source)];
}

const char* weatherName(Weather sky)
{
    constexpr Table<Weather, const char*> names{"晴", "雨", "霧", "雪", "飛沙", "流火"};
    return names[id(sky)];
}

const char* secretHint(const Combat& fight)
{
    const auto stage = fight.expedition.stage;
    const auto& tale = Secrets[id(stage)];
    return fight.record.finds.shrine ? tale.name : fight.world.shrineOpen() ? "無名祠已現，循粉色標記尋訪" :
        fight.expedition.legacy.knows(stage) ? tale.answer : tale.rumor;
}

const char* artifactHint(const Game& game)
{
    const auto& f = game.fight();
    switch (f.expedition.legacy.nextArtifact())
    {
    case Artifact::Map:
        if (game.owns(Artifact::Map)) return "下局帶山河圖出發，再尋歸雁令";
        if (f.world.surveyTarget().source == Source::Stele)
            return f.world.springsVisited() ? "已取池水   ·   到武學碑拓下山紋" : "循箭頭到武學碑拓印，再取蓮池水繪圖";
        if (f.world.surveyTarget().source == Source::Spring) return "已有山紋   ·   到蓮池取水繪製山河圖";
        return "山水俱全   ·   循青色圖記回書案取圖";
    case Artifact::Seal:
        if (game.owns(Artifact::Seal)) return "下局帶歸雁令出發，再尋羅盤";
        if (game.canVisitPost()) return "裝備已備妥   ·   從起點往西北入歸雁驛取令";
        if (!f.build.largestSet()) return "驛使要看奇品或絕品   ·   先到藏兵閣取一件裝備";
        return "到鑄兵臺將裝備淬鍊至奇品，再去歸雁驛取令";
    case Artifact::Compass:
        if (game.owns(Artifact::Compass)) break;
        if (f.record.finds.wonBell) return "鐘聲已響   ·   本局再守破陣鼓可得羅盤";
        if (f.record.finds.wonDrum) return "鼓聲已響   ·   本局再闖鎮魂鐘可得羅盤";
        return "尋龍羅盤   ·   同一卷中守住破陣鼓、踏過三道鐘印";
    case Artifact::Count: break;
    }
    return "循燈入門   ·   展開地圖追蹤奇遇";
}

void preview(UiRect anchor, std::string title, std::string body, Color color, std::string note)
{
    ChessInfoCardContent card{std::move(title), std::move(body), color};
    if (!note.empty()) card.rows.push_back({.text = std::move(note), .tone = PanelTextTone::Context});
    drawChessInfoPreview(card, anchor);
}

int distanceTo(Pointf site, Pointf player)
{
    return std::max(1, int(std::round((site-player).norm()/36)));
}

void siteBadge(Source source, UiRect box, bool selected)
{
    const auto& style = siteStyle(source);
    auto* ui = UIRenderer::getInstance();
    const int radius = box.w/2;
    ui->fillRoundedRect({16, 21, 23, 233}, box.x, box.y, box.w, box.h, radius);
    if (selected) outline(UiGeometry::inset(box,-3), ink, radius+3);
    if (box.w >= 21) outline(box, style.tint, radius);
    symbol(style.icon, UiGeometry::inset(box, std::max(1, box.w/5)), style.tint);
}

void previewSite(const Landmark& site, UiRect anchor, Pointf player)
{
    const auto& style = siteStyle(site.source);
    std::string note;
    if (site.sect != Sect::Count)
    {
        const auto& sect = Sects[id(site.sect)];
        note = std::format("{}  ·  {}\n{}", sect.name, sect.drill().name, sect.drill().tactic);
    }
    else note = site.room >= 0 ? "由燈籠旁的門口進入，靠近即可探索。" : "靠近即可探索。";
    std::string name = siteName(site.source);
    if (site.specialty != Suit::Count) name += std::format(" · {}套裝", Suits[id(site.specialty)].name);
    if (site.treasure != Relic::Count)
        note = std::format("此處珍藏{}。已取得或封禁時，改選其他珍寶。", Relics[id(site.treasure)].item);
    preview(anchor, std::format("{}   ·   {} 丈", name, distanceTo(site.position, player)),
        style.hint, style.tint, std::move(note));
}

void alignRight(const std::string& text, int size, int right, int y, Color tint)
{
    label(text, size, right-displayTextAdvance(text, size), y, tint);
}

void centered(const std::string& text, int size, UiRect frame, Color color)
{
    const int width = displayTextAdvance(text, size);
    label(text, size, frame.x + std::max(0, (frame.w - width) / 2), frame.y + (frame.h - size) / 2, color, frame.w);
}

void meter(UiRect frame, float fraction, Color color)
{
    auto* renderer = UIRenderer::getInstance();
    renderer->fillRoundedRect({10, 12, 12, 218}, frame.x, frame.y, frame.w, frame.h, frame.h / 2);
    const int width = int(frame.w * std::clamp(fraction, 0.f, 1.f));
    if (width) renderer->fillRoundedRect(color, frame.x, frame.y, width, frame.h, std::min(frame.h, width) / 2);
}

void cardFill(UiRect frame, Color color)
{
    UIRenderer::getInstance()->fillRoundedRect(color, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
}

void outline(UiRect frame, Color color, int radius)
{
    UIRenderer::getInstance()->drawRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

void symbol(Icon icon, UiRect frame, Color color)
{
    asset("chess-preparation", iconId(icon), frame, false, color);
}

void inspectionSurface(UiRect frame)
{
    UIRenderer::getInstance()->fillColor(dialogScrim, 0, 0, 1280, 720);
    popupSurface(frame);
}

void stageStrip(Stage stage, UiRect box)
{
    drawImage("chess-stage-strips", Stages[id(stage)].strip, box);
}

namespace
{
ChessInfoCardContent artInfo(const Combat& fight, Art art)
{
    const auto& build = fight.build;
    const auto& spec = Arts[id(art)];
    const auto rank = build.rank(art);
    const bool evolved = build.evolved(art);
    return {std::format("{}   {} 重", evolved ? spec.ultimate : fight.catalog.move(art).Name, rank),
        std::format("{}\n威力 {}   ·   間隔 {:.2f} 秒", build.form(art) == Form::None ? spec.description :
            evolved ? masteryEffect(art, build.form(art)) : formInfo(art, build.form(art)).summary, build.damage(art,rank),
            float(build.cooldown(art,rank))/TickRate), evolved ? gold : context,
        {{.text = "點選查看招式、絕學與戰訣", .tone = PanelTextTone::Context}}};
}

struct HintControl final : ChessPanelControl
{
    using ChessPanelControl::ChessPanelControl;

    void draw() override
    {
        const auto state = interaction();
        if (inspecting(state)) outline(bounds(), state.focused ? focusLine : gold);
    }
};

UiRegion* infoRegion(Widget& owner, UiRect box, ChessInfoCardContent card)
{
    auto* row = owner.addChild<HintControl>(card.title);
    row->setFrame(box);
    row->onClick(chessInfoPopoverAction(box, card));
    row->infoCard = std::move(card);
    return row;
}

// Result slots open the same inspection screen as the live HUD.
class Loadout final : public Widget
{
public:
    Loadout(const Combat& fight, UiRect box) : content_(fight.catalog), f_(fight)
    {
        setFrame(box);
        const auto& build = f_.build;
        int n{};
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const Art art = Art(i);
            if (!build.rank(art)) continue;
            arts_[n] = {art, infoRegion(*this, artBox(n), artInfo(f_,art))};
            arts_[n].control->onClick(inspect({Section::Arts,i}));
            ++n;
        }
        n = 0;
        for (int i = 0; i < id(InnerSkill::Count); ++i)
        {
            const auto inner = InnerSkill(i);
            if (!build.rank(inner)) continue;
            const auto pair = build.partner(inner);
            const auto label = std::format("{}   {} 重", content_.inner(inner).Name, build.rank(inner));
            innerSkills_[n] = {inner, addHint(*this, innerBox(n), label, InnerSkills[i].description, positive,
                pair == Art::Count ? "修習即生效" :
                    std::format("配 {} 重{}可悟「{}」", build.masteryRank(), content_.move(pair).Name, Arts[id(pair)].ultimate))};
            innerSkills_[n].control->onClick(inspect({Section::InnerSkills,i}));
            ++n;
        }
        n = 0;
        for (int i = 0; i < id(Relic::Count); ++i)
        {
            if (!build.has(Relic(i))) continue;
            const auto& relic = Relics[i];
            relics_[n] = {Relic(i), addHint(*this, relicBox(n), content_.item(relic.item).name,
                relicEffect(relic), exclusive, Relic(i) == Relic::Snow && f_.player.revived ? "已用於本局護命" : "本局生效")};
            relics_[n].control->onClick(inspect({Section::Relics,i}));
            ++n;
        }
    }

private:
    const Catalog& content_;
    const Combat& f_;
    template<class T>
    struct Slot { T key{}; UiRegion* control{}; };
    std::array<Slot<Art>,ArtLimit> arts_{};
    std::array<Slot<InnerSkill>,InnerLimit> innerSkills_{};
    std::array<Slot<Relic>,RelicLimit> relics_{};

    UiAction inspect(Selection selection) const
    {
        return [this,selection](UiFlow ui) { return inspectKit(ui, f_, selection); };
    }

    UiRect artBox(int i) const { return {bounds().x+18, bounds().y+46+i*46, bounds().w-36, 42}; }
    UiRect innerBox(int i) const
    {
        return UiGeometry::gridCell({bounds().x+18,bounds().y+272,bounds().w-36,72}, i, InnerLimit, 1, {6,0});
    }
    UiRect relicBox(int i) const
    {
        return UiGeometry::gridCell({bounds().x+18,bounds().y+388,bounds().w-36,62}, i, RelicLimit, 1, {6,0});
    }

    void slot(UiRect box, UiRegion* control, Icon icon) const
    {
        cardFill(box, control ? Color{70,65,53,130} : Color{18,18,17,117});
        if (control && inspecting(control->interaction())) outline(box, gold);
        if (!control)
            symbol(icon, badge(int(box.center().x), int(box.center().y)), {214, 197, 164, 59});
    }

    static UiRect badge(int x, int y) { return {x-11,y-11,22,22}; }

    void draw() override
    {
        const auto box = bounds();
        const int x = box.x+20, y = box.y;
        panel(box);
        const auto& build = f_.build;
        label(std::format("武學    {} / {}", build.artCount(), ArtLimit), 19, x, y+15, gold);
        label("傷害佔比", 16, x+box.w-114, y+17, muted);
        const auto& damage = f_.player.damage;
        const auto total = std::max(1, std::accumulate(damage.begin(), damage.end(), 0));
        for (int i = 0; i < ArtLimit; ++i)
        {
            const auto [art, control] = arts_[i];
            const auto row = artBox(i);
            slot(row, control, Icon::Sword);
            if (!control) continue;
            const auto& spec = Arts[id(art)];
            const auto tint = build.evolved(art) ? gold : context;
            const int top = row.y+6;
            drawImage("chess-magic-icons", content_.move(art).IconID, {x+5, top-2, 34, 34});
            label(build.evolved(art) ? spec.ultimate : content_.move(art).Name, 17, x+49, top, ink, 145);
            const auto branch = build.form(art);
            label(branch == Form::None ? std::format("{} 重", build.rank(art)) :
                std::format("{}·{}", build.rank(art), formInfo(art,branch).name),
                15, x+174, top+1, branch == Form::Hidden ? exclusive : muted, 69);
            const auto skill = build.partner(art);
            symbol(Icon::Link, {x+246,top,17,17}, build.rank(skill) ? positive : muted);
            label(build.harmonious(art) ? Harmonies[id(art)].name : build.evolved(art) ? "絕學" : content_.inner(skill).Name,
                16, x+272, top+1, build.rank(skill) ? positive : muted, 170);
            const float ratio = float(damage[id(art)]) / total;
            meter({x+49,top+24,row.w-119,5}, ratio, tint);
            centered(std::format("{:.0f}%", 100*ratio), 17, {row.x+row.w-65,row.y,62,row.h}, ink);
        }
        label(std::format("內功    {} / {}", build.innerCount(), InnerLimit), 19, x, y+242, gold);
        for (int i = 0; i < InnerLimit; ++i)
        {
            const auto [inner, control] = innerSkills_[i];
            const auto cell = innerBox(i);
            slot(cell, control, Icon::Cultivation);
            if (!control) continue;
            const auto& skill = content_.inner(inner);
            const auto cx = int(cell.center().x);
            drawImage("chess-magic-icons", skill.IconID, {cx-17,cell.y+5,34,34});
            centered(skill.Name, 15, {cell.x,cell.y+44,cell.w,23}, ink);
            for (int j = 0; j < InnerMax; ++j)
                UIRenderer::getInstance()->fillColor(j<build.rank(inner) ? positive : line, cx-17+j*12, cell.y+41, 10, 3);
        }
        label(std::format("珍寶    {} / {}", build.relicCount(), RelicLimit), 19, x, y+357, gold);
        for (int i = 0; i < RelicLimit; ++i)
        {
            const auto [relic, control] = relics_[i];
            const auto cell = relicBox(i);
            slot(cell, control, Icon::Bag);
            if (!control) continue;
            const auto& item = content_.item(Relics[id(relic)].item);
            drawImage("item", item.iconId, {int(cell.center().x)-16,cell.y+5,32,32});
            centered(item.name, 14, {cell.x,cell.y+38,cell.w,21}, ink);
        }
    }
};
} // namespace

void previewArt(UiRect anchor, const Combat& fight, Art art)
{
    drawChessInfoPreview(artInfo(fight,art), anchor);
}

UiRegion* addHint(Widget& owner, UiRect box, std::string title, std::string text, Color tint, std::string note)
{
    ChessInfoCardContent card{std::move(title), std::move(text), tint};
    if (!note.empty()) card.rows.push_back({.text = std::move(note), .tone = PanelTextTone::Context});
    return infoRegion(owner, box, std::move(card));
}

void addLoadout(Widget& owner, const Combat& fight, UiRect frame)
{
    owner.addChild<Loadout>(fight, frame);
}

void drawControls(UiRect frame)
{
    centered("WASD移動   空白鍵輕功   E / 右鍵護體   Q 還招   Tab 瞄準   I 行裝   M 地圖   Esc 暫停", 16, frame, ink);
}
} // namespace KysChess::Swarm
