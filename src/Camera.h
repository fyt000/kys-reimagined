#ifndef KYS_SRC_CAMERA_H
#define KYS_SRC_CAMERA_H

#include "Point.h"
#include <glm/vec3.hpp>
#include <array>
#include <vector>

class Camera
{
public:
    Camera(Pointf position, Pointf center, float width, float height, float fov, float nearPlane);

    float horizonY() const;
    float getDepth(const Pointf& p) const;

    float getNearPlane() const { return near_plane_; }
    Pointf forward() const { return {forward_.x, forward_.y, forward_.z}; }
    Pointf right() const { return {right_.x, right_.y, right_.z}; }
    float viewportWidth() const { return halfWidth_ * 2.0f; }
    float viewportHeight() const { return halfHeight_ * 2.0f; }

    Pointf project(Pointf point) const;
    std::vector<Pointf> getProj(const std::vector<Pointf>& points) const;
    bool boxMayBeVisible(Pointf minimum, Pointf maximum) const;
    bool sameProjection(const Camera& other) const;

private:
    glm::vec3 position_, forward_, right_, up_;
    std::array<glm::vec3, 4> sides_;
    float halfWidth_{}, halfHeight_{}, focal_{}, near_plane_{};
};

#endif // KYS_SRC_CAMERA_H
