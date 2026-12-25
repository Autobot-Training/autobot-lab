#include "core/scene_json.h"

#include "core/graph.h"
#include "core/scene_ops.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace boron::core {

using nlohmann::json;

NLOHMANN_JSON_SERIALIZE_ENUM(ProxyShape, {
    {ProxyShape::Box, "Box"}, {ProxyShape::Sphere, "Sphere"},
    {ProxyShape::Capsule, "Capsule"}, {ProxyShape::Cylinder, "Cylinder"}})
NLOHMANN_JSON_SERIALIZE_ENUM(TriggerKind, {
    {TriggerKind::SpawnPoint, "SpawnPoint"}, {TriggerKind::GoalZone, "GoalZone"},
    {TriggerKind::KillZone, "KillZone"}})
NLOHMANN_JSON_SERIALIZE_ENUM(RollKind, {
    {RollKind::None, "None"}, {RollKind::X, "X"}, {RollKind::Y, "Y"}, {RollKind::Z, "Z"}, {RollKind::Free, "Free"}})
NLOHMANN_JSON_SERIALIZE_ENUM(TouchRule, {
    {TouchRule::Automatic, "Automatic"}, {TouchRule::Allowed, "Allowed"}, {TouchRule::LosePoints, "LosePoints"}, {TouchRule::Crash, "Crash"}})
NLOHMANN_JSON_SERIALIZE_ENUM(EngineKind, {
    {EngineKind::Thruster, "Thruster"}, {EngineKind::Hinge, "Hinge"}, {EngineKind::Piston, "Piston"}})
NLOHMANN_JSON_SERIALIZE_ENUM(SensorKind, {
    {SensorKind::RayFan, "RayFan"}, {SensorKind::ConeSonar, "ConeSonar"},
    {SensorKind::DopplerRadar, "DopplerRadar"}, {SensorKind::Altimeter, "Altimeter"},
    {SensorKind::DepthGrid, "DepthGrid"}, {SensorKind::ObjectTracker, "ObjectTracker"}})
NLOHMANN_JSON_SERIALIZE_ENUM(NodeType, {
    {NodeType::RobotInput, "RobotInput"}, {NodeType::RunningNorm, "RunningNorm"},
    {NodeType::HistoryStack, "HistoryStack"}, {NodeType::Linear, "Linear"},
    {NodeType::LayerNorm, "LayerNorm"}, {NodeType::Dropout, "Dropout"},
    {NodeType::GRU, "GRU"}, {NodeType::LSTM, "LSTM"}, {NodeType::Activation, "Activation"},
    {NodeType::MathOp, "MathOp"}, {NodeType::Concat, "Concat"}, {NodeType::Split, "Split"},
    {NodeType::CustomCode, "CustomCode"}, {NodeType::EngineOutput, "EngineOutput"}})
NLOHMANN_JSON_SERIALIZE_ENUM(PinKind, {{PinKind::Input, "Input"}, {PinKind::Output, "Output"}})

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Transform, pos, rot_deg, scale)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Container, id, name, parent_id, transform, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    TriggerVolume, id, name, kind, pos, half_extents, yaw_jitter_deg, initial_speed, parent_id, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Obstacle, id, name, glb_relpath, glb_node, mesh_centered, shape, transform, half_extents, proxy_center,
    mass, grip, geomgroup, parent_id, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    AeroSurface, enabled, area, center, chord_dir, normal_dir, cl0, cl_alpha, cd0, stall_deg)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    RobotPart, id, name, parent_id, glb_relpath, glb_node, transform, shape, half_extents,
    proxy_center, mass, grip, roll, roll_friction, touch_ground, touch_objects, air_drag, aero, symmetry_partner_id, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    EngineMount, id, name, kind, part_id, pos, axis, max_force, lag_alpha, range_min, range_max, power_min, power_max, max_speed,
    damping, friction, in_network, hold, to_position, follows_id, follow_share, safe_power, symmetry_partner_id, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    SensorMount, id, name, kind, part_id, pos, rot_deg, num_rays, rows, fov_deg, fov_up_deg, target_id, min_range, max_range,
    noise_std, dropout, update_hz, geomgroup_mask, symmetry_partner_id, order, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    GraphNode, id, type, title, params, op, editor_pos,
    code_body, is_custom_override)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    GraphPin, id, node_id, name, kind, source_id, feature, split_parent_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GraphLink, id, start_pin_id, end_pin_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GraphGroup, id, label, bounds, color, frozen)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlueprintGraph, nodes, pins, links, groups, next_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    RewardSettings, progress, progress_around, goal_bonus, alive, time_penalty, attitude_penalty, effort_penalty,
    smoothness_penalty, clearance, crash_penalty, touch_penalty, custom_enabled, custom_python)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    TrainerSettings, algo, optimizer, batch_size, mini_batch, epochs, learning_rate, gamma,
    gae_lambda, clip_eps, value_coef, entropy_coef, checkpoint_every)

