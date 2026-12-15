#include "TitleScene.h"
#include "Audio.h"
#include "Button.h"
#include "ChangelogView.h"
#include "ChessApplicationSessionHost.h"
#include "ChessBalance.h"
#include "ChessContentLoader.h"
#include "ChessGameContent.h"
#include "ChessModHook.h"
#include "ChessSelectionScreen.h"
#include "ChessTalentUi.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "Font.h"
#include "GameSave.h"
#include "GameUtil.h"
#include "InputBox.h"
#include "Menu.h"
#include "VisualRandom.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "SubScene.h"
#include "TextureManager.h"
#include "UIRenderer.h"
#include "UISave.h"
#include "UiFlow.h"
#include "FileUtil.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <set>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace
{

void drawTitleEmblem(float centerX)
{
    using namespace KysChess::ChessUiStyle;
    constexpr float centerY = 232.0f;
    constexpr float tau = 2.0f * std::numbers::pi_v<float>;
    constexpr double cycleMs = 18000.0;
    const float phase = static_cast<float>(std::fmod(Engine::getTicks(), cycleMs) / cycleMs) * tau;

    // All paths use logical coordinates scaled by the engine; no images or extra fonts are loaded.
    const auto stroke = [&](UiPoint a, UiPoint b, Color color, float width = 1.0f)
    {
        const float length = std::hypot(b.x - a.x, b.y - a.y);
        const float nx = -(b.y - a.y) / length * (width - 1.0f) * 0.5f;
        const float ny = (b.x - a.x) / length * (width - 1.0f) * 0.5f;
        UIRenderer::getInstance()->drawLine(color, { centerX + a.x + nx, centerY + a.y + ny },
            { centerX + b.x + nx, centerY + b.y + ny });
        if (width > 1.0f)
            UIRenderer::getInstance()->drawLine(color, { centerX + a.x - nx, centerY + a.y - ny },
                { centerX + b.x - nx, centerY + b.y - ny });
    };
    const auto path = [&](std::initializer_list<UiPoint> points, Color color, float width = 2.0f)
    {
        for (auto point = points.begin() + 1; point != points.end(); ++point)
            stroke(*(point - 1), *point, color, width);
    };
    const auto curve = [&](UiPoint a, UiPoint b, UiPoint c, UiPoint d, Color color, float width = 2.0f)
    {
        UiPoint previous = a;
        for (int i = 1; i <= 20; ++i)
        {
            const float t = i / 20.0f, u = 1.0f - t;
            const UiPoint next{ u * u * u * a.x + 3 * u * u * t * b.x + 3 * u * t * t * c.x + t * t * t * d.x,
                u * u * u * a.y + 3 * u * u * t * b.y + 3 * u * t * t * c.y + t * t * t * d.y };
            stroke(previous, next, color, width);
            previous = next;
        }
    };
    const auto arc = [&](float radius, float start, float sweep, Color color, bool tapered) {
        constexpr int segments = 72;
        UiPoint previous{ radius * std::cos(start), radius * std::sin(start) };
        for (int i = 1; i <= segments; ++i)
        {
            const float t = i / float(segments);
            const float angle = start + sweep * t;
            const UiPoint next{ radius * std::cos(angle), radius * std::sin(angle) };
            auto shade = color;
            if (tapered) shade.a = static_cast<uint8_t>(color.a * std::sin(t * std::numbers::pi_v<float>));
            stroke(previous, next, shade);
            previous = next;
        }
    };

    // Moon ring and slow-orbiting sword aura; fixed silhouette stays legible at every animation frame.
    arc(128, 0, tau, line, false);
    auto aura = gold;
    aura.a = 120;
    arc(122, phase, tau * 0.34f, aura, true);
    arc(136, -phase + tau * 0.5f, tau * 0.24f, aura, true);
    path({{-178, 0}, {-150, 0}}, line, 1);
    path({{150, 0}, {178, 0}}, line, 1);

    // Wuxia chess piece with a sword crest, tapered waist, and double-tiered base.
    path({{0, -112}, {-9, -88}, {-7, -55}, {7, -55}, {9, -88}, {0, -112}}, gold);
    path({{0, -96}, {0, -61}}, ink, 1);
    path({{-26, -62}, {-20, -54}, {20, -54}, {26, -62}}, gold);
    path({{-5, -53}, {-5, -38}, {5, -38}, {5, -53}}, gold);
    path({{-18, -37}, {18, -37}, {23, -28}, {-23, -28}, {-18, -37}}, gold);
    for (float side : {-1.0f, 1.0f})
    {
        curve({side * 23, -28}, {side * 45, -17}, {side * 28, -2}, {side * 22, 12}, gold);
        curve({side * 22, 12}, {side * 18, 34}, {side * 32, 57}, {side * 45, 72}, gold);
        curve({side * 16, 20}, {side * 15, 40}, {side * 22, 52}, {side * 29, 61}, line, 1);
    }
    path({{-22, 10}, {22, 10}}, gold);
    path({{-22, 17}, {22, 17}}, gold);
    path({{0, -13}, {-6, -4}, {0, 5}, {6, -4}, {0, -13}}, ink, 1);
    path({{-45, 72}, {45, 72}, {49, 81}, {-49, 81}, {-45, 72}}, gold);
    path({{-43, 81}, {-55, 94}, {-55, 102}, {55, 102}, {55, 94}, {43, 81}}, gold);
    path({{-46, 94}, {46, 94}}, gold, 1);

    // Sword tassel swaying gently in the wind, drawn with continuous curves instead of particles or sprites.
    const float breeze = std::sin(phase * 4) * 5.0f;
    auto silk = gold;
    silk.a = 165;
    curve({20, -54}, {45, -48}, {34 + breeze, -24}, {51 + breeze, -12}, silk, 1);
    curve({20, -54}, {40, -40}, {29 + breeze, -19}, {46 + breeze, -5}, silk, 1);
}

int fitTextSizeToWidth(const std::string& text, int maxWidth, int maxSize)
{
    const int textUnits = std::max(1, Font::getTextDrawSize(text));
    const int fittedSize = std::max(1, maxWidth * 2 / textUnits);
    return std::clamp(fittedSize, 1, maxSize);
}

int rightAlignTextX(const std::string& text, int textSize, int rightMargin, int uiWidth)
{
    return uiWidth - rightMargin - textSize * Font::getTextDrawSize(text) / 2;
}

ChangelogData loadChangelogData()
{
    const std::vector<std::string> candidates = {
        GameUtil::PATH() + "config/changelog.md",
        GameUtil::PATH() + "config/更新日志.md",
        "docs/更新日志.md",
        "../docs/更新日志.md",
    };

    for (const auto& path : candidates)
    {
        if (!FileUtil::fileExist(path))
        {
            continue;
        }
        if (auto content = FileUtil::readFileToString(path); !content.empty())
        {
            return parseChangelog(Font::getInstance()->S2T(content));
        }
    }
    return { .error = "找不到更新日誌。" };
}

struct ScopedTitleArtHide
{
    bool& flag;
    bool previous;

    explicit ScopedTitleArtHide(bool& flag) : flag(flag), previous(flag)
    {
        this->flag = true;
    }

    ~ScopedTitleArtHide()
    {
        flag = previous;
    }
};

[[nodiscard]] UiTask<void> showMessageBox(UiFlow& ui, const std::string& title, const std::string& message, SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_INFORMATION)
{
    (void)flags;
    co_await KysChess::showChessMessage(ui, title + "\n\n" + message);
}

void enqueueAssetFiles(
    ScenePreloader::LoadQueue& loads,
    const std::string& label,
    const std::vector<std::string>& files)
{
    for (const auto& path : files)
    {
        const auto initial = GameUtil::prepareAssetFile(path);
        if (initial == AssetReadiness::Ready || initial == AssetReadiness::Absent)
        {
            continue;
        }
        loads.add(label, [path](ScenePreloader::LoadQueue& queue) -> UiTask<void> {
            auto state = GameUtil::prepareAssetFile(path);
            while (state == AssetReadiness::Loading)
            {
                co_await UiLoop::current().nextAnimationTick();
                state = GameUtil::prepareAssetFile(path);
            }
            if (state == AssetReadiness::Failed) queue.fail(path);
        });
    }
}

struct NewGameWarmup
{
    KysChess::ChessContentRoots roots;
    ScenePreloader::AssetPrefetch prefetch;
    std::string subMapPath;
    std::optional<SubMapInfo> leiguMap;
    ScenePreloader::LoadQueue courtyardLoads;
    UiSignal dismissed;

    struct Selection
    {
        KysChess::Difficulty difficulty;
        KysChess::ChessTalentId talent;
    };

    NewGameWarmup()
        : roots(KysChess::chessContentRootsForDataRoot(GameUtil::PATH()))
        , subMapPath(KysChess::ChessContentLoader::subMapFile(roots))
    {
        for (const auto& path : KysChess::ChessContentLoader::commonPrefetchFiles(roots))
        {
            prefetch.file(path);
        }
        // Confirmation can beat the map download. Keep discovery in the
        // same queue as the sprites so an early waiter sees pending work.
        courtyardLoads.add("場景資料", [this](ScenePreloader::LoadQueue& loads) {
            return discoverCourtyard(loads);
        });
    }

    [[nodiscard]] UiTask<void> discoverCourtyard(ScenePreloader::LoadQueue& loads)
    {
        auto& ui = UiLoop::current();
        co_await ui.nextDisplayFrame();
        auto readiness = GameUtil::prepareAssetFile(subMapPath);
        while (readiness == AssetReadiness::Loading)
        {
            co_await ui.nextAnimationTick();
            readiness = GameUtil::prepareAssetFile(subMapPath);
        }
        if (readiness != AssetReadiness::Ready) co_return;
        auto loaded = loadSubMapData(GameUtil::PATH());
        if (!loaded) co_return;
        leiguMap = std::move(*loaded);
        SubScene::enqueueOpeningCourtyardPreload(loads, prefetch, *leiguMap);
        loads.flushAtlas();
    }

    [[nodiscard]] UiTask<void> warmTalents(
        const std::vector<KysChess::ChessTalentId>& availableTalents)
    {
        std::set<int> talentIds;
        for (const auto id : availableTalents)
        {
            talentIds.insert(static_cast<int>(id));
        }
        ScenePreloader::LoadQueue talentLoads;
        talentLoads.addTextureGroup("天賦圖示", "chess-talents",
            ScenePreloader::LoadPolicy::Optional, {}, std::move(talentIds));
        talentLoads.flushAtlas();
        co_await talentLoads.run();
    }

    static UiTask<void> prepareRules(KysChess::Difficulty difficulty, ScenePreloader::LoadQueue& loads)
    {
        auto& host = KysChess::ChessApplicationSessionHost::instance();
        co_await UiLoop::current().nextDisplayFrame();
        try
        {
            auto preparation = host.prepareContent(difficulty);
            std::size_t completed{};
            for (const auto& step : preparation.steps())
            {
                co_await ScenePreloader::LoadQueue::checkpoint();
                if (!step()) co_return;
                loads.report(++completed, preparation.steps().size() + 1);
            }
            co_await ScenePreloader::LoadQueue::checkpoint();
            if (auto content = preparation.finish()) host.cacheContent(std::move(*content));
        }
        catch (const boost::system::system_error&)
        {
            throw; // Preserve coroutine cancellation.
        }
        catch (const std::runtime_error& error)
        {
            LOG("初始化棋局資料失敗：{}\n", error.what());
        }
    }

    UiTask<int> selectTalent(UiFlow& ui, const KysChess::BalanceConfig& balance)
    {
        std::vector<KysChess::ChessSelectionItem> talents;
        for (const auto id : balance.availableTalents)
        {
            const auto presentation = KysChess::buildChessTalentPresentation(balance, id);
            KysChess::ChessSelectionItem card{
                .title = KysChess::chessTalentName(id),
                .image = { "chess-talents", static_cast<int>(id) },
                .talent = presentation,
            };
            talents.push_back(std::move(card));
        }
        KysChess::ChessSelectionScreen talentMenu("選擇棋手天賦", std::move(talents));
        talentMenu.setActionLabel("開始棋局");
        talentMenu.setTalentMode();
        talentMenu.setSelectedItem(static_cast<int>(std::ranges::find(balance.availableTalents, balance.defaultTalent)
                                                    - balance.availableTalents.begin()));
        co_return co_await ui.run(
            talentMenu,
            warmTalents(balance.availableTalents));
    }

    UiTask<std::optional<Selection>> choose(UiFlow& ui)
    {
        KysChess::ChessSelectionScreen diffMenu(
            "選擇難度",
            std::vector<KysChess::ChessSelectionItem>{
                { .title = "簡單",
                  .subtitle = "初入江湖",
                  .image = KysChess::chessSelectionIcon(KysChess::ChessUiStyle::Icon::Book),
                  .accent = KysChess::ChessUiStyle::positive,
                  .summary = "固定棋池，熟悉招募與羈絆" },
                { .title = "標準",
                  .subtitle = "行走江湖",
                  .image = KysChess::chessSelectionIcon(KysChess::ChessUiStyle::Icon::Formation),
                  .summary = "透過禁棋調整棋池，打造自己的陣容" },
                { .title = "困難",
                  .subtitle = "問鼎武林",
                  .image = KysChess::chessSelectionIcon(KysChess::ChessUiStyle::Icon::Mountain),
                  .accent = KysChess::ChessUiStyle::negative,
                  .summary = "更長的征途，更緊湊的金幣預算" },
            });
        diffMenu.setActionLabel("下一步");
        diffMenu.setShortChoiceMode();
        KysChess::Difficulty difficulty{ };
        KysChess::ChessTalentId talent{ };
        for (;;)
        {
            const int diff = co_await ui.run(diffMenu);
            if (diff < 0)
            {
                dismissed.notify();
                co_return std::nullopt;
            }
            difficulty = static_cast<KysChess::Difficulty>(diff);
            prefetch.file(KysChess::ChessContentLoader::difficultyPoolFile(roots, difficulty));
            {
                ScenePreloader::LoadQueue balanceLoads;
                enqueueAssetFiles(
                    balanceLoads,
                    "棋手天賦配置",
                    KysChess::ChessContentLoader::balanceConfigFiles(roots, difficulty));
                co_await ScenePreloader::finishLoading(ui, balanceLoads, "正在載入棋手天賦…");
            }
            const auto balance = KysChess::ChessApplicationSessionHost::instance().balanceFor(difficulty);
            if (!balance)
            {
                co_await showMessageBox(ui, "錯誤", "初始化棋局資料失敗");
                dismissed.notify();
                co_return std::nullopt;
            }
            ScenePreloader::LoadQueue rules;
            if (!KysChess::ChessApplicationSessionHost::instance().hasContentFor(difficulty))
            {
                enqueueAssetFiles(rules, "棋局資料", KysChess::ChessContentLoader::contentFiles(roots, difficulty));
                rules.add("棋局規則", [difficulty](ScenePreloader::LoadQueue& loads) {
                    return prepareRules(difficulty, loads);
                });
            }

            // Confirmation waits for this same producer. Only going back cancels it.
            UiSignal back;
            auto decide = [&]() -> UiTask<int> {
                int selected{};
                if (balance->availableTalents.size() > 1)
                    selected = co_await selectTalent(ui, *balance);
                if (selected < 0)
                {
                    back.notify();
                    co_return selected;
                }
                prefetch.confirm();
                Engine::getInstance()->gameControllerRumble(50, 50, 500);
                co_await ScenePreloader::waitForLoading(ui, rules, "正在建立棋局…");
                co_return selected;
            };
            auto [background, selected] = co_await boost::cobalt::join(
                boost::cobalt::left_race(back.wait(), rules.run()), decide());
            if (selected < 0) continue;
            if (!KysChess::ChessApplicationSessionHost::instance().hasContentFor(difficulty))
            {
                co_await showMessageBox(ui, "錯誤", "初始化棋局資料失敗");
                dismissed.notify();
                co_return std::nullopt;
            }
            talent = balance->availableTalents[selected];
            break;
        }

        if (!leiguMap)
        {
            ScenePreloader::LoadQueue map;
            enqueueAssetFiles(map, "場景資料", {subMapPath});
            co_await ScenePreloader::finishLoading(ui, map, "正在載入場景…");
        }
        co_await ScenePreloader::waitForLoading(ui, courtyardLoads, "正在載入場景…");
        co_return Selection{difficulty, talent};
    }

    UiTask<std::optional<Selection>> run(UiFlow& ui)
    {
        auto [background, selection] = co_await boost::cobalt::join(
            boost::cobalt::left_race(dismissed.wait(), courtyardLoads.run()), choose(ui));
        co_return selection;
    }
};

}    // namespace

