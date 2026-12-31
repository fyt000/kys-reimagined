#include "SwarmScene.h"

#include "Audio.h"
#include "Button.h"
#include "ChangelogView.h"
#include "ChessSystemSettingsMenu.h"
#include "ChessApplicationSessionHost.h"
#include "ChessContentLoader.h"
#include "SwarmCatalog.h"
#include "ChessUiCommon.h"
#include "ExternalJsonFileTransfer.h"
#include "GameSave.h"
#include "GameUtil.h"
#include "ScenePreloader.h"
#include "SwarmAssets.h"
#include "SwarmCollection.h"
#include "SwarmInspection.h"
#include "SwarmMusic.h"
#include "SwarmPlay.h"
#include "SwarmStartup.h"
#include "SwarmUi.h"
#include "UiGeometry.h"
#include "Utf8Path.h"

#include <bit>
#include <chrono>
#include <format>
#include <utility>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace KysChess::Swarm
{
namespace
{
using namespace ChessUiStyle;

std::filesystem::path profilePath()
{
#ifdef __EMSCRIPTEN__
    return "/persist/swarm.json";
#else
    return pathFromUtf8(GameUtil::saveDirectory()) / "swarm.json";
#endif
}

bool persist(const Profile& profile)
{
    const auto path = profilePath();
    if (!saveProfile(path, profile)) return false;
    GameUtil::syncPersistentStorage(pathToUtf8(path).c_str());
    return true;
}

void drawBackdrop()
{
    auto* textures = TextureManager::getInstance();
    auto* image = textures->findTexture("swarm", 0);
    const float scale = std::max(1280.f / image->w, 720.f / image->h);
    const int width = int(std::ceil(image->w * scale)), height = int(std::ceil(image->h * scale));
    textures->renderTexture(image, (1280 - width) / 2, (720 - height) / 2, {}, width, height);
}

void fill(UiRect box, Color color)
{
    UIRenderer::getInstance()->fillColor(color, box.x, box.y, box.w, box.h);
}

enum class Action { Start, Train, Feats, Guide, Pages, Outfit, Stories, Export, Import, Changelog, Back };

UiTask<> transferProfile(UiFlow& ui, Action action, Profile& profile, Expedition& selected)
{
    if (action == Action::Export)
    {
        const auto data = serializeProfile(profile);
        if (data)
        {
            const auto result = co_await ExternalJsonFileTransfer::exportJson(
                ui, "匯出群俠劫存檔", "swarm.json", *data);
            if (result.status != ExternalJsonTransferStatus::Error) co_return;
        }
        co_await showChessMessage(ui, "無法匯出群俠劫存檔。", 22);
        co_return;
    }

    const auto result = co_await ExternalJsonFileTransfer::importJson(ui, "匯入群俠劫存檔");
    if (result.status == ExternalJsonTransferStatus::Cancelled) co_return;
    if (!result.completed())
    {
        co_await showChessMessage(ui, "無法讀取所選檔案。", 22);
        co_return;
    }
    const auto incoming = parseProfile(result.text);
    if (!incoming)
    {
        co_await showChessMessage(ui, "群俠劫存檔格式錯誤或版本不相容。原進度已保留。", 22);
        co_return;
    }
    ChessConfirmation prompt{
        .title = "匯入群俠劫存檔",
        .accept = "覆蓋進度",
        .description = "匯入後將取代目前所有進度，無法復原。建議先匯出備份。",
        .destructive = true,
        .facts = {
            {"目前歷練", std::to_string(profile.runs)}, {"匯入歷練", std::to_string(incoming->runs)},
            {"目前破卷", std::to_string(profile.victories)}, {"匯入破卷", std::to_string(incoming->victories)},
            {"目前悟性", std::to_string(profile.insight)}, {"匯入悟性", std::to_string(incoming->insight)}
        }
    };
    if (!co_await confirmChessAction(ui, std::move(prompt))) co_return;
    if (!persist(*incoming))
    {
        co_await showChessMessage(ui, "無法寫入存檔。原進度已保留。", 22);
        co_return;
    }
    profile = *incoming;
    if (!profile.unlocked(selected.hero)) selected.hero = {};
    if (!profile.unlocked(selected.stage)) selected.stage = {};
    co_await showChessMessage(ui, "已匯入群俠劫存檔。", 22);
}

class Hub final : public UiScreen<Action>
{
public:
    Hub(const Catalog& content, const Profile& profile, Expedition& selected)
        : UiScreen(UiLayer::World), content_(content), profile_(profile), selected_(selected)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        heroPage_ = id(selected_.hero) / HeroCoreCount;
        coreTab_ = addChild<Button>("正傳俠客", UiRect{48, 225, 114, 27}, 15, false, Icon::Character);
        coreTab_->onClick([this] { heroPage_ = 0; inspected_.reset(); });
        hiddenTab_ = addChild<Button>("隱藏群俠", UiRect{168, 225, 126, 27}, 15, false, Icon::Ultimate);
        hiddenTab_->onClick([this] { heroPage_ = 1; inspected_.reset(); });
        for (int i = 0; i < HeroCoreCount; ++i)
        {
            auto* portrait = addChild<UiRegion>(UiGeometry::gridCell({48, 258, 530, 66}, i, HeroCoreCount, 1, {6, 0}));
            heroes_[i] = portrait;
            portrait->onClick([this, i] {
                const auto hero = slotHero(i);
                if (profile_.unlocked(hero)) selected_.hero = hero;
                inspected_ = hero;
            });
        }
        for (int i = 0; i < id(Stage::Count); ++i)
        {
            auto* card = addChild<UiRegion>(UiGeometry::gridCell({36, 483, 1208, 93}, i, id(Stage::Count), 1, {8, 0}));
            stages_[i] = card;
            card->onClick([this, i] {
                if (profile_.unlocked(Stage(i))) selected_.stage = Stage(i);
                inspectedStage_ = Stage(i);
                inspected_.reset();
            });
        }
        for (int i = 0; i < id(Tier::Count); ++i)
        {
            auto* button = addChild<Button>(Tiers[i].name, UiRect{213 + i*104, 615, 96, 50}, 19);
            tiers_[i] = button;
            button->onClick([this, i] { selected_.tier = Tier(i); inspected_.reset(); });
        }
        int navX = 472;
        const auto navCell = [&](int width = 79) {
            const UiRect cell{navX, 30, width, 44};
            navX += width + 4;
            return cell;
        };
        for (int i = 0; i < int(actions_.size()); ++i)
        {
            auto* button = addChild<Button>(Nav[i].title, navCell(Nav[i].action == Action::Stories ? 98 : 79), 17, false, Nav[i].icon);
            button->onClick(resultAction(Nav[i].action));
            actions_[i] = button;
        }
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            worn_[i] = addChild<UiRegion>(UiRect{838+i*47, 635, 44, 44});
            worn_[i]->onClick(resultAction(Action::Outfit));
        }
#ifndef __EMSCRIPTEN__
        onBack(resultAction(Action::Back));
        addChild<Button>("離開", UiRect{52, 615, 116, 50}, 18, false, Icon::Close)->onClick(resultAction(Action::Back));
#endif
        addChild<Button>("設定", navCell(), 17, false, Icon::Sliders)
            ->onClick([](UiFlow ui) { return showSystemSettings(ui, SettingsMode::Swarm); });
        changelog_ = addChild<Button>("更新日誌", UiRect{1114, 90, 130, 34}, 16, false, Icon::Catalog);
        changelog_->onClick(resultAction(Action::Changelog));
        auto* enter = addChild<Button>("踏入畫卷", UiRect{984, 607, 240, 66}, 23, true, Icon::Sword);
        enter->onClick(resultAction(Action::Start));
        enter->focus();
    }

private:
    struct NavItem { Action action; Icon icon; const char* title; const char* hint; };
    static constexpr std::array Nav{
        NavItem{Action::Outfit, Icon::Armor, "行裝", "穿戴已帶回的兵器、衣甲與信物。同套兩件或三件可得額外效果。"},
        NavItem{Action::Stories, Icon::Flag, "江湖帖", "查看委託、八境隱聞與奇物線索。完成三章，解鎖新特質。"},
        NavItem{Action::Pages, Icon::Book, "殘卷", "各境藏著一頁天書。每局可攜帶一卷，獲得特殊招式。"},
        NavItem{Action::Train, Icon::Cultivation, "修煉", "以悟性提升根基，或招引更多墨影，換取更高報酬。"},
        NavItem{Action::Feats, Icon::Victory, "成就", "查看挑戰進度。達成成就，解鎖俠客並獲得悟性。"},
        NavItem{Action::Guide, Icon::Help, "玩法", "查看操作、奇遇、試煉與絕學搭配。"},
        NavItem{Action::Export, Icon::Save, "匯出", "將目前進度備份為 JSON 存檔。"},
        NavItem{Action::Import, Icon::Load, "匯入", "從 JSON 存檔還原進度，確認後才會覆蓋。"}
    };
    const Catalog& content_;
    const Profile& profile_;
    Expedition& selected_;
    int heroPage_{};
    Button *coreTab_{}, *hiddenTab_{}, *changelog_{};
    std::array<UiRegion*, HeroCoreCount> heroes_{};
    Table<Stage, UiRegion*> stages_{};
    Table<Tier, Button*> tiers_{};
    Table<Slot, UiRegion*> worn_{};
    std::array<Button*, Nav.size()> actions_{};
    std::optional<Hero> inspected_;
    std::optional<Stage> inspectedStage_;

    Hero slotHero(int slot) const { return Hero(heroPage_ * HeroCoreCount + slot); }

    int unlockedHiddenCount() const
    {
        int n{};
        for (int i = HeroCoreCount; i < id(Hero::Count); ++i) n += profile_.unlocked(Hero(i));
        return n;
    }

    void drawBackground() override { drawBackdrop(); }

    void layout() override
    {
        coreTab_->selected = heroPage_ == 0;
        hiddenTab_->selected = heroPage_ == 1;
        hiddenTab_->text = std::format("隱俠  {}/{}", unlockedHiddenCount(), id(Hero::Count) - HeroCoreCount);
        for (int i = 0; i < id(Tier::Count); ++i) tiers_[i]->selected = i == id(selected_.tier);
        for (auto* cell : worn_) cell->setVisible(profile_.legacy.collected() > 0);
    }

    void drawHero()
    {
        Hero current = inspected_.value_or(selected_.hero);
        for (int i = 0; i < HeroCoreCount; ++i)
            if (inspecting(heroes_[i]->interaction())) current = slotHero(i);
        const auto& hero = Heroes[id(current)];
        const bool enabled = profile_.unlocked(current);
        const auto& art = Arts[id(hero.start)];
        panel(36, 119, 554, 216);
        const UiRect bigPortrait{48, 129, 90, 90};
        drawImage("head", content_.heroes[id(current)].head, bigPortrait);
        if (!enabled && hero.hidden)
        {
            cardFill(bigPortrait, {12, 16, 18, 175});
            symbol(Icon::Lock, {79, 160, 28, 28}, exclusive);
        }
        outline(bigPortrait, enabled ? line : hero.hidden ? exclusive : line);
        label(enabled || !hero.hidden ? hero.name : "隱藏俠客", 24, 150, 130, enabled ? ink : muted);
        symbol(enabled ? Icon::Character : Icon::Lock, {262, 133, 19, 19}, enabled ? gold : muted);
        label(enabled ? current == selected_.hero ? "出陣" : "可出陣" : "未解鎖",
            15, 286, 136, enabled ? gold : muted);
        if (enabled || !hero.hidden)
        {
            drawImage("chess-magic-icons", content_.move(hero.start).IconID, {398, 125, 34, 34});
            label(content_.move(hero.start).Name, 17, 439, 134, gold, 139);
            label(hero.trait, 15, 150, 162, ink, 428);
        }
        else
        {
            label("解開江湖秘錄中的佚聞，方可邀其出陣。", 15, 150, 162, muted, 428);
        }
        if (enabled)
        {
            label(std::format("【{}】{}", hero.powerName, hero.powerDesc), 14, 150, 183, gold, 428, 2, 4);
            symbol(Icon::Link, {306, 229, 18, 18}, context);
            label(std::format("{}  ·  {}", content_.inner(art.pair).Name, art.ultimate),
                15, 330, 231, context, 248);
        }
        else
        {
            const int feat = id(hero.requirement);
            const auto& info = Feats[feat];
            const auto hint = info.hidden() ? info.clue : info.description;
            label(hint, 14, 150, 183, info.hidden() ? exclusive : negative, 428, 2, 4);
            if (!info.hidden())
                label(std::format("進度  {} / {}", profile_.feats[feat], info.goal), 15, 312, 231, negative, 266);
            else
                label("於「成就 · 秘錄」查閱線索", 15, 312, 231, exclusive, 266);
        }
        for (int i = 0; i < HeroCoreCount; ++i)
        {
            const auto member = slotHero(i);
            const auto frame = heroes_[i]->bounds();
            auto state = heroes_[i]->interaction();
            state.selected = member == selected_.hero;
            const auto picture = UiRect{frame.x, frame.y, frame.w, frame.w};
            drawImage("head", content_.heroes[id(member)].head, picture);
            if (!profile_.unlocked(member))
            {
                cardFill(picture, {12, 16, 17, std::uint8_t(Heroes[id(member)].hidden ? 185 : 135)});
                symbol(Icon::Lock, {frame.x + frame.w/2 - 9, frame.y + frame.w/2 - 9, 18, 18},
                    Heroes[id(member)].hidden ? exclusive : ink);
            }
            controlSurface(picture, state);
            if (inspecting(state)) outline(picture, ink);
        }
    }

    void drawCourts(Stage stage, int x, int y)
    {
        const auto factions = Territories[id(stage)].factions();
        const int won = profile_.stages[id(stage)].courts;
        for (int i = 0; i < 3; ++i)
        {
            const bool passed = won & (1 << i);
            const auto color = passed ? positive : muted;
            symbol(passed ? Icon::Victory : Icon::Flag, {x+i*137,y,17,17}, color);
            label(Sects[id(factions[i])].name, 16, x+i*137+23, y, color);
        }
    }

    void drawStages()
    {
        auto stageId = inspectedStage_.value_or(selected_.stage);
        for (int i = 0; i < id(Stage::Count); ++i)
            if (inspecting(stages_[i]->interaction())) stageId = Stage(i);
        const auto& stage = Stages[id(stageId)];
        panel(36, 346, 554, 119);
        drawImage("head", content_.bosses[id(stageId)].head, {52, 361, 83, 83});
        symbol(Icon::Mountain, {153, 367, 23, 23});
        label(stage.name, 22, 185, 365, gold);
        label(stage.boss, 18, 327, 368, ink);
        symbol(Icon::Duel, {466, 367, 22, 22}, muted);
        label(duration(stage.seconds), 19, 500, 368, muted);
        if (profile_.unlocked(stageId))
        {
            label(stageMap(stageId).hint, 17, 154, 402, ink);
            label(stage.danger, 16, 154, 430, muted);
        }
        else
        {
            label(std::format("先破{}，或分局通過該境三派試煉", Stages[id(stageId)-1].name), 17, 154, 402, ink);
            drawCourts(Stage(id(stageId)-1), 154, 430);
        }
        for (int i = 0; i < id(Stage::Count); ++i)
        {
            const auto box = stages_[i]->bounds();
            auto state = stages_[i]->interaction();
            state.selected = i == id(selected_.stage);
            stageStrip(Stage(i), box);
            const bool open = profile_.unlocked(Stage(i));
            if (!open) cardFill(box, {12,16,18,157});
            else if (!state.selected && !inspecting(state)) cardFill(box, {12, 16, 18, 64});
            const UiRect legend{box.x, box.y+54, box.w, 39};
            cardFill(legend);
            controlSurface(box, state);
            outline(box, state.selected ? gold : inspecting(state) ? ink : line);
            centered(Stages[i].name, 18, legend, state.selected ? gold : open ? ink : muted);
            if (!open) symbol(Icon::Lock, {box.x+box.w/2-12, box.y+14, 24, 24}, ink);
            if (profile_.stages[i].victories) symbol(Icon::Victory, {box.x+box.w-28, box.y+63, 20, 20});
            if (profile_.stages[i].page) symbol(Icon::Book, {box.x+8, box.y+63, 20, 20}, context);
            if (profile_.legacy.knows(Stage(i)))
            {
                panel(box.x+box.w-37,box.y+8,29,29,panelFill);
                symbol(Icon::Ultimate,{box.x+box.w-32,box.y+13,19,19},exclusive);
            }
            if (state.selected)
            {
                panel(box.x+8, box.y+8, 29, 29, panelFill);
                symbol(Icon::Flag, {box.x+15, box.y+14, 16, 17});
            }
        }
    }

    void drawTopmostOverlay() override
    {
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            auto* cell = worn_[i];
            if (!cell->getVisible() || !inspecting(cell->interaction())) continue;
            const auto piece = profile_.legacy.equipped(Slot(i));
            if (!piece) return preview(cell->bounds(),SlotNames[i],"前往藏兵庫穿戴裝備",muted);
            return preview(cell->bounds(),gearName(content_,piece),gearEffect(piece),gradeTint(piece.rank),
                std::format("{}套裝   ·   點選整裝",Suits[id(suitOf(piece.gear))].name));
        }
        for (int i = 0; i < int(actions_.size()); ++i)
            if (inspecting(actions_[i]->interaction()))
            {
                std::string note;
                if (Nav[i].action == Action::Outfit)
                {
                    note = std::format("收藏  {} / {}",profile_.legacy.collected(),id(Gear::Count));
                    for (int j = 0; j < id(Slot::Count); ++j)
                        if (const auto piece = profile_.legacy.equipped(Slot(j)))
                            note += "   " + content_.item(Equipment[id(piece.gear)].item).name;
                }
                if (Nav[i].action == Action::Stories)
                {
                    const int track = profile_.legacy.tracked;
                    if (track >= 0 && !profile_.legacy.stories[track].complete())
                        note = Quests[track].tasks[profile_.legacy.stories[track].step].text;
                }
                if (Nav[i].action == Action::Pages)
                    note = profile_.equipped >= 0 ? std::format("已攜帶   {}", Pages[profile_.equipped].name) :
                        std::format("已尋回   {} / {}", profile_.pageCount(), id(Stage::Count));
                if (Nav[i].action == Action::Feats)
                    note = std::format("百業 {} / {}   ·   閱歷永久 +{:.1f}%",
                        profile_.achievedCount(), id(Feat::Count), profile_.masteryXpBonus() * 100.f);
                return preview(actions_[i]->bounds(), Nav[i].title, Nav[i].hint, gold, note);
            }
        if (inspecting(changelog_->interaction()))
            return preview(changelog_->bounds(), "更新日誌", "查看群俠劫歷次改版、武功組合與難度調整。", gold);
        for (int i = 0; i < id(Tier::Count); ++i)
            if (inspecting(tiers_[i]->interaction()))
            {
                const auto& tier = Tiers[i];
                return preview(tiers_[i]->bounds(), tier.name, tier.description, gold,
                    std::format("敵群 {:.0f}%    生命 {:.0f}%    傷害 {:.0f}%", tier.density*100, tier.health*100, tier.damage*100));
            }
        for (int i = 0; i < id(Stage::Count); ++i)
            if (inspecting(stages_[i]->interaction()))
            {
                const auto& record = profile_.stages[i];
                const auto note = record.victories ? std::format("最高通關   {}    擊破 {}", Tiers[record.bestTier].name, record.bestKills)
                    : std::format("最佳擊破   {}    存活 {}", record.bestKills, duration(record.bestSeconds));
                auto anchor = stages_[i]->bounds();
                anchor.x = std::max(anchor.x, 605);
                const auto& host = Sects[id(Territories[i].home)];
                return preview(anchor, Stages[i].boss, Stages[i].danger, negative,
                    std::format("{}  ·  {}\n{}", host.name, host.drill().name, note));
            }
        for (int i = 0; i < HeroCoreCount; ++i)
            if (inspecting(heroes_[i]->interaction()))
            {
                const auto member = slotHero(i);
                const auto& hero = Heroes[id(member)];
                if (!profile_.unlocked(member) && hero.hidden)
                {
                    const auto& feat = Feats[id(hero.requirement)];
                    return preview({605, 236, 1, 5}, "隱藏俠客", feat.clue, exclusive, "達成對應秘錄即可解鎖");
                }
                const auto& art = Arts[id(hero.start)];
                // Place the detail to the right so the portrait and unlock condition remain visible.
                return preview({605, 236, 1, 5},
                    std::format("{}   ·   {}", content_.move(hero.start).Name, hero.powerName),
                    std::format("{}\n【{}】{}", art.description, hero.powerName, hero.powerDesc),
                    context, std::format("{} · {}", art.ultimate, masteryEffect(hero.start, Form::None)));
            }
    }

    void draw() override
    {
        label("群俠劫", 51, 39, 27, gold);
        label("S W A R M", 20, 218, 50, ink);
        label("擊敗夢主或分局通過本境三派試煉，即可開啟下一境。", 17, 41, 87, ink);
        // The navigation crosses the moon, the brightest part of the painting.
        constexpr UiRect navigation{334, 22, 910, 60};
        panel(navigation);
        panel(navigation, canvasScrim);
        symbol(Icon::Spark, {352, 40, 24, 24});
        label(std::to_string(profile_.insight), 20, 387, 42, gold);
        fill({462, 35, 1, 34}, line);
        drawHero();
        drawStages();
        panel(36, 589, 1208, 103);
#ifdef __EMSCRIPTEN__
        centered("歷練難度", 19, {52, 615, 116, 50}, gold);
#endif
        fill({190, 611, 1, 59}, line);
        fill({649, 611, 1, 59}, line);
        const auto& hero = Heroes[id(selected_.hero)];
        drawImage("head", content_.heroes[id(selected_.hero)].head, {662, 608, 61, 61});
        label(hero.name, 20, 732, 609, ink);
        symbol(Icon::Spark, {878, 610, 21, 21});
        label(std::format("{}%", Tiers[id(selected_.tier)].reward + profile_.pressure * InsightBonus), 17, 907, 613, gold);
        if (profile_.pressure) label(std::format("引敵 {}", profile_.pressure), 15, 811, 614, negative);
        const auto page = profile_.equipped;
        symbol(page < 0 ? Icon::Bookmark : Icon::BookmarkFilled, {731, 644, 19, 19}, context);
        label(page < 0 ? "未攜帶殘卷" : Pages[page].name, 16, 754, 646, context, 84);
        for (int i = 0; i < id(Slot::Count); ++i)
        {
            const auto* cell = worn_[i];
            if (!cell->getVisible()) continue;
            const auto box = cell->bounds();
            const auto piece = profile_.legacy.equipped(Slot(i));
            cardFill(box);
            if (piece) drawImage("item", content_.item(Equipment[id(piece.gear)].item).iconId, UiGeometry::inset(box, 2));
            outline(box,inspecting(cell->interaction()) ? ink : piece ? gradeTint(piece.rank) : line);
        }
    }
};

