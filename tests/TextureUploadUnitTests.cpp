#include "FileUtil.h"
#include "SpriteAtlas.h"
#include "SpriteDecodeJob.h"
#include "UiLoop.h"
#include "UiTestDriver.h"
#include <boost/cobalt/race.hpp>
#include <thread>
#include "TextureManager.h"
#include "TextureUpload.h"
#include "WorldRenderSize.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <zlib.h>
#include <array>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

TEST_CASE("Asset keys and frame metadata preserve UTF-8 paths and signed offsets", "[texture]")
{
    CHECK(FileUtil::normalizeAssetPath("Fight\\武功/ABC.WebP") == "fight/武功/abc.webp");
    CHECK(FileUtil::findIntegers("frame-12, +004, --7\r\n0") == std::vector<int>{-12, 4, -7, 0});
    CHECK(FileUtil::findIntegers("no-id").empty());
}

TEST_CASE("Fallen fighters use a dedicated right pose when present", "[texture][fighter]")
{
    struct Fixture : TextureGroup
    {
        using TextureGroup::populateMetadata;
        std::filesystem::path root = std::filesystem::path("tmp") /
            ("fallen-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        ~Fixture() { std::filesystem::remove_all(root); }
    } group;
    TextureWarpper left, right;
    group.dead_ = {&left, &right};
    const auto path = group.root / "fight" / "fight001";
    std::filesystem::create_directories(path);
    std::ofstream(path / "dead.webp").put('L');
    std::ofstream(path / "sprites@2x").close();
    const bool dedicated = GENERATE(false, true);
    if (dedicated) std::ofstream(path / "dead-right.webp").put('R');
    group.populateMetadata(path.generic_string(), 1);
    REQUIRE(group.deadSprite(false) == &left);
    REQUIRE(group.deadSprite(true) == &right);
    CHECK(left.sourceBase() == "dead");
    CHECK_FALSE(left.mirrored());
    CHECK(right.sourceBase() == (dedicated ? "dead-right" : "dead"));
    CHECK(right.mirrored() == !dedicated);
    CHECK(right.pixelsPerUnit == 2);
    CHECK(right.center_anchor_);
    CHECK(group.getTextureCount() == 0);
    auto* small = right.atGameScale();
    REQUIRE(small != &right);
    CHECK(small == right.atGameScale());
    CHECK(small->compact());
    CHECK(small->center_anchor_);
    CHECK(small->pixelsPerUnit == 1);
    CHECK(small->sourceBase() == right.sourceBase());
    CHECK(small->mirrored() == right.mirrored());
    const auto compactSource = small->readPrimarySource();
    REQUIRE(compactSource);
    CHECK(compactSource->pixelsPerUnit == 2);
    CHECK(compactSource->outputDensity() == 1);
    CHECK_FALSE(right.compact());
    CHECK(right.pixelsPerUnit == 2);
    left.pendingUploads = 1;
    CHECK(left.atGameScale() == &left);
}

TEST_CASE("Fight sprite density keeps atlas sampling separate from anchored layout", "[texture]")
{
    TextureWarpper fighter;
    fighter.pixelsPerUnit = 2;
    fighter.tex_rect[0] = {331, 47, 120, 220};
    fighter.tex_white_rect = {50, 204, 120, 220};
    const auto frame = fighter.logicalBounds({0, 0, 120, 220});
    CHECK(frame.w == 60);
    CHECK(frame.h == 110);
    const auto bounds = fighter.logicalBounds({5, 3, 114, 206});
    CHECK(bounds.x == 2);
    CHECK(bounds.y == 1);
    CHECK(bounds.w == 58);
    CHECK(bounds.h == 104);
    const auto crop = fighter.sourceCrop(bounds);
    CHECK(crop.x == 335);
    CHECK(crop.y == 49);
    CHECK(crop.w == 116);
    CHECK(crop.h == 208);
    CHECK(fighter.whiteSourceRect().h == 220);
    const auto physical = fighter.atlasCrop(fighter.whiteSourceRect(), bounds);
    CHECK(physical.x == 54);
    CHECK(physical.y == 206);
    CHECK(physical.w == crop.w);
    CHECK(physical.h == crop.h);

    TextureWarpper original;
    original.tex_rect[0] = {21, 36, 60, 110};
    const auto unscaled = original.sourceCrop(original.logicalBounds({2, 1, 58, 104}));
    CHECK(unscaled.x == 23);
    CHECK(unscaled.y == 37);
    CHECK(unscaled.w == 58);
    CHECK(unscaled.h == 104);
}

namespace
{
using SurfacePtr = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
using TexturePtr = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

struct UploadFixture
{
    SurfacePtr output{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{
        SDL_CreateSoftwareRenderer(output.get()), SDL_DestroyRenderer};

    UploadFixture()
    {
        REQUIRE(output);
        REQUIRE(renderer);
    }

    std::vector<Uint8> draw(SDL_Texture* texture, SDL_PixelFormat targetFormat, int copies)
    {
        std::vector<TexturePtr> targets;
        for (int i = 0; i < copies; ++i)
        {
            targets.emplace_back(SDL_CreateTexture(renderer.get(), targetFormat,
                SDL_TEXTUREACCESS_TARGET, 4, 1), SDL_DestroyTexture);
            REQUIRE(targets.back());
            REQUIRE(SDL_SetRenderTarget(renderer.get(), targets.back().get()));
            REQUIRE(SDL_SetRenderDrawColor(renderer.get(), 13, 27, 41, 59));
            REQUIRE(SDL_RenderClear(renderer.get()));
            REQUIRE(SDL_RenderTexture(renderer.get(), texture, nullptr, nullptr));
            texture = targets.back().get();
        }
        REQUIRE(SDL_SetRenderTarget(renderer.get(), nullptr));
        REQUIRE(SDL_SetRenderDrawColor(renderer.get(), 83, 61, 37, 101));
        REQUIRE(SDL_RenderClear(renderer.get()));
        REQUIRE(SDL_RenderTexture(renderer.get(), texture, nullptr, nullptr));
        SurfacePtr pixels{SDL_RenderReadPixels(renderer.get(), nullptr), SDL_DestroySurface};
        REQUIRE(pixels);
        std::vector<Uint8> result;
        for (int x = 0; x < 4; ++x)
        {
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(pixels.get(), x, 0, &r, &g, &b, &a));
            result.insert(result.end(), {r, g, b, a});
        }
        return result;
    }
};

struct SurfaceState
{
    SDL_PixelFormat format{};
    SDL_Colorspace colorspace{};
    SDL_BlendMode blend{};
    std::array<Uint8, 4> modulation{};
    bool hasKey{};
    Uint32 key{};
    std::vector<Uint8> pixels;
    bool operator==(const SurfaceState&) const = default;
};

SurfaceState snapshot(SDL_Surface* surface)
{
    SurfaceState state;
    state.format = surface->format;
    state.colorspace = SDL_GetSurfaceColorspace(surface);
    SDL_GetSurfaceBlendMode(surface, &state.blend);
    SDL_GetSurfaceColorMod(surface, &state.modulation[0], &state.modulation[1], &state.modulation[2]);
    SDL_GetSurfaceAlphaMod(surface, &state.modulation[3]);
    state.hasKey = SDL_SurfaceHasColorKey(surface);
    if (state.hasKey) SDL_GetSurfaceColorKey(surface, &state.key);
    const auto* begin = static_cast<const Uint8*>(surface->pixels);
    state.pixels.assign(begin, begin + surface->pitch * surface->h);
    return state;
}

void checkUpload(UploadFixture& fixture, SDL_Surface* surface)
{
    const auto before = snapshot(surface);
    TexturePtr reference{SDL_CreateTextureFromSurface(fixture.renderer.get(), surface), SDL_DestroyTexture};
    TexturePtr normalized{createNormalizedTextureFromSurface(fixture.renderer.get(), surface), SDL_DestroyTexture};
    REQUIRE(reference);
    REQUIRE(normalized);
    CHECK(normalized->format == SDL_PIXELFORMAT_RGBA32);
    CHECK(snapshot(surface) == before);
    SDL_BlendMode oldBlend{}, newBlend{};
    SDL_GetTextureBlendMode(reference.get(), &oldBlend);
    SDL_GetTextureBlendMode(normalized.get(), &newBlend);
    CHECK(newBlend == oldBlend);
    std::array<Uint8, 4> oldMod{}, newMod{};
    SDL_GetTextureColorMod(reference.get(), &oldMod[0], &oldMod[1], &oldMod[2]);
    SDL_GetTextureAlphaMod(reference.get(), &oldMod[3]);
    SDL_GetTextureColorMod(normalized.get(), &newMod[0], &newMod[1], &newMod[2]);
    SDL_GetTextureAlphaMod(normalized.get(), &newMod[3]);
    CHECK(newMod == oldMod);
    auto oldProps = SDL_GetTextureProperties(reference.get());
    auto newProps = SDL_GetTextureProperties(normalized.get());
    CHECK(SDL_GetNumberProperty(newProps, SDL_PROP_TEXTURE_COLORSPACE_NUMBER, 0)
        == SDL_GetNumberProperty(oldProps, SDL_PROP_TEXTURE_COLORSPACE_NUMBER, 0));
    CHECK(SDL_GetFloatProperty(newProps, SDL_PROP_TEXTURE_SDR_WHITE_POINT_FLOAT, 0)
        == SDL_GetFloatProperty(oldProps, SDL_PROP_TEXTURE_SDR_WHITE_POINT_FLOAT, 0));
    CHECK(SDL_GetFloatProperty(newProps, SDL_PROP_TEXTURE_HDR_HEADROOM_FLOAT, 0)
        == SDL_GetFloatProperty(oldProps, SDL_PROP_TEXTURE_HDR_HEADROOM_FLOAT, 0));
    for (auto scale : {SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR})
    {
        SDL_SetTextureScaleMode(reference.get(), scale);
        SDL_SetTextureScaleMode(normalized.get(), scale);
        for (int copies : {0, 1, 3})
        {
            INFO("target copies: " << copies);
            CHECK(fixture.draw(reference.get(), SDL_PIXELFORMAT_RGBA8888, copies)
                == fixture.draw(normalized.get(), SDL_PIXELFORMAT_RGBA32, copies));
        }
    }
}
}

TEST_CASE("New world targets clear to opaque black and preserve the renderer draw color", "[render][texture]")
{
    UploadFixture fixture;
    auto* renderer = fixture.renderer.get();
    TexturePtr target{SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_TARGET, 12, 6), SDL_DestroyTexture};
    REQUIRE(target);
    REQUIRE(SDL_SetRenderTarget(renderer, target.get()));
    REQUIRE(SDL_SetRenderDrawColor(renderer, 255, 0, 255, 127));
    REQUIRE(SDL_RenderClear(renderer));
    REQUIRE(SDL_SetRenderTarget(renderer, nullptr));
    REQUIRE(WorldRender::initializeTarget(renderer, target.get(), 8, 4));
    float sx{}, sy{};
    REQUIRE(SDL_GetRenderScale(renderer, &sx, &sy));
    CHECK(sx == 1.5f);
    CHECK(sy == 1.5f);
    Uint8 r{}, g{}, b{}, a{};
    REQUIRE(SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a));
    CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{255, 0, 255, 127}));
    SurfacePtr pixels{SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface};
    REQUIRE(pixels);
    for (const SDL_Point point : {SDL_Point{0, 0}, SDL_Point{11, 5}})
    {
        REQUIRE(SDL_ReadSurfacePixel(pixels.get(), point.x, point.y, &r, &g, &b, &a));
        CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{0, 0, 0, 255}));
    }
    REQUIRE(SDL_SetRenderTarget(renderer, nullptr));
}

