#include "ChessBattleOverview.h"
#include "ChessProgressionPlan.h"
#include "UIRenderer.h"
#include "UiFlow.h"

#include "Audio.h"
#include "ChessBattleOverviewLayout.h"
#include "ChessSelectionScreen.h"
#include "ChessEftIds.h"
#include "BattleWugongVfx.h"
#include "BattleSceneRenderCommon.h"
#include "ChessGameSession.h"
#include "ChessGuiBattleFlow.h"
#include "ChessPreparedBattleAnalysis.h"
#include "ChessPresentationHelpers.h"
#include "ChessPvp.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "BiomeKit.h"
#include "PaperSky.h"
#include "ScenePreloader.h"
#include "SystemSettings.h"
#include "UiRegion.h"
#include "UiScreen.h"

#include <array>
#include <chrono>
#include <format>
#include <map>
#include <set>

#ifdef __EMSCRIPTEN__
EM_JS(int, begin_battle_prefetch, (), { return Module.kysLazyAssets.beginPrefetch(); });
EM_JS(void, confirm_battle_prefetch, (int encounter), { Module.kysLazyAssets.confirmPrefetch(encounter); });
EM_JS(void, prefetch_battle_file, (int encounter, const char* path), {
    Module.kysLazyAssets.prefetchFile(encounter, UTF8ToString(path));
});
EM_JS(void, end_battle_prefetch, (int encounter), { Module.kysLazyAssets.endPrefetch(encounter); });
#endif

namespace KysChess
{
namespace
{
using namespace ChessUiStyle;
namespace Layout = ChessBattleOverviewLayout;

using ScenePreloader::LoadProgress;
using ScenePreloader::LoadState;

std::string fightTextureGroup(int headId)
{
    return std::format("fight/fight{:03}", headId);
}

bool loadedAsset(const std::string& group, int id, UiRect frame)
{
    const auto* texture = TextureManager::getInstance()->findTexture(group, id);
    if (!texture || !texture->loaded || !texture->tex[0]) return false;
    asset(group, id, frame);
    return true;
}

void rightLabel(const std::string& text, int size, UiRect cell, Color color)
{
    Font::getInstance()->draw(text, size, cell.x + cell.w - 8 - displayTextAdvance(text, size), cell.y, color);
}

class BattleOverview : public UiScreen<int>
{
public:
    UiTask<void> load(UiFlow ui);
    int battleMusicId() const { return battleMusicId_; }
    BattleOverview(const ChessGameSession& session, bool startWhenReady, const BattleAssetPrefetch& prefetch)
        : session_(session), analysis_(analyzePreparedChessBattle(*session.state().preparedBattle,
              session.content(), session.state().options.battleFrameLimit, EffectDescriptionStyle::Full)),
          startRequested_(startWhenReady)
    {
        assert(analysis_.combatInitialized);
        setSize(1280, 720);
        for (const auto& unit : analysis_.units) teams_[unit.team].push_back(&unit);
        for (const auto& team : teams_) assert(team.size() <= Layout::maximumUnits);
        rowCount_ = std::max(1, static_cast<int>(std::max(teams_[0].size(), teams_[1].size())));
        for (int side = 0; side < 2; ++side)
        {
            const auto& learned = session.state().preparedBattle->obtainedNeigongIdsByTeam[side];
            for (const auto& skill : session.content().neigong())
            {
                if (!learned.contains(skill.magicId)) continue;
                neigongs_[side].push_back(&skill);
                if (!neigongNames_[side].empty()) neigongNames_[side] += "、";
                neigongNames_[side] += skill.name;
            }
        }
        prepareLoads(prefetch);
        onClick([this]
            {
                const auto* focused = focusedChild();
                if (usesKeyboardFocus() && focused && !focused->enabled()) return;
                if (tapAnywhereEnabled() && loads_.failedAsset().empty()) startRequested_ = true;
            });
    }

private:
    void draw() override
    {
        UIRenderer::getInstance()->fillColor(canvasScrim, 0, 0, 1280, 720);
        panel(16, 16, 1248, 52);
        label("戰前總覽", 24, 32, 29, gold, 180);
        label(analysis_.identity.chosenMapName, 18, 230, 33, muted, 500);
        label("開戰數值", Type::metadata, 1184, 34, context, 64);
        drawTeam(0);
        drawTeam(1);
        panel(16, 652, 1248, 60);
        // Reserve the bottom-left corner for web and mobile platform buttons.
        constexpr int statusX = 96;
        constexpr int statusWidth = 876;
        const bool failed = !loads_.failedAsset().empty();
        if (failed)
        {
            label("無法載入戰鬥資源", Type::pageTitle, statusX, 657, negative, statusWidth);
            label(loads_.failedAsset(), Type::metadata, statusX, 685, ink, statusWidth);
        }
        else if (!loads_.complete())
        {
            label(startRequested_ ? "資源就緒後將自動繼續" : "正在載入戰鬥", Type::pageTitle, statusX, 657, context, statusWidth);
            label(std::format("{} · 載入進度 {}%", loads_.currentLabel(),
                    static_cast<int>(loads_.fraction() * 100)),
                Type::metadata, statusX, 685, ink, statusWidth);
            UIRenderer::getInstance()->fillColor(activeFill, statusX, 705, statusWidth, 3);
            UIRenderer::getInstance()->fillColor(context, statusX, 705,
                static_cast<int>(statusWidth * loads_.fraction()), 3);
        }
        else
        {
            std::string hint = "點選棋子、裝備、羈絆或內功查看詳情";
            if (tapAnywhereEnabled()) hint += " · 點擊空白處繼續";
            label(hint, Type::body, statusX, 674, muted, statusWidth);
        }
        auto proceedState = proceed_->interaction();
        proceedState.primary = true;
        controlSurface(Layout::proceed, proceedState);
        const char* labelText = failed ? "重試載入"
            : startRequested_ && !loads_.complete() ? "等候資源就緒"
            : session_.state().options.positionSwapEnabled ? "進入佈陣" : "開始戰鬥";
        controlLabel(Layout::proceed, labelText, Type::sectionTitle, darkLabel);
        if (auto* focused = focusedChild(); focused && focused != proceed_ && focused->hasKeyboardFocus())
        {
            const auto frame = focused->bounds();
            UIRenderer::getInstance()->drawRoundedRect(focusLine, frame.x, frame.y, frame.w, frame.h, Spacing::controlCorner);
        }
    }