class PageBook final : public UiScreen<int>
{
public:
    explicit PageBook(const Profile& profile) : UiScreen(UiLayer::Dialog), profile_(profile)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(-2));
        for (int i = 0; i < id(Stage::Count); ++i)
        {
            auto* card = addChild<UiRegion>(UiGeometry::gridCell({92, 130, 1096, 442}, i, 4, 2, {12, 14}));
            cards_[i] = card;
            card->setEnabled(profile.stages[i].page);
            card->onClick(resultAction(i));
        }
        auto* remove = addChild<Button>("卸下殘卷", UiRect{743, 603, 210, 48}, 19, false, Icon::Book);
        remove->setEnabled(profile.equipped != -1);
        remove->onClick(resultAction(-1));
        auto* back = addChild<Button>("返回", UiRect{978, 603, 210, 48}, 20, true, Icon::Left);
        back->onClick(resultAction(-2));
        back->focus();
    }

private:
    const Profile& profile_;
    Table<Stage, UiRegion*> cards_{};
    void draw() override
    {
        popupSurface({66, 34, 1148, 648});
        label("天書殘卷", 29, 92, 59, gold);
        label(std::format("尋回   {} / {}", profile_.pageCount(), id(Stage::Count)), 20, 274, 67, context);
        label("尋訪武學碑，循青色標記進入藏卷閣。擊敗守卷人，結算後便能攜卷再戰。", 18, 93, 99, ink);
        for (int i = 0; i < id(Stage::Count); ++i)
        {
            const auto box = cards_[i]->bounds();
            const bool found = profile_.stages[i].page;
            auto state = cards_[i]->interaction();
            state.selected = profile_.equipped == i;
            const auto& page = Pages[i];
            cardFill(box);
            const UiRect banner{box.x, box.y, box.w, 48};
            stageStrip(Stage(i), banner);
            cardFill(banner, {12, 18, 20, 111});
            symbol(found ? Icon::Book : Icon::Lock, {box.x + 15, box.y + 11, 26, 26}, found ? gold : ink);
            label(page.name, 19, box.x + 48, box.y + 14, ink);
            label(Stages[i].name, 17, box.x + box.w - 101, box.y + 17, gold);
            label(page.technique, 16, box.x + 17, box.y + 65, found ? ink : muted, box.w - 34, 2, 5);
            label(found ? page.passage : "此頁散落於秘境中，尚待尋回。", 16, box.x + 17, box.y + 119,
                found ? context : muted, box.w - 34, 2, 5);
            const auto action = !found ? "未尋回" : state.selected ? "已攜帶" : "攜帶此卷";
            if (found && *page.signature)
            {
                label(page.signature, 15, box.x + 17, box.y + 178, exclusive);
                alignRight(action, 17, box.x + box.w - 17, box.y + 177, gold);
            }
            else centered(action, 17, {box.x, box.y + 169, box.w, 33}, found ? gold : muted);
            controlSurface(box, state);
            outline(box, state.selected ? gold : line);
        }
        label("每局可攜帶一卷，不佔武學、內功或珍寶欄位。", 18, 92, 619, ink);
    }
};