TEST_CASE("Walking frames share character density and keep their logical pivot", "[scene][texture]")
{
    CHECK(TextureGroup::isCharacterGroup("resource/chess-walk"));
    CHECK(TextureGroup::isCharacterGroup("resource\\chess-walk"));
    CHECK_FALSE(TextureGroup::isFightGroup("resource/chess-walk"));
    CHECK(TextureGroup::isCharacterGroup("resource/fight/0"));
    CHECK_FALSE(TextureGroup::isCharacterGroup("resource/battle_vfx/common"));
    CHECK_FALSE(TextureGroup::isCharacterGroup("resource/kit-mountain-sect"));

    TextureWarpper idle, step;
    const std::array frames{&idle, &step};
    TextureGroup::initializeFrames(frames, {true, true}, 2, {});
    DecodedSpriteSurface image;
    image.rgba.reset(SDL_CreateSurface(104, 208, SDL_PIXELFORMAT_RGBA32));
    REQUIRE(image.rgba);
    for (auto* frame : frames)
    {
        CHECK(frame->pixelsPerUnit == 2);
        frame->setFrameAnchor(26, 104);
        frame->setFrameGeometry(image);
        CHECK(frame->w == 52);
        CHECK(frame->h == 104);
        CHECK(frame->dx == 26);
        CHECK(frame->dy == 104);
    }
}

TEST_CASE("Mixed VFX density preserves untrimmed canvases and logical anchors across retries", "[render][texture][vfx]")
{
    TextureWarpper low, high, pending;
    const std::array frames{&low, &high, &pending};
    const std::vector<bool> indices{true, true, true};
    TextureGroup::initializeFrames(frames, indices, 1, "1\n2");
    CHECK(low.pixelsPerUnit == 1);
    CHECK(high.pixelsPerUnit == 2);
    CHECK(pending.pixelsPerUnit == 2);

    for (auto* frame : frames)
    {
        frame->setFrameAnchor(7, -3);
        const int density = frame->pixelsPerUnit;
        SurfacePtr surface{SDL_CreateSurface(12 * density, 10 * density, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        REQUIRE(surface);
        REQUIRE(SDL_WriteSurfacePixel(surface.get(), 6 * density, 5 * density, 255, 128, 0, 255));
        std::array<char, 4096> bytes{};
        auto* stream = SDL_IOFromMem(bytes.data(), bytes.size());
        REQUIRE(stream);
        REQUIRE(SDL_SavePNG_IO(surface.get(), stream, false));
        const auto size = SDL_TellIO(stream);
        REQUIRE(SDL_CloseIO(stream));
        SpriteRawSource source;
        source.candidates.push_back({std::string(bytes.data(), size), {}});
        const auto decoded = decodeSpriteCandidates(source);
        REQUIRE(decoded.rgba);
        frame->setFrameGeometry(decoded);
        CHECK(frame->w == 12);
        CHECK(frame->h == 10);
        CHECK(frame->dx == 7);
        CHECK(frame->dy == -3);
        CHECK(decoded.whiteAlpha.empty());
        if (density == 2)
        {
            source.pixelsPerUnit = density;
            source.compact = true;
            const auto effect = decodeSpriteCandidates(source);
            REQUIRE(effect.rgba);
            CHECK(effect.rgba->w == 12);
            CHECK(effect.rgba->h == 10);
            CHECK(effect.whiteAlpha.empty());
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(effect.rgba.get(), 6, 5, &r, &g, &b, &a));
            CHECK(r == 255);
            CHECK(g == 128);
            CHECK(b == 0);
            CHECK(a == 64);
        }
    }
    pending.pendingUploads = 1;
    TextureGroup::initializeFrames(frames, indices, 1, "0");
    CHECK(low.pixelsPerUnit == 2);
    CHECK(high.pixelsPerUnit == 1);
    CHECK(pending.pixelsPerUnit == 2);
    CHECK(pending.dx == 7);
}

TEST_CASE("texture normalization preserves pixels and effective upload state", "[render][texture]")
{
    UploadFixture fixture;
    for (auto format : {SDL_PIXELFORMAT_RGB24, SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_RGBA32})
    for (auto blend : {SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_ADD})
    for (bool keyed : {false, true})
    {
        INFO("format: " << SDL_GetPixelFormatName(format) << " blend: " << blend << " keyed: " << keyed);
        SurfacePtr surface{SDL_CreateSurface(4, 1, format), SDL_DestroySurface};
        REQUIRE(surface);
        for (int x = 0; x < 4; ++x)
            REQUIRE(SDL_WriteSurfacePixel(surface.get(), x, 0, 211 - x * 37, 31 + x * 23, 83, x * 85));
        REQUIRE(SDL_SetSurfaceBlendMode(surface.get(), blend));
        REQUIRE(SDL_SetSurfaceColorMod(surface.get(), 137, 219, 71));
        REQUIRE(SDL_SetSurfaceAlphaMod(surface.get(), 173));
        if (keyed)
            REQUIRE(SDL_SetSurfaceColorKey(surface.get(), true, SDL_MapSurfaceRGBA(surface.get(), 174, 54, 83, 85)));
        checkUpload(fixture, surface.get());
    }
}

TEST_CASE("texture normalization preserves indexed color keys without keying duplicate colors", "[render][texture]")
{
    UploadFixture fixture;
    SurfacePtr surface{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_INDEX8), SDL_DestroySurface};
    REQUIRE(surface);
    auto* palette = SDL_CreateSurfacePalette(surface.get());
    REQUIRE(palette);
    const SDL_Color colors[]{{200, 30, 70, 255}, {200, 30, 70, 255}, {17, 213, 91, 128}, {0, 0, 0, 0}};
    REQUIRE(SDL_SetPaletteColors(palette, colors, 0, 4));
    auto* pixels = static_cast<Uint8*>(surface->pixels);
    for (int x = 0; x < 4; ++x) pixels[x] = static_cast<Uint8>(x);
    REQUIRE(SDL_SetSurfaceColorKey(surface.get(), true, 0));
    REQUIRE(SDL_SetSurfaceColorMod(surface.get(), 177, 233, 91));
    REQUIRE(SDL_SetSurfaceAlphaMod(surface.get(), 151));
    checkUpload(fixture, surface.get());
    for (int i = 0; i < 4; ++i)
    {
        CHECK(palette->colors[i].r == colors[i].r);
        CHECK(palette->colors[i].g == colors[i].g);
        CHECK(palette->colors[i].b == colors[i].b);
        CHECK(palette->colors[i].a == colors[i].a);
    }
}