    void layout() override
    {
        if (proceed_) return;
        for (int side = 0; side < 2; ++side)
        {
            if (!neigongs_[side].empty())
            {
                neigongControls_[side] = &addControl(Layout::neigong(side), [this, side](UiFlow ui)
                    {
                        return showNeigong(ui, side);
                    });
            }
            for (int row = 0; row < teams_[side].size(); ++row)
            {
                const auto frame = Layout::row(side, row, rowCount_);
                addControl(frame, [this, side, row](UiFlow ui) { return showUnit(ui, side, row); });
                const auto& unit = *teams_[side][row];
                for (int slot = 0; slot < 2; ++slot)
                {
                    if ((slot == 0 ? unit.weaponItemId : unit.armorItemId) < 0) continue;
                    addControl(Layout::equipment(frame, slot), [this, side, row, slot](UiFlow ui)
                        {
                            return showUnit(ui, side, row, slot);
                        });
                }
            }
            const auto& combos = synergies(side);
            for (int i = 0; i < Layout::synergiesPerPage && i < combos.size(); ++i)
            {
                auto& control = addControl(Layout::synergy(side, i, rowCount_), [this, side, i](UiFlow ui) -> UiTask<void>
                    {
                        const auto source = comboSource(side);
                        const int index = synergyPage_[side] * Layout::synergiesPerPage + i;
                        co_await showChessComboOverview(ui, source, source.combos[index].comboId);
                    });
                synergyControls_[side].push_back(&control);
            }
            if (combos.size() > Layout::synergiesPerPage)
            {
                pagers_[side] = &addControl(Layout::synergyPager(side, rowCount_),
                    [this, side, count = combos.size()]
                    {
                        synergyPage_[side] = (synergyPage_[side] + 1)
                            % ((count + Layout::synergiesPerPage - 1) / Layout::synergiesPerPage);
                        const int start = synergyPage_[side] * Layout::synergiesPerPage;
                        for (int i = 0; i < synergyControls_[side].size(); ++i)
                            synergyControls_[side][i]->setVisible(start + i < count);
                    });
            }
        }
        proceed_ = &addControl(Layout::proceed, [this] {
            if (loads_.failedAsset().empty()) startRequested_ = true;
            else retryRequested_ = true;
        });
        proceed_->focus();
    }

