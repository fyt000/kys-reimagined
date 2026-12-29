#pragma once

#include "BattleFightLayout.h"
#include "BattleWugongVfx.h"
#include "BiomeKit.h"
#include "Color.h"
#include "SwarmWorld.h"

#include <map>
#include <vector>

struct TextureGroup;
struct TextureWarpper;
namespace ScenePreloader { class LoadQueue; }

namespace KysChess::Swarm
{
// IDs follow tools/art/pack_swarm_world.py. All architecture is built from connected scene tiles.
enum class WorldArt
{
    Chest, OpenChest, Stone, Drum, Bell, Sword, Boulder, Basin, Lamp, Incense,
    Blades, Spears, Dummy, Cart, Barrow, Plant, TreePot, Candles, Votives, Teaware, Rope,
    Reeds, Pampas, Grass, Tree, FruitTree, HandDrum, Fish,
    Bamboo, CaneX = Bamboo + 12, CaneY = CaneX + 4, Water = CaneY + 4, Rim = Water + 16,
    Lotus = Rim + 46, Slate = Lotus + 49, Haze = Slate + 64, Wet, Glints, Count
};

struct Theme
{
    BiomeThemeOverride atmosphere;
    BiomeKitSpriteRef ground;
    std::array<BiomeKitSpriteRef, 4> obstacles;
    std::array<BiomeKitSpriteRef, 4> decorations;
    Color shade;
    Color mote;
    BiomeKitSpriteRef path;
    Color pathTint;
    std::array<BiomeKitSpriteRef, 3> accents;
};

struct Fighter
{
    TextureGroup* group{};
    BattleFightLayout layout;
    int first{};
    float scale = 1;
    bool paired{};
    bool complete{};
    std::array<TextureWarpper*, 2> fallen{};

    struct Pose
    {
        TextureWarpper* sprite;
        bool flip;
        float scale;
    };
    Pose pose(Pointf facing, float phase, int requestedStyle = -1) const;
};

enum class EffectArt { Venom, Fire, Frost, Ward, Jade, Azure, Violet, Medicine, Magnet, Coin, Chest, DangerRing, DangerStroke, Count };

struct Technique
{
    TextureGroup* group{};
    std::optional<BattleVfxProfile> profile;
    int style{};
    int sound{};
    int hitSound = 12;
};

class Assets
{
public:
    static void menu(ScenePreloader::LoadQueue& queue, const Catalog& content);
    void prepare(ScenePreloader::LoadQueue& queue, const Catalog& content, Expedition expedition);
    const Theme& theme() const;
    TextureWarpper* tile(int x, int y) const { return tiles_[(x & 7) + (y & 7) * 8]; }
    TextureWarpper* pathTile(int x, int y) const { return pathTiles_[(x & 3) + (y & 3) * 4]; }
    TextureWarpper* sprite(BiomeKitSpriteRef ref) const;
    TextureWarpper* world(WorldArt art, int offset = 0) const;
    TextureWarpper* effect(EffectArt art) const;
    TextureWarpper* shoreline(int code) const { return edges_[code]; }
    TextureWarpper* floor(Surface kind, int x, int y) const;
    BiomeKitSpriteRef wall(House house, int ports) const;
    const Fighter& fighter(int bank) const { return fighters_[bank]; }
    const Technique& technique(Art art) const { return art == Art::Count ? hostile_ : techniques_[id(art)]; }
    const Technique& counter(Counter move) const { return counters_[id(move)]; }

private:
    Stage stage_{};
    std::vector<Fighter> fighters_;
    Table<Art, Technique> techniques_{};
    Table<Counter, Technique> counters_{};
    Technique hostile_;
    std::map<BiomeKitPack, TextureGroup*> packs_;
    TextureGroup* world_{};
    TextureGroup* effects_{};
    std::array<TextureWarpper*, 256> edges_{};
    std::array<TextureWarpper*, 64> tiles_{};
    std::array<TextureWarpper*, 16> pathTiles_{};
};
} // namespace KysChess::Swarm
