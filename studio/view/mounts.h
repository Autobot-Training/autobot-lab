#pragma once

#include "core/scene_ops.h"
#include "core/simulation.h"
#include "studio/glb_model.h"
#include "studio/view/mesh.h"

#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Engines and sensors as the 3D view shows them. They have a place and a direction but no size of their own.
namespace boron::studio {

struct Mount {
    std::string id;
    core::EntityKind kind;  // Engine or Sensor
    size_t index;           // in its list
    core::Rigid pose;       // in the world; it points along +X
};
// All on the robot, with its parts where `parts` says.
std::vector<Mount> MountsOf(const core::ProjectData& p, std::span<const core::Rigid> parts);

// How large they are drawn, in metres: a small share of the robot.
float MountSize(const core::ProjectData& p, std::span<const core::Rigid> parts);

struct SurfaceHit {
    float distance = -1;      // below 0 = missed
    glm::vec3 normal{0.0f};   // in the world, towards where the ray came from
};
// What a ray hits of part `i`: its model, or its shape when it has none or `models` is null.
SurfaceHit RaycastPart(const core::ProjectData& p, size_t i, const core::Rigid& pose, const Ray& ray, ModelCache* models);

// Moves an engine or sensor along the line it points, to the outside of its part: a sensor to where it looks out, an
// engine to the nearer end. When the line misses the part, it takes the one through its middle. False when it was there.
bool PutOnSurface(core::ProjectData& p, const std::string& id, ModelCache* models);
// The same for a new sensor, which begins in the middle.
void StartOnSurface(core::ProjectData& p, const std::string& sensor_id);

// Where an ObjectTracker's target is while nothing runs.
std::optional<core::Vec3> TargetPlace(const core::ProjectData& p, const core::SensorMount& s, std::span<const core::Rigid> obstacles, std::span<const core::Vec3> triggers);
// What a sensor sees while nothing runs, against the same shapes as in the physics. At most kEditRays rays.
inline constexpr uint32_t kEditRays = 128, kEditGridSide = 8;
core::SensorReading LookAround(const core::ProjectData& p, std::span<const core::Rigid> parts, std::span<const core::Rigid> obstacles,
                               std::span<const core::Vec3> triggers, const Mount& sensor);

// Likely mistakes in placing them, by id.
std::map<std::string, std::string> MountProblems(const core::ProjectData& p, std::span<const core::Rigid> parts, ModelCache* models);

}  // namespace boron::studio
