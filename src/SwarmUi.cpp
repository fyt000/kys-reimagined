#include "SwarmUi.h"

#include "ChessGameContent.h"
#include "ChessGlossaryUi.h"
#include "ChessItemDefinition.h"
#include "ChessMagicDefinition.h"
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

const std::string& artName(const ChessGameContent& content, Art art)
{
    return content.magics().at(Arts[id(art)].magic).Name;
}

const std::string& itemName(const ChessGameContent& content, int item)
{
    return content.items().at(item).name;
}

std::string gearName(const ChessGameContent& content, Piece piece)
{
    return std::format("{}  ·  {}", GradeNames[piece.rank], itemName(content,Equipment[id(piece.gear)].item));
}

std::string gearEffect(Piece piece)
{
    const auto& spec = Equipment[id(piece.gear)];
    if (piece.gear == Gear::Fur) return std::format("{} {:.1f} {}", spec.effect, float(spec.value(piece.rank))/TickRate, spec.unit);
    return std::format("{} {} {}", spec.effect, spec.value(piece.rank), spec.unit);
}

Color gradeTint(int grade)
{
    return grade == GearMax ? gold : grade == 2 ? exclusive : grade ? context : muted;
}

std::string setBonus(Suit suit, int pieces)
{
    const auto& set = Suits[id(suit)];
    return std::format("{}  {} / 3   ·   {}件  {}", set.name, pieces, pieces == 3 ? "三" : "兩",
        pieces == 3 ? set.full : set.pair);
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
        {Icon::Seal, {119, 240, 225, 255}, "限時踏過三處陣眼，首次可得尋龍羅盤"},
        {Icon::Map, {121, 226, 255, 255}, "拾取後永久開啟小地圖與尋路標記"},
        {Icon::TagEquipment, {207, 172, 255, 255}, "選一件裝備穿戴。同套兩件、三件各有奇效"},
        {Icon::Transfer, {126, 228, 189, 255}, "初訪取得歸雁令，可從行裝寄回裝備。往後每局造訪多一次寄送"},
        {Icon::Ultimate, {255, 168, 210, 255}, "解開隱聞，取回兩式祕傳與一件絕品裝備"}
    }};
    return styles[id(source)];
}

