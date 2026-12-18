#include "SubScene.h"
#include "Audio.h"
#include "ChessApplicationSessionHost.h"
#include "ChessGameSession.h"
#include "ChessModHook.h"
#include "ChessProgressionPlan.h"
#include "ChessSubSceneCatalog.h"
#include "ChessUiCommon.h"
#include "ChessUiStyle.h"
#include "GameUtil.h"
#include "Save.h"
#include "ScenePreloader.h"
#include "TextureManager.h"
#include "UiFlow.h"
#include "Weather.h"
#include <algorithm>
#include <format>
#include <set>
#include <vector>

SubScene::SubScene()
{
    COORD_COUNT = SubMapInfo::gridSize;
    const UiAction console = [](UiFlow ui)
    {
        return openConsole(std::move(ui));
    };
    onShortcut(K_TAB, console);
    onShortcut(GAMEPAD_BUTTON_BACK, console);
    const UiAction quickMenu = [this](UiFlow ui) -> UiTask<void>
    {
        co_await openQuickChessMenu(ui);
    };
    onContextMenu(quickMenu);
    onDismiss(quickMenu);
    onShortcut(K_Q, quickMenu);
    onShortcut(GAMEPAD_BUTTON_START, quickMenu);
    onClick(
            [this](UiFlow ui)
            {
                return interact(std::move(ui));
            });
    onOpen(
        [this](UiFlow ui)
        {
            return initialize(std::move(ui));
        });
    chess_mod_ = std::make_unique<KysChess::ChessMod>(KysChess::applicationChessSession());
    restoreFromSave();
}

SubScene::~SubScene() = default;

void SubScene::restoreFromSave()
{
    const auto& scene = Save::getInstance()->scene;
    submap_id_ = scene.inSubMap;
    setManViewPosition(scene.subMapX, scene.subMapY);
    setTowards(scene.faceTowards);
    way_que_.clear();
    walk_target_.reset();
    setMouseEventPoint(-1, -1);
    step_ = heldWalkTicks_ = 0;
    walkTimer_ = {};
    applied_hub_fight_ = -1;
    Audio::getInstance()->playMusic(KysChess::getRandomChessMusic());
    syncChessHubScene();
}

void SubScene::syncChessHubScene()
{
    const auto& session = KysChess::applicationChessSession();
    const auto roadmap = KysChess::buildChessProgressionRoadmap(session.state(), session.content());
    const auto* nextNode = roadmap.currentNode();
    const auto desiredTheme = nextNode ? nextNode->theme : KysChess::ChessStageThemeId::LeiguSpring;
    const auto& themeInfo = KysChess::chessStageThemeInfo(desiredTheme);
    const int desiredSubMapId = themeInfo.hubSubMapId;
    if (desiredSubMapId == submap_id_
        && applied_hub_fight_ == session.state().fight
        && applied_hub_complete_ == roadmap.campaignComplete
        && applied_hub_theme_ == desiredTheme)
    {
        return;
    }

    const bool switchedHub = (desiredSubMapId != submap_id_);
    submap_id_ = desiredSubMapId;
    applied_hub_fight_ = session.state().fight;
    applied_hub_complete_ = roadmap.campaignComplete;
    applied_hub_theme_ = desiredTheme;

    if (KysChess::isCustomChessHubSubMap(submap_id_))
    {
        submap_info_ = nullptr;
        biome_kit_plan_ = KysChess::buildCustomChessHubPlan(submap_id_);
    }
    else
    {
        submap_info_ = &Save::getInstance()->leiguMap();
        assert(submap_info_->id == submap_id_);
        biome_kit_plan_ = KysChess::resolveSubMapBiomeKit(
            submap_id_, submap_info_->ground, submap_info_->buildings, submap_info_->decorations).value();
    }

    KysChess::applyChessHubOverlays(biome_kit_plan_, submap_id_, nextNode, roadmap.campaignComplete);
    const bool milestone = nextNode && (nextNode->isMilestone || nextNode->isFinal) && !roadmap.campaignComplete;
    atmosphere_.configureSubMap(submap_id_, themeInfo.battleBiomeTheme, milestone);
    if (switchedHub)
    {
        const auto* hub = KysChess::findChessHubScene(submap_id_);
        setManViewPosition(hub->spawnPos.x, hub->spawnPos.y);
        setTowards(Towards_RightUp);
        way_que_.clear();
        walk_target_.reset();
        setMouseEventPoint(-1, -1);
    }
}