json ProjectToJson(const ProjectData& p) {
    std::vector<Container> env_containers, robot_containers;
    for (const auto& c : p.containers) (InRobot(p, c.id) ? robot_containers : env_containers).push_back(c);
    json j;
    j["schema_version"] = kProjectSchemaVersion;
    j["metadata"] = {
        {"name", p.name},
        {"template_id", p.template_id},
        {"pending_glb_import", p.pending_glb_import},
    };
    j["simulation_settings"] = {
        {"parallel_instances", p.sim.parallel_instances},
        {"ui_friendly_priority", p.sim.ui_friendly_priority},
        {"physics_hz", p.sim.physics_hz},
        {"brain_hz", p.sim.brain_hz},
        {"max_episode_sec", p.sim.max_episode_sec},
    };
    // Environment and robot_rig stay separate so either can be imported into another project.
    j["environment"] = {
        {"terrain", {
            {"file", "terrain.bin"},
            {"width", p.terrain_width},
            {"height", p.terrain_height},
            {"cell_size", p.terrain_cell_size},
        }},
        {"gravity", p.sim.gravity},
        {"base_wind", p.sim.base_wind},
        {"wind_gust_amplitude", p.sim.wind_gust_amplitude},
        {"ambient_temp_celsius", p.sim.ambient_temp_celsius},
        {"containers", env_containers},
        {"triggers", p.triggers},
        {"obstacles", p.obstacles},
    };
    j["robot_rig"] = {
        {"exists", p.has_robot},
        {"name", p.robot_name},
        {"transform", p.robot_pose},
        {"containers", robot_containers},
        {"parts", p.parts},
        {"engines", p.engines},
        {"sensors", p.sensors},
    };
    j["blueprint"] = p.blueprint;
    j["rewards"] = p.rewards;
    j["trainer"] = p.trainer;
    return j;
}

namespace {

const json& Section(const json& doc, const char* key) {
    static const json kEmpty = json::object();
    const auto it = doc.find(key);
    return it == doc.end() || it->is_null() ? kEmpty : *it;
}

template <typename T>
void Read(const json& obj, const char* key, T& out) {
    if (const auto it = obj.find(key); it != obj.end()) {
        it->get_to(out);
    }
}

// v1 stored summaries only: trigger radius, reward keys with a tier prefix, mounts without a part.
void MigrateV1(const json& doc, ProjectData& p) {
    const json& env = Section(doc, "environment");
    if (const auto it = env.find("triggers"); it != env.end()) {
        for (size_t i = 0; i < p.triggers.size(); ++i) {
            if (const auto r = (*it)[i].find("radius"); r != (*it)[i].end()) {
                p.triggers[i].half_extents.fill(r->get<float>());
            }
            if (p.triggers[i].name.empty()) {
                p.triggers[i].name = p.triggers[i].id;
            }
        }
    }
    const json& r = Section(doc, "rewards");
    Read(r, "tier1_goal_progress_weight", p.rewards.progress);
    Read(r, "tier1_goal_reached_bonus", p.rewards.goal_bonus);
    Read(r, "tier1_alive_weight", p.rewards.alive);
    Read(r, "tier1_effort_penalty", p.rewards.effort_penalty);
    Read(r, "tier1_crash_penalty", p.rewards.crash_penalty);
    Read(r, "tier2_custom_enabled", p.rewards.custom_enabled);
    Read(r, "tier2_custom_python", p.rewards.custom_python);
}

}  // namespace

