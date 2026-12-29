#include "SwarmPause.h"

#include "BattlePieceInspector.h"
#include "Button.h"
#include "ChessUiCommon.h"
#include "SwarmCollection.h"
#include "SwarmInspection.h"
#include "SwarmPerformance.h"
#include "SwarmUi.h"
#include "UiFlow.h"
#include "UiGeometry.h"

#include <algorithm>
#include <format>

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;

void alignRight(const std::string& text, int size, int right, int y, Color tint)
{
    label(text, size, right-displayTextAdvance(text,size), y, tint);
}

class BattleDetails final : public InspectionPage
{
public:
    BattleDetails(const Game& game, bool effects) : game_(game)
    {
        stats_ = addChild<Button>("屬性", UiRect{436,111,184,48}, 19, false, Icon::Character);
        effects_ = addChild<Button>("戰況", UiRect{632,111,184,48}, 19, false, Icon::Duel);
        stats_->onClick([this] { show(false); });
        effects_->onClick([this] { show(true); });
        addChild<Button>("返回", UiRect{960,111,140,48}, 18, false, Icon::Left)->onClick(backAction());
        const auto& f = game_.fight();
        const auto& s = f.build.stats();
        const auto pct = [](float value) { return std::format("{:.0f}%", value*100); };
        stat(Icon::Cultivation, "生命", std::format("{} / {}", f.player.unit->vitals.hp, s.life), "目前生命與生命上限。生命耗盡時，雪蓮可護命一次。");
        stat(Icon::Spark, "調息", std::format("{} / 5 秒", s.regeneration), "每五秒自動回復的生命。");
        stat(Icon::Armor, "減傷", pct(s.protection), "受到攻擊時抵消的傷害比例。");
        stat(Icon::HeavyStrike, "傷害", pct(s.power), "武學的基礎增傷倍率。對特定敵人或在特定條件下的加成另計。");
        stat(Icon::LightStrike, "出招速度", pct(s.rate), "速度越高，兩次出招的間隔越短。");
        stat(Icon::Duel, "會心率", std::format("{}%",s.critical), "命中敵人時，造成雙倍傷害的機率。");
        stat(Icon::AttackFormRing, "招式範圍", pct(s.size), "擴大招式的作用範圍。");
        stat(Icon::AttackFormFan, "飛彈與連擊", std::format("{:+}",s.bonus), "適用的招式額外發射飛彈、增加金鈴或增加連擊段數。");
        stat(Icon::Speed, "移動速度", std::format("{:.0f}",s.speed), "行走時的移動速度，與輕功回氣分開計算。");
        stat(Icon::Refresh, "輕功回氣", std::format("{:.2f} 秒",float(s.dashDelay)/TickRate), "施展輕功後，再次使用需等待的時間。");
        stat(Icon::Formation, "拾取距離", std::format("{:.0f}",s.magnet), "在此範圍內自動吸取玉露。");
        stat(Icon::Book, "閱歷", pct(s.experience), "每次拾取玉露時，獲得閱歷的倍率。");
        stat(Icon::Luck, "尋寶", pct(s.fortune), "尋常敵人掉落寶匣的機率倍率。");
        stat(Icon::Dice, "剩餘重選", std::to_string(f.build.rerolls()), "遇到可重選的獎勵時，消耗一次以更換選項。");
        const auto& hero = Heroes[id(f.expedition.hero)];
        column(0, *f.player.unit, hero.name, hero.head);
        if (const auto* enemy = game.duel())
        {
            column(1, *enemy->unit, game.opponent(enemy).name, enemy->head);
        }
        if (pages_ > 1)
        {
            prev_ = addChild<Button>("", UiRect{840,113,42,44}, 16, false, Icon::Left);
            next_ = addChild<Button>("", UiRect{904,113,42,44}, 16, false, Icon::Right);
            prev_->onClick([this] { page_ = (page_+pages_-1)%pages_; show(true); });
            next_->onClick([this] { page_ = (page_+1)%pages_; show(true); });
        }
        show(effects);
        (effects ? effects_ : stats_)->focus();
    }

private:
    const Game& game_;
    static constexpr int PageSize = 4;
    struct Stat { UiRegion* control; Icon icon; const char* name; std::string value; };
    struct Effect { UiRegion* control; BattlePieceEffectRow row; std::string amount, detail; };
    struct Column
    {
        std::string title;
        int head{};
        std::string hp;
        std::vector<Effect> effects;
    };
    std::array<Column,2> columns_{};
    std::vector<Stat> values_;
    Button *stats_{}, *effects_{}, *prev_{}, *next_{};
    int pages_ = 1;
    int page_{};