UiTask<void> SubScene::advanceChessHub(UiFlow& ui, Texture* battlefield)
{
    const int previous = submap_id_;
    syncChessHubScene();
    if (submap_id_ == previous) co_return;

    ScenePreloader::LoadQueue loads;
    enqueueCurrentSceneAssets(loads);
    const auto venue = KysChess::chessStageThemeInfo(applied_hub_theme_).venueName;
    co_await ScenePreloader::finishTravel(ui, loads, std::format("前往{}…", venue), battlefield);
}

void SubScene::enqueueScenePreload(ScenePreloader::LoadQueue& loads, const KysChess::BiomeKitScenePlan& plan,
    const SubMapInfo* map, const ScenePreloader::AssetPrefetch* prefetch)
{
    // The actual scene validates its final sprite set, including progression overlays.
    const auto policy = prefetch ? ScenePreloader::LoadPolicy::Optional : ScenePreloader::LoadPolicy::Required;
    auto sprites = collectSubMapSprites(plan, map);
    for (auto& [pack, ids] : sprites)
    {
        const auto group = KysChess::biomeKitTextureGroup(pack);
        if (prefetch) prefetch->texture(group);
        loads.addTextureGroup("場景模組", group, policy, {}, std::move(ids));
    }
    std::set<int> frames;
    for (int id = 0; id < Towards_None * MAN_PIC_COUNT; ++id) frames.insert(id);
    if (prefetch) prefetch->texture(walkGroup);
    loads.addTextureGroup("人物行走", walkGroup, policy, {}, std::move(frames));
}

void SubScene::enqueueOpeningCourtyardPreload(ScenePreloader::LoadQueue& loads,
    const ScenePreloader::AssetPrefetch& prefetch, const SubMapInfo& leiguMap)
{
    const auto plan = KysChess::resolveSubMapBiomeKit(
        leiguMap.id, leiguMap.ground, leiguMap.buildings, leiguMap.decorations);
    if (!plan) return;
    enqueueScenePreload(loads, *plan, &leiguMap, &prefetch);
    prefetch.texture("head", KysChess::kIntroPortraitHeadId);
    loads.addTexture("對話頭像", "head", KysChess::kIntroPortraitHeadId, ScenePreloader::LoadPolicy::Optional);
}

void SubScene::enqueueCurrentSceneAssets(ScenePreloader::LoadQueue& loads) const
{
    enqueueScenePreload(loads, biome_kit_plan_, submap_info_);
    loads.flushAtlas();
}

UiTask<void> SubScene::preloadAssets(UiFlow& ui)
{
    ScenePreloader::LoadQueue loads;
    enqueueCurrentSceneAssets(loads);
    // Retain the underlying scene until the new ground can be drawn.
    setBackgroundPolicy(UiBackground::SceneOnly);
    UiScopeExit restore([this] { setBackgroundPolicy(UiBackground::None); });
    co_await ScenePreloader::finishLoading(ui, loads, "正在載入場景…");
}