TEST_CASE("texture normalization retains source color management", "[render][texture]")
{
    UploadFixture fixture;
    for (auto format : {SDL_PIXELFORMAT_BGRA32, SDL_PIXELFORMAT_RGBA32})
    {
        SurfacePtr surface{SDL_CreateSurface(4, 1, format), SDL_DestroySurface};
        REQUIRE(surface);
        REQUIRE(SDL_SetSurfaceColorspace(surface.get(), SDL_COLORSPACE_SRGB_LINEAR));
        auto props = SDL_GetSurfaceProperties(surface.get());
        REQUIRE(SDL_SetFloatProperty(props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 1.0f));
        REQUIRE(SDL_SetFloatProperty(props, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 2.0f));
        for (int x = 0; x < 4; ++x)
            REQUIRE(SDL_WriteSurfacePixel(surface.get(), x, 0, 32 + x * 48, 64, 128, 255));
        checkUpload(fixture, surface.get());
        CHECK(SDL_GetFloatProperty(props, SDL_PROP_SURFACE_SDR_WHITE_POINT_FLOAT, 0) == 1.0f);
        CHECK(SDL_GetFloatProperty(props, SDL_PROP_SURFACE_HDR_HEADROOM_FLOAT, 0) == 2.0f);
    }
}

TEST_CASE("Texture upload records the bounds of even faint sprite pixels", "[render][texture]")
{
    UploadFixture fixture;
    SurfacePtr pixels{SDL_CreateSurface(6, 7, SDL_PIXELFORMAT_BGRA32), SDL_DestroySurface};
    REQUIRE(pixels);
    REQUIRE(SDL_FillSurfaceRect(pixels.get(), nullptr, SDL_MapSurfaceRGBA(pixels.get(), 250, 250, 250, 0)));
    REQUIRE(SDL_WriteSurfacePixel(pixels.get(), 1, 3, 40, 50, 60, 1));
    REQUIRE(SDL_WriteSurfacePixel(pixels.get(), 4, 2, 40, 50, 60, 255));
    REQUIRE(SDL_WriteSurfacePixel(pixels.get(), 3, 5, 40, 50, 60, 255));
    SDL_Rect bounds{};
    TexturePtr uploaded{createNormalizedTextureFromSurface(fixture.renderer.get(), pixels.get(), &bounds),
        SDL_DestroyTexture};
    REQUIRE(uploaded);
    CHECK(bounds.x == 1);
    CHECK(bounds.y == 2);
    CHECK(bounds.w == 4);
    CHECK(bounds.h == 4);
}

TEST_CASE("White sprite masks retain alpha and leave padded rows intact", "[render][texture]")
{
    for (auto format : {SDL_PIXELFORMAT_RGBA32, SDL_PIXELFORMAT_BGRA32})
    {
        constexpr int pitch = 16;
        std::array<Uint8, pitch * 2> bytes{};
        bytes.fill(0x5a);
        SurfacePtr surface{SDL_CreateSurfaceFrom(3, 2, format, bytes.data(), pitch), SDL_DestroySurface};
        REQUIRE(surface);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 3; ++x)
                REQUIRE(SDL_WriteSurfacePixel(surface.get(), x, y, 12, 34, 56, (y * 3 + x) * 51));

        whitenTextureSurface(surface.get());
        for (int y = 0; y < 2; ++y)
        {
            for (int x = 0; x < 3; ++x)
            {
                Uint8 r, g, b, a;
                REQUIRE(SDL_ReadSurfacePixel(surface.get(), x, y, &r, &g, &b, &a));
                CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{255, 255, 255, Uint8((y * 3 + x) * 51)}));
            }
            for (int padding = 12; padding < pitch; ++padding) CHECK(bytes[y * pitch + padding] == 0x5a);
        }
    }
}

TEST_CASE("White mask upload preserves alpha and matches whitened RGBA rendering", "[render][texture]")
{
    UploadFixture fixture;
    SurfacePtr surface{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_BGRA32), SDL_DestroySurface};
    REQUIRE(surface);
    for (int x = 0; x < 4; ++x)
        REQUIRE(SDL_WriteSurfacePixel(surface.get(), x, 0, 20 + x * 40, 80, 150, x * 85));
    const auto before = snapshot(surface.get());

    TexturePtr mask{createWhiteMaskTextureFromSurface(fixture.renderer.get(), surface.get()), SDL_DestroyTexture};
    REQUIRE(mask);
    CHECK(snapshot(surface.get()) == before);

    SurfacePtr whitened{SDL_ConvertSurface(surface.get(), SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(whitened);
    whitenTextureSurface(whitened.get());
    TexturePtr reference{createNormalizedTextureFromSurface(fixture.renderer.get(), whitened.get()), SDL_DestroyTexture};
    REQUIRE(reference);
    SDL_SetTextureBlendMode(reference.get(), SDL_BLENDMODE_BLEND);

    // SDL's software renderer uses a >> 8 approximation for INDEX8 palette blending in SDL_RenderTexture (at most 1 LSB delta),
    // while geometry additive lighting and normal rendering must match the RGBA32 white mask across all four channels.
    const auto maskBlit = fixture.draw(mask.get(), SDL_PIXELFORMAT_RGBA32, 0);
    const auto refBlit = fixture.draw(reference.get(), SDL_PIXELFORMAT_RGBA32, 0);
    REQUIRE(maskBlit.size() == refBlit.size());
    for (std::size_t i = 0; i < maskBlit.size(); i += 4)
    {
        for (int c = 0; c < 3; ++c)
            CHECK(std::abs(int(maskBlit[i + c]) - int(refBlit[i + c])) <= 1);
    }

    // Geometry additive lighting and normal rendering must match the RGBA32 white mask across all four channels.
    const auto drawGeometry = [&](SDL_Texture* texture, SDL_BlendMode blend) {
        REQUIRE(SDL_SetRenderTarget(fixture.renderer.get(), nullptr));
        REQUIRE(SDL_SetRenderDrawColor(fixture.renderer.get(), 83, 61, 37, 101));
        REQUIRE(SDL_RenderClear(fixture.renderer.get()));
        REQUIRE(SDL_SetTextureBlendMode(texture, blend));
        const SDL_FColor tint{0.8f, 0.5f, 0.25f, 1.0f};
        const SDL_Vertex vertices[4] = {
            {{0, 0}, tint, {0, 0}},
            {{4, 0}, tint, {1, 0}},
            {{4, 1}, tint, {1, 1}},
            {{0, 1}, tint, {0, 1}},
        };
        const int indices[6] = {0, 1, 2, 2, 3, 0};
        REQUIRE(SDL_RenderGeometry(fixture.renderer.get(), texture, vertices, 4, indices, 6));
        SurfacePtr pixels{SDL_RenderReadPixels(fixture.renderer.get(), nullptr), SDL_DestroySurface};
        REQUIRE(pixels);
        std::vector<Uint8> result;
        for (int x = 0; x < 4; ++x)
        {
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(pixels.get(), x, 0, &r, &g, &b, &a));
            result.insert(result.end(), {r, g, b, a});
        }
        return result;
    };
    CHECK(drawGeometry(mask.get(), SDL_BLENDMODE_BLEND) == drawGeometry(reference.get(), SDL_BLENDMODE_BLEND));
    CHECK(drawGeometry(mask.get(), SDL_BLENDMODE_ADD) == drawGeometry(reference.get(), SDL_BLENDMODE_ADD));
}