TitleScene::TitleScene()
{
    setBackgroundPolicy(UiBackground::None);
}

void TitleScene::drawBackground()
{
    auto engine = Engine::getInstance();
    int w = engine->getUIWidth();
    int h = engine->getUIHeight();
    UIRenderer::getInstance()->fillColor({ 18, 17, 16, 255 }, 0, 0, w, h);
    if (hide_title_art_for_external_save_)
    {
        return;
    }

    drawTitleEmblem(w * 0.5f);

    int titleSize = 48;
    int titleW = 5 * titleSize;    // 5 CJK chars, each = titleSize width
    int titleX = (w - titleW) / 2;
    int titleY = 386;
    Font::getInstance()->draw("金群自走棋", titleSize, titleX, titleY, KysChess::ChessUiStyle::gold, 255);
    UIRenderer::getInstance()->fillColor(KysChess::ChessUiStyle::line, 120, 504, w - 240, 1);

    const std::string qqGroupText = "QQ群910723737";
    const int qqGroupSize = fitTextSizeToWidth(qqGroupText, w - 20, 18);
    const int qqGroupX = rightAlignTextX(qqGroupText, qqGroupSize, 10, w);
    Font::getInstance()->draw(qqGroupText, qqGroupSize, qqGroupX, h - 30, { 150, 150, 150, 255 }, 255);

    // Version string below title
    Font::getInstance()->draw(GameUtil::VERSION(), 20, 10, h - 30, { 150, 150, 150, 255 }, 255);
}