    bool onNavigate(UiNavigation navigation) override
    {
        return navigateFocus(navigation);
    }

    const ChessGameSession& session_;
    ChessPreparedBattleAnalysis analysis_;
    int battleMusicId_ = -1;
    bool startRequested_{};
    bool retryRequested_{};
    std::array<std::vector<const ChessPreparedBattleUnitAnalysis*>, 2> teams_;
    int rowCount_{};
    std::array<std::vector<const NeigongDef*>, 2> neigongs_;
    std::array<std::string, 2> neigongNames_;
    std::array<UiRegion*, 2> neigongControls_{};
    std::array<int, 2> synergyPage_{};
    std::array<std::vector<UiRegion*>, 2> synergyControls_;
    std::array<UiRegion*, 2> pagers_{};
    ScenePreloader::LoadQueue loads_;
    UiRegion* proceed_{};

    UiRegion& addControl(UiRect frame, UiAction action)
    {
        auto& region = *addChild<UiRegion>();
        region.setFrame(frame);
        region.onClick(std::move(action));
        return region;
    }

    bool tapAnywhereEnabled() const { return SystemSettings::getInstance()->data().preBattleTapAnywhere; }

    const std::vector<ChessComboMetadata>& synergies(int side) const
    {
        return side == 0 ? analysis_.allySynergies : analysis_.enemySynergies;
    }

    const ComboDef& comboDefinition(int id) const
    {
        const auto& definitions = session_.content().combos();
        const auto definition = std::ranges::find(definitions, id, &ComboDef::id);
        assert(definition != definitions.end());
        return *definition;
    }

    void prepareLoads(const BattleAssetPrefetch& prefetch)
    {
        prefetch.confirm(analysis_.presentationAssets);
        std::set<std::pair<std::string, int>> portraits;
        std::set<std::string> groups;
        for (const auto& unit : analysis_.units)
        {
            portraits.emplace("head", unit.headId);
            if (unit.weaponItemId >= 0) portraits.emplace("item", unit.weaponItemId);
            if (unit.armorItemId >= 0) portraits.emplace("item", unit.armorItemId);
            groups.insert(fightTextureGroup(unit.headId));
        }
        for (int side = 0; side < 2; ++side)
        {
            for (const auto* skill : neigongs_[side]) portraits.emplace("item", skill->itemId);
            for (const auto& combo : synergies(side))
                portraits.emplace("chess-synergies", comboDefinition(combo.comboId).iconId);
        }
        for (const auto& [group, id] : portraits) textureLoad("棋子與裝備圖示", group, id);
        textureGroupLoad("介面圖示", "chess-preparation", ScenePreloader::LoadPolicy::Optional);
        textureGroupLoad("戰場雲層", "cloud", ScenePreloader::LoadPolicy::Optional);
        std::set<std::string> vfxGroups;
        vfxGroups.emplace(BattleCommonVfxGroup);
        std::set<int> effects{EFT_DEFAULT_WUGONG, EFT_SHIELD_BLAST_VFX, EFT_BLADE_PROJECTILE};
        effects.insert(analysis_.presentationAssets.visualEffectIds.begin(), analysis_.presentationAssets.visualEffectIds.end());
        for (const int id : effects) collectBattleVfxGroups(vfxGroups, id);
        prefetch.groups(vfxGroups);
        // Consume the same order as the bounded browser queue to release reservations promptly.
        for (const auto& path : groups) textureGroupLoad("棋子動作", path);
        for (const auto& path : vfxGroups) textureGroupLoad("武學特效", path);
        loads_.add("通用特效資料", [](bool) {
            battleCommonVfxClip(BattleCommonVfx::Block);
            return LoadProgress{1, 1};
        });
        for (int id : effects)
        {
            if (battleVfxPackageId(id) < 0) continue;
            loads_.add("武學特效資料", [id](bool) {
                battleWugongVfxProfile(id);
                return LoadProgress{1, 1};
            });
        }
        std::string skillNames;
        for (const auto& unit : analysis_.units) skillNames += unit.skillNames;
        BattleSceneRenderCommon::queueFloatingTextGlyphs(loads_, skillNames);
        const auto map = session_.content().battleMaps().find(analysis_.identity.chosenMapId);
        assert(map != session_.content().battleMaps().end());
        const int battlefield = session_.state().preparedBattle->layout == PreparedChessBattleLayout::PvpArena
            ? ChessPvpMapLayout::BattlefieldId : map->second.battlefieldId;
        const auto terrain = session_.content().battlefields().find(battlefield);
        assert(terrain != session_.content().battlefields().end());
        const bool fullMapEarthSupported = KysChess::supportsFullMapEarthCanvas(
            Engine::getInstance()->getMaxTextureSize(), GameUtil::isLegacyBrowser());
        const auto visualTheme = KysChess::chessBattleThemeForSession(session_.state(), session_.content());
        const auto kit = KysChess::resolveBattlefieldBiomeKit(terrain->second, visualTheme.biomeTheme).value();
        // Classic lighting scatters through these props, including after a mid-battle view switch.
        std::map<BiomeKitPack, std::set<int>> whiteMasks;
        for (const auto& cell : kit.cells)
            for (const auto ref : {cell.foregroundPrimary, cell.foregroundSecondary})
                if (ref.valid()) whiteMasks[ref.pack].insert(ref.spriteId);
        // Upload only the biome sprites referenced by this battlefield so shared biome atlas pages stay unsplit.
        auto referencedSprites = kit.collectReferencedSprites();
        for (const auto pack : kit.requiredPacks)
        {
            const std::string group(biomeKitTextureGroup(pack));
            prefetch.texture(group);
            const auto it = referencedSprites.find(pack);
            loads_.addTextureGroup("場景模組", group, ScenePreloader::LoadPolicy::Required,
                std::move(whiteMasks[pack]), it != referencedSprites.end() ? std::move(it->second) : std::set<int>{});
        }
        if (fullMapEarthSupported && SystemSettings::getInstance()->data().paperBattleView)
        {
            // Paper sky has a built-in gradient fallback if unavailable.
            prefetch.texture(PaperSky::PanoramaGroup, 0);
            textureLoad("戰場天空", PaperSky::PanoramaGroup, 0, ScenePreloader::LoadPolicy::Optional);
        }
        battleMusicId_ = session_.state().preparedBattle->kind == PreparedChessBattleKind::Standalone
            ? map->second.musicId
            : getRandomBattleMusic();
        Audio::getInstance()->prefetchMusic(battleMusicId_);
        for (const int id : analysis_.presentationAssets.attackSoundIds)
            audioLoad("攻擊音效", BattleAudio::Attack, id);
        for (const int id : analysis_.presentationAssets.impactSoundIds)
            audioLoad("武學音效", BattleAudio::Effect, id);
    }

