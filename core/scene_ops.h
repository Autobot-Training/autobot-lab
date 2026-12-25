#pragma once

#include "core/math3d.h"
#include "core/scene_data.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace boron::core {

// Part and later only exist inside the robot.
enum class EntityKind : uint8_t { Container, Trigger, Obstacle, Robot, Part, Engine, Sensor };

struct EntityRef {
    EntityKind kind;
    size_t index;  // 0 for the robot
};

std::optional<EntityRef> FindEntity(const ProjectData& p, std::string_view id);
const std::string& EntityName(const ProjectData& p, EntityRef ref);
// Surrounding spaces are dropped. False when nothing is left or the name is unchanged.
bool RenameEntity(ProjectData& p, std::string_view id, std::string_view name);
std::string TrimName(std::string_view name);
RobotPart* FindPart(ProjectData& p, std::string_view id);
const RobotPart* FindPart(const ProjectData& p, std::string_view id);

// ---- Hierarchy ----
std::string ParentOf(const ProjectData& p, std::string_view id);
// True when `id` is `ancestor` or below it.
bool IsWithin(const ProjectData& p, std::string_view id, std::string_view ancestor);
// True for the robot and everything inside it.
bool InRobot(const ProjectData& p, std::string_view id);
// Ids in display order. An empty parent lists the top of the environment.
std::vector<std::string> ChildrenOf(const ProjectData& p, std::string_view parent_id);
// Nearest part at or above `id`, looking through containers. `offset` gets the pose of `id` in it.
bool TurnedByHinge(const ProjectData& p, const RobotPart& part);  // which then replaces free rolling
const RobotPart* OwningPart(const ProjectData& p, std::string_view id, Rigid* offset = nullptr);
// Whether a new entity of this kind may sit directly under `parent` (empty = the environment).
bool CanHold(const ProjectData& p, EntityKind kind, std::string_view parent);
// Where a new entity goes when `selected` is selected: under it, or else the nearest place above it that
// can hold one. Engines and sensors need an object in the robot; without one this is empty.
std::string ParentForNew(const ProjectData& p, EntityKind kind, std::string_view selected);

bool CanMove(const ProjectData& p, std::string_view id, std::string_view new_parent);
// Puts `id` under `new_parent`, before the sibling `before` (empty = last), keeping its world pose.
// Returns false when the move is not allowed or changes nothing. Objects become parts when they enter
// the robot and plain objects when they leave it, which removes the engines and sensors on them.
// A robot without parts comes to its first object, so the two never sit apart.
bool MoveEntity(ProjectData& p, std::string_view id, std::string_view new_parent, std::string_view before = {});
// For something new dropped on `parent` in the robot: moves it there and puts it exactly on the
// parent's position. The first object stands where the robot was, and the robot's origin fits to it.
void DropInRobot(ProjectData& p, std::string_view id, std::string_view parent, std::string_view before = {});
// Detaches entities with a missing, wrong or circular parent. For files edited outside the app.
void RepairHierarchy(ProjectData& p);
// Engines and sensors on `id` or anything below it.
std::vector<std::string> MountsWithin(const ProjectData& p, std::string_view id);
// Changes an id everywhere it is used.
void ReplaceId(ProjectData& p, std::string_view from, std::string_view to);
// Sorts after every existing sibling, wherever it is added.
int NextOrder(const ProjectData& p);

std::string MakeUniqueId(const ProjectData& p, std::string_view prefix);
std::string MakeUniqueName(const ProjectData& p, std::string_view base);

// Transform of a part relative to the robot. Part scale only affects its own geometry.
Rigid PartInRoot(const ProjectData& p, const RobotPart& part);

// Where the robot starts an episode: at the first spawn point, or 1 m above the origin, turned the way it
// was built.
Rigid SpawnPose(const ProjectData& p);

// Terrain is centred on the origin. Points outside are clamped to the edge.
float TerrainHeightAt(const ProjectData& p, float x, float y);

// World pose of an entity. An engine's local +X is its axis; triggers never rotate.
std::optional<Rigid> EntityFrame(const ProjectData& p, std::string_view id);
void SetEntityFrame(ProjectData& p, std::string_view id, const Rigid& world);

struct Box {
    Vec3 lo, hi;
};
// World box around the objects or parts at and below `id`. Nothing when there are none.
std::optional<Box> BoundsOf(const ProjectData& p, std::string_view id);
// The same with every part and object where these world poses say, in the order of the project's lists.
std::optional<Box> BoundsOf(const ProjectData& p, std::string_view id, std::span<const Rigid> parts, std::span<const Rigid> obstacles);

// Each returns the new entity's id. They go last in the environment or under the given parent.
// AddRobot returns nothing when there is one already, AddEngine and AddSensor when `part_id` is not
// on or below an object in the robot.
std::string AddRobot(ProjectData& p, const Vec3& pos);
std::string AddContainer(ProjectData& p, std::string_view parent_id);
std::string AddTrigger(ProjectData& p, TriggerKind kind, const Vec3& pos);
std::string AddObstacle(ProjectData& p, ProxyShape shape, const Vec3& ground_pos);
// What the gears of a typical motor of this strength lose.
inline float UsualFriction(float max_force) { return 0.02f * max_force; }
std::string AddEngine(ProjectData& p, EngineKind kind, std::string_view part_id);
// Settings a new DepthGrid or ObjectTracker starts with, also when a sensor becomes one. The other kinds keep theirs.
void SetUsualSensor(const ProjectData& p, SensorMount& s);
std::string AddSensor(ProjectData& p, SensorKind kind, std::string_view part_id);

