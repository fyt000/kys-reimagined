#include "UIRenderer.h"
#include "ChessUiStyle.h"
#include "Font.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <random>
#include <type_traits>
#include <utility>

UIRenderer::Recording::Recording(UIRenderer& renderer, Drawing& drawing) : renderer_(renderer), previous_(std::exchange(renderer.destination_, &drawing.commands_))
{
}

UIRenderer::Recording::~Recording()
{
    renderer_.destination_ = previous_;
}

UIRenderer::Recording UIRenderer::record(Drawing& drawing)
{
    return Recording(*this, drawing);
}

void UIRenderer::draw(const Drawing& drawing)
{
    assert(destination_ != &drawing.commands_);
    destination_->insert(destination_->end(), drawing.commands_.begin(), drawing.commands_.end());
}

namespace
{
using namespace KysChess::ChessUiStyle;

void drawUtilityIcon(Icon symbol, SDL_Rect frame, Color color)
{
    auto* engine = Engine::getInstance();
    const int unit = std::min(frame.w, frame.h);
    const int x = frame.x + (frame.w - unit) / 2, y = frame.y + (frame.h - unit) / 2;
    const auto box = [&](int left, int top, int width, int height)
    {
        engine->fillColor(color, x + left * unit / 24, y + top * unit / 24,
            std::max(1, width * unit / 24), std::max(1, height * unit / 24));
    };
    const auto line = [&](int x1, int y1, int x2, int y2)
    {
        for (int offset = 0; offset < std::max(1, unit / 16); ++offset)
        {
            engine->drawLine(color, { float(x + x1 * unit / 24), float(y + y1 * unit / 24 + offset) },
                { float(x + x2 * unit / 24), float(y + y2 * unit / 24 + offset) });
        }
    };
    switch (symbol)
    {
    case Icon::Dice:
        line(3, 3, 21, 3);
        line(21, 3, 21, 21);
        line(21, 21, 3, 21);
        line(3, 21, 3, 3);
        box(6, 6, 3, 3);
        box(15, 6, 3, 3);
        box(10, 10, 4, 4);
        box(6, 15, 3, 3);
        box(15, 15, 3, 3);
        break;
    default: assert(false); break;
    }
}

namespace Rounded
{
    // Share one rounded contour between the shadow, the backdrop and the lit edge.
    constexpr std::array<FPoint, 5> arc{{{1, 0}, {.924f, .383f}, {.707f, .707f}, {.383f, .924f}, {0, 1}}};
    constexpr int count = 4 * int(arc.size());
    constexpr auto fan = [] {
        std::array<int, (count - 2) * 3> indices{};
        for (int i = 0; i < count - 2; ++i)
        {
            indices[i * 3 + 1] = i + 1;
            indices[i * 3 + 2] = i + 2;
        }
        return indices;
    }();

