#pragma once

#include "core/math3d.h"
#include "core/scene_data.h"

#include <optional>
#include <string>
#include <string_view>

namespace autobot::core {

enum class EntityKind : uint8_t { Trigger, Obstacle, Part, Engine, Sensor };

struct EntityRef {
    EntityKind kind;
    size_t index;
};

std::optional<EntityRef> FindEntity(const ProjectData& p, std::string_view id);
const std::string& EntityName(const ProjectData& p, EntityRef ref);
RobotPart* FindPart(ProjectData& p, std::string_view id);
const RobotPart* FindPart(const ProjectData& p, std::string_view id);

std::string MakeUniqueId(const ProjectData& p, std::string_view prefix);
std::string MakeUniqueName(const ProjectData& p, std::string_view base);

// Transform of a part relative to the robot root frame. Part scale only affects its own geometry.
// Broken or cyclic parent links are treated as roots.
Rigid PartInRoot(const ProjectData& p, const RobotPart& part);

// Pose the robot is edited and spawned in: the first spawn point, or 1 m above the origin.
Rigid RobotRootPose(const ProjectData& p);

// World pose of an entity. An engine's local +X is its axis; triggers never rotate.
std::optional<Rigid> EntityFrame(const ProjectData& p, std::string_view id);
void SetEntityFrame(ProjectData& p, std::string_view id, const Rigid& world);

// Each returns the new entity's id. Engines and sensors need a part; one is created if there is none.
std::string AddTrigger(ProjectData& p, TriggerKind kind, const Vec3& pos);
std::string AddObstacle(ProjectData& p, ProxyShape shape, const Vec3& ground_pos);
std::string AddPart(ProjectData& p, std::string_view parent_id);
std::string AddEngine(ProjectData& p, EngineKind kind, std::string_view part_id);
std::string AddSensor(ProjectData& p, SensorKind kind, std::string_view part_id);

// Removes the entity plus whatever cannot exist without it (child parts, mounts), and clears
// partner and blueprint references to anything removed.
bool RemoveEntity(ProjectData& p, std::string_view id);

// Creates a counterpart mirrored across the robot root plane whose normal is `axis` (0=X, 1=Y, 2=Z)
// and links the pair. Returns the partner id, or empty when the entity cannot be mirrored.
std::string MirrorEntity(ProjectData& p, std::string_view id, int axis);

// Copies pose (mirrored) and hardware specs from `id` to its partner, if it has one.
void SyncPartner(ProjectData& p, std::string_view id, int axis);

}  // namespace autobot::core