// Removes the entity plus everything below it in the hierarchy, and clears
// partner links and blueprint pins of anything removed. The network layers stay.
bool RemoveEntity(ProjectData& p, std::string_view id);

// Creates a counterpart mirrored across the robot root plane whose normal is `axis` (0=X, 1=Y, 2=Z)
// and links the pair. Returns the partner id, or empty when the entity cannot be mirrored.
std::string MirrorEntity(ProjectData& p, std::string_view id, int axis);

// Copies pose (mirrored) and hardware specs from `id` to its partner, if it has one.
void SyncPartner(ProjectData& p, std::string_view id, int axis);

// The other side of a mirrored pair, or empty.
std::string PartnerOf(const ProjectData& p, std::string_view id);

// ---- Hidden things ----
// Hiding something leaves it and everything inside it out of the 3D view, the physics, training and exports. It
// stays in the project with its settings and wires. The robot itself cannot be hidden.
bool HidesItself(const ProjectData& p, std::string_view id);
bool IsHidden(const ProjectData& p, std::string_view id);  // itself, or something it is in
// Hides or shows each of `ids` itself. Returns whether that changed anything.
bool SetHidden(ProjectData& p, std::span<const std::string> ids, bool hidden);
bool AnyHidden(const ProjectData& p);
// What the robot is made of, without what is hidden.
struct RobotTotals {
    size_t parts = 0, engines = 0, sensors = 0;
    float mass = 0;
};
RobotTotals TotalsOf(const ProjectData& p);
// The project as if everything hidden was deleted. The functions that check, run, train or export a project apply
// it themselves; indices they return or take then count without the hidden things.
ProjectData WithoutHidden(const ProjectData& p);
// The same for the length of a function. Copies only when something is hidden, so `p` has to stay.
class ActiveScene {
public:
    explicit ActiveScene(const ProjectData& p) : project_(&p) {
        if (AnyHidden(p)) project_ = &copy_.emplace(WithoutHidden(p));
    }
    ActiveScene(const ActiveScene&) = delete;
    ActiveScene& operator=(const ActiveScene&) = delete;
    const ProjectData& operator*() const { return *project_; }

private:
    std::optional<ProjectData> copy_;
    const ProjectData* project_;
};

// ---- Several at once ----
// Each id once, from top to bottom as the hierarchy lists them. Unknown ones are left out.
std::vector<std::string> InDisplayOrder(const ProjectData& p, std::span<const std::string> ids);
// The same without those below another one of `ids`: they go along with it.
std::vector<std::string> TopLevelOf(const ProjectData& p, std::span<const std::string> ids);

bool CanMoveAll(const ProjectData& p, std::span<const std::string> ids, std::string_view new_parent);
// MoveEntity for several, which keep their order. Either all move or none.
bool MoveEntities(ProjectData& p, std::span<const std::string> ids, std::string_view new_parent, std::string_view before = {});
bool RemoveEntities(ProjectData& p, std::span<const std::string> ids);

// Copied entities with everything inside them. Later changes to the project do not reach them.
struct SceneClip {
    struct Top {
        std::string id, parent;  // in the project they were copied from
        Rigid world;
    };
    std::vector<Top> tops;
    ProjectData items;           // only the entity lists are used
    std::vector<std::pair<std::string, std::string>> signals;  // chosen ones: sensor, key

    bool Empty() const { return tops.empty(); }
};
// Empty when there is nothing to copy or the robot is among them: a scene holds one.
SceneClip CopyEntities(const ProjectData& p, std::span<const std::string> ids);
bool CanPaste(const ProjectData& p, const SceneClip& clip, std::string_view parent);
// Adds new copies under `parent`, before the sibling `before` (empty = last), and returns the outer ones.
// Objects keep their place in the world; engines and sensors keep their place on the object. Outside the robot,
// parts become plain objects without engines and sensors. A pair copied together is a new pair; a copy of one
// side has no partner. Copied sensors offer the same signals, not wired to anything yet.
std::vector<std::string> PasteEntities(ProjectData& p, const SceneClip& clip, std::string_view parent, std::string_view before = {});
// Puts a copy of each right below the original, in the same place.
std::vector<std::string> DuplicateEntities(ProjectData& p, std::span<const std::string> ids);

// Puts them into a new container where the first one was, and returns it. Empty when that would change what
// they are fixed to: things in the robot must sit on the same object.
std::string GroupEntities(ProjectData& p, std::span<const std::string> ids);
// Replaces every container among `ids` with what is in it, which is returned. Nothing when there is no container
// or its contents cannot be where it is.
std::optional<std::vector<std::string>> UngroupEntities(ProjectData& p, std::span<const std::string> ids);

}  // namespace boron::core