class Training final : public UiScreen<int>
{
public:
    Training(const Profile& profile, const Catalog& content)
        : UiScreen(UiLayer::Dialog), profile_(profile), content_(content)
    {
        setFocusNavigation(UiFocusDirection::Spatial);
        onBack(resultAction(-1));
        for (int i = 0; i < id(Perk::Count); ++i)
        {
            const auto box = UiGeometry::gridCell({146, 173, 988, 340}, i, 3, 2, {14, 14});
            cells_[i] = addChild<UiRegion>(box);
            cells_[i]->onClick(resultAction(i));
        }
        for (int i = 0; i <= PressureMax; ++i)
        {
            auto* select = addChild<Button>(i ? std::to_string(i) : "關", UiRect{548 + 58*i, 539, 50, 41}, 18);
            select->onClick(resultAction(id(Perk::Count)+i));
            pressure_[i] = select;
        }
        buy_ = addChild<Button>("", UiRect{923, 534, 211, 44}, 17, false, Icon::Spark);
        buy_->onClick([this] { complete(id(Perk::Count)+profile_.pressureLimit+1); });
        auto* back = addChild<Button>("返回", UiRect{923, 588, 211, 52}, 20, true, Icon::Left);
        back->onClick(resultAction(-1));
        layout();
        auto affordable = std::ranges::find_if(cells_, [](const auto* cell) { return cell->enabled(); });
        if (affordable != cells_.end()) (*affordable)->focus();
        else back->focus();
    }

private:
    const Profile& profile_;
    const Catalog& content_;
    Table<Perk, UiRegion*> cells_{};
    std::array<Button*, PressureMax + 1> pressure_{};
    Button* buy_{};

