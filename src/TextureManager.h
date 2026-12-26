#ifndef KYS_SRC_TEXTURE_MANAGER_H
#define KYS_SRC_TEXTURE_MANAGER_H

#include "AtlasManager.h"
#include "Engine.h"
#include "FighterCalibration.h"
#include "FileUtil.h"
#include "InMemZipReader.h"
#include "TextureUpload.h"
#include <array>
#include <cassert>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

// Image texture manager indexed by group name and numeric ID.
// A texture entry can hold up to 10 sub-textures, rendered randomly/cyclically for animation effects.
// Per-group image offsets are stored as int16[n][2]; UI element images should keep zero offset to simplify mouse hit-testing.

struct GroupInfo
{
    InMemZipReader zip;
    AtlasManager atlas;
    std::string path;
    int pixelsPerUnit = 1;
    std::vector<KysChess::FighterPose> fighterPoses;
    std::vector<int> fighterPairs;
    // Normalized lowercase filenames from the active zip or atlas, cached once per open/refresh for O(1) lookup.
    std::unordered_set<std::string> archiveEntries;
};

struct RenderInfo
{
    Color c{ 255, 255, 255, 255 };
    uint8_t alpha = 255;
    double zoom_x = 1;
    double zoom_y = 1;
    double angle = 0;
    uint8_t white = 0;
    std::vector<Color> color_v{ };
    std::vector<float> brightness_v{ };
    std::optional<int> animationPhase;
};

struct TextureWarpper
{
    enum
    {
        SUB_TEXTURE_COUNT = 10,
    };

    Texture* tex[SUB_TEXTURE_COUNT] = { nullptr };
    Texture* tex_white = nullptr;
    Rect tex_rect[SUB_TEXTURE_COUNT]{};
    Rect tex_white_rect{};
    bool owns_tex[SUB_TEXTURE_COUNT]{};
    bool owns_tex_white{};
    // Layout and anchors use game units. Atlas rectangles and shadow footprints use texels.
    int w = 0, h = 0, dx = 0, dy = 0;
    int pixelsPerUnit = 1;
    std::string named_source_;
    const KysChess::FighterPose* named_pose_{};
    bool mirrored_override_{};
    bool center_anchor_{};
    bool mirrored() const
    {
        return mirrored_override_
            || (group_info_ && !group_info_->fighterPairs.empty() && num_ >= 0 && group_info_->fighterPairs[num_] < num_);
    }
    int sourceIndex() const { return mirrored() && num_ >= 0 ? group_info_->fighterPairs[num_] : num_; }
    std::string sourceBase() const { return !named_source_.empty() ? named_source_ : std::to_string(sourceIndex()); }
    int cropLeft() const { return authoredAnchor_.x - (mirrored() ? w - dx : dx); }
    void setFrameAnchor(int x, int y)
    {
        authoredAnchor_ = {x, y};
        dx = x;
        dy = y;
    }
    void setFrameGeometry(const DecodedSpriteSurface& decoded)
    {
        assert(decoded.rgba->w % pixelsPerUnit == 0 && decoded.rgba->h % pixelsPerUnit == 0);
        w = decoded.rgba->w / pixelsPerUnit;
        h = decoded.rgba->h / pixelsPerUnit;
        if (center_anchor_)
        {
            const Rect visible = decoded.alphaBounds.w > 0 ? logicalBounds(decoded.alphaBounds) : Rect{0, 0, w, h};
            dx = visible.x + visible.w / 2;
            dy = visible.y + visible.h / 2;
            return;
        }
        dx = authoredAnchor_.x - decoded.cropOrigin.x;
        if (mirrored()) dx = w - dx;
        dy = authoredAnchor_.y - decoded.cropOrigin.y;
    }
    bool loaded = false;
    bool hasImage{};
    uint8_t pendingUploads{};
    Texture* pendingColorPages[SUB_TEXTURE_COUNT]{};
    Texture* pendingWhitePage{};
    int count = 1;
    int prev_show = -1;
    void setTex(Texture* t);

    bool isUploadPending() const { return pendingUploads > 0; }
    Texture* getTexture(int i = 0) { return tex[i]; }
    Rect sourceRect(int i = 0) const { return tex_rect[i].w > 0 ? tex_rect[i] : Rect{0, 0, w, h}; }
    FPoint sourceOrigin(int i = 0) const { return {static_cast<float>(tex_rect[i].x), static_cast<float>(tex_rect[i].y)}; }
    Rect whiteSourceRect() const { return tex_white_rect.w > 0 ? tex_white_rect : Rect{0, 0, w, h}; }
    FPoint whiteSourceOrigin() const { return {static_cast<float>(tex_white_rect.x), static_cast<float>(tex_white_rect.y)}; }
    Rect logicalBounds(Rect pixels) const
    {
        const int x = pixels.x / pixelsPerUnit;
        const int y = pixels.y / pixelsPerUnit;
        // Round outwards so a partially covered edge still contributes to the silhouette.
        return {x, y, (pixels.x + pixels.w + pixelsPerUnit - 1) / pixelsPerUnit - x,
            (pixels.y + pixels.h + pixelsPerUnit - 1) / pixelsPerUnit - y};
    }
    Rect atlasCrop(Rect src, Rect logical) const
    {
        return {src.x + logical.x * pixelsPerUnit, src.y + logical.y * pixelsPerUnit,
            logical.w * pixelsPerUnit, logical.h * pixelsPerUnit};
    }
    Rect sourceCrop(Rect logical, int i = 0) const { return atlasCrop(sourceRect(i), logical); }

