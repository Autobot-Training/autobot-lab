#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace boron::core {

struct BuildInfo {
    std::string_view version;
    std::string_view platform;
    uint32_t logical_cpu_cores;
    uint32_t recommended_instances;
};

BuildInfo GetBuildInfo() noexcept;

enum class ProjectTemplateKind : uint8_t {
    EmptyArena = 0,       // Blank 1-Scene Project
    BlankImportGlb = 1,   // Custom .glb Import Arena
    StarterRcPlane = 2,   // Aerial RC Flight
    GroundRoverMaze = 3,  // Ground Rover Maze (Frame 1 Starter Template)
};

struct SimulationSettings {
    uint32_t parallel_instances = 4;
    bool ui_friendly_priority = true;
    uint32_t physics_hz = 500;
    uint32_t brain_hz = 50;
    float max_episode_sec = 30.0f;
    std::array<float, 3> gravity = {0.0f, 0.0f, -9.81f};
    std::array<float, 3> base_wind = {0.0f, 0.0f, 0.0f};
    float wind_gust_amplitude = 0.0f;      // m/s; the wind never changes by more
    float ambient_temp_celsius = 20.0f;
};

using Vec3 = std::array<float, 3>;

// World frame: +X forward, +Y left, +Z up (MuJoCo convention). Terrain is centred on the origin.
// Rotations are XYZ Euler angles in degrees applied as R = Rz * Ry * Rx.
struct Transform {
    Vec3 pos = {0.0f, 0.0f, 0.0f};
    Vec3 rot_deg = {0.0f, 0.0f, 0.0f};
    Vec3 scale = {1.0f, 1.0f, 1.0f};
};

enum class ProxyShape : uint8_t { Box, Sphere, Capsule, Cylinder };
enum class TriggerKind : uint8_t { SpawnPoint, GoalZone, KillZone };
enum class EngineKind : uint8_t { Thruster, Hinge, Piston };
// DepthGrid: like a small depth camera, a distance for every cell of a grid. ObjectTracker: where one chosen thing is.
enum class SensorKind : uint8_t { RayFan, ConeSonar, DopplerRadar, Altimeter, DepthGrid, ObjectTracker };

// Geom groups. Sensors choose which groups they see through SensorMount::geomgroup_mask.
inline constexpr int kGeomGroupTerrain = 0;
inline constexpr int kGeomGroupObstacle = 1;
inline constexpr int kGeomGroupRobot = 2;
inline constexpr int kGeomGroupTrigger = 4;

// The hierarchy: every entity names its parent and has a position (`order`) among its siblings.
//   Environment: triggers, 3D objects (obstacles) and containers. Triggers have no children.
//   Robot: at most one. What is directly below it has the parent kRobotId. Objects inside it are
//   parts, held together by the robot; engines and sensors hang off one through `part_id`.
// Positions are relative to the parent. An empty parent is the environment.
inline constexpr const char* kRobotId = "@robot";

// Groups other entities and moves them together. It has no geometry, mass or collision.
struct Container {
    std::string id;
    std::string name;
    std::string parent_id;         // empty, kRobotId, or anything that can have children
    Transform transform;           // scale is unused
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

struct TriggerVolume {
    std::string id;
    std::string name;
    TriggerKind kind = TriggerKind::SpawnPoint;
    Vec3 pos = {0.0f, 0.0f, 1.0f};
    Vec3 half_extents = {1.0f, 1.0f, 1.0f};
    float yaw_jitter_deg = 0.0f;   // SpawnPoint only
    float initial_speed = 0.0f;    // SpawnPoint only: forward speed at reset (m/s)
    std::string parent_id = {};    // a container, or empty
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

// How well a surface holds another without sliding: the sideways force it can take, as a share of the force
// pressing them together. On the terrain an object's own grip counts; between two objects, the lower one.
inline constexpr float kMaxGrip = 3.0f;
inline constexpr float kRubberGrip = 1.0f, kIceGrip = 0.05f;

// A 3D object outside the robot. Moving it into the robot turns it into a RobotPart and back.
struct Obstacle {
    std::string id;
    std::string name;
    std::string glb_relpath;       // optional visual mesh; the proxy shape is what collides
    int glb_node = -1;             // -1 = whole file, otherwise a node index
    bool mesh_centered = false;    // from before schema 4: the mesh is centred on `transform`
    ProxyShape shape = ProxyShape::Cylinder;
    Transform transform;
    Vec3 half_extents = {0.4f, 0.4f, 3.0f};  // Sphere: x = radius. Capsule/Cylinder: x = radius, z = half length
    Vec3 proxy_center = {0.0f, 0.0f, 0.0f};
    float mass = 0.0f;             // 0 = static scenery, > 0 = free rigid body
    float grip = kRubberGrip;
    int geomgroup = kGeomGroupObstacle;
    std::string parent_id;         // a container, another object, or empty
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

struct AeroSurface {
    bool enabled = false;
    float area = 0.1f;                         // m^2
    Vec3 center = {0.0f, 0.0f, 0.0f};          // aerodynamic centre in part space
    Vec3 chord_dir = {1.0f, 0.0f, 0.0f};       // towards the leading edge
    Vec3 normal_dir = {0.0f, 0.0f, 1.0f};
    float cl0 = 0.0f;
    float cl_alpha = 5.0f;                     // per radian
    float cd0 = 0.02f;
    float stall_deg = 15.0f;