    void layout() override
    {
        for (int i = 0; i < id(Perk::Count); ++i)
            cells_[i]->setEnabled(profile_.perks[i] < PerkMax && profile_.insight >= Profile::price(profile_.perks[i]));
        for (int i = 0; i <= PressureMax; ++i)
        {
            pressure_[i]->selected = profile_.pressure == i;
            pressure_[i]->setEnabled(i <= profile_.pressureLimit);
        }
        const auto rank = profile_.pressureLimit;
        buy_->text = !profile_.runs ? "歷練一局後開啟" : rank == PressureMax ? "已全開" :
            std::format("開啟 {} 重    {} 悟性", rank+1, Profile::price(rank));
        buy_->setEnabled(profile_.runs && rank < PressureMax && profile_.insight >= Profile::price(rank));
    }

    void draw() override
    {
        popupSurface({118, 82, 1044, 582});
        label("閉關修煉", 28, 148, 111, gold);
        label(std::format("可用悟性   {}", profile_.insight), 22, 923, 115, gold);
        label("消耗悟性提升根基，所有俠客永久受益", 18, 324, 119, ink);
        for (int i = 0; i < id(Perk::Count); ++i)
        {
            const auto box = cells_[i]->bounds();
            const auto& perk = Perks[i];
            const int rank = profile_.perks[i];
            const auto state = cells_[i]->interaction();
            cardFill(box);
            controlSurface(box, state);
            drawImage("item", content_.item(perk.icon).iconId, {box.x + 16, box.y + 15, 50, 50});
            label(perk.name, 23, box.x + 78, box.y + 26, ink);
            label(std::format("{} / {}", rank, PerkMax), 18, box.x + 238, box.y + 29, muted);
            label(perk.description, 17, box.x + 20, box.y + 75, ink);
            meter({box.x + 20, box.y + 105, box.w - 40, 5}, float(rank) / PerkMax, gold);
            centered(rank == PerkMax ? "已臻化境" : std::format("修煉    {} 悟性", Profile::price(rank)),
                18, {box.x, box.y + 117, box.w, 38}, state.disabled ? muted : gold);
        }
        label("引敵", 21, 148, 546, gold);
        label(std::format("散兵 +{}%    基礎悟性 +{}%", profile_.pressure * SpawnBonus, profile_.pressure * InsightBonus),
            18, 224, 548, ink);
        label(std::format("每重多引來 {}% 散兵，悟性倍率加 {} 個百分點。追兵從前方截路，不掉物品。已開重數可免費調整或關閉。",
            SpawnBonus, InsightBonus), 16, 148, 604, muted, 747, 2, 4);
    }
};

