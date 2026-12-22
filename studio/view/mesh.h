#pragma once

#ifndef GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#endif
#include <glm/glm.hpp>

#include "core/math3d.h"

#include <cstdint>
#include <vector>

namespace autobot::studio {

struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    uint32_t rgba = 0xFFFFFFFFu;  // R in the low byte
    glm::vec2 uv{0.0f};
};

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

uint32_t PackColor(glm::vec3 c);

// Unit primitives: half extents, radius and half height are all 1. Cone points along +Z from z=0 to 1.
MeshData MakeBox();
MeshData MakeSphere();
MeshData MakeCylinder();
MeshData MakeCone();
MeshData MakeTerrain(const core::ProjectData& project);

inline glm::vec3 ToGlm(const core::Vec3& v) { return {v[0], v[1], v[2]}; }
inline core::Vec3 FromGlm(const glm::vec3& v) { return {v.x, v.y, v.z}; }
glm::mat4 ToGlm(const core::Rigid& r);

struct Ray {
    glm::vec3 origin;
    glm::vec3 dir;  // unit length
};

// Terrain is centred on the origin. Points outside are clamped to the edge.
float TerrainHeightAt(const core::ProjectData& p, float x, float y);
// Distance along the ray, or a negative value on a miss.
float RaycastTerrain(const core::ProjectData& p, const Ray& ray, float max_dist = 2000.0f);
// `to_local` maps world to the shape's own frame; the shape is centred on that frame's origin.
float RaycastShape(core::ProxyShape shape, const core::Vec3& half_extents, const glm::mat4& to_local, const Ray& ray);

}  // namespace autobot::studio