void SubScene::drawBackground()
{
    auto* textures = TextureManager::getInstance();
    const bool preview = backgroundPolicy() == UiBackground::SceneOnly;
    auto published = [textures](const std::string& group, int id) -> TextureWarpper* {
        auto* texture = textures->findTexture(group, id);
        return texture && texture->getTexture() && !texture->isUploadPending() ? texture : nullptr;
    };
    auto resolveKitTexture = [&](const KysChess::BiomeKitSpriteRef& ref) -> TextureWarpper* {
        if (!ref.valid())
        {
            return nullptr;
        }
        const auto& group = KysChess::biomeKitTextureGroup(ref.pack);
        if (preview) return published(group, ref.spriteId);
        if (textures->prepareTexture(group, ref.spriteId) != TextureManager::Availability::Ready)
        {
            return nullptr;
        }
        auto* tex = textures->getTexture(group, ref.spriteId);
        if (!tex || !tex->hasImage
            || textures->prepareTexture(*tex) != TextureManager::Availability::Ready)
        {
            return nullptr;
        }
        tex->load();
        return tex->getTexture() ? tex : nullptr;
    };
    if (preview && !resolveKitTexture(biome_kit_plan_.at(view_x_, view_y_).ground)) return;
    Engine::getInstance()->setRenderTarget("scene");
    int sceneW{}, sceneH{};
    Engine::getInstance()->getUISize(sceneW, sceneH);
    Engine::getInstance()->fillColor({ 0, 0, 0, 255 }, 0, 0, sceneW, sceneH);

    auto renderKitSprite = [&](TextureWarpper* tex, int sx, int sy, const TextureManager::RenderInfo& baseInfo) {
        TextureManager::RenderInfo info = baseInfo;
        info.zoom_x *= KysChess::kBiomeKitSpriteScale;
        info.zoom_y *= KysChess::kBiomeKitSpriteScale;
        textures->renderTexture(tex, sx, sy, info);
    };

    const double atmosphereTimeSec = Engine::atmosphereTicks() * 0.001;
    const double animTimeSec = static_cast<double>(Engine::getInstance()->presentedTicks()) * 0.001;
    const Rect atmosBaseRect{
        (-view_y_ + view_x_ + COORD_COUNT) * TILE_W - render_center_x_ - x_,
        (view_y_ + view_x_) * TILE_H - render_center_y_ - y_,
        sceneW,
        sceneH,
    };
    const Rect atmosDstRect{ 0, 0, sceneW, sceneH };
    const auto* hub = KysChess::findChessHubScene(submap_id_);
    auto isHostSprite = [](KysChess::BiomeKitSpriteRef ref) {
        return ref.pack == KysChess::BiomeKitPack::MountainSect && ref.spriteId == KysChess::SectKitSprite::kSuXinghe;
    };

    auto eventSprite = [&](int x, int y) {
        const auto* event = submap_info_ ? submap_info_->eventAt(x, y) : nullptr;
        return event ? event->sprite : KysChess::BiomeKitSpriteRef{};
    };
    auto replacesBuilding = [&](KysChess::BiomeKitSpriteRef ref, int x, int y) {
        if (!ref.valid()) return false;
        const int tile = submap_info_->buildings[SubMapInfo::index(x, y)] / 2;
        return tile == 1233 || tile == 1234;
    };
    auto* walkTexture = preview ? published(walkGroup, calManPic()) : textures->getTexture(walkGroup, calManPic());
    {
        auto* engine = Engine::getInstance();
        const TextureManager::RenderInfo groundInfo{};
        Texture* groundPage{};
        auto flushGround = [&] {
            if (ground_indices_.empty()) return;
            engine->setColor(groundPage, {255, 255, 255, 255});
            engine->renderTexturedGeometry(groundPage, ground_vertices_, ground_indices_);
            ground_vertices_.clear();
            ground_indices_.clear();
        };
        auto drawGroundSprite = [&](TextureWarpper* tex, int sx, int sy, Color tint = {255, 255, 255, 255}) {
            if (!tex) return;
            if (tex->count > 1)
            {
                flushGround();
                TextureManager::RenderInfo info = groundInfo;
                info.c = tint;
                renderKitSprite(tex, sx, sy, info);
                return;
            }
            const int left = sx - tex->dx, top = sy - tex->dy;
            const int tileW = int(tex->w * KysChess::kBiomeKitSpriteScale);
            const int tileH = int(tex->h * KysChess::kBiomeKitSpriteScale);
            if (left >= sceneW || top >= sceneH || left + tileW <= 0 || top + tileH <= 0) return;
            if (tex->getTexture() != groundPage)
            {
                flushGround();
                groundPage = tex->getTexture();
            }
            const auto src = tex->sourceRect();
            const float x0 = static_cast<float>(left), y0 = static_cast<float>(top);
            const float x1 = x0 + tileW, y1 = y0 + tileH;
            const float invW = 1.0f / static_cast<float>(groundPage->w);
            const float invH = 1.0f / static_cast<float>(groundPage->h);
            const float u0 = src.x * invW, v0 = src.y * invH;
            const float u1 = (src.x + src.w) * invW, v1 = (src.y + src.h) * invH;
            const SDL_FColor fc{tint.r / 255.f, tint.g / 255.f, tint.b / 255.f, tint.a / 255.f};
            const int base = static_cast<int>(ground_vertices_.size());
            ground_vertices_.insert(ground_vertices_.end(), {
                {{x0, y0}, fc, {u0, v0}}, {{x1, y0}, fc, {u1, v0}},
                {{x1, y1}, fc, {u1, v1}}, {{x0, y1}, fc, {u0, v1}}
            });
            ground_indices_.insert(ground_indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        };
        const int rate = TILE_W / 18;
        for (int sum = -view_sum_region_; sum <= view_sum_region_ + 20; sum++)
        {
            for (int i = -view_width_region_; i <= view_width_region_; i++)
            {
                const int ix = view_x_ + i + (sum / 2);
                const int iy = view_y_ - i + (sum - sum / 2);
                auto p = getPositionOnRender(ix, iy, view_x_, view_y_);
                p.x += x_;
                p.y += y_;
                if (isOutLine(ix, iy))
                {
                    drawGroundSprite(resolveKitTexture(biome_kit_plan_.extendedGround(ix, iy)), p.x, p.y);
                    drawGroundSprite(resolveKitTexture(biome_kit_plan_.extendedTrail(ix, iy)), p.x, p.y);
                    continue;
                }
                const int bh = submap_info_ ? submap_info_->buildingHeight(ix, iy) * rate : 0;
                const int groundY = (bh > 2) ? (p.y - bh) : p.y;
                const auto& cell = biome_kit_plan_.at(ix, iy);
                if (auto* gTex = resolveKitTexture(cell.ground))
                {
                    if (bh > 2)
                    {
                        // Continue the forest floor beneath the elevated cabin deck.
                        drawGroundSprite(resolveKitTexture(KysChess::bambooGround(ix, iy)), p.x, p.y);
                        drawGroundSprite(gTex, p.x, p.y - 2, { 56, 48, 42, 255 });
                        drawGroundSprite(gTex, p.x, p.y - (bh / 2) - 1, { 76, 66, 58, 255 });
                    }
                    drawGroundSprite(gTex, p.x, groundY);
                    drawGroundSprite(resolveKitTexture(cell.groundOverlay), p.x, groundY);
                    drawGroundSprite(resolveKitTexture(cell.groundSecondaryOverlay), p.x, groundY);
                }
            }
        }
        flushGround();
        shadow_casters_.clear();
        auto appendSubCaster = [&](TextureWarpper* tex, int footX, int footY, float scale, std::optional<int> phase,
            float opacity, bool actor) {
            if (!tex || opacity <= 0) return;
            tex->load();
            const int frameIdx = phase
                ? TextureManager::cyclicFrameIndex(*tex, animTimeSec, *phase)
                : 0;
            auto* rawTex = tex->getTexture(frameIdx);
            if (!rawTex) return;
            const Rect src = tex->sourceRect(frameIdx);
            shadow_casters_.push_back(KysChess::BattleAtmosphere::makeClassicSilhouetteCaster(
                rawTex,
                SDL_Rect{ src.x, src.y, src.w, src.h },
                static_cast<float>(src.w),
                static_cast<float>(src.h),
                static_cast<float>(tex->dx),
                static_cast<float>(tex->dy),
                static_cast<float>(footX),
                static_cast<float>(footY),
                scale / tex->pixelsPerUnit,
                opacity,
                tex->shadowFootprint(frameIdx),
                actor ? KysChess::BattleFootContact{0, 17.6f, 1, .16f} : KysChess::BattleFootContact{}));
        };
        for (int sum = -view_sum_region_ - 4; sum <= view_sum_region_ + 20; sum++)
        {
            for (int i = -view_width_region_ - 2; i <= view_width_region_ + 2; i++)
            {
                const int ix = view_x_ + i + (sum / 2);
                const int iy = view_y_ - i + (sum - sum / 2);
                if (isOutLine(ix, iy))
                {
                    continue;
                }
                auto p = getPositionOnRender(ix, iy, view_x_, view_y_);
                p.x += x_;
                p.y += y_;
                const int bh = submap_info_ ? submap_info_->buildingHeight(ix, iy) * rate : 0;
                const int footY = p.y - bh;
                const int animPhase = ix * 3 + iy * 5;
                const auto eventKitRef = eventSprite(ix, iy);
                const auto& cell = biome_kit_plan_.at(ix, iy);
                if (!replacesBuilding(eventKitRef, ix, iy))
                {
                    for (const auto ref : { cell.foregroundPrimary, cell.foregroundSecondary })
                    {
                        const float opacity = atmosphere_.silhouetteOpacity(ref);
                        if (opacity == 0) continue;
                        appendSubCaster(
                            resolveKitTexture(ref), p.x, footY, KysChess::kBiomeKitSpriteScale, animPhase, opacity, isHostSprite(ref));
                    }
                }
                if (ix == man_x_ && iy == man_y_)
                {
                    appendSubCaster(walkTexture, p.x, footY, 1.0f, std::nullopt, 1.0f, true);
                }
                if (auto* kitEventTex = resolveKitTexture(eventKitRef))
                {
                    appendSubCaster(kitEventTex, p.x, footY, KysChess::kBiomeKitSpriteScale, animPhase,
                        atmosphere_.silhouetteOpacity(eventKitRef), isHostSprite(eventKitRef));
                }
            }
        }
        const auto buildingHeights = submap_info_ ? std::span<const std::int16_t>{submap_info_->buildingHeights}
                                                 : std::span<const std::int16_t>{};
        atmosphere_.updateCastShadows(
            biome_kit_plan_,
            { view_x_, view_y_ },
            view_width_region_ + 2,
            view_sum_region_ + 4,
            buildingHeights,
            rate);
        atmosphere_.drawClassicGroundLighting(
            Engine::getInstance(), atmosBaseRect, atmosDstRect, sceneW, sceneH, atmosphereTimeSec, shadow_casters_);
    }

    for (int sum = -view_sum_region_; sum <= view_sum_region_ + 20; sum++)
    {
        for (int i = -view_width_region_; i <= view_width_region_; i++)
        {
            int ix = view_x_ + i + (sum / 2);
            int iy = view_y_ - i + (sum - sum / 2);
            auto p = getPositionOnRender(ix, iy, view_x_, view_y_);
            p.x += x_;
            p.y += y_;
            const bool outside = isOutLine(ix, iy);
            const auto fringe = outside ? biome_kit_plan_.extendedUnderstory(ix, iy) : KysChess::BiomeKitSpriteRef{};
            if (!outside || fringe.valid())
            {
                int rate = TILE_W / 18;
                int bh = submap_info_ && !outside ? submap_info_->buildingHeight(ix, iy) * rate : 0;
                if (show_controls_ && !outside && ix == cursor_x_ && iy == cursor_y_)
                {
                    renderMouseCursorFloor(p.x, p.y - bh);
                }
                // Sample only occupied cells, at the actual deck or decoration elevation.
                auto litInfo = [&](int y, KysChess::BiomeKitSpriteRef ref = {}) {
                    TextureManager::RenderInfo info;
                    const Pointf world{float(p.x + atmosBaseRect.x), 2.0f * (y + atmosBaseRect.y)};
                    // Keep the board and reward legible beside the host, without making them emit light.
                    const bool goSet = ref.pack == KysChess::BiomeKitPack::MountainSect
                        && (ref.spriteId == KysChess::SectKitSprite::kStoneGoTable || ref.spriteId == KysChess::SectKitSprite::kStoneStool);
                    const bool focal = !ref.valid() || isHostSprite(ref) || goSet
                        || (ix == hub->rewardAnchor.x && iy == hub->rewardAnchor.y);
                    if (ref.pack == KysChess::BiomeKitPack::MountainCave)
                        info.c = atmosphere_.caveRockLight(info.c);
                    else if (!atmosphere_.selfLit(ref))
                    {
                        const bool meadowPlant = KysChess::isMeadowPlant(ref);
                        info.c = atmosphere_.spriteLight(world, info.c,
                            {.actor = focal && !meadowPlant, .meadowPlant = meadowPlant});
                    }
                    if (ref.valid()) info.animationPhase = ix * 3 + iy * 5;
                    return info;
                };

                if (outside)
                {
                    if (auto* texture = resolveKitTexture(fringe))
                        renderKitSprite(texture, p.x, p.y, litInfo(p.y, fringe));
                    continue;
                }
                const auto eventKitRef = eventSprite(ix, iy);
                if (!replacesBuilding(eventKitRef, ix, iy))
                {
                    const auto& cell = biome_kit_plan_.at(ix, iy);
                    for (const auto ref : {cell.foregroundPrimary, cell.foregroundSecondary})
                    {
                        if (auto* texture = resolveKitTexture(ref))
                            renderKitSprite(texture, p.x, p.y - bh, litInfo(p.y - bh, ref));
                    }
                }
                if (walkTexture && ix == man_x_ && iy == man_y_)
                {
                    textures->renderTexture(walkTexture, p.x, p.y - bh, litInfo(p.y - bh));
                }
                if (auto* kitEventTex = resolveKitTexture(eventKitRef))
                {
                    renderKitSprite(kitEventTex, p.x, p.y - bh, litInfo(p.y - bh, eventKitRef));
                }
                // Decorations always render after actors and events to preserve original depth ordering.
                if (submap_info_)
                {
                    const int index = SubMapInfo::index(ix, iy);
                    const auto ref = biome_kit_plan_.at(ix, iy).decoration;
                    if (submap_info_->decorations[index] > 0)
                    {
                        const int decoY = p.y - submap_info_->decorationHeights[index] * rate;
                        if (auto* texture = resolveKitTexture(ref))
                            renderKitSprite(texture, p.x, decoY, litInfo(decoY, ref));
                    }
                }
            }
        }
    }
    atmosphere_.drawSceneOverlay(
        Engine::getInstance(),
        sceneW,
        sceneH,
        static_cast<float>(atmosBaseRect.x),
        static_cast<float>(atmosBaseRect.y),
        atmosphereTimeSec);
    Engine::getInstance()->renderTextureToMain("scene");
    Weather::getInstance()->draw();

    if (show_controls_ && isInputOwner() && !walkingToEvent())
    {
        using namespace KysChess::ChessUiStyle;
        const auto pointer = PointerInput::instance().logicalPointerUiPosition();
        const auto& frame = preparation_button_;
        const bool hovered = pointer.x >= frame.x && pointer.x < frame.x + frame.w
            && pointer.y >= frame.y && pointer.y < frame.y + frame.h;
        panel(frame.x, frame.y, frame.w, frame.h);
        controlSurface(frame, { .hovered = hovered });
        asset("chess-preparation", iconId(Icon::Formation), { frame.x + 16, frame.y + 14, 28, 28 });
        label("整備  [Q]", 22, frame.x + 60, frame.y + 17, gold, frame.w - 72);
    }
}

Point SubScene::resolvePointerTile(UiPoint uiPosition, int refX, int refY)
{
    const auto p = getMousePosition(uiPosition, refX, refY);
    const auto* hub = KysChess::findChessHubScene(submap_id_);

    int uiW{}, uiH{};
    Engine::getInstance()->getUISize(uiW, uiH);
    const double sx = uiPosition.x * (render_center_x_ * 2.0) / uiW;
    const double sy = uiPosition.y * (render_center_y_ * 2.0) / uiH;
    auto screen = [&](Point tile) {
        auto pos = getPositionOnRender(tile.x, tile.y, refX, refY);
        if (submap_info_) pos.y -= submap_info_->buildingHeight(tile.x, tile.y) * (TILE_W / 18);
        return pos;
    };
    const auto host = screen(hub->hostPos);
    if (sx >= host.x - 32 && sx <= host.x + 26 && sy >= host.y - 102 && sy <= host.y + 6)
        return hub->hostPos;

    // Match the oval playing surface and narrow pedestal without taking clicks on the stool.
    const auto table = screen(hub->goTablePos());
    const double dx = sx - (table.x + 4), dy = sy - (table.y - 54);
    if (dx * dx / (40 * 40) + dy * dy / (24 * 24) <= 1.0
        || (std::abs(dx) <= 16 && dy >= 0 && dy <= 50))
        return hub->goTablePos();
    return p;
}

void SubScene::approachGoTable(const KysChess::ChessHubSceneLayout& hub)
{
    const auto guest = hub.goGuestPos();
    assert(canWalk(guest.x, guest.y));
    FindWay(man_x_, man_y_, guest.x, guest.y);
    const auto table = hub.goTablePos();
    setMouseEventPoint(table.x, table.y);
}

void SubScene::updateHoverCursor(UiPoint uiPosition)
{
    const Point p = resolvePointerTile(uiPosition, view_x_, view_y_);
    cursor_x_ = p.x;
    cursor_y_ = p.y;
}

Widget::PointerResult SubScene::onPointerEvent(const PointerEvent& event)
{
    if (walkingToEvent()) return PointerResult::Handled;
    if (event.phase == PointerPhase::Motion)
    {
        if (event.insidePresent && (!last_motion_pointer_ || *last_motion_pointer_ != event.uiPosition))
        {
            last_motion_pointer_ = event.uiPosition;
            walk_target_.reset();
            updateHoverCursor(event.uiPosition);
        }
        return PointerResult::Ignored;
    }
    if (event.button != SDL_BUTTON_LEFT)
    {
        return PointerResult::Ignored;
    }
    if (event.phase == PointerPhase::ButtonDown)
    {
        return event.insidePresent ? PointerResult::Captured : PointerResult::Ignored;
    }
    if (event.phase != PointerPhase::ButtonUp)
    {
        return PointerResult::Handled;
    }
    if (GameUtil::isMobileDevice()
        && Engine::getTicks() - GameUtil::lastDialogDismissTime() < GameUtil::DIALOG_DISMISS_DELAY_MS)
    {
        return PointerResult::Handled;
    }

    if (isInputOwner()
        && event.uiPosition.x >= preparation_button_.x && event.uiPosition.x < preparation_button_.x + preparation_button_.w
        && event.uiPosition.y >= preparation_button_.y && event.uiPosition.y < preparation_button_.y + preparation_button_.h)
    {
        activate(
            [this](UiFlow ui) -> UiTask<void>
            {
                co_await openQuickChessMenu(ui);
            });
        return PointerResult::Handled;
    }

    const int x = man_x_;
    const int y = man_y_;
    setMouseEventPoint(-1, -1);
    const Point p = resolvePointerTile(event.uiPosition, view_x_, view_y_);
    cursor_x_ = p.x;
    cursor_y_ = p.y;
    last_motion_pointer_ = event.uiPosition;
    way_que_.clear();
    if (const auto* hub = KysChess::findChessHubScene(submap_id_); hub->isGoTarget(p))
    {
        approachGoTable(*hub);
    }
    else if (isCannotPassEvent(p.x, p.y))
    {
        if (calDistance(x, y, p.x, p.y) == 1)
        {
            way_que_.push_back({ x, y });
            setMouseEventPoint(p.x, p.y);
        }
        else
        {
            FindWay(x, y, p.x, p.y);
            std::erase_if(way_que_, [=](const Point& point) { return point.x == p.x && point.y == p.y; });
            if (!way_que_.empty())
            {
                setMouseEventPoint(p.x, p.y);
            }
        }
    }
    else if (hasPassableInteraction(p.x, p.y) && calDistance(p.x, p.y, x, y) == 1)
    {
        FindWay(x, y, x, y);
        setMouseEventPoint(p.x, p.y);
    }
    else if (canWalk(p.x, p.y))
    {
        FindWay(x, y, p.x, p.y);
    }
    // Pin the floor cursor onto the clicked destination tile while auto-walking so it does not drift with the camera.
    if (!way_que_.empty())
    {
        walk_target_ = p;
    }
    else
    {
        walk_target_.reset();
    }
    return PointerResult::Handled;
}

UiTask<void> SubScene::openQuickChessMenu(UiFlow& ui)
{
    if (walkingToEvent()) co_return;
    // Preparation is an overlay layer; preserve character, camera, and scene animations when reopening.
    way_que_.clear();
    walk_target_.reset();
    setMouseEventPoint(-1, -1);
    co_await chess_mod_->showContextMenu(ui);
    syncChessHubScene();
}

UiTask<void> SubScene::animate(UiFlow ui)
{
    for (;;)
    {
        co_await ui.nextAnimationTick();
        ++rest_time_;
        if (rest_time_ > 50)
        {
            step_ = 0;
        }
    }
}

void SubScene::tryWalk(int x, int y)
{
    if (canWalk(x, y))
    {
        man_x_ = x;
        man_y_ = y;
        view_x_ = x;
        view_y_ = y;
    }
    step_++;
    if (step_ >= MAN_PIC_COUNT)
    {
        step_ = 1;
    }
    rest_time_ = 0;
}

UiTask<void> SubScene::checkEvent(UiFlow& ui, int x, int y, int tw)
{
    getTowardsPosition(man_x_, man_y_, tw, &x, &y);
    bool facingBoard = false;
    if (tw != Towards_None)
    {
        const auto* hub = KysChess::findChessHubScene(submap_id_);
        // Keyboard and gamepad interaction from another side uses the same walk as a click.
        if (hub->isGoTarget({x, y}))
        {
            approachGoTable(*hub);
            co_return;
        }
        const auto guest = hub->goGuestPos();
        const auto table = hub->goTablePos();
        facingBoard = man_x_ == guest.x && man_y_ == guest.y && tw == calTowards(guest.x, guest.y, table.x, table.y);
    }
    if (!facingBoard)
    {
        const auto* event = submap_info_ ? submap_info_->eventAt(x, y) : nullptr;
        if (!event || (tw == Towards_None ? event->stepOn : event->interact) <= 0) co_return;
    }
    if (tw != Towards_None) step_ = 0;
    co_await chess_mod_->showContextMenu(ui);
    syncChessHubScene();
}

bool SubScene::isBuilding(int x, int y)
{
    if (!submap_info_)
    {
        const auto* hub = KysChess::findChessHubScene(submap_id_);
        return x < hub->walkableMin.x || x > hub->walkableMax.x || y < hub->walkableMin.y || y > hub->walkableMax.y
            || biome_kit_plan_.at(x, y).occupied;
    }
    const int building = submap_info_->buildings[SubMapInfo::index(x, y)];
    if (building > 0 && building < 9999) return true;
    // Include dynamic camp overlay props placed on map 53 without blocking passable events.
    return biome_kit_plan_.at(x, y).occupied && !hasPassableInteraction(x, y);
}

bool SubScene::isWater(int x, int y)
{
    if (!submap_info_)
    {
        return false;
    }
    const int num = submap_info_->ground[SubMapInfo::index(x, y)] / 2;
    if (num >= 179 && num <= 181 || num == 261 || num == 511 || num >= 662 && num <= 665 || num == 674)
    {
        return true;
    }
    return false;
}

bool SubScene::hasPassableInteraction(int x, int y)
{
    if (!submap_info_)
    {
        return false;
    }
    const auto* event = submap_info_->eventAt(x, y);
    return event && !event->blocked && event->interact > 0;
}

bool SubScene::isCannotPassEvent(int x, int y)
{
    if (!submap_info_) return false;
    const auto* event = submap_info_->eventAt(x, y);
    return event && (event->blocked || isBuilding(x, y));
}

bool SubScene::canWalk(int x, int y)
{
    return !isOutLine(x, y) && !isBuilding(x, y) && !isWater(x, y) && !isCannotPassEvent(x, y);
}

UiTask<void> SubScene::interact(UiFlow ui)
{
    if (walkingToEvent()) co_return;
    co_await checkEvent(ui, man_x_, man_y_, towards_);
}

UiTask<void> SubScene::advance(UiFlow ui)
{
    auto& view = *this;
    int x = view.man_x_, y = view.man_y_;

    co_await view.checkEvent(ui, x, y);
    const auto pressed = view.walkingToEvent() ? 0 : view.readMovementKey();
    const auto stepDue = [&view] {
        return view.walkTimer_.takeStep(Engine::getTicks(), GameUtil::getInstance()->runtimeConfig().walkIntervalMs);
    };
    if (pressed)
    {
        view.way_que_.clear();
        view.walk_target_.reset();
        view.setMouseEventPoint(-1, -1);
        if (view.heldWalkTicks_ > 0 && view.heldWalkTicks_ < view.first_step_delay_)
        {
            ++view.heldWalkTicks_;
        }
        else if (stepDue())
        {
            view.changeTowardsByKey(pressed);
            view.getTowardsPosition(view.man_x_, view.man_y_, view.towards_, &x, &y);
            view.tryWalk(x, y);
            if (view.heldWalkTicks_ == 0) view.heldWalkTicks_ = 1;
        }
    }
    else
    {
        if (view.rest_time_ > 2) view.heldWalkTicks_ = 0;
        if (!view.way_que_.empty() && stepDue())
        {
            Point p = view.way_que_.back();
            x = p.x;
            y = p.y;
            if (view.calDistance(view.man_x_, view.man_y_, x, y) <= 1)
            {
                auto tw = view.calTowards(view.man_x_, view.man_y_, x, y);
                if (tw != Towards_None)
                {
                    view.towards_ = tw;
                }
                view.tryWalk(x, y);
                view.way_que_.pop_back();
                if (view.way_que_.empty() && view.mouse_event_x_ >= 0 && view.mouse_event_y_ >= 0)
                {
                    auto tw = view.calTowards(view.man_x_, view.man_y_, view.mouse_event_x_, view.mouse_event_y_);
                    if (tw != Towards_None)
                    {
                        view.towards_ = tw;
                    }
                    co_await view.checkEvent(ui, view.man_x_, view.man_y_, view.towards_);
                    view.setMouseEventPoint(-1, -1);
                }
            }
            else
            {
                view.way_que_.clear();
            }
        }
    }
    if (view.way_que_.empty())
    {
        view.walk_target_.reset();
    }
    if (view.walk_target_)
    {
        view.cursor_x_ = view.walk_target_->x;
        view.cursor_y_ = view.walk_target_->y;
    }
    else
    {
        view.updateHoverCursor(PointerInput::instance().logicalPointerUiPosition());
    }
}

UiTask<int> SubScene::run(UiFlow& ui)
{
    calViewRegion();
    {
        auto preview = ui.openWithoutInput(*this);
        co_await preloadAssets(ui);
    }
    co_return co_await ui.run(*this, runScene(ui, animate(ui)));
}

UiTask<void> SubScene::initialize(UiFlow ui)
{
    const bool newChessGame = co_await chess_mod_->onSubSceneEntrance(ui, submap_id_);
    syncChessHubScene();
    if (newChessGame)
    {
        approachGoTable(*KysChess::findChessHubScene(submap_id_));
    }
    else
    {
        co_await openQuickChessMenu(ui);
    }
}