class Journal final : public UiScreen<>
{
public:
    Journal(const Profile& profile, const Catalog& content, bool guide)
        : UiScreen(UiLayer::Dialog), profile_(profile), content_(content), guide_(guide)
    {
        onBack(resultAction());
        setFocusNavigation(UiFocusDirection::Spatial);
        if (guide_) prepareGuide();
        else
        {
            constexpr std::array tabIcons{Icon::Victory, Icon::Character, Icon::Mountain, Icon::Sword, Icon::Ultimate, Icon::Bag};
            for (int i = 0; i < TabCount; ++i)
            {
                const char* title = i < id(FeatGroup::Count) ? FeatGroupNames[i] : "珍寶";
                auto* tab = addChild<Button>(title, UiRect{98 + i * 116, 54, 110, 44}, 17, false, tabIcons[i]);
                tab->onClick([this, i] { tab_ = i; page_ = 0; });
                tabs_[i] = tab;
            }
            prev_ = addChild<Button>("", UiRect{704, 610, 48, 48}, 18, false, Icon::Left);
            prev_->onClick([this] { page_ = (page_ + pageCount() - 1) % pageCount(); });
            next_ = addChild<Button>("", UiRect{842, 610, 48, 48}, 18, false, Icon::Right);
            next_->onClick([this] { page_ = (page_ + 1) % pageCount(); });
        }
        auto* back = addChild<Button>("返回", UiRect{971, 610, 210, 48}, 20, true, Icon::Left);
        back->onClick(resultAction());
        back->focus();
    }

private:
    static constexpr int TabCount = id(FeatGroup::Count) + 1;
    static constexpr int DeedsTab = id(FeatGroup::Count);
    static constexpr int PerPage = 12;
    const Profile& profile_;
    const Catalog& content_;
    bool guide_{};
    int tab_{};
    int page_{};
    std::array<Button*, TabCount> tabs_{};
    Button *prev_{}, *next_{};

    std::vector<Feat> currentFeats() const
    {
        std::vector<Feat> list;
        if (tab_ >= id(FeatGroup::Count)) return list;
        const auto group = FeatGroup(tab_);
        for (int i = 0; i < id(Feat::Count); ++i)
            if (Feats[i].group == group) list.push_back(Feat(i));
        return list;
    }

    int pageCount() const
    {
        if (tab_ == DeedsTab) return 1;
        const int count = int(currentFeats().size());
        return std::max(1, (count + PerPage - 1) / PerPage);
    }

    void layout() override
    {
        if (guide_) return;
        for (int i = 0; i < TabCount; ++i) tabs_[i]->selected = tab_ == i;
        const bool paged = pageCount() > 1;
        prev_->setVisible(paged);
        next_->setVisible(paged);
    }

    void drawTopmostOverlay() override { drawHoverPreview(); }

    void drawFeats()
    {
        const auto list = currentFeats();
        const int totalPages = pageCount();
        if (page_ >= totalPages) page_ = 0;
        const int earnedAll = profile_.achievedCount();
        alignRight(std::format("百業 {} / {}    ·    閱歷永久 +{:.1f}%",
            earnedAll, id(Feat::Count), profile_.masteryXpBonus() * 100.f), 17, 1180, 66, gold);
        const int start = page_ * PerPage;
        const int end = std::min(int(list.size()), start + PerPage);
        for (int slot = 0; slot < end - start; ++slot)
        {
            const Feat featId = list[start + slot];
            const int i = id(featId);
            const auto box = UiGeometry::gridCell({98, 117, 1084, 465}, slot, 2, 6, {14, 9});
            const auto& feat = Feats[i];
            const bool earned = profile_.achieved(featId);
            const bool secret = feat.hidden();
            cardFill(box, earned ? (secret ? Color{60, 48, 66, 230} : Color{65, 61, 39, 226}) : panelFill);
            const auto rewardHero = heroReward(featId);
            Hero portraitHero = rewardHero;
            if (portraitHero == Hero::Count && feat.group == FeatGroup::Heroes)
                portraitHero = Hero((i - id(Feat::HeroWandererWin)) / 2);
            const bool maskPortrait = portraitHero != Hero::Count && Heroes[id(portraitHero)].hidden
                && !profile_.unlocked(portraitHero);
            if (portraitHero != Hero::Count && (!secret || earned))
            {
                const UiRect pic{box.x + 10, box.y + 7, 52, 52};
                drawImage("head", content_.heroes[id(portraitHero)].head, pic);
                if (maskPortrait)
                {
                    cardFill(pic, {12, 16, 18, 185});
                    symbol(Icon::Lock, {pic.x + 17, pic.y + 17, 18, 18}, exclusive);
                }
            }
            else if (secret)
                symbol(earned ? Icon::Ultimate : Icon::Lock, {box.x + 20, box.y + 17, 32, 32}, earned ? exclusive : muted);
            else
                symbol(earned ? Icon::Victory : Icon::Seal, {box.x + 20, box.y + 17, 32, 32}, earned ? gold : muted);

            if (maskPortrait && feat.group == FeatGroup::Heroes)
            {
                label("隱藏俠客列傳", 19, box.x + 74, box.y + 8, muted);
                label("解鎖對應隱藏俠客後揭曉。", 15, box.x + 74, box.y + 36, muted, 328);
            }
            else if (secret && !earned)
            {
                label(std::format("秘聞  {:02}", start + slot + 1), 19, box.x + 74, box.y + 8, exclusive);
                if (rewardHero != Hero::Count)
                    label("解鎖 隱藏俠客", 15, box.x + 190, box.y + 11, context);
                label(feat.clue, 15, box.x + 74, box.y + 36, ink, 328);
            }
            else
            {
                label(feat.name, 19, box.x + 74, box.y + 8, earned ? (secret ? exclusive : gold) : ink);
                if (rewardHero != Hero::Count)
                    label(std::format("解鎖 {}", Heroes[id(rewardHero)].name), 15, box.x + 190, box.y + 11, context);
                const char* body = secret && earned && *feat.flavor ? feat.flavor : feat.description;
                if (featId == Feat::StageSnowMatchup && !profile_.unlocked(Hero::Outcast))
                    body = "以胡斐或隱藏俠客在雪嶺孤關破卷";
                else if (featId == Feat::StageSanctumMatchup && !profile_.unlocked(Hero::Simpleton))
                    body = "以喬峰或隱藏俠客在地火幽窟破卷";
                label(body, 15, box.x + 74, box.y + 36, secret && earned ? ink : muted, 328);
            }
            if (secret)
            {
                const auto fight = std::ranges::find(HiddenFights, featId, &HiddenFight::feat);
                if (fight != HiddenFights.end() && fight->minimumTier != Tier::Story)
                    label(std::format("{}{}", Tiers[id(fight->minimumTier)].name,
                        fight->minimumTier == Tier::Abyss ? "限定" : "以上"), 15, box.x + 190, box.y + 11, context);
            }
            const auto count = profile_.feats[i];
            const bool hiddenCard = (secret && !earned) || (maskPortrait && feat.group == FeatGroup::Heroes);
            centered(earned ? "已達成" : hiddenCard ? "未揭曉" : std::format("{} / {}", count, feat.goal), 16,
                {box.x + 403, box.y + 9, 112, 27}, earned ? positive : muted);
            meter({box.x + 410, box.y + 43, 98, 5}, earned ? 1.f : hiddenCard ? 0.f : float(count) / feat.goal,
                secret ? exclusive : gold);
        }
        if (totalPages > 1)
            centered(std::format("{} / {}", page_ + 1, totalPages), 18, {752, 610, 90, 48}, ink);
        label("每項成就永久加成 0.5% 閱歷。常規得 25 悟性，秘錄得 35 悟性。",
            16, 100, 624, muted, 590);
    }