    void stat(Icon icon, const char* name, const std::string& value, const char* hint)
    {
        const int n = int(values_.size());
        const UiRect box{180+472*(n/7), 229+52*(n%7), 448, 46};
        values_.push_back({addHint(*this, box, name, hint, gold, value), icon, name, value});
    }

    void column(int index, const Battle::BattleRuntimeUnitRecord& actor, const char* name, int head)
    {
        auto& column = columns_[index];
        column.title = name;
        column.head = head;
        column.hp = std::format("{} / {}", actor.vitals.hp, actor.vitals.maxHp);
        auto rows = battlePieceEffectRows(game_.fight().battle.runtime(), actor.id);
        pages_ = std::max(pages_, (int(rows.size()) + PageSize - 1)/PageSize);
        for (auto& row : rows)
        {
            auto value = battleInspectorValue(row).text;
            auto meta = battleInspectorMetadata(row).text;
            std::string note = battleInspectorLifetimeLabel(row.lifetime);
            if (!meta.empty()) note += "   ·   " + meta;
            const auto term = std::ranges::find(chessGlossary, row.name, &ChessTermDefinition::label);
            const std::string explanation = term == chessGlossary.end() ? row.detail : std::string(term->description);
            auto body = value;
            if (!explanation.empty()) body += (body.empty() ? "" : "\n") + explanation;
            if (!row.detail.empty() && row.detail != explanation) body += "\n" + row.detail;
            auto amount = row.remainingFrames ? BattleTerms::formatBattleSeconds(*row.remainingFrames)
                : std::string(battleInspectorLifetimeLabel(row.lifetime));
            if (row.icon == BattleEffectIcon::Shield && row.name == chessTermDefinition(ChessTerm::Shield).label)
            {
                amount = value;
                value.clear();
            }
            const int n = int(column.effects.size()) % PageSize;
            const UiRect box{180+index*472, 258+84*n, 448, 76};
            auto* control = addHint(*this, box, row.name, body, row.negative ? negative : context, note);
            column.effects.push_back({control, std::move(row), std::move(amount), value.empty() ? explanation : value});
        }
    }

    void show(bool effects)
    {
        stats_->selected = !effects;
        effects_->selected = effects;
        for (const auto& stat : values_) stat.control->setVisible(!effects);
        for (const auto& column : columns_)
            for (int i = 0; i < int(column.effects.size()); ++i)
                column.effects[i].control->setVisible(effects && i/PageSize == page_);
        if (pages_ > 1)
        {
            prev_->setVisible(effects);
            next_->setVisible(effects);
        }
    }

    void draw() override
    {
        inspectionSurface({154,86,972,548});
        symbol(Icon::Duel, {182,121,28,28});
        label("屬性與戰況", 24, 222, 123, gold);
        if (stats_->selected)
        {
            label("攻守", 20, 186, 190, gold);
            label("招式與歷練", 20, 658, 190, gold);
            for (const auto& stat : values_)
            {
                const auto box = stat.control->bounds();
                controlSurface(box, stat.control->interaction());
                symbol(stat.icon, {box.x+16, box.y+12, 22, 22}, muted);
                label(stat.name, 18, box.x+53, box.y+14, ink);
                alignRight(stat.value, 19, box.x+box.w-17, box.y+13, context);
            }
            return;
        }
        if (pages_ > 1) centered(std::format("{} / {}",page_+1,pages_), 16, {818,159,150,24}, muted);
        for (int i = 0; i < 2; ++i)
        {
            const auto& col = columns_[i];
            const int x = 180 + i*472;
            if (col.title.empty())
            {
                symbol(Icon::Duel, {x+203,340,42,42}, muted);
                centered("尚未與強敵交手", 18, {x,398,448,30}, muted);
                continue;
            }
            asset("head", col.head, {x+6,185,56,56});
            label(col.title, 21, x+78, 203, i ? negative : gold);
            alignRight(col.hp, 18, x+432, 205, ink);
            if (int(col.effects.size()) <= page_*PageSize)
                centered(page_ ? "本頁無其他狀態" : "暫無狀態", 18, {x,398,448,30}, muted);
            for (const auto& effect : col.effects)
            {
                if (!effect.control->getVisible()) continue;
                const auto& row = effect.row;
                const auto box = effect.control->bounds();
                const Color tone = row.negative ? negative : context;
                controlSurface(box, effect.control->interaction());
                asset("chess-status", int(row.icon), {x+15,box.y+21,34,34}, false, tone);
                const int top = box.y + (effect.detail.empty() ? 29 : 13);
                label(row.name, 18, x+65, top, tone);
                alignRight(effect.amount, 17, x+433, top+1, ink);
                label(effect.detail, 16, x+65, box.y+44, muted, 365);
            }
        }
    }
};