    template<class Emit>
    void contour(SDL_Rect frame, float radius, Emit emit)
    {
        radius = std::min(radius, std::min(frame.w, frame.h) * .5f);
        int i = 0;
        for (int corner = 0; corner < 4; ++corner)
        {
            const bool right = corner < 2, bottom = corner == 1 || corner == 2;
            const float cx = frame.x + (right ? frame.w - radius : radius);
            const float cy = frame.y + (bottom ? frame.h - radius : radius);
            for (auto [u, v] : arc)
            {
                if (corner % 2 == 0) std::swap(u, v);
                const float nx = right ? u : -u, ny = bottom ? v : -v;
                const FPoint p{cx + radius * nx, cy + radius * ny};
                emit(i++, p, nx, ny, bottom);
            }
        }
    }
}

SDL_FColor normalized(Color c)
{
    return {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f};
}

void renderRoundedCover(const TextureWarpper& image, SDL_Rect frame, float radius, Color tint)
{
    auto* page = image.tex[0];
    const auto src = image.sourceRect();
    const float fit = std::max(float(frame.w) / image.w, float(frame.h) / image.h);
    const float uScale = src.w / (image.w * fit);
    const float vScale = src.h / (image.h * fit);
    const auto color = normalized(tint);
    std::array<SDL_Vertex, Rounded::count> face;
    Rounded::contour(frame, radius, [&](int i, FPoint p, float, float, bool) {
        const float u = src.x + src.w * .5f + (p.x - frame.x - frame.w * .5f) * uScale;
        const float v = src.y + src.h * .5f + (p.y - frame.y - frame.h * .5f) * vScale;
        face[i] = {p, color, {std::clamp(u / page->w, 0.f, 1.f), std::clamp(v / page->h, 0.f, 1.f)}};
    });
    Engine::getInstance()->renderTexturedGeometry(page, face, Rounded::fan);
}

void renderAsset(const std::string& group, int id, SDL_Rect frame, bool bottomAligned,
    std::optional<Color> tintOverride, float scale, int coverRadius)
{
    if (id < 0)
    {
        return;
    }
    const Color tint = tintOverride.value_or(group == "chess-preparation" || group == "chess-synergies" ? gold : Color{ 255, 255, 255, 255 });
    if (group == "chess-preparation" && id == iconId(Icon::Dice))
    {
        drawUtilityIcon(static_cast<Icon>(id), frame, tint);
        return;
    }
    if (group == "chess-preparation" && id == iconId(Icon::Home))
    {
        const int unit = std::min(frame.w, frame.h);
        const int x = frame.x + (frame.w - unit) / 2, y = frame.y + (frame.h - unit) / 2;
        auto* engine = Engine::getInstance();
        for (int row = 0; row < unit / 3; ++row)
        {
            engine->fillColor(tint, x + unit / 2 - row, y + unit / 8 + row, row * 2 + 1, 1);
        }
        engine->fillColor(tint, x + unit / 4, y + unit * 5 / 12, unit / 2, unit * 5 / 12);
        engine->fillColor(darkLabel, x + unit * 5 / 12, y + unit * 7 / 12, std::max(2, unit / 6), unit / 4);
        return;
    }
    if (group == "chess-preparation" && id == iconId(Icon::Formation))
    {
        // Roster icon depicts three chess-piece silhouettes, sharing tool-icon padding without an embedded button frame.
        const int unit = std::min(frame.w, frame.h);
        const int left = frame.x + (frame.w - unit) / 2, top = frame.y + (frame.h - unit) / 2;
        for (int i = 0; i < 3; ++i)
        {
            const int x = left + unit * (20 + i * 30) / 100;
            const int y = top + unit * (48 - i * 16) / 100;
            const int head = std::max(3, unit * 14 / 100);
            Engine::getInstance()->fillRoundedRect(tint, x - head / 2, y, head, head, head / 2);
            Engine::getInstance()->fillRoundedRect(tint, x - head / 2, y + head,
                head, unit * 22 / 100, std::max(1, head / 4));
            Engine::getInstance()->fillRoundedRect(tint, x - unit * 11 / 100, y + unit * 34 / 100,
                unit * 22 / 100, std::max(2, unit * 6 / 100), 1);
        }
        return;
    }
    auto* textures = TextureManager::getInstance();
    auto availability = textures->prepareTexture(group, id);
    if (availability == TextureManager::Availability::Ready)
    {
        // Keep showing the loading placeholder while the preload queue owns a staged atlas upload.
        if (const auto* existing = textures->findTexture(group, id); existing && existing->isUploadPending())
        {
            availability = TextureManager::Availability::Loading;
        }
    }
    if (availability != TextureManager::Availability::Ready)
    {
        const int size = std::min({ frame.w, frame.h, int(28 * scale) });
        const SDL_Rect indicator{ frame.x + (frame.w - size) / 2, frame.y + (frame.h - size) / 2, size, size };
        Engine::getInstance()->fillRoundedRect(quietFill, frame.x, frame.y, frame.w, frame.h, int(Spacing::panelCorner * scale));
        if (availability == TextureManager::Availability::Loading)
        {
            Engine::getInstance()->drawAnimatedRoundedRect(context, indicator.x, indicator.y,
                indicator.w, indicator.h, int(Spacing::controlCorner * scale),
                std::fmod(Engine::getTicks() * 0.001, 1.0));
            const int dot = std::max(1, size / 8);
            for (int i = 0; i < 3; ++i)
            {
                auto color = context;
                if (static_cast<int>(Engine::getTicks() / 250) % 3 != i)
                {
                    color.a = 100;
                }
                Engine::getInstance()->fillColor(color,
                    indicator.x + size / 2 + (i - 1) * dot * 2 - dot / 2,
                    indicator.y + (size - dot) / 2, dot, dot);
            }
        }
        else
        {
            Font::getInstance()->renderText("!", int(Type::metadata * scale), indicator.x + size / 3, indicator.y, negative, 255);
        }
        return;
    }
    auto* texture = textures->getTexture(group, id);
    if (!texture)
    {
        return;
    }
    texture->load();
    if (texture->w <= 0 || texture->h <= 0)
    {
        return;
    }
    if (coverRadius > 0)
    {
        renderRoundedCover(*texture, frame, coverRadius * scale, tint);
        return;
    }
    const double fit = std::min(double(frame.w) / texture->w, double(frame.h) / texture->h);
    const int width = static_cast<int>(texture->w * fit);
    const int height = static_cast<int>(texture->h * fit);
    TextureManager::getInstance()->renderTexture(texture,
        frame.x + (frame.w - width) / 2 + texture->dx,
        frame.y + (frame.h - height) / (bottomAligned ? 1 : 2) + texture->dy, { tint, tint.a }, width, height);
}

int scalePosition(int origin, int value, float scale)
{
    return origin + int(value * scale);
}

int scaleSize(int value, float scale)
{
    return value < 0 ? value : int(value * scale);
}

int scaleRadius(int radius, float sx, float sy)
{
    return int(radius * (std::min)(sx, sy));
}

struct AcrylicTextures
{
    Texture* backdrop;
    Texture* grain;
    int blurPercent;
};

// Tile a fixed, fine grain in the tint pass so flat areas don't band or shimmer.
Texture* acrylicGrain(Engine& engine)
{
    constexpr int size = 128;
    constexpr auto name = "glassGrain";
    if (auto* grain = engine.getTexture(name)) return grain;
    engine.createRenderedTexture(name, size, size);
    auto* grain = engine.getTexture(name);
    if (!grain) return nullptr;
    std::minstd_rand random(42);
    std::vector<SDL_Color> pixels(size * size);
    for (auto& pixel : pixels)
    {
        const auto value = static_cast<Uint8>(232 + random() % 24);
        pixel = {value, value, value, 255};
    }
    if (!SDL_UpdateTexture(grain, nullptr, pixels.data(), size * sizeof(SDL_Color))
        || !SDL_SetTextureScaleMode(grain, SDL_SCALEMODE_NEAREST)
        || !SDL_SetTextureBlendMode(grain, SDL_BLENDMODE_BLEND))
    {
        engine.destroyTexture(name);
        return nullptr;
    }
    return grain;
}

// Panels and popups share the world image without text or portraits from earlier UI layers.
// Build each reduction once per frame, and only as far as the requested blur needs.
struct AcrylicFrame
{
    Engine& engine;
    int width, height;
    static constexpr std::array blurSteps{0, 10, 25, 50, 100};
    std::array<Texture*, blurSteps.size()> levels{engine.getMainTexture()};
    std::optional<AcrylicTextures> panel, deep;