bool ProjectFromJson(const json& doc, ProjectData& out_project, std::string& out_error) {
    if (!doc.is_object()) {
        out_error = "Invalid project.json: expected an object";
        return false;
    }
    try {
        const int version = doc.value("schema_version", 1);
        if (version > kProjectSchemaVersion) {
            out_error = "project.json uses schema v" + std::to_string(version) +
                        "; this build supports up to v" + std::to_string(kProjectSchemaVersion);
            return false;
        }

        ProjectData p;
        const json& meta = Section(doc, "metadata");
        Read(meta, "name", p.name);
        Read(meta, "template_id", p.template_id);
        Read(meta, "pending_glb_import", p.pending_glb_import);

        const json& s = Section(doc, "simulation_settings");
        Read(s, "parallel_instances", p.sim.parallel_instances);
        Read(s, "ui_friendly_priority", p.sim.ui_friendly_priority);
        Read(s, "physics_hz", p.sim.physics_hz);
        Read(s, "brain_hz", p.sim.brain_hz);
        Read(s, "max_episode_sec", p.sim.max_episode_sec);
        p.sim.parallel_instances = std::clamp(p.sim.parallel_instances, 1u, 256u);
        p.sim.physics_hz = std::clamp(p.sim.physics_hz, 10u, 10000u);
        p.sim.brain_hz = std::clamp(p.sim.brain_hz, 1u, p.sim.physics_hz);
        p.sim.max_episode_sec = std::max(1.0f, p.sim.max_episode_sec);

        const json& env = Section(doc, "environment");
        const json& t = Section(env, "terrain");
        Read(t, "width", p.terrain_width);
        Read(t, "height", p.terrain_height);
        Read(t, "cell_size", p.terrain_cell_size);
        p.terrain_width = std::clamp(p.terrain_width, 2u, 4096u);
        p.terrain_height = std::clamp(p.terrain_height, 2u, 4096u);
        p.terrain_cell_size = std::max(0.05f, p.terrain_cell_size);
        Read(env, "gravity", p.sim.gravity);
        Read(env, "base_wind", p.sim.base_wind);
        Read(env, "wind_gust_amplitude", p.sim.wind_gust_amplitude);
        Read(env, "ambient_temp_celsius", p.sim.ambient_temp_celsius);
        Read(env, "containers", p.containers);
        Read(env, "triggers", p.triggers);
        Read(env, "obstacles", p.obstacles);

        const json& rig = Section(doc, "robot_rig");
        Read(rig, "exists", p.has_robot);
        Read(rig, "name", p.robot_name);
        Read(rig, "transform", p.robot_pose);
        std::vector<Container> robot_containers;
        Read(rig, "containers", robot_containers);
        p.containers.insert(p.containers.end(), robot_containers.begin(), robot_containers.end());
        Read(rig, "parts", p.parts);
        Read(rig, "engines", p.engines);
        Read(rig, "sensors", p.sensors);

        if (version >= 2) {
            Read(doc, "blueprint", p.blueprint);
            Read(doc, "rewards", p.rewards);
            Read(doc, "trainer", p.trainer);
        } else {
            MigrateV1(doc, p);
        }
        if (version < 6) {
            // One switch for the whole robot used to decide.
            const json& r = Section(doc, "rewards");
            bool ground = true, objects = true;
            Read(r, "crash_on_terrain", ground);
            Read(r, "crash_on_objects", objects);
            for (auto& part : p.parts) {
                if (!ground) part.touch_ground = TouchRule::Allowed;
                if (!objects) part.touch_objects = TouchRule::Allowed;
            }
        }
        RepairHierarchy(p);
        if (version < 5) {
            p.blueprint = {};  // nothing could edit it yet
            SetUpRobotNodes(p);
        }
        RepairGraph(p);
        if (version < 4) {
            // The robot used to stand at the spawn point, and meshes of objects were centred.
            if (p.has_robot) p.robot_pose.pos = SpawnPose(p).pos;
            for (auto& o : p.obstacles) o.mesh_centered = !o.glb_relpath.empty();
        }
        out_project = std::move(p);
        return true;
    } catch (const json::exception& ex) {
        out_error = std::string("Invalid project.json: ") + ex.what();
        return false;
    }
}

}  // namespace boron::core