class FactionDetails final : public InspectionPage
{
public:
    explicit FactionDetails(const Game& game) : run_(game.fight().expedition), order_(arrivalOrder(run_))
    {
        const auto* enemy = game.duel();
        const auto active = enemy ? enemy->sect : game.localFaction();
        for (int i = 0; i < int(tabs_.size()); ++i)
        {
            const auto& sect = Sects[id(order_[i])];
            const auto box = UiGeometry::gridCell({180,180,920,54}, i, 3, 1, {12,0});
            tabs_[i] = addChild<Button>(sect.name, box, 19, false);
            tabs_[i]->onClick([this,i] { select(i); });
            if (active == order_[i]) selected_ = i;
        }
        select(selected_);
        tabs_[selected_]->focus();
        addChild<Button>("返回", UiRect{960,111,140,48}, 18, false, Icon::Left)->onClick(backAction());
        addHint(*this, Banner, "破陣", "趁陣形未散前擊破領隊，仍在陣中的部眾會短暫暈眩。",
            gold, "繞過牆角、穿門或拉開距離，也能拆散隊形。");
    }

private:
    const Expedition& run_;
    std::array<Sect,3> order_;
    std::array<Button*,3> tabs_{};
    int selected_{};
    static constexpr UiRect Banner{180,250,920,126};

    void select(int index)
    {
        selected_ = index;
        for (int i = 0; i < int(tabs_.size()); ++i) tabs_[i]->selected = i == index;
    }

    void draw() override
    {
        const auto sect = order_[selected_];
        const auto& info = Sects[id(sect)];
        const auto& drill = info.drill();
        inspectionSurface({154,86,972,548});
        label("門派情報", 24, 184, 123, gold);
        label(Stages[id(run_.stage)].name, 18, 312, 127, ink);
        stageStrip(run_.stage, Banner);
        UIRenderer::getInstance()->fillColor({12,16,17,158}, Banner.x, Banner.y, Banner.w, Banner.h);
        const auto site = Territories[id(run_.stage)].court(sect);
        label(std::format("駐守{}", siteName(site)), 24, 204, 277, gold);
        alignRight(drill.name, 18, 1075, 281, ink);
        label(drill.tactic, 19, 204, 327, ink);
        const auto officer = [&](int x, const Officer& person, const char* rank, const std::string& note,
            const char* hint, Color tone) {
            panel({x,392,452,154}, panelFill);
            asset("head", person.head, {x+14,418,100,100});
            label(rank, 17, x+132, 415, tone);
            alignRight(note, 16, x+430, 416, muted);
            label(person.name, 22, x+132, 450, ink);
            label(hint, 17, x+132, 489, ink, 304, 2, 6);
        };
        officer(180, info.elite, "精銳", "擊破獲得寶匣", drill.eliteMove, gold);
        officer(648, info.champion, "強敵", duration((selected_+1)*ChampionInterval)+" 首次現身",
            ChampionHints[id(info.style)], negative);
        label("先破領隊，陣中部眾會短暫暈眩。", 17, 184, 577, muted);
        alignRight(std::format("{} 起   ·   各路群俠加入混戰", duration(crossover(run_.stage))), 17, 1096, 577, context);
    }
};

