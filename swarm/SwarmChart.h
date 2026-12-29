#pragma once

#include "SwarmGame.h"
#include "SwarmSight.h"
#include "TextureManager.h"
#include "UiTask.h"
#include "UiTypes.h"

namespace KysChess::Swarm
{
// Two viewport-sized textures use the same terrain and exploration data. The paused
// route picker can change scale without touching the radar behind it.
class Chart
{
public:
    Chart(const Game& game, const Sight& sight);
    Chart(const Chart&) = delete;
    Chart& operator=(const Chart&) = delete;

    UiTask<> open(UiFlow& ui);
    const Landmark* pinned() const;
    const Landmark* target() const;
    bool discovered(const Landmark& site) const;
    void draw(UiRect frame, float scale, bool expanded, FrameSample sample = {});
    float routeScale(UiRect frame) const;
    static UiPoint project(UiRect frame, float scale, Pointf offset);

private:
    const Game& game_;
    const Sight& sight_;
    struct Raster
    {
        std::unique_ptr<Texture, decltype(&SDL_DestroyTexture)> texture{nullptr, SDL_DestroyTexture};
        TextureWarpper image;
        bool prepare(int width, int height, SDL_BlendMode mode);
        void paint(auto sample);
    };
    struct Layer
    {
        Raster terrain, mask, enemies;
        Pointf center;
        float scale{};
        int revision{};
        float pressureTick = -1;
        float pressureScale{};
        int pressureRevision{};
    };
    Layer radar_, route_;
    std::vector<Color> radarTerrain_;
    std::vector<unsigned> pressure_;
    const Landmark* pin_{};
    void drawTerrain(Layer& layer, UiRect frame, float scale, Pointf player);
    void drawEnemies(Layer& layer, UiRect frame, float scale, bool expanded, FrameSample sample);
    Color terrainColor(Pointf p) const;
    void drawRooms(UiRect frame, float scale, Pointf player) const;
};
} // namespace KysChess::Swarm