    GroupInfo* group_info_ = nullptr;
    int num_ = -1;
    const KysChess::FighterPose* fighterPose() const
    {
        if (num_ < 0) return named_pose_;
        if (!group_info_ || group_info_->fighterPoses.empty()) return nullptr;
        return &group_info_->fighterPoses[num_];
    }
    std::span<const KysChess::FighterRun> fighterRuns() const
    {
        return fighter_runs_ ? std::span<const KysChess::FighterRun>(*fighter_runs_)
                             : std::span<const KysChess::FighterRun>{};
    }

    using RawCandidate = SpriteRawCandidate;
    using RawSource = SpriteRawSource;

    int minimumFrames() const;
    std::optional<std::vector<RawSource>> readAnimationSources(bool whiteMask) const;
    std::shared_ptr<TextureWarpper> stageAnimation() const;
    static bool stageFrame(const std::shared_ptr<TextureWarpper>& staged, int slot, const DecodedSpriteSurface& decoded, bool optional);
    bool publishAnimation(TextureWarpper& staged, int frames, bool whiteMask);

    // Read all ordered frame candidates on the main thread (webp->png, archive/atlas->loose file) for thread-safe decoding.
    std::optional<RawSource> readPrimarySource(bool whiteMask = false) const;
    static DecodedSpriteSurface decodeRawSource(const RawSource& source) { return decodeSpriteCandidates(source); }
    void applyPrimaryDecoded(DecodedSpriteSurface& decoded, bool optional = false);

    // One immutable battle frame can appear at several indices and pivots.
    // Only the original owns the uploaded pixels.
    void sharePixels(TextureWarpper& source)
    {
        assert(!tex[0] && !tex_white && !isUploadPending() && pixelsPerUnit == source.pixelsPerUnit);
        assert(mirrored() == source.mirrored());
        w = source.w;
        h = source.h;
        if (center_anchor_)
        {
            dx = source.dx;
            dy = source.dy;
        }
        else
        {
            dx = authoredAnchor_.x - source.cropLeft();
            if (mirrored()) dx = w - dx;
            dy = authoredAnchor_.y - (source.authoredAnchor_.y - source.dy);
        }
        alpha_bounds_ = source.alpha_bounds_;
        fighter_runs_ = source.fighter_runs_;
        shadow_footprints_[0] = source.shadow_footprints_[0];
        copyRegions(source);
        if (source.isUploadPending())
        {
            nextCopy_ = std::exchange(source.nextCopy_, this);
        }
    }

    void finishUpload()
    {
        assert(pendingUploads);
        if (!--pendingUploads) loaded = tex[0] != nullptr;
        // Color and mask pages can commit in either order. A synchronous
        // draw must see the committed page even while the other is pending.
        for (auto* copy = nextCopy_; copy;)
        {
            copy->copyRegions(*this);
            copy = pendingUploads ? copy->nextCopy_ : std::exchange(copy->nextCopy_, nullptr);
        }
        if (!pendingUploads) nextCopy_ = nullptr;
    }

    void load(bool optional = false, bool whiteMask = false);
    void createWhiteTexture();
    const std::optional<Rect>& alphaBounds() const { return alpha_bounds_; }
    const auto& kitSolidRows() const { return kit_solid_rows_; }
    const SpriteShadowFootprint& shadowFootprint(int i = 0) const
    {
        return shadow_footprints_[i >= 0 && i < SUB_TEXTURE_COUNT ? i : 0];
    }

private:
    TextureWarpper* nextCopy_{};
    void copyRegions(const TextureWarpper& source)
    {
        tex[0] = source.tex[0];
        tex_rect[0] = source.tex_rect[0];
        tex_white = source.tex_white;
        tex_white_rect = source.tex_white_rect;
        pendingColorPages[0] = source.pendingColorPages[0];
        pendingWhitePage = source.pendingWhitePage;
        pendingUploads = source.pendingUploads;
        loaded = source.loaded;
    }
    SDL_Point authoredAnchor_{};
    void recordFrameGeometry(int slot, const DecodedSpriteSurface& decoded);
    void destory();
    std::optional<Rect> alpha_bounds_;
    std::shared_ptr<const std::vector<KysChess::FighterRun>> fighter_runs_;
    std::array<Uint16, 16> kit_solid_rows_{}; // Primary Classic tile, one bit per sampled texel.
    SpriteShadowFootprint shadow_footprints_[SUB_TEXTURE_COUNT]{};
};

