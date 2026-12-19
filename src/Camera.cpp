#include "Camera.h"
#include <algorithm>

#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

namespace
{
glm::vec3 vectorOf(Pointf p)
{
    return {p.x, p.y, p.z};
}
}

Camera::Camera(Pointf position, Pointf center, float width, float height, float fov, float nearPlane)
    : position_(vectorOf(position)), forward_(vectorOf(center) - position_),
      halfWidth_(width * 0.5f), halfHeight_(height * 0.5f), near_plane_(nearPlane)
{
    forward_ = forward_ == glm::vec3(0) ? glm::vec3(0, 1, 0) : glm::normalize(forward_);
    const glm::vec3 axis = forward_.x == 0 && forward_.y == 0 ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
    right_ = glm::normalize(glm::cross(forward_, axis));
    up_ = glm::cross(right_, forward_);
    focal_ = halfHeight_ / std::tan(glm::radians(fov) * 0.5f);
    const auto horizontal = forward_ * (halfWidth_ / focal_);
    const auto vertical = forward_ * (halfHeight_ / focal_);
    sides_ = {horizontal + right_, horizontal - right_, vertical + up_, vertical - up_};
}

float Camera::horizonY() const
{
    // The vanishing line of the ground plane can lie outside the viewport.
    return halfHeight_ + focal_ * forward_.z / std::hypot(forward_.x, forward_.y);
}

float Camera::getDepth(const Pointf& p) const
{
    return glm::dot(vectorOf(p) - position_, forward_);
}

Pointf Camera::project(Pointf point) const
{
    const auto relative = vectorOf(point) - position_;
    const float z = std::max(glm::dot(relative, forward_), near_plane_);
    const float scale = focal_ / z;
    return {halfWidth_ + glm::dot(relative, right_) * scale,
        halfHeight_ - glm::dot(relative, up_) * scale, z};
}

std::vector<Pointf> Camera::getProj(const std::vector<Pointf>& points) const
{
    std::vector<Pointf> out;
    out.reserve(points.size());
    for (const auto& point : points) out.push_back(project(point));
    return out;
}

bool Camera::boxMayBeVisible(Pointf minimum, Pointf maximum) const
{
    const auto center = (vectorOf(minimum) + vectorOf(maximum)) * .5f - position_;
    const auto extent = (vectorOf(maximum) - vectorOf(minimum)) * .5f;
    // Discard only when the entire region lies outside a single clipping plane; regions straddling the near plane or viewport edge are still processed.
    const auto outside = [&](glm::vec3 normal, float boundary) {
        constexpr float tolerance = .01f;
        const float farthest = glm::dot(center, normal) + glm::dot(extent, glm::abs(normal));
        return farthest < boundary - tolerance;
    };
    return !outside(forward_, near_plane_) && std::ranges::none_of(sides_, [&](glm::vec3 side) { return outside(side, 0); });
}

bool Camera::sameProjection(const Camera& other) const
{
    return position_ == other.position_ && forward_ == other.forward_
        && halfWidth_ == other.halfWidth_ && halfHeight_ == other.halfHeight_ && focal_ == other.focal_
        && near_plane_ == other.near_plane_;
}
