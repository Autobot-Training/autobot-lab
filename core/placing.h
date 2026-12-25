#pragma once

#include "core/math3d.h"

#include <optional>
#include <string_view>
#include <vector>

// Placing engines and sensors: where they point, and what an engine moves. Both point along their own +X. Directions
// and angles here are those of the robot: +X is forward, +Y left and +Z up.
namespace boron::core {

enum class Direction : uint8_t { Forward, Left, Up, Back, Right, Down };
Vec3 VectorOf(Direction d);

// Points engine or sensor `id` along `dir`. A sensor is held level.
void PointAlong(ProjectData& p, std::string_view id, const Vec3& dir);
void TurnAround(ProjectData& p, std::string_view id);
// Where it points, and which of the six directions that is.
Vec3 PointsAlong(const ProjectData& p, std::string_view id);
std::optional<Direction> DirectionOf(const ProjectData& p, std::string_view id);

struct TurnTilt {
    float turn = 0;  // deg, to the left
    float tilt = 0;  // deg, upwards
};
TurnTilt AnglesOf(const ProjectData& p, std::string_view id);
// Turns a sensor without rolling it.
void SetAngles(ProjectData& p, std::string_view id, const TurnTilt& angles);

// Puts it on a surface, at a point and with a normal in the world. With `turn` it also points away from the surface.
void PlaceOnSurface(ProjectData& p, std::string_view id, const Vec3& point, const Vec3& normal, bool turn);

// Moves the world poses of the parts as hinge or piston `engine_id` does, from 0 to `value` (degrees or metres).
void MoveByEngine(const ProjectData& p, std::string_view engine_id, float value, std::vector<Rigid>& parts);

}  // namespace boron::core