    Texture* resample(Texture* source, const std::string& name, int divisor) const
    {
        if (!source) return nullptr;
        auto* renderer = engine.getRenderer();
        engine.createRenderedTexture(name, width / divisor, height / divisor);
        auto* target = engine.getTexture(name);
        if (!target || !SDL_SetTextureScaleMode(target, SDL_SCALEMODE_LINEAR)
            || !SDL_SetTextureBlendMode(target, SDL_BLENDMODE_NONE)
            || !SDL_SetRenderTarget(renderer, target)
            || !SDL_RenderTexture(renderer, source, nullptr, nullptr))
            return nullptr;
        return target;
    }

    Texture* backdrop(int blur)
    {
        assert(blur >= 0 && blur <= 100);
        static constexpr std::array names{"glassHalf", "glassQuarter", "glassEighth", "glass16"};
        int level = 0;
        while (blurSteps[level] < blur)
        {
            if (!levels[level + 1])
                levels[level + 1] = resample(levels[level], names[level], 1 << (level + 1));
            ++level;
        }
        auto* source = levels[level];
        if (!source) return nullptr;

        // Interpolate neighboring blur levels once for the entire panel layer. Keep the
        // reductions intact so an overlay can still request full blur later in the frame.
        if (blur < blurSteps[level])
        {
            const int lower = blurSteps[level - 1];
            const float weight = float(blur - lower) / (blurSteps[level] - lower);
            --level;
            auto* mixed = resample(levels[level], "glassMix", 1 << level);
            if (!mixed) return nullptr;
            const bool ok = SDL_SetTextureBlendMode(source, SDL_BLENDMODE_BLEND)
                && SDL_SetTextureAlphaModFloat(source, weight)
                && SDL_RenderTexture(engine.getRenderer(), source, nullptr, nullptr);
            SDL_SetTextureAlphaModFloat(source, 1.f);
            SDL_SetTextureBlendMode(source, SDL_BLENDMODE_NONE);
            if (!ok) return nullptr;
            source = mixed;
        }
        // Upsample in stages because software rendering uses nearest sampling for triangles.
        if (level == 4)
        {
            source = resample(source, "glassDeepEighth", 8);
            return resample(source, "glassDeepQuarter", 4);
        }
        if (level == 3) return resample(source, "glassLightQuarter", 4);
        return source;
    }