class ExpeditionDetails final : public InspectionPage
{
public:
    explicit ExpeditionDetails(const Game& game) : game_(game)
    {
        const auto& f = game_.fight();
        const int stage = id(f.expedition.stage);
        const auto& page = Pages[stage];
        addHint(*this, Strip, Stages[stage].name, Stages[stage].story, gold, Tiers[id(f.expedition.tier)].description);
        addHint(*this, Manuscript, page.name, page.passage, context, page.technique);
        addChild<Button>("門派情報", UiRect{777,111,166,48}, 18, false)->onClick(
            [&game](UiFlow ui) -> UiTask<> {
                FactionDetails factions(game);
                co_await ui.run(factions);
            });
        if (f.expedition.page != Stage::Count)
        {
            const auto& carried = Pages[id(f.expedition.page)];
            addHint(*this, Carried, carried.name, carried.passage, gold, carried.technique);
        }
        auto* back = addChild<Button>("返回", UiRect{960,111,140,48}, 18, false, Icon::Left);
        back->onClick(backAction());
        back->focus();
    }

private:
    const Game& game_;
    static constexpr UiRect Strip{180,183,448,106};
    static constexpr UiRect Manuscript{652,183,448,132};
    static constexpr UiRect Carried{652,327,448,102};

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& run = f.expedition;
        const auto& stage = Stages[id(run.stage)];
        inspectionSurface({154,86,972,548});
        symbol(Icon::Mountain, {182,121,28,28});
        label("秘境進度", 24, 222, 123, gold);
        label(std::format("{}   ·   {}   ·   第 {} 波", stage.name, Tiers[id(run.tier)].name, game_.wave()), 18, 380, 127, ink);
        stageStrip(run.stage, Strip);
        const auto* enemy = game_.duel();
        const bool final = enemy ? enemy->kind == Kind::Boss : game_.nextEncounter() == game_.bossTime();
        const auto foe = game_.opponent(enemy);
        panel({180,301,448,118}, panelFill);
        asset("head", foe.head, {196,320,76,76});
        label(foe.name, 21, 288, 322, gold);
        alignRight(enemy ? "交戰中" : std::format("{} 現身",duration(game_.nextEncounter())), 17, 608, 325, negative);
        label(foe.hint, 17, 288, 359, ink, 316, 2);
        if (!final)
        {
            asset("head", stage.bossHead, {198,450,62,62});
            label(std::format("夢主   ·   {}", stage.boss), 19, 280, 451, gold);
            alignRight(duration(stage.seconds), 17, 608, 453, muted);
            label(stage.danger, 17, 280, 487, ink, 330, 2);
        }
        else
        {
            symbol(Icon::Ultimate, {202,463,37,37}, gold);
            label(stage.story, 18, 262, 452, ink, 352, 3, 6);
        }
        const auto& page = Pages[id(run.stage)];
        panel(Manuscript, panelFill);
        symbol(Icon::Book, {672,202,24,24}, context);
        label(std::format("本境殘卷   ·   {}",page.name), 19, 710, 205, context);
        label(page.technique, 17, 674, 242, ink, 410, 2);
        const auto progress = f.record.recovered ? "已尋回，結算後可攜帶" : f.world.scroll().visited ? "擊敗守卷人，奪回殘卷" :
            f.world.scrollKnown() ? "循青色標記前往藏卷閣" : "尋訪武學碑，查明藏卷閣方位";
        label(progress, 17, 674, 281, f.record.recovered ? positive : muted);
        panel(Carried, panelFill);
        const bool equipped = run.page != Stage::Count;
        symbol(Icon::BookmarkFilled, {672,344,24,24}, gold);
        label(equipped ? std::format("攜帶殘卷   ·   {}", Pages[id(run.page)].name) : "未攜帶殘卷", 19, 710, 346, gold);
        label(equipped ? Pages[id(run.page)].technique : "尋回殘卷後，可在出發前挑選一卷。", 17, 674, 382, ink, 410, 2);
        symbol(Icon::Ultimate, {672,451,24,24}, exclusive);
        label("本境隱聞", 19, 710, 453, exclusive);
        label(secretHint(f), 17, 674, 488, ink, 410, 2);
        UIRenderer::getInstance()->fillColor(line, 180, 548, 920, 1);
        controlLabel({180,562,162,44}, std::format("強敵   {}", f.record.champions), 18, ink, Icon::Duel, negative);
        controlLabel({372,562,162,44}, std::format("試煉   {}", f.record.trials), 18, ink, Icon::Formation, context);
        controlLabel({564,562,162,44}, std::format("奇遇   {}", f.record.sites), 18, ink, Icon::Map, gold);
        alignRight(std::format("卷號    {:08X}", run.seed), 17, 1080, 576, muted);
    }
};