namespace
{
UiTask<void> playGame(UiFlow& ui)
{
    UiScopeExit restoreMusic([] { Audio::getInstance()->playMusic(16); });
    SubScene location;
    auto gameUi = ui.gameFlow(location);
    co_await gameUi.runGame(location.run(gameUi));
}
}    //namespace

UiTask<void> TitleScene::act(UiFlow& ui, Action action)
{
    auto& view = *this;
    if (action == Action::ContinueAutoSave)
    {
        if (co_await loadGame(ui, Save::AutoSlot))
        {
            co_await playGame(ui);
        }
        co_return;
    }
    if (action == Action::NewGame)
    {
        // Difficulty selection before entering the game
        ScopedTitleArtHide hideTitleArt(view.hide_title_art_for_external_save_);
        bool prepared{ };
        {
            NewGameWarmup warmup;
            const auto selection = co_await warmup.run(ui);
            if (!selection) co_return;
            const auto [difficulty, talent] = *selection;
            prepared = warmup.leiguMap
                ? Save::getInstance()->prepareChessMode(std::move(*warmup.leiguMap))
                : Save::getInstance()->prepareChessMode();
            if (prepared)
            {
                try
                {
                    KysChess::ChessModHook::startNewGame(difficulty, talent);
                }
                catch (const std::runtime_error& error)
                {
                    LOG("初始化棋局資料失敗：{}\n", error.what());
                    prepared = false;
                }
            }
        }
        if (!prepared)
        {
            co_await showMessageBox(ui, "錯誤", "初始化棋局資料失敗");
            co_return;
        }
        co_await playGame(ui);
    }
    if (action == Action::LoadSave)
    {
        ScopedTitleArtHide hideTitleArt(view.hide_title_art_for_external_save_);
        UISave loadMenu(UISave::Mode::Load);
        if (co_await ui.run(loadMenu) >= 0)
        {
            co_await playGame(ui);
        }
    }
    if (action == Action::Changelog)
    {
        ChangelogView changelog(loadChangelogData());
        co_await ui.run(changelog);
    }
    if (action == Action::Quit)
    {
        ui.requestShutdown();
        co_return;    // Let the application boundary shut down the session.
        // exit(0);    // Force exit; otherwise Android may not terminate cleanly
    }
}