    bool operator==(const AeroSurface&) const = default;
};

// How a part turns freely, without an engine: not at all, around one of its own axes through the middle of
// its shape like a wheel, or in every direction like a ball caster.
enum class RollKind : uint8_t { None, X, Y, Z, Free };

// What happens when a part touches something. Lose Points: the touch penalty for as long as it touches.
enum class TouchRule : uint8_t { Automatic, Allowed, LosePoints, Crash };

struct RobotPart {
    std::string id;
    std::string name;
    std::string parent_id;         // kRobotId, or a part or container in the robot
    std::string glb_relpath;       // e.g. "assets/robot.glb"; empty = draw the proxy shape
    int glb_node = -1;             // -1 = whole file, otherwise a node index
    Transform transform;           // relative to the parent part
    ProxyShape shape = ProxyShape::Box;
    Vec3 half_extents = {0.25f, 0.25f, 0.25f};
    Vec3 proxy_center = {0.0f, 0.0f, 0.0f};
    float mass = 1.0f;
    float grip = kRubberGrip;
    RollKind roll = RollKind::None;  // ignored while a hinge turns the part
    float roll_friction = 0.002f;    // N*m, of its bearing
    TouchRule touch_ground = TouchRule::Automatic;   // see core/touch_rules.h
    TouchRule touch_objects = TouchRule::Automatic;  // anything outside the robot
    float air_drag = 1.0f;           // how much the air slows its shape: 1 = as it is, less = streamlined.
                                     // Unused by a wing, which has its own drag
    AeroSurface aero;
    std::string symmetry_partner_id;
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

struct EngineMount {
    std::string id;
    std::string name;
    EngineKind kind = EngineKind::Thruster;
    std::string part_id;           // Thruster: part it pushes. Hinge/Piston: child part it moves.
                                   // May be a container; the physics then uses its OwningPart()
    Vec3 pos = {0.0f, 0.0f, 0.0f}; // in part space
    Vec3 axis = {1.0f, 0.0f, 0.0f};
    float max_force = 20.0f;       // N, or N*m for hinges
    float lag_alpha = 0.05f;       // first-order time constant (s)
    float range_min = -30.0f;      // Hinge: degrees. Piston: metres. min == max means unlimited
    float range_max = 30.0f;
    float power_min = -100.0f;     // % of max_force that it may be told to give. Read both with PowerLimits().
    float power_max = 100.0f;      // New thrusters start at 0, because most cannot push backward
    float max_speed = 0.0f;        // rpm, 0 = no limit. Only for wheels; read it with TopSpeed()
    float damping = 0.05f;         // resistance that grows with speed
    float friction = 0.0f;         // N or N*m that resists any movement, also when the engine is off.
                                   // Unused by thrusters. New engines get UsualFriction()
    bool in_network = true;        // whether the network controls it
    float hold = 0.0f;             // what it does otherwise. Thruster: % of max_force. Hinge: degrees.
                                   // Piston: metres. Read it with HoldValue()
    bool to_position = false;      // the network's -1 to 1 is a place between its limits instead of power, like a servo.
                                   // Read it with GoesToPosition()
    std::string follows_id;        // another engine whose command it copies, see LeaderOf()
    float follow_share = 100.0f;   // % of that command, below 0 = the other way
    float safe_power = 0.0f;       // % of max_force that an exported brain gives when a sensor fails
    std::string symmetry_partner_id;
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

struct SensorMount {
    std::string id;
    std::string name;
    SensorKind kind = SensorKind::RayFan;
    std::string part_id;
    Vec3 pos = {0.0f, 0.0f, 0.0f};
    Vec3 rot_deg = {0.0f, 0.0f, 0.0f};  // looks along local +X
    uint32_t num_rays = 16;        // DepthGrid: its columns, see GridOf()
    uint32_t rows = 8;             // DepthGrid only
    float fov_deg = 120.0f;
    float fov_up_deg = 45.0f;      // DepthGrid only: how far it sees from its lowest to its highest row
    std::string target_id;         // ObjectTracker only: an object or trigger, see TargetOf()
    float min_range = 0.0f;
    float max_range = 40.0f;
    float noise_std = 0.0f;
    float dropout = 0.0f;
    uint32_t update_hz = 50;
    uint32_t geomgroup_mask = (1u << kGeomGroupTerrain) | (1u << kGeomGroupObstacle);
    std::string symmetry_partner_id;
    int order = 0;
    bool hidden = false;            // see WithoutHidden() in core/scene_ops.h
};

// ---- Blueprint graph (independent of any editor library; see core/graph.h) ----
// While there is a robot the graph has exactly one RobotInput and one EngineOutput node.
enum class NodeType : uint8_t {
    RobotInput, RunningNorm, HistoryStack, Linear, LayerNorm, Dropout, GRU, LSTM,
    Activation, MathOp, Concat, Split, CustomCode, EngineOutput,
};
enum class PinKind : uint8_t { Input, Output };

struct GraphNode {
    int id = 0;
    NodeType type = NodeType::Linear;
    std::string title;                           // empty = the name of its type
    std::map<std::string, float> params;         // e.g. out_features, bias, k, p
    std::string op;                              // Activation / MathOp variant, or init scheme
    std::array<float, 2> editor_pos = {0.0f, 0.0f};
    std::string code_body;
    bool is_custom_override = false;
};

struct GraphPin {
    int id = 0;
    int node_id = 0;
    std::string name;
    PinKind kind = PinKind::Input;
    std::string source_id;                       // RobotInput only: the entity this pin reads from,
    std::string feature;                         // and which of its signals. Sizes are never stored
    int split_parent_id = 0;
};

struct GraphLink {
    int id = 0;
    int start_pin_id = 0;
    int end_pin_id = 0;
};

struct GraphGroup {
    int id = 0;
    std::string label;
    std::array<float, 4> bounds = {0.0f, 0.0f, 300.0f, 200.0f};  // x, y, w, h
    std::array<float, 3> color = {0.231f, 0.557f, 0.918f};
    bool frozen = false;
};

struct BlueprintGraph {
    std::vector<GraphNode> nodes;
    std::vector<GraphPin> pins;
    std::vector<GraphLink> links;
    std::vector<GraphGroup> groups;
    int next_id = 1;
};

struct RewardSettings {
    float progress = 1.5f;
    bool progress_around = false;    // measured along the way around fixed objects instead of straight, see WayMap
    float goal_bonus = 100.0f;
    float alive = 0.0f;
    float time_penalty = 0.01f;
    float attitude_penalty = 0.0f;
    float effort_penalty = 0.0f;
    float smoothness_penalty = 0.02f;
    float clearance = 0.25f;
    float crash_penalty = 35.0f;
    float touch_penalty = 5.0f;      // per second, for every part that touches what costs it points
    bool custom_enabled = false;
    std::string custom_python;
};

struct TrainerSettings {
    std::string algo = "PPO";        // "PPO" or "SAC"
    std::string optimizer = "Adam";  // "Adam" or "AdamW"
    uint32_t batch_size = 2048;
    uint32_t mini_batch = 64;
    uint32_t epochs = 4;
    float learning_rate = 3e-4f;
    float gamma = 0.99f;
    float gae_lambda = 0.95f;
    float clip_eps = 0.2f;
    float value_coef = 0.5f;
    float entropy_coef = 0.0f;
    uint32_t checkpoint_every = 20;  // updates
};

struct ProjectData {
    std::string name = "Untitled_Bot";
    std::string project_dir;
    std::string template_id = "empty_arena";
    bool pending_glb_import = false;

    uint32_t terrain_width = 128;
    uint32_t terrain_height = 128;
    float terrain_cell_size = 1.0f;
    std::vector<float> terrain_heights;  // row-major, rows along +Y

    SimulationSettings sim;
    std::vector<Container> containers;   // of the environment and of the robot
    std::vector<TriggerVolume> triggers;
    std::vector<Obstacle> obstacles;
    bool has_robot = false;
    std::string robot_name = "Robot";
    Transform robot_pose;                // where it is built; episodes start at the spawn point. Scale is unused
    std::vector<RobotPart> parts;
    std::vector<EngineMount> engines;
    std::vector<SensorMount> sensors;
    BlueprintGraph blueprint;
    RewardSettings rewards;
    TrainerSettings trainer;

    std::string RigSummaryLabel() const {
        const auto count = [](size_t n, const char* noun) {
            return std::to_string(n) + " " + noun + (n == 1 ? "" : "s");
        };
        return (has_robot ? count(parts.size(), "Part") : std::string("No Robot")) + " • " +
               count(engines.size(), "Engine") + " • " + count(sensors.size(), "Sensor");
    }
};

}  // namespace boron::core