class Pause final : public InspectionPage
{
public:
    Pause(Game& game, const ChessGameContent& content, FrameBudget& budget) : game_(game), budget_(budget)
    {
        onShortcut(SDLK_P, backAction());
        onShortcut(SDL_GAMEPAD_BUTTON_START, backAction());
        auto* resume = addChild<Button>(game.offer() ? "返回選擇" : "繼續戰鬥", UiRect{760,211,304,60}, 21, true, Icon::Play);
        resume->onClick(backAction());
        resume->focus();
        const UiAction pack = [&game, &content](UiFlow ui) -> UiTask<> { co_await inspectPack(ui, game, content); };
        onShortcut(SDLK_I, pack);
        onShortcut(SDL_GAMEPAD_BUTTON_NORTH, pack);
        const UiAction stats = [&game](UiFlow ui) { return inspectBattle(ui, game, false); };
        const UiAction progress = [&game](UiFlow ui) { return inspectExpedition(ui, game); };
        for (int i = 0; i < int(menu_.size()); ++i)
            menu_[i] = addChild<UiRegion>(UiRect{760,285+i*61,304,51});
        menu_[0]->onClick(stats);
        menu_[1]->onClick(pack);
        menu_[2]->onClick(progress);
        const auto& f = game.fight();
        const auto& stage = Stages[id(f.expedition.stage)];
        const auto& hero = Heroes[id(f.expedition.hero)];
        addHint(*this, Strip, stage.name, stage.story, gold, "查看秘境進度")->onClick(progress);
        addHint(*this, Portrait, hero.name, hero.trait, gold, "查看屬性與戰況")->onClick(stats);
        for (int i = 0; i < int(kit_.size()); ++i)
        {
            const auto section = Section(i);
            const auto info = sectionInfo(f.build, section);
            const auto box = UiGeometry::gridCell({216,473,508,96}, i, 3, 1, {12,0});
            kit_[i] = addHint(*this, box, info.name, info.hint, info.tint);
            kit_[i]->onClick([&game, &content, section](UiFlow ui) { return inspectKit(ui, content, game.fight(), {section}); });
        }
        quality_ = addChild<Button>(qualityLabel(), UiRect{760,479,304,42}, 17, false, Icon::Sliders);
        quality_->onClick([this] {
            budget_.cycle();
            quality_->text = qualityLabel();
        });
        leave_ = addChild<UiRegion>(UiRect{760,528,304,42});
        leave_->onClick([this](UiFlow ui) -> UiTask<> {
            ChessConfirmation prompt{.title = "此刻撤離？", .accept = "撤離結算",
                .description = "本局立即結束。保留一半基礎悟性、成就與奇物。尚未寄回的新裝不會入庫。", .destructive = true};
            if (co_await confirmChessAction(ui, std::move(prompt)))
            {
                game_.retreat();
                complete();
            }
        });
    }

private:
    Game& game_;
    FrameBudget& budget_;
    static constexpr UiRect Strip{216,211,508,122};
    static constexpr UiRect Portrait{216,345,508,116};
    Button* quality_{};
    UiRegion* leave_{};
    std::array<UiRegion*,3> kit_{}, menu_{};

    const char* qualityLabel() const
    {
        using enum FrameBudget::Mode;
        return budget_.mode() == Automatic ? "畫面 · 自動" : budget_.mode() == Fast ? "畫面 · 流暢" : "畫面 · 精細";
    }

