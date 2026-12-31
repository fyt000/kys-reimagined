#pragma once

#include "SwarmAssets.h"
#include "SwarmGame.h"
#include "SwarmWarnings.h"
#include "BattleAtmosphereRenderer.h"
#include "BattlePresentationEffects.h"
#include "BattleVfxRenderer.h"
#include "SwarmSight.h"
#include "BattleFootwork.h"
#include "BattleSceneRenderMath.h"
#include "BattleSpriteBatch.h"
#include "Engine.h"

#include <memory>

namespace KysChess::Swarm
{
// Logical coordinates on the shared 1280 x 720 canvas. World distances remain circular in simulation.
inline const Pointf ViewCenter{640, 379};
inline Pointf project(Pointf position, Pointf camera)
{
    return Projection.screen(position, camera, ViewCenter);
}

class CameraShake
{
public:
    void add(float strength) { pending_ = std::max(pending_, strength); }
    Pointf offset(double nowMs, bool enabled);

private:
    float pending_{};
    float amplitude_{};
    double startMs_{};
};

class Renderer
{
public:
    explicit Renderer(const Assets& assets);
    void draw(const Game& game, FrameSample sample, bool reduced);
    void addShake(float amount) { shake_.add(amount); }
    const Sight& sight() const { return sight_; }

private:
    const Assets& assets_;
    Pointf camera_;
    CameraShake shake_;
    Climate weather_;
    FrameSample sample_;
    float frame_{};
    double time_{};
    BattleSpriteBatch batch_;
    BattleSceneRenderMath::FighterWallFades wallFades_{std::pmr::get_default_resource(), 48};
    BattleAtmosphereRenderer sky_;
    Sight sight_;
    BattleFogOfWar::ActorLightColumn column_;
    std::vector<BattleOutdoorProp> props_;
    std::vector<BattleSilhouetteCaster> casters_;
    std::vector<BattleFogLight> lights_;
    BattleWaveRenderer waves_{std::pmr::get_default_resource(), BattleVfxTextureScale::Game};
    std::vector<BattleAttackEffect> crests_;
    std::size_t activeCrests_{};
    BattleAttackEffect pulse_, link_;
    using TexturePtr = std::unique_ptr<Texture, decltype(&SDL_DestroyTexture)>;
    BattleLightingRenderer lighting_;
    TexturePtr fogTexture_{nullptr, SDL_DestroyTexture};
    std::vector<float> fogCoverage_;
    int fogRevision_{};
    Pointf fogCamera_;
    bool software_{};
    bool reduced_{};
    TexturePtr terrainPass_{nullptr, SDL_DestroyTexture};
    TexturePtr groundCache_{nullptr, SDL_DestroyTexture};
    TexturePtr previousGround_{nullptr, SDL_DestroyTexture};
    struct GroundTile
    {
        TextureWarpper* sprite;
        Pointf position;
        bool overlay{};
        std::array<float, 4> alpha{1, 1, 1, 1};
        Surface surface{};
        int layer{};
    };
    std::vector<GroundTile> terrainTiles_;
    std::vector<Pointf> ripples_;
    struct Rampart { Pointf position; int ports; };
    std::vector<Rampart> ramparts_;
    int terrainColumn_{}, terrainRow_{};
    struct Sprite
    {
        TextureWarpper* texture;
        Pointf foot;
        float scale;
        Color tint;
        bool flip{};
        bool fighter{};
        float lift{};
        BiomeKitSpriteRef ref{};
        bool echo{};
        int motion = -1;
        float angle{};
        bool fallen{};
        bool distant{};
        bool crowd{};
        int wallPorts{};
        bool hero{};
        int lantern = -1;
        std::size_t insertionOrder{};
        const BattleStatusVfx::Pulses* cues{};
        float cueScale{};

        struct Placement { Pointf pivot; float scale; };
        Placement placement() const;
        SDL_FRect bounds() const;
    };
    std::vector<Sprite> sprites_;
    struct Lantern { Pointf base; float height; float strength; };
    std::vector<Lantern> lanterns_;
    float pressure_{};
    std::vector<Warning> warnings_;
    Pointf marker_;
    struct HealthBar { int serial; Pointf center; float fraction; bool invincible; };
    std::vector<HealthBar> bars_;
    std::vector<BattleFootworkPose> motions_;
    BattleSceneRenderMath::SpriteSurfaceMesh strideMesh_;

    void quad(TextureWarpper* sprite, Pointf anchor, Pointf pivot, Pointf scale,
        Color tint, bool flip = false, float angle = 0);
    void quad(TextureWarpper* sprite, Pointf anchor, Pointf pivot, float scale, Color tint, bool flip = false)
    {
        quad(sprite, anchor, pivot, {scale, scale}, tint, flip);
    }
    void stamp(EffectArt art, Pointf center, float width, float height, float alpha = 1.f, bool flip = false);
    void line(Pointf start, Pointf end, float width, Color tint);
    void taper(Pointf a, Pointf b, float widthA, float widthB, Color start, Color end);
    void ellipse(Pointf center, float rx, float ry, Color edge, Color fill, int segments = 24);
    void ring(Pointf center, float radius, float width, Color color, float arc = 1.f);
    void image(const Sprite& sprite, std::span<const BattleSceneRenderMath::WallFade> fades);
    void illuminate(const Sprite& sprite, std::span<SDL_Vertex> vertices,
        const BattleFogOfWar::SpriteSurface& surface, int stride);
    Pointf lightPoint(Pointf screen, float height = 0) const;
    void updateFog();
    void drawFog();
    void step(Sprite& sprite, Pointf heading, float stride, float weight);
    void terrain(const Combat& fight);
    void hiddenMark(const Combat& fight);
    void prepareTerrainPass();
    Sprite* scenery(TextureWarpper* tex, Pointf foot, float scale, float opacity,
        BiomeKitSpriteRef ref = {}, bool flip = false, int wallPorts = 0, float lift = 0);
    void prop(WorldArt art, Pointf p, float scale, float opacity = 1, bool flip = false, float lift = 0);
    void rooms(const World& world);
    void fixture(const Lantern& lamp);
    void conditions(const Combat& fight);
    void haze();
    void fieldTexture(WorldArt art, Pointf offset, float scale, Color tint);
    void rebuildGround(const World& world, int column, int row);
    void paintGround(Pointf offset, int width, int height, Rect cached = {});
    void cacheGround(int shiftX, int shiftY, bool reuse);
    SDL_FRect groundSource() const;
    void ground(const World& world);
    void addCaster(const Sprite& sprite);
    void prepareWave(const WaveFront& wave, Battle::BattleAttackForm shape, const Technique& skill);
    void groundWaves(const Combat& fight);
    void lightScene(const Combat& fight);
    void prepareActors(const Combat& fight);
    void drawSprites(int frame);
    void drawStatus(const Sprite& sprite, int frame);
    void cues(const Game& game);
    void windup(const World& world, const Enemy& enemy);
    void telegraphs();
    void trialArea(const Trial& trial);
    void towerGate(const TowerGate& gate);
    void pickups(const Combat& fight);
    void attacks(const Combat& fight);
    void damageNumbers(const Combat& fight);
    void drawMarkers(const Combat& f);
    void enemyShots(const Combat& fight);
    void atmosphere(const Combat& fight);
    float effectOpacity(Art art, Pointf position, bool flight) const;
    void impact(const Effect& effect, Pointf position, float size);
    void projectile(const Missile& shot, int frame, bool ground);
};
} // namespace KysChess::Swarm