    void drawDeeds() const
    {
        const auto& legacy = profile_.legacy;
        alignRight(std::format("尋回珍寶   {} / {}", std::popcount(unsigned(legacy.deeds)), id(Deed::Count)),
            18, 1180, 66, exclusive);
        for (int i = 0; i < id(Deed::Count); ++i)
        {
            const auto box = UiGeometry::gridCell({98,117,1084,465},i,2,3,{14,12});
            const auto& deed = Deeds[i];
            const auto& relic = Relics[id(deed.treasure)];
            const bool earned = legacy.achieved(Deed(i));
            cardFill(box, earned ? Color{54,43,55,226} : panelFill);
            const UiRect art{box.x+20,box.y+22,59,59};
            if (earned) drawImage("item",content_.item(relic.item).iconId,art);
            else
            {
                outline(art,line,30);
                symbol(Icon::Lock,UiGeometry::inset(art,16),muted);
            }
            label(earned ? deed.name : std::format("佚聞   {:02}",i+1),21,box.x+101,box.y+21,earned ? exclusive : ink);
            if (earned) label(content_.item(relic.item).name,18,box.x+262,box.y+24,gold);
            label(earned ? deed.condition : deed.hint,17,box.x+101,box.y+59,ink,412,2,5);
            if (earned) label(relicEffect(relic),16,box.x+101,box.y+93,positive,413,2,5);
            else
            {
                symbol(Icon::Bag,{box.x+101,box.y+106,18,18},exclusive);
                label("未解鎖的珍寶",16,box.x+129,box.y+107,muted);
            }
        }
        label(std::format("每項珍寶秘聞獎勵 {} 悟性。解鎖的珍寶從下一局起可在藏寶匣中找到。",DeedReward),
            16,100,624,muted);
    }

    Table<Source, UiRegion*> sites_{};
    Table<Art, UiRegion*> recipes_{};
    int mastery() const { return Build::masteryRank(profile_.selectedPage()); }

    void prepareGuide()
    {
        for (int i = 1; i < id(Source::Count); ++i)
        {
            const auto source = Source(i);
            const auto& style = siteStyle(source);
            const auto box = UiGeometry::gridCell({98,407,470,174}, i-1, 6,2,{6,8});
            const auto detail = source == Source::Bell ? "十三秒內依次踏過亮起的三處陣眼，避開追身掌印。" :
                source == Source::Sword ? "二十二秒內破三劍。留意劍客交錯的衝鋒路線。" :
                source == Source::Drum ? "十八秒內累計守住十秒。離陣可暫避鋒芒。" :
                source == Source::Scroll ? "觸碑得路引。即使此局落敗，尋回的殘卷仍可帶回。" :
                source == Source::Spring ? "再次遇見蓮池可回復四分之一生命，並吸取全場玉露。" :
                "點選地圖可追蹤方位。循燈入門，靠近即可探索。";
            sites_[i] = addHint(*this, box, siteName(source), style.hint, style.tint, detail);
        }
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const auto box = UiGeometry::gridCell({594,111,588,470},i,4,4,{8,8});
            const auto& art = Arts[i];
            const auto need = taughtBy(Art(i));
            if (!profile_.studies().allows(need))
            {
                recipes_[i] = addHint(*this, box, content_.move(Art(i)).Name, unlockHint(need), muted, art.description);
                continue;
            }
            const auto& inner = content_.inner(art.pair);
            recipes_[i] = addHint(*this, box, art.ultimate, masteryEffect(Art(i), Form::None), gold,
                std::format("{} {} 重配{}   ·   查看分支", content_.move(Art(i)).Name, mastery(), inner.Name));
            recipes_[i]->onClick([this,i](UiFlow ui) {
                return inspectRecipe(ui, content_, Art(i), mastery(), profile_.legacy.knows(secretFor(Art(i))), profile_.studies());
            });
        }
        addHint(*this, {98,607,844,48}, "操作", "手把左搖桿移動，南鍵輕功，北鍵行裝，開始鍵暫停，返回鍵開圖。", context,
            "觸控時拖曳移動，點選輕功閃避。點選圖示可查看說明。");
    }

    void drawGuide()
    {
        label("破卷之道", 28, 98, 63, gold);
        label("絕學圖譜", 25, 595, 66, gold);
        label(std::format("三重可習合招，{} 重配任一相合內功即成絕學", mastery()), 16, 786, 73, muted);
        constexpr std::array marks{Icon::Sword, Icon::Duel, Icon::Map, Icon::Cultivation};
        constexpr std::array rules{
            "自動出招，拾玉露升級。武學三重選分支，四、九、十五級選特質。",
            "每 45 秒強敵來襲，擊敗夢主破卷。輕功穿過敵人、暗器或重擊可借招，按 Q 還招。",
            "訪武學碑與蓮池，回書案取山河圖，按 M 尋路。解開隱聞後入無名祠習祕傳。",
            "取回歸雁令後，按 I 寄回行裝。戰敗仍可帶回，破卷還能多帶一件。"
        };
        panel(98,111,470,236,panelFill);
        for (int i = 0; i < int(rules.size()); ++i)
        {
            const int y = 124+i*56;
            symbol(marks[i], {116,y+6,24,24}, i == 1 ? negative : gold);
            label(rules[i], 16, 156, y, ink, 394, 2, 5);
        }
        label("奇遇", 22, 99, 366, gold);
        label("指向或點選圖示查看詳情", 16, 354, 371, muted);
        for (int i = 1; i < id(Source::Count); ++i)
        {
            const auto box = sites_[i]->bounds();
            const auto source = Source(i);
            cardFill(box);
            controlSurface(box, sites_[i]->interaction());
            siteBadge(source, {int(box.center().x)-16,box.y+10,32,32});
            centered(siteName(source), 16, {box.x,box.y+47,box.w,26}, siteStyle(source).tint);
        }
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const auto box = recipes_[i]->bounds();
            const auto& art = Arts[i];
            const int cx = int(box.center().x);
            cardFill(box);
            controlSurface(box, recipes_[i]->interaction());
            const auto need = taughtBy(Art(i));
            if (!profile_.studies().allows(need))
            {
                symbol(Icon::Lock, {cx-14,box.y+13,28,28}, muted);
                centered(content_.move(Art(i)).Name, 16, {box.x,box.y+49,box.w,24}, ink);
                centered(unlockHint(need), 16, {box.x,box.y+75,box.w,24}, context);
                continue;
            }
            const auto& harmony = Harmonies[i];
            const bool both = profile_.studies().allows(harmony.need);
            const int left = cx - (both ? 62 : 46);
            drawImage("chess-magic-icons", content_.move(Art(i)).IconID, {left, box.y+8, 36,36});
            symbol(Icon::Link, {left+38,box.y+18,16,16}, muted);
            drawImage("chess-magic-icons", content_.inner(art.pair).IconID, {left+56, box.y+8, 36,36});
            if (both) drawImage("chess-magic-icons", content_.inner(harmony.inner).IconID, {left+92,box.y+8,36,36});
            centered(content_.move(Art(i)).Name, 16, {box.x,box.y+49,box.w,24}, ink);
            centered(art.ultimate, 19, {box.x,box.y+74,box.w,26}, gold);
        }
        drawControls({98, 612, 844, 45});
    }

    void draw() override
    {
        popupSurface({72, 34, 1136, 652});
        if (guide_) drawGuide();
        else if (tab_ == DeedsTab) drawDeeds();
        else drawFeats();
    }
};

enum class Next { Menu, Retry, NewSeed };