    void textureLoad(
        const std::string& title, const std::string& group, int id,
        ScenePreloader::LoadPolicy policy = ScenePreloader::LoadPolicy::AllowMissing)
    {
        loads_.addTexture(title, group, id, policy);
    }

    void textureGroupLoad(
        const std::string& title, const std::string& path,
        ScenePreloader::LoadPolicy policy = ScenePreloader::LoadPolicy::AllowMissing)
    {
        loads_.addTextureGroup(title, path, policy);
    }

    void audioLoad(const std::string& title, BattleAudio kind, int id)
    {
        if (id < 0) return;
        loads_.add(title, [kind, id, title](bool retry) {
            const auto readiness = Audio::getInstance()->preloadBattleAudio(kind, id, retry);
            if (readiness == AssetReadiness::Loading) return LoadProgress{.state = LoadState::Waiting};
            if (readiness == AssetReadiness::Failed)
                return LoadProgress{.state = LoadState::Failed, .failedAsset = std::format("{} {}", title, id)};
            return LoadProgress{1, 1};
        });
    }

    void drawTeam(int side)
    {
        const auto frame = Layout::team(side);
        const int x = frame.x + 12;
        panel(frame.x, frame.y, frame.w, frame.h);
        label(std::format("{}　{}名", side == 0 ? "我方" : "敵方", teams_[side].size()),
            Type::sectionTitle, x, frame.y + 14, side == 0 ? positive : negative, 140);
        if (const auto* button = neigongControls_[side])
        {
            const auto area = button->bounds();
            controlSurface(area, button->interaction());
            asset("chess-preparation", iconId(Icon::Book), { area.x + 8, area.y + 6, 22, 22 }, false, gold);
            label("內功", Type::metadata, area.x + 36, area.y + 9, gold, 36);
            label(neigongNames_[side], Type::metadata, area.x + 80, area.y + 9, ink, area.w - 112);
            asset("chess-preparation", iconId(Icon::Right), { area.x + area.w - 24, area.y + 9, 16, 16 }, false, muted);
        }
        const std::array headers{ "棋子", "星", "生命", "攻擊", "防禦", "輕功", "裝備" };
        for (int column = 0; column < headers.size(); ++column)
        {
            const int tableColumn = column == headers.size() - 1 ? Layout::equipmentColumn : column + 1;
            const auto cell = Layout::columns.cell({ x, Layout::rowsTop - 24, 592, 20 }, tableColumn);
            if (tableColumn >= Layout::statColumnStart && tableColumn < Layout::statColumnEnd)
                rightLabel(headers[column], Type::metadata, cell, muted);
            else
                label(headers[column], Type::metadata, cell.x, cell.y, muted, cell.w);
        }
        auto& pointer = PointerInput::instance();
        const auto hovered = [&](UiRect area)
        {
            return isInputOwner() && !usesKeyboardFocus() && pointer.hasMouseHover()
                && area.contains(pointer.logicalPointerUiPosition());
        };
        for (int i = 0; i < static_cast<int>(teams_[side].size()); ++i)
        {
            const auto& unit = *teams_[side][i];
            const auto& stats = *unit.initializedCombatStats;
            const auto row = Layout::row(side, i, rowCount_);
            if (hovered(row)) panel(row.x, row.y, row.w, row.h, activeFill);
            else if (i % 2 == 0) panel(row.x, row.y, row.w, row.h, quietFill);
            const int portrait = std::min(42, row.h - 4);
            loadedAsset("head", unit.headId, { x, row.y + (row.h - portrait) / 2, portrait, portrait });
            const int textY = row.y + (row.h - Type::body) / 2;
            const auto name = Layout::columns.cell(row, 1);
            const auto star = Layout::columns.cell(row, 2);
            label(unit.name, Type::body, name.x, textY, chessPieceTierColor(unit.tier), name.w - 6);
            label(std::format("★{}", unit.star), Type::body, star.x, textY, gold, star.w - 4);
            const std::array values{ stats.maxHp, stats.attack, stats.defence, stats.speed };
            const std::array colors{ positive, ink, ink, context };
            for (int column = 0; column < values.size(); ++column)
            {
                auto cell = Layout::columns.cell(row, column + Layout::statColumnStart);
                cell.y = textY;
                rightLabel(std::to_string(values[column]), Type::body, cell, colors[column]);
            }
            for (int slot = 0; slot < 2; ++slot)
            {
                const int item = slot == 0 ? unit.weaponItemId : unit.armorItemId;
                if (item < 0) continue;
                const auto rect = Layout::equipment(row, slot);
                if (hovered(rect)) controlSurface(rect, { .hovered = true });
                if (!loadedAsset("item", item, rect))
                    asset("chess-preparation", iconId(slot == 0 ? Icon::Sword : Icon::Armor), rect, false, muted);
            }
        }
        const auto& combos = synergies(side);
        const int start = synergyPage_[side] * Layout::synergiesPerPage;
        for (int i = 0; i < Layout::synergiesPerPage && start + i < static_cast<int>(combos.size()); ++i)
        {
            const auto& combo = combos[start + i];
            const auto rect = Layout::synergy(side, i, rowCount_);
            const bool synHovered = hovered(rect);
            if (synHovered) controlSurface(rect, { .hovered = true });
            loadedAsset("chess-synergies", comboDefinition(combo.comboId).iconId, {rect.x + 2, rect.y + 3, 24, 24});
            const int threshold = combo.nextThresholdIndex >= 0 ? combo.nextThresholdIndex : static_cast<int>(combo.thresholds.size()) - 1;
            label(std::format("{}/{}", combo.effectiveCount, combo.thresholds[threshold].requiredCount), 15,
                rect.x + 28, rect.y + 7, synHovered ? gold : positive, 40);
        }
        if (const auto* pager = pagers_[side])
            controlButton(pager->bounds(), {}, Type::body, pager->interaction(), Icon::Right, ink, 18);
    }