TEST_CASE("SpriteAtlas packs RGBA sprites and white masks with transparent gutters and page rollover", "[render][texture][atlas]")
{
    UploadFixture fixture;
    SpriteAtlas atlas(16, 12);

    SurfacePtr red{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    SurfacePtr blue{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(red);
    REQUIRE(blue);
    for (int x = 0; x < 4; ++x)
    {
        REQUIRE(SDL_WriteSurfacePixel(red.get(), x, 0, 220, 40, 20, 255));
        REQUIRE(SDL_WriteSurfacePixel(blue.get(), x, 0, 20, 80, 230, 255));
    }

    const auto regionA = atlas.packRgba(fixture.renderer.get(), *red);
    const auto regionB = atlas.packRgba(fixture.renderer.get(), *blue);
    REQUIRE(regionA.packed);
    REQUIRE(regionB.packed);
    CHECK(regionA.texture == regionB.texture);
    CHECK(regionA.rect.x == SpriteAtlas::Padding);
    CHECK(regionA.rect.y == SpriteAtlas::Padding);
    CHECK(regionB.rect.x >= regionA.rect.x + regionA.rect.w + SpriteAtlas::Padding * 2);
    CHECK(atlas.colorPageCount() == 1);

    const auto linearA = atlas.packRgba(fixture.renderer.get(), *red, {}, {}, false, SDL_SCALEMODE_LINEAR);
    const auto linearB = atlas.packRgba(fixture.renderer.get(), *blue, {}, {}, false, SDL_SCALEMODE_LINEAR);
    REQUIRE(linearA.packed);
    REQUIRE(linearB.packed);
    CHECK(linearA.texture == linearB.texture);
    CHECK(linearA.texture != regionA.texture);
    SDL_ScaleMode filter{};
    REQUIRE(SDL_GetTextureScaleMode(linearA.texture, &filter));
    CHECK(filter == SDL_SCALEMODE_LINEAR);

    // Adjacent packed subregions must preserve exact source colors, and 1 px extruded borders (including corners) must not bleed transparency.
    REQUIRE(SDL_SetRenderTarget(fixture.renderer.get(), nullptr));
    REQUIRE(SDL_SetRenderDrawColor(fixture.renderer.get(), 0, 0, 0, 0));
    REQUIRE(SDL_RenderClear(fixture.renderer.get()));
    SDL_FRect srcA{float(regionA.rect.x), float(regionA.rect.y), float(regionA.rect.w), float(regionA.rect.h)};
    REQUIRE(SDL_RenderTexture(fixture.renderer.get(), regionA.texture, &srcA, nullptr));
    SurfacePtr pixels{SDL_RenderReadPixels(fixture.renderer.get(), nullptr), SDL_DestroySurface};
    REQUIRE(pixels);
    for (int x = 0; x < 4; ++x)
    {
        Uint8 r{}, g{}, b{}, a{};
        REQUIRE(SDL_ReadSurfacePixel(pixels.get(), x, 0, &r, &g, &b, &a));
        CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{220, 40, 20, 255}));
    }

    // Sampling the extruded corner gutter (x-1, y-1) must return the opaque edge color rather than transparent black.
    SDL_FRect gutterSample{float(regionA.rect.x - 1), float(regionA.rect.y - 1), 1.0f, 1.0f};
    SDL_FRect singlePixel{0, 0, 1, 1};
    REQUIRE(SDL_RenderClear(fixture.renderer.get()));
    REQUIRE(SDL_RenderTexture(fixture.renderer.get(), regionA.texture, &gutterSample, &singlePixel));
    SurfacePtr cornerPixels{SDL_RenderReadPixels(fixture.renderer.get(), nullptr), SDL_DestroySurface};
    REQUIRE(cornerPixels);
    Uint8 cr{}, cg{}, cb{}, ca{};
    REQUIRE(SDL_ReadSurfacePixel(cornerPixels.get(), 0, 0, &cr, &cg, &cb, &ca));
    CHECK((std::array{cr, cg, cb, ca} == std::array<Uint8, 4>{220, 40, 20, 255}));

    // Batched upload mode must flush all staged sprites on batch end, including partial-width single-copy bands and shelf backfills across batches.
    {
        SpriteAtlas batchedAtlas(64, 32);
        SurfacePtr green{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        SurfacePtr tallYellow{SDL_CreateSurface(4, 24, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        REQUIRE(green);
        REQUIRE(tallYellow);
        for (int x = 0; x < 4; ++x)
        {
            REQUIRE(SDL_WriteSurfacePixel(green.get(), x, 0, 30, 210, 60, 255));
            for (int y = 0; y < 24; ++y)
            {
                const Uint8 r = y == 23 ? 180 : 240;
                const Uint8 g = y == 23 ? 90 : 220;
                const Uint8 b = y == 23 ? 250 : 40;
                REQUIRE(SDL_WriteSurfacePixel(tallYellow.get(), x, y, r, g, b, 255));
            }
        }
        SpriteAtlasRegion bA{}, bB{}, bC{}, bD{};
        {
            // First batch: occupy only part of the page width (bandMaxX < pageWidth) to test full-page-pitch single-copy upload.
            SpriteAtlas::ScopedBatch batch(batchedAtlas);
            bA = batchedAtlas.packRgba(fixture.renderer.get(), *red);
            bB = batchedAtlas.packRgba(fixture.renderer.get(), *blue);
            REQUIRE(bA.packed);
            REQUIRE(bB.packed);
        }
        {
            // Second batch: backfill the first shelf (dirtyStartX > 0) and open a new shelf (dirtyStartX == 0) in the same batch.
            SpriteAtlas::ScopedBatch batch(batchedAtlas);
            bC = batchedAtlas.packRgba(fixture.renderer.get(), *green);
            bD = batchedAtlas.packRgba(fixture.renderer.get(), *tallYellow);
            REQUIRE(bC.packed);
            REQUIRE(bD.packed);
            CHECK(bC.rect.y == bA.rect.y);
            CHECK(bD.rect.y > bA.rect.y);
        }
        auto verifyRegionRowColor = [&](const SpriteAtlasRegion& region, int rowOffset, std::array<Uint8, 4> expected) {
            SDL_FRect src{float(region.rect.x), float(region.rect.y + rowOffset), float(region.rect.w), 1.0f};
            REQUIRE(SDL_RenderClear(fixture.renderer.get()));
            REQUIRE(SDL_RenderTexture(fixture.renderer.get(), region.texture, &src, nullptr));
            SurfacePtr readback{SDL_RenderReadPixels(fixture.renderer.get(), nullptr), SDL_DestroySurface};
            REQUIRE(readback);
            for (int x = 0; x < 4; ++x)
            {
                Uint8 r{}, g{}, b{}, a{};
                REQUIRE(SDL_ReadSurfacePixel(readback.get(), x, 0, &r, &g, &b, &a));
                CHECK((std::array{r, g, b, a} == expected));
            }
        };
        verifyRegionRowColor(bA, 0, {220, 40, 20, 255});
        verifyRegionRowColor(bB, 0, {20, 80, 230, 255});
        verifyRegionRowColor(bC, 0, {30, 210, 60, 255});
        verifyRegionRowColor(bD, 0, {240, 220, 40, 255});
        verifyRegionRowColor(bD, 23, {180, 90, 250, 255});
        verifyRegionRowColor(bD, 24, {180, 90, 250, 255});
    }

    // Allocate a new page when the first page is full; reject oversized sprites without leaving an empty page behind.
    SurfacePtr block{SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(block);
    const auto regionC = atlas.packRgba(fixture.renderer.get(), *block);
    const auto regionD = atlas.packRgba(fixture.renderer.get(), *block);
    REQUIRE(regionC.packed);
    REQUIRE(regionD.packed);
    CHECK(regionC.texture != regionD.texture);
    CHECK(atlas.colorPageCount() >= 2);
    CHECK_FALSE(atlas.canPack(13, 4));
    {
        SpriteAtlas tinyAtlas(8, 12);
        const auto tooBig = tinyAtlas.packRgba(fixture.renderer.get(), *block);
        CHECK_FALSE(tooBig.packed);
        CHECK(tinyAtlas.colorPageCount() == 0);
    }

    // White masks also pack into the atlas and blend cleanly through geometry rendering.
    const std::array<Uint8, 4> alphas{0, 85, 170, 255};
    const auto maskRegion = atlas.packWhiteMask(fixture.renderer.get(), 4, 1, alphas.data(), 4);
    REQUIRE(maskRegion.packed);
    CHECK(maskRegion.rect.w == 4);
    CHECK(maskRegion.rect.h == 1);
    CHECK((atlas.maskPageCount() == 1 || atlas.colorPageCount() >= 2));

    atlas.clear();
    CHECK(atlas.colorPageCount() == 0);
    CHECK(atlas.maskPageCount() == 0);
}

TEST_CASE("Crowd atlases group similar heights and reuse the space beside a taller pose", "[swarm][render][texture][atlas]")
{
    UploadFixture fixture;
    SpriteAtlas atlas(64, 62);
    auto pose = [&](int w, int h) {
        SurfacePtr pixels{SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        REQUIRE(pixels);
        return atlas.packRgba(fixture.renderer.get(), *pixels, {}, {}, false, SDL_SCALEMODE_LINEAR, SpriteAtlas::CrowdGroup);
    };
    const auto a = pose(12,31);
    const auto b = pose(12,44);
    REQUIRE(a.packed);
    REQUIRE(b.packed);
    CHECK(a.texture == b.texture);
    CHECK(a.rect.y == b.rect.y);
    CHECK(a.rect.x + a.rect.w < b.rect.x);
    const auto wide = pose(62,14);
    REQUIRE(wide.packed);
    CHECK(wide.texture == a.texture);
    CHECK(wide.rect.y > b.rect.y + b.rect.h);
    const auto small = pose(10,11);
    REQUIRE(small.packed);
    CHECK(small.texture == a.texture);
    CHECK(small.rect.y == a.rect.y);
    CHECK(small.rect.x > b.rect.x + b.rect.w);
    CHECK(atlas.colorPageCount() == 1);
}

TEST_CASE("SpriteAtlas publishes each sprite after its final row strip and retries the failed strip", "[render][texture]")
{
    UploadFixture fixture;
    SpriteAtlas atlas(512, 510);
    SurfacePtr shortSprite{SDL_CreateSurface(510, 8, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    SurfacePtr tallSprite{SDL_CreateSurface(510, 300, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(shortSprite);
    REQUIRE(tallSprite);
    std::vector<int> committed;
    atlas.beginBatch();
    REQUIRE(atlas.packRgba(fixture.renderer.get(), *shortSprite,
        [&](const auto&) { committed.push_back(1); }).packed);
    REQUIRE(atlas.packRgba(fixture.renderer.get(), *tallSprite,
        [&](const auto&) { committed.push_back(2); }).packed);
    atlas.endBatchWithoutFlush();
    CHECK_FALSE(atlas.uploadingPage());
    REQUIRE(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Uploaded);
    CHECK(atlas.uploadingPage());
    CHECK(committed == std::vector<int>{1});
    REQUIRE(atlas.hasPendingUploads());
    atlas.setUploadFnForTesting([](SDL_Texture*, const SDL_Rect*, const void*, int) { return false; });
    CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Failed);
    CHECK(atlas.uploadingPage());
    CHECK(committed == std::vector<int>{1});
    atlas.setUploadFnForTesting(nullptr);
    REQUIRE(atlas.flushAll());
    CHECK_FALSE(atlas.uploadingPage());
    CHECK(committed == std::vector<int>{1, 2});
}

TEST_CASE("cancelled preloads finish at most one strip per idle frame and leave failed uploads for retry",
    "[render][texture]")
{
    UploadFixture fixture;
    SpriteAtlas atlas(512, 510);
    SurfacePtr sprite{SDL_CreateSurface(510, 300, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(sprite);
    int committed{};
    const auto stage = [&] {
        atlas.beginBatch();
        REQUIRE(atlas.packRgba(fixture.renderer.get(), *sprite, [&](const auto&) { ++committed; }).packed);
        atlas.finishPreloadFrame(false);
        atlas.flushIdleFrame();
    };

    stage();
    // At a 512 pixel pitch this sprite needs three strips, all after cancellation.
    atlas.flushIdleFrame();
    atlas.flushIdleFrame();
    CHECK(committed == 0);
    atlas.flushIdleFrame();
    CHECK(committed == 1);
    CHECK_FALSE(atlas.hasPendingUploads());
    CHECK(atlas.reusableBandCapacityForTesting() == 0);

    stage();
    atlas.setUploadFnForTesting([](SDL_Texture*, const SDL_Rect*, const void*, int) { return false; });
    atlas.flushIdleFrame();
    atlas.setUploadFnForTesting(nullptr);
    for (int i = 0; i < 4; ++i) atlas.flushIdleFrame();
    CHECK(committed == 1);
    REQUIRE(atlas.hasPendingUploads());
    REQUIRE(atlas.flushAll());
    CHECK(committed == 2);
}

TEST_CASE("SpriteAtlas retains failed band and backfill uploads until retry succeeds", "[render][texture]")
{
    UploadFixture fixture;
    SurfacePtr red{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    SurfacePtr blue{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(red);
    REQUIRE(blue);
    for (int x = 0; x < 4; ++x)
    {
        REQUIRE(SDL_WriteSurfacePixel(red.get(), x, 0, 220, 40, 20, 255));
        REQUIRE(SDL_WriteSurfacePixel(blue.get(), x, 0, 20, 80, 230, 255));
    }

    auto alwaysFail = [](SDL_Texture*, const SDL_Rect*, const void*, int) -> bool { return false; };

    SpriteAtlas atlas(64, 32);
    SpriteAtlasRegion committedBand{};
    atlas.beginBatch();
    const auto stagedBand = atlas.packRgba(fixture.renderer.get(), *red,
        [&](const SpriteAtlasRegion& region) { committedBand = region; });
    atlas.endBatchWithoutFlush();
    REQUIRE(stagedBand.packed);
    CHECK(atlas.hasPendingUploads());
    CHECK_FALSE(committedBand.packed);

    // Simulate a failed band upload: commit callbacks must not run and staged pixels must be retained.
    atlas.setUploadFnForTesting(alwaysFail);
    CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Failed);
    CHECK(atlas.hasPendingUploads());
    CHECK_FALSE(committedBand.packed);

    // An immediate unbatched upload while a paused batch page is dirty must not corrupt the dirty page.
    atlas.setUploadFnForTesting(SDL_UpdateTexture);
    const auto immediate = atlas.packRgba(fixture.renderer.get(), *blue);
    REQUIRE(immediate.packed);
    CHECK(immediate.texture != stagedBand.texture);

    // Retry once uploads succeed: commits should fire and pixels should upload intact.
    CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Uploaded);
    CHECK_FALSE(atlas.hasPendingUploads());
    CHECK(committedBand.packed);
    CHECK(committedBand.texture == stagedBand.texture);

    // Backfill the same shelf (dirtyStartX > 0) and verify failure preservation + retry recovery.
    SpriteAtlasRegion committedBackfill{};
    atlas.beginBatch();
    const auto stagedBackfill = atlas.packRgba(fixture.renderer.get(), *blue,
        [&](const SpriteAtlasRegion& region) { committedBackfill = region; });
    atlas.endBatchWithoutFlush();
    REQUIRE(stagedBackfill.packed);
    CHECK(stagedBackfill.rect.y == stagedBand.rect.y);
    CHECK(atlas.hasPendingUploads());

    atlas.setUploadFnForTesting(alwaysFail);
    CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Failed);
    CHECK(atlas.hasPendingUploads());
    CHECK_FALSE(committedBackfill.packed);

    atlas.setUploadFnForTesting(SDL_UpdateTexture);
    CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Uploaded);
    CHECK_FALSE(atlas.hasPendingUploads());
    CHECK(committedBackfill.packed);

    REQUIRE(SDL_SetRenderTarget(fixture.renderer.get(), nullptr));
    REQUIRE(SDL_SetRenderDrawColor(fixture.renderer.get(), 0, 0, 0, 0));
    SDL_FRect src{float(committedBackfill.rect.x), float(committedBackfill.rect.y), float(committedBackfill.rect.w), 1.0f};
    REQUIRE(SDL_RenderClear(fixture.renderer.get()));
    REQUIRE(SDL_RenderTexture(fixture.renderer.get(), committedBackfill.texture, &src, nullptr));
    SurfacePtr readback{SDL_RenderReadPixels(fixture.renderer.get(), nullptr), SDL_DestroySurface};
    REQUIRE(readback);
    for (int x = 0; x < 4; ++x)
    {
        Uint8 r{}, g{}, b{}, a{};
        REQUIRE(SDL_ReadSurfacePixel(readback.get(), x, 0, &r, &g, &b, &a));
        CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{20, 80, 230, 255}));
    }
}

TEST_CASE("SpriteAtlas rolls back failed immediate uploads, discards optional failures, flushes per-page, and reuses band buffers",
    "[render][texture]")
{
    UploadFixture fixture;
    SurfacePtr red{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    SurfacePtr blue{SDL_CreateSurface(4, 1, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    SurfacePtr tall{SDL_CreateSurface(4, 24, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(red);
    REQUIRE(blue);
    REQUIRE(tall);
    for (int x = 0; x < 4; ++x)
    {
        REQUIRE(SDL_WriteSurfacePixel(red.get(), x, 0, 220, 40, 20, 255));
        REQUIRE(SDL_WriteSurfacePixel(blue.get(), x, 0, 20, 80, 230, 255));
        for (int y = 0; y < 24; ++y)
        {
            REQUIRE(SDL_WriteSurfacePixel(tall.get(), x, y, 60, 200, 110, 255));
        }
    }

    auto alwaysFail = [](SDL_Texture*, const SDL_Rect*, const void*, int) -> bool { return false; };

    // 1. Immediate upload failure on a new shelf rolls back so a subsequent batch never sees dirtyStartX == 0 above bandTopY.
    {
        SpriteAtlas atlas(64, 32);
        atlas.setUploadFnForTesting(alwaysFail);
        CHECK_FALSE(atlas.packRgba(fixture.renderer.get(), *red).packed);

        atlas.setUploadFnForTesting(SDL_UpdateTexture);
        atlas.beginBatch();
        const auto lower = atlas.packRgba(fixture.renderer.get(), *tall);
        const auto revisit = atlas.packRgba(fixture.renderer.get(), *blue);
        atlas.endBatchWithoutFlush();
        REQUIRE(lower.packed);
        REQUIRE(revisit.packed);
        CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::Uploaded);
        CHECK_FALSE(atlas.hasPendingUploads());

        // Recycled band buffer must be acquired on the next new-shelf band instead of sitting idle.
        CHECK(atlas.reusableBandCapacityForTesting() > 0);
        SurfacePtr taller{SDL_CreateSurface(4, 26, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        REQUIRE(taller);
        atlas.beginBatch();
        const auto nextBand = atlas.packRgba(fixture.renderer.get(), *taller);
        REQUIRE(nextBand.packed);
        CHECK(nextBand.rect.y > revisit.rect.y);
        CHECK(atlas.reusableBandCapacityForTesting() == 0);
        atlas.endBatch();
    }

    // 2. Optional staged uploads discard cleanly on upload failure without stalling preload.
    {
        SpriteAtlas atlas(64, 32);
        bool uploaded = false;
        bool discarded = false;
        atlas.beginBatch();
        const auto staged = atlas.packRgba(
            fixture.renderer.get(), *red,
            [&](const SpriteAtlasRegion&) { uploaded = true; },
            [&]() { discarded = true; },
            true);
        atlas.endBatchWithoutFlush();
        REQUIRE(staged.packed);

        atlas.setUploadFnForTesting(alwaysFail);
        CHECK(atlas.flushOneStep() == SpriteAtlas::FlushStatus::DiscardedOptional);
        CHECK_FALSE(atlas.hasPendingUploads());
        CHECK_FALSE(uploaded);
        CHECK(discarded);
    }

    // 3. flushPageFor() flushes only the target page and leaves unrelated dirty pages pending.
    {
        SpriteAtlas atlas(16, 12);
        SurfacePtr block{SDL_CreateSurface(10, 10, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
        REQUIRE(block);
        bool pageACommitted = false;
        bool pageBCommitted = false;
        atlas.beginBatch();
        const auto regA = atlas.packRgba(fixture.renderer.get(), *block,
            [&](const SpriteAtlasRegion&) { pageACommitted = true; });
        const auto regB = atlas.packRgba(fixture.renderer.get(), *block,
            [&](const SpriteAtlasRegion&) { pageBCommitted = true; });
        atlas.endBatchWithoutFlush();
        REQUIRE(regA.packed);
        REQUIRE(regB.packed);
        REQUIRE(regA.texture != regB.texture);

        CHECK(atlas.flushPageFor(regA.texture));
        CHECK(pageACommitted);
        CHECK_FALSE(pageBCommitted);
        CHECK(atlas.hasPendingUploads());

        CHECK(atlas.flushAll());
        CHECK(pageBCommitted);
        CHECK_FALSE(atlas.hasPendingUploads());
    }
}

TEST_CASE("Direct PNG decoder falls back past corrupt WebP in decodeRawSource and decodes concurrently", "[render][texture]")
{
    // 1x1 solid red PNG (RGBA = 255, 0, 0, 255).
    static constexpr auto validPng = std::to_array<unsigned char>({
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4,
        0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
        0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
        0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
    });
    const std::string corruptWebp("RIFF\x10\x00\x00\x00WEBPVP8 corrupted", 26);
    const std::string validPngBytes(reinterpret_cast<const char*>(validPng.data()), validPng.size());

    // Within a single decodeRawSource() call, a corrupt WebP candidate must fall through to the valid PNG candidate.
    TextureWarpper::RawSource fallbackSource;
    fallbackSource.fightSprite = true;
    fallbackSource.candidates.push_back({corruptWebp, {}});
    fallbackSource.candidates.push_back({validPngBytes, {}});
    CHECK(estimateSpritePixelBytes(fallbackSource) == 0);
    const auto fallbackDecoded = TextureWarpper::decodeRawSource(fallbackSource);
    REQUIRE(fallbackDecoded.rgba);
    CHECK(fallbackDecoded.rgba->w == 1);
    CHECK(fallbackDecoded.rgba->h == 1);
    CHECK(fallbackDecoded.alphaBounds.w == 1);
    REQUIRE(fallbackDecoded.whiteAlpha.size() == 1);
    CHECK(fallbackDecoded.whiteAlpha[0] == 255);
    {
        Uint8 r{}, g{}, b{}, a{};
        REQUIRE(SDL_ReadSurfacePixel(fallbackDecoded.rgba.get(), 0, 0, &r, &g, &b, &a));
        CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{255, 0, 0, 255}));
    }

    fallbackSource.fightSprite = false;
    fallbackSource.extractWhiteAlpha = true;
    const auto foreground = TextureWarpper::decodeRawSource(fallbackSource);
    REQUIRE(foreground.rgba);
    CHECK(foreground.whiteAlpha == std::vector<Uint8>{255});
    CHECK(foreground.alphaBounds.w == 0);

    fallbackSource.fightSprite = true;
    UiLoop loop([] {});
    const auto mainThread = std::this_thread::get_id();
    auto decode = [&]() -> UiTask<void> {
        std::vector<SpriteDecodeJob> jobs;
        for (int i = 0; i < 16; ++i) jobs.emplace_back(fallbackSource);
        for (auto& job : jobs)
        {
            auto decoded = co_await job.take();
            CHECK(std::this_thread::get_id() == mainThread);
            REQUIRE(decoded.rgba);
            CHECK(decoded.rgba->w == 1);
            CHECK(decoded.rgba->h == 1);
            CHECK(decoded.alphaBounds.w == 1);
            CHECK(decoded.alphaBounds.h == 1);
            REQUIRE(decoded.whiteAlpha.size() == 1);
            CHECK(decoded.whiteAlpha[0] == 255);
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(decoded.rgba.get(), 0, 0, &r, &g, &b, &a));
            CHECK((std::array{r, g, b, a} == std::array<Uint8, 4>{255, 0, 0, 255}));
        }
    };
    auto run = [&]() -> UiTask<void> {
        const auto finished = co_await boost::cobalt::left_race(decode(), uiTestTimeout());
        REQUIRE(finished == 0);
    };
    runUi(loop, run());
}

TEST_CASE("Cancelled sprite batches cannot resume a later waiter or outlive the UI executor", "[render][texture][coroutine]")
{
    UiLoop loop([] {});
    auto abandon = [&]() -> UiTask<void> {
        std::vector<SpriteDecodeJob> batch;
        for (int i = 0; i < 24; ++i) batch.emplace_back(SpriteRawSource{});
        co_await batch.back().take();
    };
    auto cancel = []() -> UiTask<void> { co_return; };
    auto run = [&]() -> UiTask<void> {
        const auto winner = co_await boost::cobalt::left_race(abandon(), cancel());
        CHECK(winner == 1);
        SpriteDecodeJob invalid(SpriteRawSource{});
        CHECK_FALSE((co_await invalid.take()).rgba);
        SpriteDecodeJob discarded(SpriteRawSource{});
    };
    runUi(loop, run());
}

TEST_CASE("Fight decode preserves authored alpha in the texture, bounds and white mask", "[render][texture]")
{
    constexpr int w = 16, h = 16;
    SurfacePtr surface{SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface};
    REQUIRE(surface);
    std::array<Uint8, w * h> alpha{};
    for (int y = 9; y < h; ++y)
        for (int x = 1; x < w - 1; ++x)
            if ((x + y) % 2 == 0) alpha[y * w + x] = 212;

    for (int i = 0; i < w * h; ++i)
        REQUIRE(SDL_WriteSurfacePixel(surface.get(), i % w, i / w, 3, 3, 3, alpha[i]));

    std::array<char, 8192> bytes{};
    auto* stream = SDL_IOFromMem(bytes.data(), bytes.size());
    REQUIRE(stream);
    REQUIRE(SDL_SavePNG_IO(surface.get(), stream, false));
    const auto size = SDL_TellIO(stream);
    REQUIRE(SDL_CloseIO(stream));

    SpriteRawSource source;
    source.fightSprite = true;
    source.candidates.push_back({std::string(bytes.data(), size), {}});
    CHECK(estimateSpritePixelBytes(source) == w * h * 5);
    const auto decoded = decodeSpriteCandidates(source);
    REQUIRE(decoded.rgba);
    CHECK(decoded.alphaBounds.x == 1);
    CHECK(decoded.alphaBounds.y == 9);
    CHECK(decoded.alphaBounds.w == w - 2);
    CHECK(decoded.alphaBounds.h == h - 9);
    REQUIRE(decoded.whiteAlpha.size() == alpha.size());
    for (int i = 0; i < w * h; ++i)
    {
        Uint8 r{}, g{}, b{}, a{};
        REQUIRE(SDL_ReadSurfacePixel(decoded.rgba.get(), i % w, i / w, &r, &g, &b, &a));
        CHECK(a == alpha[i]);
        CHECK(decoded.whiteAlpha[i] == alpha[i]);
    }

    auto legacy = source;
    legacy.compact = true;
    legacy.computeShadowFootprint = true;
    const auto cropped = decodeSpriteCandidates(legacy);
    REQUIRE(cropped.rgba);
    CHECK(cropped.cropOrigin.y == 8);
    CHECK(cropped.rgba->h == 8);
    CHECK(cropped.shadowFootprint.solidBounds.y == 1);
    CHECK(cropped.whiteAlpha.empty());
    source.pixelsPerUnit = 2;
    source.computeShadowFootprint = true;
    const auto hd = decodeSpriteCandidates(source);
    REQUIRE(hd.rgba);
    CHECK(hd.cropOrigin.x == 0);
    CHECK(hd.cropOrigin.y == 3);
    CHECK(hd.rgba->w == 16);
    CHECK(hd.rgba->h == 10);
    CHECK(hd.alphaBounds.y == 3);
    CHECK(hd.shadowFootprint.solidBounds.y == 3);
    REQUIRE(hd.whiteAlpha.size() == 160);
    for (int y = 0; y < hd.rgba->h; ++y)
        for (int x = 0; x < hd.rgba->w; ++x)
        {
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(hd.rgba.get(), x, y, &r, &g, &b, &a));
            CHECK(a == alpha[(y + hd.cropOrigin.y * 2) * w + x]);
            CHECK(a == hd.whiteAlpha[y * hd.rgba->w + x]);
        }
}

TEST_CASE("Baked 2x WebP frames retain their pivot, white mask and shadow", "[render][texture]")
{
    // Q80 16x16 with a 4x4 opaque square centered at (8,8), baked by bake_sprites.py.
    constexpr Uint8 image[] = {
        82,73,70,70,134,0,0,0,87,69,66,80,86,80,56,88,10,0,0,0,16,0,0,0,15,0,0,15,0,0,
        65,76,80,72,23,0,0,0,1,15,48,255,17,17,130,64,210,70,88,255,78,15,247,16,17,253,
        15,0,88,15,0,0,86,80,56,32,24,0,0,0,48,1,0,157,1,42,16,0,16,0,1,64,38,37,164,0,
        3,112,0,254,249,1,32,0,
        'K','Y','S','1',40,0,0,0,4,0,4,0,8,0,8,0,2,0,2,0,4,0,4,0,2,0,2,0,4,0,4,0,
        2,0,6,0,0,0,96,64,0,0,192,64,0,0,0,0
    };
    SpriteRawSource source;
    source.fightSprite = source.computeShadowFootprint = true;
    source.pixelsPerUnit = 2;
    source.candidates.push_back({std::string(reinterpret_cast<const char*>(image), sizeof(image)), {}});
    for (int density : {1, 2})
    {
        SpriteRawSource vfx;
        vfx.pixelsPerUnit = density;
        vfx.candidates = source.candidates;
        vfx.candidates.front().bytes[sizeof(image) - 45] = 'V';
        CHECK(estimateSpritePixelBytes(vfx) == 8 * 8 * 4);
        const auto effect = decodeSpriteCandidates(vfx);
        REQUIRE(effect.rgba);
        CHECK(effect.rgba->w == 8);
        CHECK(effect.cropOrigin.x == 4 / density);
        CHECK(effect.cropOrigin.y == 4 / density);
        CHECK(effect.whiteAlpha.empty());
        CHECK_FALSE(effect.shadowFootprint.valid);
    }
    CHECK(estimateSpritePixelBytes(source) == 8 * 8 * 5);
    const auto decoded = decodeSpriteCandidates(source);
    REQUIRE(decoded.rgba);
    CHECK(decoded.rgba->w == 8);
    CHECK(decoded.rgba->h == 8);
    CHECK(decoded.cropOrigin.x == 2);
    CHECK(decoded.cropOrigin.y == 2);
    CHECK(decoded.alphaBounds.x == 2);
    CHECK(decoded.alphaBounds.w == 4);
    CHECK(decoded.shadowFootprint.valid);
    CHECK(decoded.shadowFootprint.refX == 3.5f);
    CHECK(decoded.shadowFootprint.refY == 6.0f);
    CHECK(decoded.shadowFootprint.footLeft == 2);
    CHECK(decoded.shadowFootprint.footRight == 6);
    REQUIRE(decoded.whiteAlpha.size() == 64);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            CHECK(decoded.whiteAlpha[y * 8 + x] == ((x >= 2 && x < 6 && y >= 2 && y < 6) ? 255 : 0));

    auto crowd = source;
    crowd.compact = true;
    const auto compact = decodeSpriteCandidates(crowd);
    REQUIRE(compact.rgba);
    CHECK(compact.rgba->w == 4);
    CHECK(compact.rgba->h == 4);
    CHECK(compact.cropOrigin.x == decoded.cropOrigin.x);
    CHECK(compact.cropOrigin.y == decoded.cropOrigin.y);
    CHECK(compact.alphaBounds.x == 1);
    CHECK(compact.alphaBounds.w == 2);
    CHECK(compact.shadowFootprint.refX == 1.5f);
    CHECK(compact.shadowFootprint.refY == 3.f);
    CHECK(compact.shadowFootprint.footLeft == 1);
    CHECK(compact.shadowFootprint.footRight == 3);
    CHECK(compact.whiteAlpha.empty());
    CHECK(crowd.outputDensity() == 1);
    TextureWarpper detail, reduced;
    detail.pixelsPerUnit = source.outputDensity();
    reduced.pixelsPerUnit = crowd.outputDensity();
    for (auto* frame : {&detail, &reduced}) frame->setFrameAnchor(4, 7);
    detail.setFrameGeometry(decoded);
    reduced.setFrameGeometry(compact);
    CHECK(reduced.dx == detail.dx);
    CHECK(reduced.dy == detail.dy);
    CHECK(reduced.w == detail.w);
    CHECK(reduced.h == detail.h);
    crowd.extractWhiteAlpha = true;
    const auto flash = decodeSpriteCandidates(crowd);
    REQUIRE(flash.whiteAlpha.size() == 16);
    CHECK(flash.whiteAlpha[5] == 255);
    CHECK(flash.whiteAlpha[4] == 0);

    // The leftmost column of the square represents a painted trail. It can
    // stay bright or fade while the adjacent blade stays solid in both planes.
    auto difference = [](Uint8 amount) {
        std::array<Uint8, 64> plane{};
        for (int y = 2; y < 6; ++y) plane[8 * y + 2] = amount;
        constexpr auto count = static_cast<uLong>(plane.size());
        uLongf length = compressBound(count);
        std::string data(length, '\0');
        REQUIRE(compress(reinterpret_cast<Bytef*>(data.data()), &length, plane.data(), count) == Z_OK);
        data.resize(length);
        return data;
    };
    for (const Uint8 removed : {0, 170})
    {
        auto masked = source;
        const auto fade = removed ? difference(removed) : std::string{};
        const auto solid = difference(255 - removed);
        auto& bytes = masked.candidates[0].bytes;
        auto little = [](size_t size) {
            const auto n = static_cast<Uint32>(size);
            return std::string(reinterpret_cast<const char*>(&n), sizeof(n));
        };
        auto chunk = "KYSA" + little(4 + fade.size() + solid.size()) + little(fade.size()) + fade + solid;
        if (chunk.size() % 2) chunk += '\0';
        bytes.insert(sizeof(image) - 48, chunk);
        bytes.replace(4, 4, little(bytes.size() - 8));
        CHECK(estimateSpritePixelBytes(masked) == 8 * 8 * 5);
        auto frame = decodeSpriteCandidates(masked);
        REQUIRE(frame.rgba);
        REQUIRE(frame.whiteAlpha.size() == 64);
        CHECK(frame.cropOrigin.x == 2);
        CHECK(frame.cropOrigin.y == 2);
        for (int x : {2, 5})
        {
            Uint8 r{}, g{}, b{}, a{};
            REQUIRE(SDL_ReadSurfacePixel(frame.rgba.get(), x, 3, &r, &g, &b, &a));
            CHECK(a == 255 - removed);
            CHECK(frame.whiteAlpha[3 * 8 + x] == 0);
            CHECK(frame.whiteAlpha[3 * 8 + (7 - x)] == 255);
            mirrorFighterSurface(frame);
        }
        auto small = masked;
        small.compact = true;
        const auto reducedTrail = decodeSpriteCandidates(small);
        REQUIRE(reducedTrail.rgba);
        REQUIRE(reducedTrail.whiteAlpha.size() == 16);
        CHECK(reducedTrail.whiteAlpha[5] == 128);
        CHECK(reducedTrail.whiteAlpha[6] == 255);
        Uint8 r{}, g{}, b{}, a{};
        REQUIRE(SDL_ReadSurfacePixel(reducedTrail.rgba.get(), 1, 1, &r, &g, &b, &a));
        CHECK(a == 255 - removed/2);
        // A corrupt mask falls back to the intact color WebP.
        bytes[sizeof(image) - 48 + 12 + fade.size()] = 0;
        const auto recovered = decodeSpriteCandidates(masked);
        REQUIRE(recovered.rgba);
        CHECK(recovered.whiteAlpha == decoded.whiteAlpha);
        CHECK(snapshot(recovered.rgba.get()) == snapshot(decoded.rgba.get()));
    }

    // An authored reference point distinguishes the baked path from the fallback.
    source.candidates[0].bytes[sizeof(image) - 10] = 64; // 3.0f
    CHECK(decodeSpriteCandidates(source).shadowFootprint.refX == 3.0f);
    source.candidates[0].bytes[sizeof(image) - 40] = 63; // Outside the source image.
    CHECK(estimateSpritePixelBytes(source) == 16 * 16 * 5);
    CHECK(decodeSpriteCandidates(source).shadowFootprint.refX == 3.5f);
}

TEST_CASE("Fighter mirrors align trimmed color, mask, shadow and independently anchored copies", "[texture][fighter]")
{
    DecodedSpriteSurface frame;
    frame.rgba.reset(SDL_CreateSurface(8, 2, SDL_PIXELFORMAT_RGBA32));
    REQUIRE(frame.rgba);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 8; ++x)
        {
            const auto alpha = Uint8(8 * y + x);
            frame.whiteAlpha.push_back(alpha);
            REQUIRE(SDL_WriteSurfacePixel(frame.rgba.get(), x, y, 37, 55, Uint8(x), alpha));
        }
    frame.cropOrigin = {3, 6};
    frame.alphaBounds = {1, 0, 4, 2};
    frame.shadowFootprint = {{1, 0, 3, 2}, 2.5f, 2, .4f, true, 1, 4};
    const auto original = snapshot(frame.rgba.get());
    mirrorFighterSurface(frame);
    Uint8 r{}, g{}, b{}, a{};
    REQUIRE(SDL_ReadSurfacePixel(frame.rgba.get(), 1, 1, &r, &g, &b, &a));
    CHECK(b == 6);
    CHECK(a == 14);
    CHECK(frame.whiteAlpha[1] == 6);
    CHECK(frame.whiteAlpha[9] == a);
    CHECK(frame.alphaBounds.x == 3);
    CHECK(frame.shadowFootprint.solidBounds.x == 4);
    CHECK(frame.shadowFootprint.refX == 4.5f);
    CHECK(frame.shadowFootprint.slope == -.4f);
    CHECK(frame.shadowFootprint.footLeft == 4);
    CHECK(frame.shadowFootprint.footRight == 7);

    GroupInfo group;
    group.fighterPairs = {2, 3, 0, 1};
    TextureWarpper owner, copy;
    owner.group_info_ = copy.group_info_ = &group;
    owner.num_ = 2;
    copy.num_ = 3;
    owner.pixelsPerUnit = copy.pixelsPerUnit = 2;
    owner.setFrameAnchor(4, 12);
    owner.setFrameGeometry(frame);
    CHECK(owner.sourceIndex() == 0);
    CHECK(owner.dx == 3);
    CHECK(owner.dy == 6);
    CHECK(owner.cropLeft() == 3);
    copy.setFrameAnchor(8, 14);
    copy.sharePixels(owner);
    CHECK(copy.dx == -1);
    CHECK(copy.dy == 8);
    CHECK(copy.cropLeft() == 3);
    mirrorFighterSurface(frame);
    CHECK(snapshot(frame.rgba.get()) == original);
    CHECK(frame.whiteAlpha[9] == 9);
}

TEST_CASE("shared battle pixels retain separate pivots across atlas publication", "[texture][loading]")
{
    TextureWarpper owner, early, partial, late;
    owner.setFrameAnchor(28, 104);
    owner.dx -= 2;
    owner.dy -= 4;
    owner.w = 42;
    owner.h = 96;
    auto* color = reinterpret_cast<SDL_Texture*>(&owner);
    auto* mask = reinterpret_cast<SDL_Texture*>(&late);
    owner.pendingColorPages[0] = color;
    owner.pendingWhitePage = mask;
    owner.pendingUploads = 2;
    for (auto* copy : {&early, &partial, &late}) copy->setFrameAnchor(30, 108);
    early.sharePixels(owner);
    CHECK(early.isUploadPending());
    CHECK_FALSE(early.loaded);
    owner.pendingColorPages[0] = nullptr;
    owner.tex[0] = color;
    owner.tex_rect[0] = {130, 220, 42, 96};
    owner.finishUpload();
    CHECK(early.tex[0] == color);
    CHECK(early.pendingColorPages[0] == nullptr);
    CHECK(early.pendingUploads == 1);
    partial.sharePixels(owner);
    CHECK(partial.isUploadPending());
    CHECK_FALSE(early.loaded);
    owner.pendingWhitePage = nullptr;
    owner.tex_white = mask;
    owner.tex_white_rect = {20, 30, 42, 96};
    owner.finishUpload();
    late.sharePixels(owner);
    for (auto* copy : {&early, &partial, &late})
    {
        CHECK(copy->loaded);
        CHECK_FALSE(copy->isUploadPending());
        CHECK(copy->dx == 28);
        CHECK(copy->dy == 104);
        CHECK(copy->tex[0] == color);
        CHECK(copy->tex_white == mask);
        CHECK(copy->sourceRect().x == 130);
        CHECK(copy->whiteSourceRect().y == 30);
        CHECK_FALSE(copy->owns_tex[0]);
        CHECK_FALSE(copy->owns_tex_white);
    }
}

TEST_CASE("shared masks are visible before color and cannot hide a discarded color page", "[texture][loading]")
{
    TextureWarpper owner, copy;
    auto* color = reinterpret_cast<SDL_Texture*>(&owner);
    auto* mask = reinterpret_cast<SDL_Texture*>(&copy);
    owner.pendingColorPages[0] = color;
    owner.pendingWhitePage = mask;
    owner.pendingUploads = 2;
    copy.sharePixels(owner);
    owner.pendingWhitePage = nullptr;
    owner.tex_white = mask;
    owner.finishUpload();
    REQUIRE(copy.pendingWhitePage == nullptr);
    REQUIRE(copy.tex_white == mask);
    CHECK_FALSE(copy.owns_tex_white);
    CHECK(copy.pendingColorPages[0] == color);
    CHECK(copy.pendingUploads == 1);
    owner.pendingColorPages[0] = nullptr;
    owner.finishUpload();
    for (const auto* frame : {&owner, &copy})
    {
        CHECK_FALSE(frame->isUploadPending());
        CHECK_FALSE(frame->loaded);
        CHECK(frame->tex[0] == nullptr);
        CHECK(frame->tex_white == mask);
    }
}

TEST_CASE("centered dead sprites anchor on visible bounds and preserve center across mirroring and sharing", "[texture][loading]")
{
    DecodedSpriteSurface decoded;
    decoded.rgba.reset(SDL_CreateSurface(40, 24, SDL_PIXELFORMAT_RGBA32));
    REQUIRE(decoded.rgba);
    decoded.alphaBounds = {8, 4, 24, 16}; // logical (4, 2, 12, 8) -> center (10, 6)

    TextureWarpper owner, mirrored, shared;
    owner.pixelsPerUnit = 2;
    owner.center_anchor_ = true;
    owner.named_source_ = "dead";
    owner.setFrameGeometry(decoded);
    CHECK(owner.w == 20);
    CHECK(owner.h == 12);
    CHECK(owner.dx == 10);
    CHECK(owner.dy == 6);
    CHECK(owner.sourceBase() == "dead");

    DecodedSpriteSurface flipped;
    flipped.rgba.reset(SDL_CreateSurface(40, 24, SDL_PIXELFORMAT_RGBA32));
    REQUIRE(flipped.rgba);
    flipped.alphaBounds = {40 - 8 - 24, 4, 24, 16}; // mirrored visible x = 8..32 -> logical center (10, 6)
    mirrored.pixelsPerUnit = 2;
    mirrored.center_anchor_ = true;
    mirrored.mirrored_override_ = true;
    mirrored.named_source_ = "dead";
    mirrored.setFrameGeometry(flipped);
    CHECK(mirrored.mirrored());
    CHECK(mirrored.dx == 10);
    CHECK(mirrored.dy == 6);

    owner.tex[0] = reinterpret_cast<SDL_Texture*>(&owner);
    owner.tex_rect[0] = {10, 20, 40, 24};
    owner.loaded = true;
    shared.pixelsPerUnit = 2;
    shared.center_anchor_ = true;
    shared.sharePixels(owner);
    CHECK(shared.dx == 10);
    CHECK(shared.dy == 6);
    CHECK(shared.loaded);
}