class Results final : public UiScreen<Next>
{
public:
    Results(const Game& game, const Reward& reward, const Profile& profile)
        : UiScreen(UiLayer::World), game_(game), reward_(reward), profile_(profile)
    {
        onBack(resultAction(Next::Menu));
        setFocusNavigation(UiFocusDirection::Spatial);
        addLoadout(*this, game.fight(), {94, 110, 582, 468});
        addHint(*this, {949, 209, 85, 40}, "擊敗強敵", "每擊敗一名強敵，基礎悟性增加 8 點，輪流獲得裝備與珍寶。", negative);
        addHint(*this, {1051, 209, 86, 40}, "試煉成功", "每完成一場試煉，基礎悟性增加 5 點，並獲得一個寶匣。", context);
        auto* menu = addChild<Button>("返回選單", UiRect{94, 613, 212, 50}, 20, false, Icon::Home);
        menu->onClick(resultAction(Next::Menu));
        menu->focus();
        addChild<Button>("重試此卷", UiRect{720, 613, 214, 50}, 20, false, Icon::Refresh)
            ->onClick(resultAction(Next::Retry));
        addChild<Button>("再闖新卷", UiRect{952, 613, 234, 50}, 21, true, Icon::Dice)
            ->onClick(resultAction(Next::NewSeed));
        recordRewards(game.fight().catalog);
        if (pages() > 1)
        {
            addChild<Button>("",UiRect{1020,267,42,35},16,false,Icon::Left)->onClick([this] {
                page_ = (page_ + pages() - 1) % pages();
            });
            addChild<Button>("",UiRect{1121,267,42,35},16,false,Icon::Right)->onClick([this] {
                page_ = (page_ + 1) % pages();
            });
        }
    }
private:
    const Game& game_;
    const Reward& reward_;
    const Profile& profile_;
    struct Entry { Icon icon; std::string title, detail; Color tint; int itemIcon = -1; };
    static constexpr int Rows = 5;
    std::vector<Entry> gains_;
    int page_{};
    int pages() const { return (int(gains_.size()) + Rows - 1)/Rows; }

    void recordRewards(const Catalog& content)
    {
        const auto& f = game_.fight();
        const auto stage = id(f.expedition.stage);
        const auto& journey = reward_.journey;
        const auto& before = f.expedition.studies;
        const auto after = profile_.studies();
        const auto factions = Territories[stage].factions();
        for (int i = 0; i < int(factions.size()); ++i)
            if (reward_.newCourts & (1 << i))
                gains_.push_back({Icon::Flag, Sects[id(factions[i])].name,
                    std::format("初破{}  ·  本境 {}/3", siteName(Territories[stage].court(factions[i])),
                        std::popcount(unsigned(profile_.stages[stage].courts))), positive});
        for (int i = 1; i < id(Stage::Count); ++i)
            if (!before.stages[i] && after.stages[i])
                gains_.push_back({Icon::Mountain, Stages[i].name, "開啟新秘境", gold});
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const auto need = taughtBy(Art(i));
            const auto& harmony = Harmonies[i];
            if (!after.allows(need)) continue;
            if (!before.allows(need))
                gains_.push_back({Icon::Sword, content.move(Art(i)).Name, "新武學加入修習選項", context});
            if ((!before.allows(need) || !before.allows(harmony.need)) && after.allows(harmony.need))
                gains_.push_back({Icon::Link, harmony.name,
                    std::format("{} ＋ {}", content.move(Art(i)).Name, content.inner(harmony.inner).Name), exclusive});
        }
        for (int i = 0; i < id(Artifact::Count); ++i)
            if (journey.artifacts & (1 << i))
                gains_.push_back({Icon::Spark, Artifacts[i].name,Artifacts[i].effect,context,content.item(Artifacts[i].icon).iconId});
        if (journey.secret)
        {
            const auto arts = secretArts(Stage(stage));
            gains_.push_back({Icon::Ultimate,Secrets[stage].name,
                std::format("祕傳  {}、{}   +50",Forms[id(arts[0])][2].name, Forms[id(arts[1])][2].name),exclusive});
        }
        for (int i = 0; i < id(Deed::Count); ++i)
        {
            if (!(journey.deeds & (1 << i))) continue;
            const auto& deed = Deeds[i];
            const auto& item = content.item(Relics[id(deed.treasure)].item);
            gains_.push_back({Icon::Ultimate,deed.name,
                std::format("解鎖珍寶  {}   +{}",item.name,DeedReward),exclusive,item.iconId});
        }
        if (reward_.newPage) gains_.push_back({Icon::Book,Pages[stage].name,"殘卷已尋回",context});
        const int collected = profile_.legacy.collected();
        const int previous = f.expedition.legacy.collected();
        for (const auto& pair : Pairings)
            if (!pair.unlocked(previous) && pair.unlocked(collected))
                gains_.push_back({Icon::Link, pair.name, std::format("混搭  {} ＋ {}",
                    Equipment[id(pair.first)].item, Equipment[id(pair.second)].item), exclusive});
        for (int i = 0; i < id(Gear::Count); ++i)
        {
            const int rank = journey.returned[i];
            if (!rank) continue;
            const bool trophy = f.record.finds.trophy.gear == Gear(i);
            gains_.push_back({Icon::Armor,gearName(content,{Gear(i),rank}),trophy ? "破卷帶回" : "已寄回藏兵庫",
                gradeTint(rank),content.item(Equipment[i].item).iconId});
        }
        for (int i = 0; i < id(Quest::Count); ++i)
        {
            if (!journey.advanced[i]) continue;
            const auto& chapter = profile_.legacy.stories[i];
            const auto& story = Quests[i];
            const auto detail = chapter.complete() ? std::format("解鎖特質  {}",Traits[id(story.teaches)].name) :
                std::format("完成第 {} 章",chapter.step);
            gains_.push_back({Icon::Flag,story.name,std::format("{}   +{}",detail,ChapterRewards[chapter.step-1]),positive});
        }
        for (int i = 0; i < id(Feat::Count); ++i)
        {
            if (!reward_.achieved[i]) continue;
            const auto& feat = Feats[i];
            const auto hero = heroReward(Feat(i));
            const int pts = feat.rewardInsight();
            gains_.push_back({feat.hidden() ? Icon::Ultimate : Icon::Victory, feat.name,
                hero == Hero::Count ? std::format("{}   +{}", feat.hidden() ? "秘錄" : "成就", pts)
                : std::format("解鎖 {}   +{}", Heroes[id(hero)].name, pts),
                feat.hidden() ? exclusive : gold});
        }
    }

    const OutcomeStyle style_ = outcomeStyle(game_.outcome());
    const double opened_ = Engine::getTicks();

    void drawTopmostOverlay() override
    {
        const double elapsed = Engine::getTicks() - opened_;
        if (game_.outcome() != Outcome::Retreat && elapsed < 260)
        {
            auto veil = style_.wash;
            veil.a = uint8_t(255 * (1 - elapsed / 260));
            fill({0, 0, 1280, 720}, veil);
        }
        drawHoverPreview();
    }
    void drawBackground() override
    {
        drawBackdrop();
        // Dim the painting before both acrylic panels sample it.
        Engine::getInstance()->fillColor(style_.wash, 0, 0, -1, -1);
    }

    void draw() override
    {
        const auto& f = game_.fight();
        const auto& run = f.expedition;
        const auto& record = f.record;
        const bool victory = game_.outcome() == Outcome::Victory;
        label(style_.title, 34, 94, 43, style_.accent);
        label(std::format("{}   ·   {}   ·   {}   ·   {} 級", Stages[id(run.stage)].name,
            Tiers[id(run.tier)].name, Heroes[id(run.hero)].name, f.player.level), 20, 298, 54, ink);
        label(std::format("卷號  {:08X}", run.seed), 17, 1004, 57, muted);
        panel(688, 110, 498, 468);
        label(std::format("存活 {}      擊破 {}      奇遇 {}", duration(record.seconds), record.kills, record.sites),
            20, 712, 133, ink);
        label(std::format("悟性   +{}", reward_.total()), 28, 712, 180, gold);
        label(std::format("累計持有   {}", profile_.insight), 17, 1003, 190, muted);
        label(std::format("歷練 +{}   成就 +{}   奇遇 +{}", reward_.base, reward_.bonus, reward_.journey.insight),
            15, 712, 223, muted, 237);
        symbol(Icon::Duel, {955, 219, 22, 22}, negative);
        label(std::format("強敵 {}",record.champions), 16, 983, 222, ink);
        symbol(Icon::Formation, {1060, 219, 22, 22}, context);
        label(std::format("試煉 {}",record.trials), 16, 1088, 222, ink);
        fill({711, 258, 449, 1}, line);
        label("此行收穫", 21, 712, 277, gold);
        if (pages() > 1) centered(std::format("{}/{}",page_+1,pages()),16,{1062,267,59,35},ink);
        for (int n = 0; n < Rows && page_*Rows+n < int(gains_.size()); ++n)
        {
            const auto& gain = gains_[page_*Rows+n];
            const int y = 311 + n*49;
            const UiRect icon{714,y+4,32,32};
            if (gain.itemIcon >= 0) drawImage("item",gain.itemIcon,icon);
            else symbol(gain.icon,UiGeometry::inset(icon,4),gain.tint);
            label(gain.title,17,759,y+11,gain.tint,156);
            const bool wrap = displayTextAdvance(gain.detail,16)>242;
            label(gain.detail,16,919,y+(wrap ? 0 : 12),ink,242,2,4);
        }
        if (gains_.empty())
        {
            label(victory ? "墨影散盡，天書又多了一頁你的傳說。" : "修煉根基或更換武學搭配，再闖一次。",
                18, 712, 328, muted, 431, 2);
            if (!victory) label("換卷後道路與駐地不變，天候與際遇不同。", 17, 712, 395, context);
        }
    }
};

