#pragma once

#include "Engine.h"
#include "Point.h"

#include <span>
#include <vector>

namespace BattleSceneRenderMath { struct WallFade; }
class BattleFogOfWar;

struct BattleWallShading
{
    static constexpr int Columns = 6;
    std::span<const BattleSceneRenderMath::WallFade> contacts;
    float anchorX{};
    float tileWidth = 36.f;
    float left = 1.f;
    float right = 1.f;
    bool sampleLight{};

    void applyFog(const BattleFogOfWar& fog, Pointf center, int ports, float rowStep);
};

// A batch is a contiguous run of one atlas page in painter order. Colored
// geometry, direct draws and target changes must respect the same ordering.
class BattleSpriteBatch
{
public:
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;

    void bind(Texture* texture);
    void flush();
    void append(Texture* texture, std::span<const SDL_Vertex> mesh, std::span<const int> triangles);
    // Callers may deform or light the returned vertices before the next submission.
    std::span<SDL_Vertex> sprite(Texture* texture, Rect source, SDL_FRect bounds, Color tint,
        bool flip = false, const BattleWallShading& shading = {});

private:
    Texture* page_{};
};