    AcrylicTextures textures(int blur)
    {
        auto& cached = blur == 100 ? deep : panel;
        if (cached && cached->blurPercent == blur) return *cached;
        auto* previous = engine.getRenderTarget();
        auto* texture = backdrop(blur);
        engine.setRenderTarget(previous);
        cached = AcrylicTextures{texture, acrylicGrain(engine), blur};
        return *cached;
    }
};

void renderAcrylic(Engine& engine, AcrylicTextures textures, SDL_Rect canvas, SDL_Rect frame,
    float radius, float scale, const UIRenderer::Acrylic& material)
{
    using namespace Rounded;
    static constexpr auto strip = [] {
        std::array<int, count * 6> indices{};
        for (int i = 0; i < count; ++i)
        {
            const int a = 2 * i, b = 2 * ((i + 1) % count);
            std::ranges::copy(std::array{a, a + 1, b, b, a + 1, b + 1}, indices.begin() + i * 6);
        }
        return indices;
    }();
    std::array<SDL_Vertex, count> face, tint;
    std::array<SDL_Vertex, count * 2> shadow, rim;
    const float spread = scale * material.shadow;
    const float stroke = std::max(1.f, scale);
    const auto edge = normalized(material.rim);
    contour(frame, radius, [&](int i, FPoint p, float nx, float ny, bool bottom) {
        auto wash = normalized(bottom ? material.bottom : material.top);
        if (!textures.backdrop) wash.a = 1;
        const FPoint uv{std::clamp((p.x - canvas.x) / canvas.w, 0.f, 1.f),
            std::clamp((p.y - canvas.y) / canvas.h, 0.f, 1.f)};
        face[i] = {p, {1, 1, 1, 1}, uv};
        tint[i] = {p, wash, {}};
        if (auto* grain = textures.grain) tint[i].tex_coord = {p.x / grain->w, p.y / grain->h};
        shadow[i * 2] = {p, {0, 0, 0, .32f}, {}};
        shadow[i * 2 + 1] = {{p.x + nx * spread, p.y + (ny + .4f) * spread}, {0, 0, 0, 0}, {}};
        auto light = edge;
        light.a *= .75f - .25f * ny;
        rim[i * 2] = {p, light, {}};
        rim[i * 2 + 1] = {{p.x - nx * stroke, p.y - ny * stroke}, light, {}};
    });
    engine.renderColoredMesh(shadow, strip);
    if (textures.backdrop) engine.renderTexturedGeometry(textures.backdrop, face, fan);
    if (textures.grain) engine.renderTexturedGeometry(textures.grain, tint, fan);
    else engine.renderColoredMesh(tint, fan);
    engine.renderColoredMesh(rim, strip);
}
}