struct TextureGroup
{
    friend class TextureManager;

public:
    struct WalkFrame
    {
        TextureWarpper sprite;
        KysChess::FighterPose pose;
    };
    static constexpr int WalkFrames = 4;
    std::vector<TextureWarpper*> group_;
    std::array<TextureWarpper*, 2> dead_{};
    std::vector<WalkFrame> walk_;
    int inited_ = 0;
    GroupInfo info_;
    //ZipFile zip_;
    //ZipFile* getZip() { return &zip_; }
    //std::string path_;
    //const std::string& getPath() { return path_; }
    std::string getFileContent(const std::string& filename);

    int getTextureCount() const { return static_cast<int>(group_.size()); }
    TextureWarpper* deadSprite(bool mirror) const
    {
        auto* sprite = dead_[mirror ? 1 : 0];
        return sprite && sprite->hasImage ? sprite : nullptr;
    }

    TextureWarpper* walkSprite(int facing, float phase)
    {
        if (walk_.empty() || phase < 0) return nullptr;
        assert(facing >= 0 && facing < 4 && phase < 1);
        return &walk_[facing * WalkFrames + int(phase * WalkFrames)].sprite;
    }

    static bool isFightGroup(std::string_view path)
    {
        return path.contains("/fight/") || path.contains("\\fight\\");
    }

    static bool isBattleVfxGroup(std::string_view path)
    {
        return path.contains("/battle_vfx/") || path.contains("\\battle_vfx\\");
    }

    static bool isCharacterGroup(std::string_view path)
    {
        return isFightGroup(path) || path.ends_with("/chess-walk") || path.ends_with("\\chess-walk");
    }

    static void initializeFrames(std::span<TextureWarpper* const> frames, const std::vector<bool>& indices,
        int groupDensity, std::string_view hdFrameIds)
    {
        for (std::size_t i = 0; i < frames.size(); ++i)
        {
            auto* frame = frames[i];
            if (frame->tex[0] || frame->isUploadPending()) continue;
            frame->setFrameAnchor(0, 0);
            frame->pixelsPerUnit = groupDensity;
            frame->hasImage = i < indices.size() && indices[i];
            frame->loaded = false;
        }
        for (int id : FileUtil::findIntegers(hdFrameIds))
        {
            if (id < 0 || static_cast<std::size_t>(id) >= frames.size()) continue;
            auto* frame = frames[id];
            if (!frame->tex[0] && !frame->isUploadPending()) frame->pixelsPerUnit = 2;
        }
    }

protected:
    void init(const std::string& path, int load_from_path);
    void populateMetadata(const std::string& path, int load_from_path);
    //void loadTexture(int num, Texture* t);
    //void loadTextureWhite(int num, Texture* t);

private:
    void openZip(const std::string& filename);
    bool zipChecked_{};
};

class TextureManager
{
public:
    using RenderInfo = RenderInfo;
    enum class Availability
    {
        Failed = -1,
        Loading,
        Ready
    };

    // On WebAssembly, ensure lazy archives or loose files are downloaded before initializing a group or decoding.
    Availability prepareTexture(const std::string& group, int id);
    Availability prepareTexture(const TextureWarpper& texture, bool needsSource = false) const;
    void prefetchTexture(int encounter, const std::string& group, int id) const;

    static int cyclicFrameIndex(const TextureWarpper& tex, double timeSeconds, int phaseOffset = 0);

    static TextureManager* getInstance()
    {
        static TextureManager tm;
        return &tm;
    }

    void renderTexture(TextureWarpper* tex, int x, int y, const RenderInfo& info = { }, int w = -1, int h = -1);
    void renderTexture(const std::string& path, int num, int x, int y, const RenderInfo& info = { }, int w = -1, int h = -1);

    TextureWarpper* getTexture(const std::string& path, int num);
    // Cache lookup only; does not initialize groups or load textures.
    TextureWarpper* findTexture(const std::string& path, int num) const;
    const TextureGroup* findTextureGroup(const std::string& path) const;
    int getTextureGroupCount(const std::string& path);
    TextureGroup* getTextureGroup(const std::string& path);

    void setLoadFromPath(int l) { load_from_path_ = l; }

private:
    TextureManager();
    virtual ~TextureManager();
    std::string path_;
    int load_from_path_ = 0;    // 0: try zip/atlas first, fall back to directory; 1: load directly from directory
    std::map<const std::string, TextureGroup> map_;
};

#endif // KYS_SRC_TEXTURE_MANAGER_H
