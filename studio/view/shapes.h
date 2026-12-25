#pragma once

#include "studio/view/mesh.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

// Where the shape and the model of a robot part or an object are, given its world pose.
namespace boron::studio {

inline core::Vec3 Mul(const core::Vec3& a, const core::Vec3& b) { return {a[0] * b[0], a[1] * b[1], a[2] * b[2]}; }

// Scale is negative on mirrored parts; extents never are.
inline core::Vec3 ScaledExtents(const core::Vec3& half, const core::Vec3& scale) {
    const core::Vec3 e = Mul(half, scale);
    return {std::abs(e[0]), std::abs(e[1]), std::abs(e[2])};
}

inline glm::mat4 ShapeModel(const auto& e, const core::Rigid& pose) {
    return ToGlm(pose) * glm::translate(glm::mat4(1.0f), ToGlm(Mul(e.proxy_center, e.transform.scale)));
}

inline glm::mat4 MeshModel(const auto& e, const core::Rigid& pose) {
    return glm::scale(ToGlm(pose), ToGlm(e.transform.scale));
}

}  // namespace boron::studio
