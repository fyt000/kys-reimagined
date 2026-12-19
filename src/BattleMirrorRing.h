#pragma once

#include "Point.h"
#include <SDL3/SDL_render.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

struct BattleWaveSample;

// The crest, its two reflections and their ornaments share one untextured mesh.
class BattleMirrorRing
{
public:
    static constexpr int FrameCount = 16;
    static constexpr int FrameWidth = 128, FrameHeight = 2048;
    static constexpr float DesignWidth = 58.f;
    static float widthAt(float width, float radius) { return std::min(width, DesignWidth * radius / 80.f); }
    static constexpr SDL_Rect frameRect(int index) { return {index * FrameWidth, 0, FrameWidth, FrameHeight}; }

    bool preload(SDL_Renderer* renderer);
    SDL_Texture* atlas() const { return atlas_.get(); }

    bool build(Pointf origin, float radius, const BattleWaveSample& wave, float alpha,
        const std::function<std::optional<Pointf>(Pointf)>& project);

    std::span<const SDL_Vertex> vertices() const { return vertices_; }
    std::span<const int> indices() const { return indices_; }

private:
    void prepareMesh(bool strip);
    template<class Project>
    bool buildMesh(float phase, float alpha, bool strip, Project project);
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> atlas_{nullptr, SDL_DestroyTexture};
    std::vector<SDL_Vertex> vertices_;
    std::vector<int> indices_;
};