    void drawTopmostOverlay() override
    {
        if (!previewReady() || drawHoverPreview()) return;
        if (inspecting(quality_->interaction()))
            preview(quality_->bounds(), qualityLabel(), "自動模式會依流暢度調整地面光影、天候與遠處動作。切換畫面不影響戰鬥速度。",
                gold, budget_.reduced() ? "目前採用流暢畫面" : "目前採用精細畫面");
        if (inspecting(leave_->interaction()))
            preview(leave_->bounds(), "撤離結算", "結束本局，保留一半基礎悟性、成就與奇物。未寄回的新裝會遺失。", negative);
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& p = f.player;
        inspectionSurface({184,117,912,486});
        symbol(Icon::Pause, {216,150,28,28});
        label("暫停", 26, 258, 151, gold);
        label(duration(f.record.seconds), 23, 337, 153, ink);
        controlLabel({742,140,168,48}, std::format("擊破   {}", f.record.kills), 18, ink, Icon::Duel, gold, 22);
        controlLabel({915,140,149,48}, std::format("奇遇   {}", f.record.sites), 18, ink, Icon::Map, context, 22);
        auto* ui = UIRenderer::getInstance();
        ui->fillColor(line, 216, 192, 848, 1);
        stageStrip(f.expedition.stage, Strip);
        ui->fillColor({15,17,18,197}, Strip.x, 284, Strip.w, 49);
        label(Stages[id(f.expedition.stage)].name, 21, 232, 299, ink);
        label(Tiers[id(f.expedition.tier)].name, 17, 338, 301, gold);
        const auto sky = f.world.climate(f.frame, p.position).sky;
        alignRight(std::format("第 {} 波    ·    {}", game_.wave(), weatherName(sky)), 17, 704, 301, ink);
        const auto& hero = Heroes[id(f.expedition.hero)];
        panel(Portrait, panelFill);
        asset("head", hero.head, {232,362,82,82});
        label(hero.name, 21, 331, 366, gold);
        label(std::format("{} 級",p.level), 17, 331, 410, muted);
        const int life = f.build.stats().life;
        label("生命", 16, 447, 362, muted);
        alignRight(std::format("{} / {}",p.unit->vitals.hp,life), 17, 702, 361, ink);
        meter({447,386,255,7},float(p.unit->vitals.hp)/life,positive);
        label("閱歷", 16, 447, 408, muted);
        alignRight(std::format("{:.0f} / {}",p.xp,game_.experienceNeeded()), 17, 702, 407, ink);
        meter({447,432,255,7},p.xp/game_.experienceNeeded(),context);
        for (int i = 0; i < int(kit_.size()); ++i)
        {
            const auto info = sectionInfo(f.build, Section(i));
            const auto box = kit_[i]->bounds();
            controlSurface(box, kit_[i]->interaction());
            controlLabel({box.x, box.y+11,box.w,36}, info.name, 19, ink, info.icon, info.tint, 25);
            centered(std::format("{} / {}", info.count, info.limit), 18, {box.x,box.y+52,box.w,28}, info.tint);
        }
        constexpr std::array icons{Icon::Character, Icon::Armor, Icon::Mountain};
        constexpr std::array names{"屬性與戰況", "隨身行裝", "秘境進度"};
        for (int i = 0; i < int(menu_.size()); ++i)
        {
            const auto box = menu_[i]->bounds();
            controlSurface(box, menu_[i]->interaction());
            symbol(icons[i], {box.x+19,box.y+13,24,24});
            label(names[i], 18, box.x+60, box.y+16, ink);
            symbol(Icon::Right, {box.x+box.w-37,box.y+16,18,18}, muted);
        }
        controlButton(leave_->bounds(), "撤離結算", 17, leave_->interaction(), Icon::Home, negative, 22, negative);
    }
};
} // namespace

UiTask<> pauseRun(UiFlow ui, Game& game, const ChessGameContent& content, FrameBudget& budget)
{
    Pause pause(game, content, budget);
    co_await ui.run(pause);
}

UiTask<> inspectBattle(UiFlow ui, const Game& game, bool effects)
{
    BattleDetails details(game, effects);
    co_await ui.run(details);
}

UiTask<> inspectExpedition(UiFlow ui, const Game& game)
{
    ExpeditionDetails details(game);
    co_await ui.run(details);
}
} // namespace KysChess::Swarm