    ChessComboBrowseData comboSource(int side) const
    {
        return {
            .content = &session_.content(),
            .combos = synergies(side),
            .units = analysis_.units,
            .team = side,
            .title = side == 0 ? "我方羈絆" : "敵方羈絆",
        };
    }

    UiTask<void> showUnit(UiFlow ui, int side, int row, std::optional<int> equipmentSlot = std::nullopt)
    {
        std::vector<ChessSelectionItem> items(1);
        items.front().character = buildChessBattleCharacterPresentation(session_.content(), *teams_[side][row], synergies(side));
        items.front().comboSource = [this, side] { return comboSource(side); };
        ChessSelectionScreen dialog("角色詳情", std::move(items));
        dialog.setCharacterDialog(usesKeyboardFocus(), equipmentSlot);
        co_await ui.run(dialog);
    }

    UiTask<void> showNeigong(UiFlow ui, int side)
    {
        std::vector<ChessSelectionItem> items;
        for (const auto* skill : neigongs_[side]) items.push_back(chessNeigongCard(*skill, true));
        ChessSelectionScreen list(side == 0 ? "我方內功" : "敵方內功", std::move(items));
        list.setBrowseOnly(true);
        co_await ui.run(list);
    }
};

UiTask<void> BattleOverview::load(UiFlow ui)
{
    co_await ui.nextDisplayFrame();
    while (!loads_.complete())
    {
        if (!loads_.failedAsset().empty() && !retryRequested_)
        {
            co_await ui.nextAnimationTick();
            continue;
        }
        ScenePreloader::advanceForFrame(loads_, retryRequested_);
        if (!loads_.complete()) co_await ui.nextAnimationTick();
    }
    while (!startRequested_ || !ui.ownsInput(*this) || actionRunning())
        co_await ui.nextAnimationTick();
    co_await complete(0);
}

}

BattleAssetPrefetch::BattleAssetPrefetch(const ChessGameSession& session)
{
#ifdef __EMSCRIPTEN__
    encounter_ = begin_battle_prefetch();
    const auto& roster = session.state().preparedBattle->units;
    for (const auto& unit : roster)
    {
        const auto& role = *session.content().role(unit.roleId);
        if (role.HeadID >= 0) texture("head", role.HeadID);
        if (unit.weaponItemId >= 0) texture("item", unit.weaponItemId);
        if (unit.armorItemId >= 0) texture("item", unit.armorItemId);
    }
    for (const auto& learned : session.state().preparedBattle->obtainedNeigongIdsByTeam)
        for (const auto& skill : session.content().neigong())
            if (learned.contains(skill.magicId)) texture("item", skill.itemId);
    texture("cloud");
    std::set<std::string> fighters;
    for (const auto& unit : roster)
    {
        const auto& role = *session.content().role(unit.roleId);
        if (role.HeadID >= 0) fighters.insert(fightTextureGroup(role.HeadID));
    }
    groups(fighters);
#endif
}

BattleAssetPrefetch::~BattleAssetPrefetch()
{
#ifdef __EMSCRIPTEN__
    end_battle_prefetch(encounter_);
#endif
}

void BattleAssetPrefetch::texture(const std::string& group, int id) const
{
#ifdef __EMSCRIPTEN__
    TextureManager::getInstance()->prefetchTexture(encounter_, group, id);
#endif
}

void BattleAssetPrefetch::confirm(const ChessPreparedBattleAssetIds& assets) const
{
#ifdef __EMSCRIPTEN__
    confirm_battle_prefetch(encounter_);
    // Transfer short clips while fighter sheets decode. The load queue still
    // owns sound decoding, failures and explicit retries.
    const auto sounds = [this](BattleAudio kind, const std::vector<int>& ids) {
        for (const int id : ids)
            if (id >= 0) prefetch_battle_file(encounter_, Audio::battleSoundPath(kind, id).c_str());
    };
    sounds(BattleAudio::Attack, assets.attackSoundIds);
    sounds(BattleAudio::Effect, assets.impactSoundIds);
#endif
}

void BattleAssetPrefetch::groups(const std::set<std::string>& groupPaths) const
{
#ifdef __EMSCRIPTEN__
    for (const auto& path : groupPaths) texture(path);
#endif
}

[[nodiscard]] UiTask<int> showChessBattleOverview(
    UiFlow& ui, const ChessGameSession& session, bool startWhenReady, const BattleAssetPrefetch* prefetch)
{
    std::optional<BattleAssetPrefetch> localPrefetch;
    if (!prefetch) prefetch = &localPrefetch.emplace(session);
    BattleOverview view(session, startWhenReady, *prefetch);
    co_await ui.run(view, view.load(ui));
    co_return view.battleMusicId();
}
}