void UIRenderer::drawText(const std::string& text, int size, int x, int y, Color color, uint8_t alpha, bool logicalAdvances)
{
    destination_->emplace_back(TextCommand{ text, size, x, y, color, alpha, logicalAdvances });
}

void UIRenderer::fillColor(Color color, int x, int y, int w, int h, BlendMode blend)
{
    destination_->emplace_back(FillCommand{ color, x, y, w, h, blend });
}

void UIRenderer::drawLine(Color color, UiPoint start, UiPoint end, BlendMode blend)
{
    destination_->emplace_back(LineCommand{ color, start, end, blend });
}

void UIRenderer::fillRoundedRect(Color color, int x, int y, int w, int h, int radius, BlendMode blend)
{
    destination_->emplace_back(RoundedRectCommand{ color, x, y, w, h, radius, blend, true });
}

void UIRenderer::drawRoundedRect(Color color, int x, int y, int w, int h, int radius, BlendMode blend)
{
    destination_->emplace_back(RoundedRectCommand{ color, x, y, w, h, radius, blend, false });
}

void UIRenderer::drawAcrylic(UiRect frame, int radius, Acrylic material)
{
    destination_->emplace_back(AcrylicCommand{frame, radius, material});
}

void UIRenderer::drawAnimatedRoundedRect(Color color, int x, int y, int w, int h, int radius,
    double phase, int dotCount, double dotLength, BlendMode blend)
{
    destination_->emplace_back(AnimatedRoundedRectCommand{
        color, x, y, w, h, radius, phase, dotCount, dotLength, blend });
}

void UIRenderer::drawTexture(TextureWarpper* texture, int x, int y,
    const TextureManager::RenderInfo& info, int w, int h)
{
    if (texture == nullptr)
    {
        return;
    }
    destination_->emplace_back(TextureCommand{ texture, x, y, info, w, h });
}

void UIRenderer::drawTexture(const std::string& group, int id, int x, int y,
    const TextureManager::RenderInfo& info, int w, int h)
{
    drawTexture(TextureManager::getInstance()->getTexture(group, id), x, y, info, w, h);
}

void UIRenderer::drawAsset(std::string_view group, int id, UiRect frame, bool bottomAligned,
    std::optional<Color> tint, int coverRadius)
{
    auto it = asset_groups_.lower_bound(group);
    if (it == asset_groups_.end() || *it != group)
        it = asset_groups_.emplace_hint(it, group);
    destination_->emplace_back(AssetCommand{ &*it, id, frame, bottomAligned, tint, coverRadius });
}

void UIRenderer::pushClip(UiRect frame)
{
    destination_->emplace_back(ClipCommand{ frame });
}
void UIRenderer::popClip()
{
    destination_->emplace_back(ClipCommand{ });
}