std::uint32_t newSeed()
{
    const auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    return std::uint32_t(ChessRunRandom::rank(now, 0));
}
} // namespace

UiTask<> run(UiFlow& ui)
{
    Engine::getInstance()->setWindowTitle("群俠劫 SWARM");
#ifdef __EMSCRIPTEN__
    // SWARM goes straight to its loading screen and never opens TitleScene.
    EM_ASM({ Module._onFirstCanvasFrame?.(); });
#endif
    auto* audio = Audio::getInstance();
    audio->playMusic(HubMusic);
    auto profile = loadProfile(profilePath());
    if (!profile)
    {
        co_await showChessMessage(ui, "無法讀取群俠劫進度。\n原檔已保留，請檢查 swarm.json。", 22);
        co_return;
    }
    // The catalog is shared with chess. An expedition never starts or replaces a chess session.
    constexpr auto difficulty = Difficulty::Easy;
    auto& host = ChessApplicationSessionHost::instance();
    std::optional<Catalog> content;
    Techniques links;
    std::string trouble;
    {
        ScenePreloader::LoadQueue menu;
        menu.useCompactBattleArt();
        const auto roots = chessContentRootsForDataRoot(pathFromUtf8(GameUtil::PATH()));
        enqueueGameRules(menu, roots, difficulty, trouble);
        menu.add("群俠圖錄", [&](ScenePreloader::LoadQueue& loads) -> UiTask<> {
            if (!host.hasContentFor(difficulty))
            {
                trouble = contentLoadError("無法載入群俠與武學資料。", trouble);
                co_return;
            }
            try
            {
                content.emplace(*host.contentFor(difficulty));
                links = loadTechniques(roots.configRoot / "swarm_effects.yaml", *content);
                Assets::menu(loads, *content);
            }
            catch (const std::exception& error)
            {
                trouble = std::format("無法載入群俠劫圖錄與戰訣。\n{}", error.what());
            }
            co_return;
        });
        co_await ScenePreloader::finishLoading(ui, menu, "正在展開畫卷…", "選擇一位俠客，移動閃避，武學會自動施展。");
        if (!menu.complete()) co_return;
    }
    if (!trouble.empty())
    {
        co_await showChessMessage(ui, trouble, 22);
        co_return;
    }
    auto* engine = Engine::getInstance();
    const auto* display = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(engine->getWindow()));
    FrameBudget budget(display ? display->refresh_rate : 0, engine->softwareRenderer());
    Expedition start;
    Hub hub(*content, *profile, start);
    for (;;)
    {
        const auto action = co_await ui.run(hub);
        if (action == Action::Back) co_return;
        if (action == Action::Export || action == Action::Import)
        {
            auto preview = ui.openWithoutInput(hub);
            co_await transferProfile(ui, action, *profile, start);
            continue;
        }
        if (action == Action::Outfit || action == Action::Stories)
        {
            auto preview = ui.openWithoutInput(hub);
            auto candidate = *profile;
            const bool apply = action == Action::Outfit
                ? co_await editOutfit(ui, candidate.legacy, *content)
                : co_await chooseStory(ui, candidate.legacy, start.stage, *content);
            if (!apply || (candidate.legacy.worn == profile->legacy.worn &&
                candidate.legacy.tracked == profile->legacy.tracked)) continue;
            if (persist(candidate)) *profile = candidate;
            else co_await showChessMessage(ui, "無法儲存行裝或江湖帖的選擇。", 22);
            continue;
        }
        if (action == Action::Pages)
        {
            auto preview = ui.openWithoutInput(hub);
            PageBook book(*profile);
            const int choice = co_await ui.run(book);
            if (choice == -2 || choice == profile->equipped) continue;
            auto candidate = *profile;
            candidate.equipped = choice;
            if (persist(candidate)) *profile = candidate;
            else co_await showChessMessage(ui, "無法儲存殘卷選擇。", 22);
            continue;
        }
        if (action == Action::Train)
        {
            auto preview = ui.openWithoutInput(hub);
            Training training(*profile, *content);
            for (;;)
            {
                const int choice = co_await ui.run(training);
                if (choice < 0) break;
                auto candidate = *profile;
                const bool changed = choice < id(Perk::Count) ? candidate.train(Perk(choice)) :
                    candidate.changePressure(choice - id(Perk::Count));
                if (!changed) continue;
                if (persist(candidate)) *profile = candidate;
                else co_await showChessMessage(ui, "無法儲存進度，未扣除悟性。", 22);
            }
            continue;
        }
        if (action == Action::Changelog)
        {
            auto preview = ui.openWithoutInput(hub);
            ChangelogView changelog(loadChangelog());
            co_await ui.run(changelog);
            continue;
        }
        if (action == Action::Guide || action == Action::Feats)
        {
            auto preview = ui.openWithoutInput(hub);
            Journal journal(*profile, *content, action == Action::Guide);
            co_await ui.run(journal);
            continue;
        }

        start.pressure = profile->pressure;
        start.seed = newSeed();
        start.page = profile->selectedPage();
        audio->prefetchMusic(battlePlaylist(start).front().track);
        Assets assets;
        {
            auto preview = ui.openWithoutInput(hub);
            ScenePreloader::LoadQueue loads;
            assets.prepare(loads, *content, start);
            co_await ScenePreloader::finishLoading(ui, loads, "正在召集群俠…",
                std::format("{}。{}", Stages[id(start.stage)].danger, profile->legacy.owns(Artifact::Map) ?
                    stageMap(start.stage).hint : "依右上箭頭訪武學碑與蓮池，再回書案取圖。"));
            if (!loads.complete()) continue;
        }
        for (;;)
        {
            start.legacy = profile->legacy;
            start.studies = profile->studies();
            start.masteryCount = profile->achievedCount();
            Game game(start, profile->perks, *content, links);
            co_await play(ui, game, assets, budget);
            audio->playMusic(HubMusic);
            const auto reward = profile->settle(start, game.outcome(), game.fight().record);
            if (!persist(*profile))
                co_await showChessMessage(ui, "無法寫入群俠劫進度。\n本次所得將在下次結算或修煉時再次儲存。", 22);
            Results results(game, reward, *profile);
            const auto next = co_await ui.run(results);
            if (next == Next::Menu) break;
            if (next == Next::NewSeed) start.seed = newSeed();
        }
    }
}
} // namespace KysChess::Swarm