UiTask<void> TitleScene::run(UiFlow& ui)
{
    auto& view = *this;
    auto presentation = ui.open(view);
    co_await presentation.presented();
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module._onFirstCanvasFrame?.(); });
#endif
    Audio::getInstance()->playMusic(16);

    ScenePreloader::LoadQueue uiLoads;
    // The roadmap, synergy and status views request their own art on first use.
    uiLoads.addTextureGroup("操作圖示", "chess-preparation", ScenePreloader::LoadPolicy::Optional);
    uiLoads.flushAtlas();
    co_await boost::cobalt::join(runMenu(ui, uiLoads), uiLoads.run());
}

UiTask<void> TitleScene::runMenu(UiFlow& ui, ScenePreloader::LoadQueue& uiLoads)
{
    std::optional<Action> focusedAction;
    for (;;)
    {
        const bool hasAutoSave = Save::getInstance()->checkSaveFileExist(Save::AutoSlot);
        struct MenuEntry
        {
            std::string label;
            Action action;
            KysChess::ChessUiStyle::Icon icon;
        };
        std::vector<MenuEntry> hero;
        if (hasAutoSave)
        {
            hero.push_back({ "繼續棋局", Action::ContinueAutoSave, KysChess::ChessUiStyle::Icon::Play });
        }
        hero.push_back({ "開始新局", Action::NewGame, KysChess::ChessUiStyle::Icon::Formation });
        hero.push_back({ "載入進度", Action::LoadSave, KysChess::ChessUiStyle::Icon::Load });
#ifndef __EMSCRIPTEN__
        hero.push_back({ "離開遊戲", Action::Quit, KysChess::ChessUiStyle::Icon::Close });
#endif
        std::vector<std::string> labels;
        std::vector<Action> actions;
        for (const auto& entry : hero)
        {
            labels.push_back(entry.label);
            actions.push_back(entry.action);
        }
        labels.push_back("更新日誌");
        actions.push_back(Action::Changelog);

        MenuText menu(std::move(labels));
        menu.setPosition(0, 0);
        constexpr int buttonWidth = 200;
        constexpr int buttonGap = 20;
        const int heroCount = static_cast<int>(hero.size());
        const int totalWidth = heroCount * buttonWidth + (heroCount - 1) * buttonGap;
        const int startX = (Engine::getInstance()->getUIWidth() - totalWidth) / 2;
        for (int i = 0; i < heroCount; ++i)
        {
            auto* btn = static_cast<Button*>(menu.getChild(i));
            btn->setFlatStyle(buttonWidth, 56)
                .setFlatIcon(hero[i].icon)
                .setFlatPrimary(i == 0)
                .setPosition(startX + i * (buttonWidth + buttonGap), 520);
        }
        const int versionWidth = Font::getTextDrawSize(GameUtil::VERSION()) * 20 / 2;
        auto* changelogBtn = static_cast<Button*>(menu.getChild(heroCount));
        changelogBtn->setFontSize(16)
            .setFlatStyle(96, 30)
            .setPosition(10 + versionWidth + 16, Engine::getInstance()->getUIHeight() - 35);

        if (focusedAction)
        {
            const auto found = std::ranges::find(actions, *focusedAction);
            if (found != actions.end())
            {
                menu.focusChild(static_cast<int>(found - actions.begin()));
            }
        }

        const int choice = co_await ui.run(menu);
        if (choice >= 0 && choice < static_cast<int>(actions.size()))
        {
            focusedAction = actions[choice];
            if (*focusedAction != Action::Quit && *focusedAction != Action::Changelog)
            {
                co_await ScenePreloader::waitForLoading(ui, uiLoads, "正在載入介面…");
#ifdef __EMSCRIPTEN__
                EM_ASM({ Module.kysSpriteDecoder?.enableParallelism(); });
#endif
            }
            co_await act(ui, actions[choice]);
        }
    }
}