void UIRenderer::execute()
{
    assert(destination_ == &commands_);
    auto* engine = Engine::getInstance();
    int presentX = 0, presentY = 0, presentW = 0, presentH = 0;
    engine->getPresentRect(presentX, presentY, presentW, presentH);
    int uiW = 0, uiH = 0;
    engine->getUISize(uiW, uiH);

    if (presentW <= 0 || presentH <= 0 || uiW <= 0 || uiH <= 0)
    {
        commands_.clear();
        return;
    }

    const float sx = float(presentW) / uiW;
    const float sy = float(presentH) / uiH;
    const auto scaleFrame = [&](UiRect frame) {
        return SDL_Rect{scalePosition(presentX, frame.x, sx), scalePosition(presentY, frame.y, sy),
            scaleSize(frame.w, sx), scaleSize(frame.h, sy)};
    };
    AcrylicFrame acrylic{*engine, uiW, uiH};
    const bool originallyClipped = SDL_RenderClipEnabled(engine->getRenderer());
    SDL_Rect originalClip{ };
    SDL_GetRenderClipRect(engine->getRenderer(), &originalClip);
    std::vector<SDL_Rect> clips;

    for (auto& command : commands_)
    {
        std::visit([&](auto& draw)
        {
            using T = std::decay_t<decltype(draw)>;
            if constexpr (std::is_same_v<T, TextCommand>)
            {
                Font::getInstance()->renderText(draw.text, (std::max)(1, int(draw.size * sx)),
                    scalePosition(presentX, draw.x, sx), scalePosition(presentY, draw.y, sy),
                    draw.color, draw.alpha, draw.logicalAdvances ? draw.size : 0, draw.logicalAdvances ? sx : 1);
            }
            else if constexpr (std::is_same_v<T, FillCommand>)
            {
                const int w = draw.w < 0 ? presentW : scaleSize(draw.w, sx);
                const int h = draw.h < 0 ? presentH : scaleSize(draw.h, sy);
                engine->fillColor(draw.color,
                    scalePosition(presentX, draw.x, sx), scalePosition(presentY, draw.y, sy),
                    w, h, draw.blend);
            }
            else if constexpr (std::is_same_v<T, AssetCommand>)
            {
                renderAsset(*draw.group, draw.id, scaleFrame(draw.frame), draw.bottomAligned, draw.tint, sx, draw.coverRadius);
            }
            else if constexpr (std::is_same_v<T, LineCommand>)
            {
                engine->drawLine(draw.color,
                    {presentX + draw.start.x * sx, presentY + draw.start.y * sy},
                    {presentX + draw.end.x * sx, presentY + draw.end.y * sy}, draw.blend);
            }
            else if constexpr (std::is_same_v<T, RoundedRectCommand>)
            {
                const int x = scalePosition(presentX, draw.x, sx);
                const int y = scalePosition(presentY, draw.y, sy);
                const int w = scaleSize(draw.w, sx);
                const int h = scaleSize(draw.h, sy);
                const int radius = scaleRadius(draw.radius, sx, sy);
                if (draw.filled)
                {
                    engine->fillRoundedRect(draw.color, x, y, w, h, radius, draw.blend);
                }
                else
                {
                    engine->drawRoundedRect(draw.color, x, y, w, h, radius, draw.blend);
                }
            }
            else if constexpr (std::is_same_v<T, AcrylicCommand>)
            {
                const float scale = std::min(sx, sy);
                renderAcrylic(*engine, acrylic.textures(draw.material.blurPercent), {presentX, presentY, presentW, presentH},
                    scaleFrame(draw.frame), draw.radius * scale, scale, draw.material);
            }
            else if constexpr (std::is_same_v<T, AnimatedRoundedRectCommand>)
            {
                engine->drawAnimatedRoundedRect(draw.color,
                    scalePosition(presentX, draw.x, sx), scalePosition(presentY, draw.y, sy),
                    scaleSize(draw.w, sx), scaleSize(draw.h, sy), scaleRadius(draw.radius, sx, sy),
                    draw.phase, draw.dotCount, draw.dotLength, draw.blend);
            }
            else if constexpr (std::is_same_v<T, TextureCommand>)
            {
                draw.texture->load();
                auto info = draw.info;
                info.zoom_x *= sx;
                info.zoom_y *= sy;
                const int w = scaleSize(draw.w, sx);
                const int h = scaleSize(draw.h, sy);
                const int x = presentX + int((draw.x - draw.texture->dx) * sx) + draw.texture->dx;
                const int y = presentY + int((draw.y - draw.texture->dy) * sy) + draw.texture->dy;
                TextureManager::getInstance()->renderTexture(draw.texture, x, y, info, w, h);
            }
            else
            {
                if (draw.frame)
                {
                    SDL_Rect frame = scaleFrame(*draw.frame);
                    if (!clips.empty())
                    {
                        SDL_GetRectIntersection(&clips.back(), &frame, &frame);
                    }
                    else if (originallyClipped)
                    {
                        SDL_GetRectIntersection(&originalClip, &frame, &frame);
                    }
                    clips.push_back(frame);
                }
                else
                {
                    assert(!clips.empty());
                    clips.pop_back();
                }
                SDL_SetRenderClipRect(engine->getRenderer(), !clips.empty() ? &clips.back() : originallyClipped ? &originalClip :
                                                                                                                  nullptr);
            }
        }, command);
    }

    assert(clips.empty());
    commands_.clear();
}