const char* weatherName(Weather sky)
{
    constexpr Table<Weather, const char*> names{"晴", "雨", "霧", "雪", "飛沙", "流火"};
    return names[id(sky)];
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
    preview(anchor, std::format("{}   ·   {} 丈", siteName(site.source), distanceTo(site.position, player)),
        style.hint, style.tint, site.room >= 0 ? "由燈籠旁的門口進入，靠近即可探索。" :
        isChallenge(site.source) ? "靠近後可選擇挑戰或帶走其他獎勵。" : "靠近即可探索。");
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

void outline(UiRect frame, Color color, int radius)
{
    UIRenderer::getInstance()->drawRoundedRect(color, frame.x, frame.y, frame.w, frame.h, radius);
}

void symbol(Icon icon, UiRect frame, Color color)
{
    asset("chess-preparation", iconId(icon), frame, false, color);
}

namespace
{
ChessInfoCardContent artInfo(const ChessGameContent& content, const Combat& fight, Art art)
{
    const auto& build = fight.build;
    const auto& spec = Arts[id(art)];
    const auto rank = build.rank(art);
    const bool evolved = build.evolved(art);
    std::string extra = evolved ? spec.bonus : std::format("{} 重配{}可悟「{}」", build.masteryRank(),
        itemName(content, Manuals[id(spec.pair)].item), spec.ultimate);
    if (const auto form = build.form(art); form != Form::None)
    {
        const auto& branch = formInfo(art,form);
        extra += std::format("\n{}   ·   {}", branch.name, branch.effect);
    }
    else extra += "\n升至三重時可選招式分支";
    ChessInfoCardContent card{std::format("{}   {} 重", evolved ? spec.ultimate : artName(content,art), rank),
        std::format("{}\n威力 {}   ·   間隔 {:.2f} 秒", spec.description, build.damage(art,rank),
            float(build.cooldown(art,rank))/TickRate), evolved ? gold : context,
        {{.text = extra, .tone = PanelTextTone::Context}}};
    for (const auto& link : fight.techniques())
    {
        if (link.art != art) continue;
        if (link.form != Form::None && build.form(art) != Form::None && link.form != build.form(art)) continue;
        std::string need;
        if (rank < link.rank) need += std::format("  {} 重", link.rank);
        if (link.partner != Art::Count && !build.rank(link.partner))
            need += "  " + artName(content,link.partner);
        if (link.manual != Manual::Count && !build.rank(link.manual))
            need += "  " + itemName(content,Manuals[id(link.manual)].item);
        if (link.form != Form::None && build.form(art) != link.form)
            need += std::format("  {}", formInfo(art,link.form).name);
        if (link.mastery && !evolved) need += "  絕學";
        const auto label = need.empty() ? link.name : std::format("{}  ·  需{}", link.name, need);
        card.rows.push_back({.text = std::format("{}    {}", label, link.description), .spacingBefore = 5,
            .tone = need.empty() ? PanelTextTone::Effect : PanelTextTone::Inactive});
    }
    return card;
}

UiRegion* infoRegion(Widget& owner, UiRect box, ChessInfoCardContent card)
{
    auto* row = owner.addChild<ChessPanelControl>(card.title);
    row->setFrame(box);
    row->onClick(chessInfoPopoverAction(box, card));
    row->infoCard = std::move(card);
    return row;
}

// Both screens show a snapshot. Allocate the controls once, so touch, keyboard focus
// and the popovers always use exactly the rectangles that own the item artwork.
class Loadout final : public Widget
{
public:
    Loadout(const ChessGameContent& content, const Combat& fight, UiRect box) : content_(content), f_(fight)
    {
        setFrame(box);
        const auto& build = f_.build;
        int n{};
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const Art art = Art(i);
            if (!build.rank(art)) continue;
            arts_[n] = {art, infoRegion(*this, artBox(n), artInfo(content_,f_,art))};
            ++n;
        }
        n = 0;
        for (int i = 0; i < id(Manual::Count); ++i)
        {
            const auto manual = Manual(i);
            if (!build.rank(manual)) continue;
            const auto match = std::ranges::find(Arts, manual, &ArtInfo::pair);
            const auto pair = Art(match-Arts.begin());
            const auto label = std::format("{}   {} 重", itemName(content_, Manuals[i].item), build.rank(manual));
            manuals_[n] = {manual, addHint(*this, manualBox(n), label, Manuals[i].description, positive,
                std::format("配 {} 重{}可悟「{}」", build.masteryRank(), artName(content_,pair), match->ultimate))};
            ++n;
        }
        n = 0;
        for (int i = 0; i < id(Relic::Count); ++i)
        {
            if (!build.has(Relic(i))) continue;
            const auto& relic = Relics[i];
            relics_[n] = {Relic(i), addHint(*this, relicBox(n), itemName(content_,relic.item),
                relic.description, exclusive, Relic(i) == Relic::Snow && f_.player.revived ? "已用於本局護命" : "本局生效")};
            ++n;
        }
    }

private:
    const ChessGameContent& content_;
    const Combat& f_;
    template<class T>
    struct Slot { T key{}; UiRegion* control{}; };
    std::array<Slot<Art>,ArtLimit> arts_{};
    std::array<Slot<Manual>,ManualLimit> manuals_{};
    std::array<Slot<Relic>,RelicLimit> relics_{};

    UiRect artBox(int i) const { return {bounds().x+18, bounds().y+46+i*46, bounds().w-36, 42}; }
    UiRect manualBox(int i) const
    {
        return UiGeometry::gridCell({bounds().x+18,bounds().y+272,bounds().w-36,72}, i, ManualLimit, 1, {6,0});
    }
    UiRect relicBox(int i) const
    {
        return UiGeometry::gridCell({bounds().x+18,bounds().y+388,bounds().w-36,62}, i, RelicLimit, 1, {6,0});
    }

    void slot(UiRect box, UiRegion* control, Icon icon) const
    {
        panel(box, control ? Color{70,65,53,130} : Color{18,18,17,117});
        if (control && inspecting(control->interaction())) outline(box, gold);
        if (!control)
            symbol(icon, badge(int(box.center().x), int(box.center().y)), {214, 197, 164, 59});
    }

    static UiRect badge(int x, int y) { return {x-11,y-11,22,22}; }

    void draw() override
    {
        const auto box = bounds();
        const int x = box.x+20, y = box.y;
        panel(box, {26, 24, 22, 228});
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
            asset("item", spec.icon, {x+5, top-2, 34, 34});
            label(build.evolved(art) ? spec.ultimate : artName(content_,art), 17, x+49, top, ink, 145);
            const auto branch = build.form(art);
            label(branch == Form::None ? std::format("{} 重", build.rank(art)) :
                std::format("{}·{}", build.rank(art), formInfo(art,branch).name),
                15, x+174, top+1, branch == Form::Hidden ? exclusive : muted, 69);
            symbol(Icon::Link, {x+246,top,17,17}, build.rank(spec.pair) ? positive : muted);
            label(build.evolved(art) ? "絕學" : itemName(content_,Manuals[id(spec.pair)].item),
                16, x+272, top+1, build.rank(spec.pair) ? positive : muted, 170);
            const float ratio = float(damage[id(art)]) / total;
            meter({x+49,top+24,row.w-119,5}, ratio, tint);
            centered(std::format("{:.0f}%", 100*ratio), 17, {row.x+row.w-65,row.y,62,row.h}, ink);
        }
        label(std::format("內功    {} / {}", build.manualCount(), ManualLimit), 19, x, y+242, gold);
        for (int i = 0; i < ManualLimit; ++i)
        {
            const auto [manual, control] = manuals_[i];
            const auto cell = manualBox(i);
            slot(cell, control, Icon::Book);
            if (!control) continue;
            const auto item = Manuals[id(manual)].item;
            const auto cx = int(cell.center().x);
            asset("item", item, {cx-17,cell.y+5,34,34});
            centered(itemName(content_,item), 15, {cell.x,cell.y+44,cell.w,23}, ink);
            for (int j = 0; j < ManualMax; ++j)
                UIRenderer::getInstance()->fillColor(j<build.rank(manual) ? positive : line, cx-17+j*12, cell.y+41, 10, 3);
        }
        label(std::format("珍寶    {} / {}", build.relicCount(), RelicLimit), 19, x, y+357, gold);
        for (int i = 0; i < RelicLimit; ++i)
        {
            const auto [relic, control] = relics_[i];
            const auto cell = relicBox(i);
            slot(cell, control, Icon::Bag);
            if (!control) continue;
            const int item = Relics[id(relic)].item;
            asset("item", item, {int(cell.center().x)-16,cell.y+5,32,32});
            centered(itemName(content_,item), 15, {cell.x,cell.y+38,cell.w,21}, ink);
        }
    }
};
} // namespace

void previewArt(UiRect anchor, const ChessGameContent& content, const Combat& fight, Art art)
{
    drawChessInfoPreview(artInfo(content,fight,art), anchor);
}

UiRegion* addHint(Widget& owner, UiRect box, std::string title, std::string text, Color tint, std::string note)
{
    ChessInfoCardContent card{std::move(title), std::move(text), tint};
    if (!note.empty()) card.rows.push_back({.text = std::move(note), .tone = PanelTextTone::Context});
    return infoRegion(owner, box, std::move(card));
}

void addLoadout(Widget& owner, const ChessGameContent& content, const Combat& fight, UiRect frame)
{
    owner.addChild<Loadout>(content, fight, frame);
}

void drawControls(UiRect frame)
{
    centered("WASD / 方向鍵移動    滑鼠或觸控拖曳    空白鍵輕功    Q 還招    I 行裝    M 地圖    Esc 暫停", 17, frame, ink);
}
} // namespace KysChess::Swarm
