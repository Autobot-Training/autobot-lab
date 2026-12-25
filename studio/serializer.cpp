#include "studio/serializer.h"

#include "core/graph.h"
#include "core/project_files.h"
#include "core/scene_ops.h"
#include "studio/model_import.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <map>
#include <utility>

namespace boron::studio {

namespace {

std::vector<float> GenerateInitialHeightfield(
    uint32_t width,
    uint32_t height,
    core::ProjectTemplateKind kind) {
    std::vector<float> grid(static_cast<size_t>(width) * height, 0.0f);
    if (kind != core::ProjectTemplateKind::StarterRcPlane) {
        return grid;
    }

    // Gentle valley flight corridor along +X with raised ridge walls on +/-Y
    const float half_y = 0.5f * static_cast<float>(height);
    for (uint32_t y = 0; y < height; ++y) {
        const float ny = (static_cast<float>(y) - half_y) / std::max(1.0f, half_y);
        for (uint32_t x = 0; x < width; ++x) {
            const float nx = static_cast<float>(x) / std::max(1.0f, static_cast<float>(width));
            const float valley_wall = 12.0f * std::pow(std::abs(ny), 2.4f);
            const float rolling = 1.5f * std::sin(nx * 12.56637f) * std::abs(ny);
            grid[static_cast<size_t>(y) * width + x] = valley_wall + rolling;
        }
    }
    return grid;
}

core::TriggerVolume MakeTrigger(
    const char* id, const char* name, core::TriggerKind kind, core::Vec3 pos, core::Vec3 half) {
    core::TriggerVolume t;
    t.id = id;
    t.name = name;
    t.kind = kind;
    t.pos = pos;
    t.half_extents = half;
    return t;
}

core::RobotPart MakePart(
    const char* id, const char* name, const char* parent, core::Vec3 pos, core::Vec3 half, float mass) {
    core::RobotPart p;
    p.id = id;
    p.name = name;
    p.parent_id = parent;
    p.transform.pos = pos;
    p.half_extents = half;
    p.mass = mass;
    return p;
}

core::EngineMount MakeEngine(
    const char* id, const char* name, core::EngineKind kind, const char* part,
    core::Vec3 pos, core::Vec3 axis, float max_force, float lag, float range) {
    core::EngineMount e;
    e.id = id;
    e.name = name;
    e.kind = kind;
    e.part_id = part;
    e.pos = pos;
    e.axis = axis;
    e.max_force = max_force;
    if (kind != core::EngineKind::Thruster) e.friction = core::UsualFriction(max_force);
    core::SetUsualPowerLimits(e);
    e.lag_alpha = lag;
    e.range_min = -range;
    e.range_max = range;
    return e;
}

// A group that keeps the Hierarchy short. It stands at 0, 0, 0, so what is in it keeps its place.
std::string AddGroup(core::ProjectData& p, const char* id, const char* name) {
    core::Container c;
    c.id = id;
    c.name = name;
    p.containers.push_back(std::move(c));
    return id;
}

// A trunk of 6 m on the ground, with a crown that belongs to it.
void AddTree(core::ProjectData& p, const std::string& group, int number, float x, float y) {
    const std::string n = std::to_string(number);
    core::Obstacle trunk;
    trunk.id = "obs_" + n;
    trunk.name = "Tree_" + n;
    trunk.parent_id = group;
    trunk.half_extents = {0.25f, 0.25f, 3.0f};
    trunk.transform.pos = {x, y, core::TerrainHeightAt(p, x, y) + 2.9f};
    core::Obstacle crown;
    crown.id = "obs_crown_" + n;
    crown.name = "Crown_" + n;
    crown.parent_id = trunk.id;
    crown.shape = core::ProxyShape::Sphere;
    const float radius = number % 2 ? 1.6f : 1.3f;
    crown.half_extents = {radius, radius, radius};
    crown.transform.pos = {0, 0, 3.0f};
    p.obstacles.push_back(std::move(trunk));
    p.obstacles.push_back(std::move(crown));
}

// A wall that stands on flat ground.
void AddWall(core::ProjectData& p, const std::string& group, float x, float y, float half_x, float half_y) {
    core::Obstacle o;
    const std::string n = std::to_string(p.obstacles.size() + 1);
    o.id = "obs_" + n;
    o.name = "Wall_" + n;
    o.parent_id = group;
    o.shape = core::ProxyShape::Box;
    o.half_extents = {half_x, half_y, 0.5f};
    o.transform.pos = {x, y, 0.5f};
    p.obstacles.push_back(std::move(o));
}

// A network that is ready to train: what it reads, two layers of 64, and one value for every engine it controls.
void WireBrain(core::ProjectData& p, std::initializer_list<std::pair<const char*, const char*>> signals) {
    for (const auto& [source, key] : signals) core::AddSignal(p, source, key);
    auto& g = p.blueprint;
    const auto pin_of = [&](int node, core::PinKind kind) {
        for (const auto& pin : g.pins) if (pin.node_id == node && pin.kind == kind) return pin.id;
        return 0;
    };
    int from = core::AllSignalsPin(g);
    const auto add = [&](core::NodeType type, float size = 0) {
        const int id = core::AddNode(g, type, {0, 0});
        if (size > 0) core::FindNode(g, id)->params["out_features"] = size;
        core::Connect(g, from, pin_of(id, core::PinKind::Input));
        from = pin_of(id, core::PinKind::Output);
    };
    add(core::NodeType::RunningNorm);
    for (int layer = 0; layer < 2; ++layer) {
        add(core::NodeType::Linear, 64);
        add(core::NodeType::Activation);
    }
    add(core::NodeType::Linear, static_cast<float>(core::NetworkEngines(p).size()));
    std::map<int, std::array<float, 2>> sizes;
    for (const auto& node : g.nodes) {
        if (node.type == core::NodeType::EngineOutput) core::Connect(g, from, pin_of(node.id, core::PinKind::Input));
        const auto rows = std::count_if(g.pins.begin(), g.pins.end(), [&](const auto& pin) { return pin.node_id == node.id; });
        sizes[node.id] = {node.type == core::NodeType::RobotInput ? 260.0f : 150.0f, 40 + 19 * static_cast<float>(rows)};
    }
    core::ArrangeNodes(g, sizes);
}

void SetAero(core::RobotPart& p, float area, core::Vec3 normal) {
    p.aero.enabled = true;
    p.aero.area = area;
    p.aero.normal_dir = normal;
}

// Starter rigs use primitive shapes; the repository ships no .glb models.
void ApplyTemplate(core::ProjectTemplateKind kind, core::ProjectData& p) {
    using core::EngineKind;
    using core::TriggerKind;

    if (kind == core::ProjectTemplateKind::StarterRcPlane) {
        p.template_id = "starter_rc_plane";
        p.robot_name = "RC_Plane_v1";
        p.sim.base_wind = {-2.5f, 0.4f, 0.0f};
        p.sim.wind_gust_amplitude = 1.2f;

        p.triggers = {
            MakeTrigger("spawn_a", "Spawn Point A", TriggerKind::SpawnPoint, {-40, 0, 12}, {2, 2, 1}),
            MakeTrigger("goal_b", "Goal Zone B", TriggerKind::GoalZone, {45, 0, 12}, {6, 6, 6}),
        };
        p.triggers[0].initial_speed = 14.0f;
        p.triggers[0].yaw_jitter_deg = 5.0f;

        const core::Vec3 up = {0, 0, 1};
        p.parts = {
            MakePart("part_fuselage", "Fuselage", core::kRobotId, {0, 0, 0}, {0.42f, 0.06f, 0.07f}, 0.64f),
            MakePart("part_wing_l", "Wing_L", "part_fuselage", {0.06f, 0.42f, 0.05f}, {0.12f, 0.36f, 0.01f}, 0.15f),
            MakePart("part_wing_r", "Wing_R", "part_fuselage", {0.06f, -0.42f, 0.05f}, {0.12f, 0.36f, 0.01f}, 0.15f),
            MakePart("part_aileron_l", "Aileron_L_Flap", "part_wing_l", {-0.15f, 0.12f, 0}, {0.03f, 0.2f, 0.006f}, 0.02f),
            MakePart("part_aileron_r", "Aileron_R_Flap", "part_wing_r", {-0.15f, -0.12f, 0}, {0.03f, 0.2f, 0.006f}, 0.02f),
            MakePart("part_elevator", "Elevator_Flap", "part_fuselage", {-0.6f, 0, 0.02f}, {0.04f, 0.24f, 0.006f}, 0.03f),
            MakePart("part_fin", "Fin", "part_fuselage", {-0.5f, 0, 0.16f}, {0.07f, 0.006f, 0.1f}, 0.03f),
            MakePart("part_rudder", "Rudder_Flap", "part_fin", {-0.1f, 0, 0.02f}, {0.03f, 0.005f, 0.08f}, 0.015f),
            MakePart("part_nose", "Nose", "part_fuselage", {0.46f, 0, 0}, {0.068f, 0.068f, 0.068f}, 0.1f),
            MakePart("part_propeller", "Propeller", "part_nose", {0.072f, 0, 0}, {0.005f, 0.14f, 0.012f}, 0.01f),
            MakePart("part_canopy", "Canopy", "part_fuselage", {0.23f, 0, 0.065f}, {0.04f, 0.04f, 0.07f}, 0.02f),
            MakePart("part_tail_boom", "Tail_Boom", "part_fuselage", {-0.45f, 0, 0.02f}, {0.12f, 0.03f, 0.035f}, 0.1f),
            MakePart("part_stabilizer", "Stabilizer", "part_tail_boom", {-0.07f, 0, 0}, {0.038f, 0.24f, 0.006f}, 0.03f),
        };
        p.parts[0].proxy_center = {0.04f, 0, 0};
        p.parts[8].shape = core::ProxyShape::Sphere;
        p.parts[10].shape = core::ProxyShape::Capsule;
        p.parts[10].transform.rot_deg = {0, 90, 0};
        SetAero(p.parts[1], 0.17f, up);
        SetAero(p.parts[2], 0.17f, up);
        p.parts[1].aero.cl0 = p.parts[2].aero.cl0 = 0.25f;
        SetAero(p.parts[3], 0.024f, up);
        SetAero(p.parts[4], 0.024f, up);
        SetAero(p.parts[5], 0.038f, up);
        SetAero(p.parts[12], 0.036f, up);
        SetAero(p.parts[6], 0.028f, {0, 1, 0});
        SetAero(p.parts[7], 0.012f, {0, 1, 0});
        p.parts[1].symmetry_partner_id = "part_wing_r";
        p.parts[2].symmetry_partner_id = "part_wing_l";
        p.parts[3].symmetry_partner_id = "part_aileron_r";
        p.parts[4].symmetry_partner_id = "part_aileron_l";

        p.engines = {
            MakeEngine("eng_nose_thruster", "Nose_Thruster", EngineKind::Thruster, "part_fuselage",
                       {0.55f, 0, 0}, {1, 0, 0}, 28.0f, 0.06f, 0),
            MakeEngine("eng_aileron_l", "Aileron_L", EngineKind::Hinge, "part_aileron_l",
                       {0.03f, 0, 0}, {0, 1, 0}, 4.5f, 0.03f, 25),
            MakeEngine("eng_aileron_r", "Aileron_R", EngineKind::Hinge, "part_aileron_r",
                       {0.03f, 0, 0}, {0, 1, 0}, 4.5f, 0.03f, 25),
            MakeEngine("eng_elevator", "Elevator", EngineKind::Hinge, "part_elevator",
                       {0.04f, 0, 0}, {0, 1, 0}, 5.0f, 0.03f, 25),
            MakeEngine("eng_rudder", "Rudder", EngineKind::Hinge, "part_rudder",
                       {0.03f, 0, 0}, {0, 0, 1}, 3.0f, 0.03f, 25),
        };
        // Servos, as in a real one. The right aileron goes up when the left one goes down.
        for (size_t i = 1; i < p.engines.size(); ++i) p.engines[i].to_position = true;
        p.engines[2].follows_id = "eng_aileron_l";
        p.engines[2].follow_share = -100;
        p.engines[1].symmetry_partner_id = "eng_aileron_r";
        p.engines[2].symmetry_partner_id = "eng_aileron_l";

        core::SensorMount fan;
        fan.id = "sens_nose_rayfan";
        fan.name = "Nose_RayFan";
        fan.part_id = "part_fuselage";
        fan.pos = {0.57f, 0, 0};
        fan.num_rays = 21;
        fan.max_range = 50.0f;
        core::SensorMount alt;
        alt.id = "sens_belly_alt";
        alt.name = "Belly_Altimeter";
        alt.kind = core::SensorKind::Altimeter;
        alt.part_id = "part_fuselage";
        alt.pos = {0, 0, -0.08f};
        alt.rot_deg = {0, 90, 0};
        alt.num_rays = 1;
        alt.max_range = 30.0f;
        p.sensors = {fan, alt};

        const std::string trees = AddGroup(p, "con_trees", "Trees");
        int number = 0;
        for (const auto& [x, y] : {std::pair{-15.f, 6.f}, {-4.f, -7.f}, {8.f, 4.f}, {18.f, -5.f}, {28.f, 8.f}}) {
            AddTree(p, trees, ++number, x, y);
        }
        return;
    }

    p.triggers = {
        MakeTrigger("spawn_a", "Spawn Point A", TriggerKind::SpawnPoint, {-20, 0, 1}, {1, 1, 0.1f}),
        MakeTrigger("goal_b", "Goal Zone B", TriggerKind::GoalZone, {20, 0, 1}, {2, 2, 2}),
    };

    if (kind == core::ProjectTemplateKind::GroundRoverMaze) {
        p.template_id = "ground_rover_maze";
        p.robot_name = "Rover_v1";
        p.triggers = {
            MakeTrigger("spawn_a", "Spawn Point A", TriggerKind::SpawnPoint, {-11.5f, 0, 0.3f}, {0.8f, 3, 0.1f}),
            MakeTrigger("goal_b", "Goal Zone B", TriggerKind::GoalZone, {11.5f, 0, 0.5f}, {1, 1, 0.5f}),
        };
        p.triggers[0].yaw_jitter_deg = 45;
        p.sim.brain_hz = 20;
        p.sim.max_episode_sec = 40;
        // Getting closer has to be worth more than the risk of a crash, or it learns to stand still. Walls are always
        // near here, so staying away from them costs nothing.
        p.rewards.progress = 5;
        p.rewards.progress_around = true;
        p.rewards.crash_penalty = 10;
        p.rewards.time_penalty = 0.05f;
        p.rewards.clearance = 0;
        p.trainer.batch_size = 4096;
        p.trainer.mini_batch = 256;
        p.trainer.epochs = 5;
        p.trainer.learning_rate = 1e-3f;
        p.parts = {
            MakePart("part_chassis", "Chassis", core::kRobotId, {0, 0, 0}, {0.3f, 0.2f, 0.07f}, 3.4f),
            MakePart("part_wheel_l", "Wheel_L", "part_chassis", {0.12f, 0.25f, -0.05f}, {0.12f, 0.12f, 0.03f}, 0.4f),
            MakePart("part_wheel_r", "Wheel_R", "part_chassis", {0.12f, -0.25f, -0.05f}, {0.12f, 0.12f, 0.03f}, 0.4f),
            MakePart("part_caster", "Caster", "part_chassis", {-0.22f, 0, -0.11f}, {0.06f, 0.06f, 0.06f}, 0.2f),
            MakePart("part_bumper", "Bumper", "part_chassis", {0.32f, 0, -0.03f}, {0.02f, 0.19f, 0.03f}, 0.1f),
            MakePart("part_deck", "Top_Deck", "part_chassis", {-0.04f, 0, 0.09f}, {0.2f, 0.15f, 0.02f}, 0.4f),
            MakePart("part_lidar", "LiDAR_Tower", "part_deck", {0.13f, 0, 0.05f}, {0.05f, 0.05f, 0.03f}, 0.1f),
        };
        p.parts[6].shape = core::ProxyShape::Cylinder;
        for (int i : {1, 2}) {
            p.parts[i].shape = core::ProxyShape::Cylinder;
            p.parts[i].transform.rot_deg = {90, 0, 0};
        }
        p.parts[3].shape = core::ProxyShape::Sphere;
        p.parts[3].roll = core::RollKind::Free;
        p.parts[1].symmetry_partner_id = "part_wheel_r";
        p.parts[2].symmetry_partner_id = "part_wheel_l";
        // More torque than this tips it over when it goes from full power forward to full power back.
        // Wheels are rolled 90 degrees about X, so local -Z is the chassis +Y axle direction.
        p.engines = {
            MakeEngine("eng_wheel_l", "DriveWheel_L", EngineKind::Hinge, "part_wheel_l",
                       {0, 0, 0}, {0, 0, -1}, 1.5f, 0.04f, 0),
            MakeEngine("eng_wheel_r", "DriveWheel_R", EngineKind::Hinge, "part_wheel_r",
                       {0, 0, 0}, {0, 0, -1}, 1.5f, 0.04f, 0),
        };
        p.engines[0].symmetry_partner_id = "eng_wheel_r";
        p.engines[1].symmetry_partner_id = "eng_wheel_l";

        core::SensorMount fan;
        fan.id = "sens_front_rayfan";
        fan.name = "RayFan_LiDAR";
        fan.part_id = "part_lidar";
        fan.pos = {0.05f, 0, 0.01f};
        fan.max_range = 35.0f;
        fan.update_hz = 40;
        p.sensors = {fan};

        // Between the start and the goal stand four walls. Each has its gap at the other side than the one before.
        const std::string walls = AddGroup(p, "con_walls", "Walls");
        constexpr float kLong = 14, kWide = 5, kThin = 0.15f, kGap = 3;
        AddWall(p, walls, 0, kWide, kLong, kThin);
        AddWall(p, walls, 0, -kWide, kLong, kThin);
        AddWall(p, walls, -kLong, 0, kThin, kWide);
        AddWall(p, walls, kLong, 0, kThin, kWide);
        for (int i = 0; i < 4; ++i) {
            const float side = i % 2 ? 1.0f : -1.0f;
            AddWall(p, walls, -7.5f + 5 * static_cast<float>(i), side * 0.5f * kGap, kThin, kWide - 0.5f * kGap);
        }
        return;
    }

    if (kind == core::ProjectTemplateKind::BlankImportGlb) {
        p.template_id = "blank_import_glb";
        p.pending_glb_import = true;
    } else {
        p.template_id = "empty_arena";
    }
}

}  // namespace

std::string SanitizeProjectFolderSlug(std::string_view raw_name) {
    std::string slug;
    slug.reserve(raw_name.size());

    bool prev_sep = false;
    for (unsigned char ch : raw_name) {
        if (std::isalnum(ch) || ch == '-' || ch == '_') {
            slug.push_back(static_cast<char>(ch));
            prev_sep = false;
        } else if (std::isspace(ch) || ch == '.') {
            if (!slug.empty() && !prev_sep) {
                slug.push_back('_');
                prev_sep = true;
            }
        }
    }

    while (!slug.empty() && slug.back() == '_') {
        slug.pop_back();
    }
    return slug;
}

bool CreateNewProjectOnDisk(
    const std::filesystem::path& project_dir,
    const std::string& display_name,
    core::ProjectTemplateKind template_kind,
    uint32_t recommended_instances,
    core::ProjectData& out_project,
    std::string& out_error) {
    std::error_code ec;
    if (std::filesystem::exists(project_dir / "project.json", ec)) {
        out_error = "A project already exists at: " + project_dir.string();
        return false;
    }

    std::filesystem::create_directories(project_dir / "assets", ec);
    if (ec) {
        out_error = "Could not create project directory: " + ec.message();
        return false;
    }
    std::filesystem::create_directories(project_dir / "checkpoints", ec);

    core::ProjectData proj;
    proj.name = display_name.empty() ? project_dir.filename().string() : display_name;
    proj.project_dir = std::filesystem::weakly_canonical(project_dir, ec).string();
    if (proj.project_dir.empty()) {
        proj.project_dir = project_dir.string();
    }

    proj.sim.parallel_instances = std::max(1u, recommended_instances);
    proj.sim.ui_friendly_priority = true;
    proj.sim.physics_hz = 500;
    proj.sim.brain_hz = 50;
    proj.sim.max_episode_sec = 30.0f;

    proj.terrain_width = 128;
    proj.terrain_height = 128;
    proj.terrain_cell_size = 1.0f;
    proj.terrain_heights = GenerateInitialHeightfield(
        proj.terrain_width, proj.terrain_height, template_kind);

    ApplyTemplate(template_kind, proj);
    proj.has_robot = !proj.parts.empty();
    core::SetUpRobotNodes(proj);
    if (template_kind == core::ProjectTemplateKind::StarterRcPlane) {
        WireBrain(proj, {{core::kRobotId, "goal_dir"}, {core::kRobotId, "goal_dist"}, {"part_fuselage", "velocity"}, {"part_fuselage", "gyro"}, {"part_fuselage", "gravity_dir"}});
    }
    if (template_kind == core::ProjectTemplateKind::GroundRoverMaze) {
        WireBrain(proj, {{core::kRobotId, "goal_dir"}, {core::kRobotId, "goal_dist"}, {"part_chassis", "velocity"}, {"part_chassis", "gyro"}});
    }
    if (proj.has_robot) proj.robot_pose.pos = core::SpawnPose(proj).pos;

    if (!SaveProjectToDisk(proj, out_error)) {
        return false;
    }

    out_project = std::move(proj);
    return true;
}

bool SaveProjectToDisk(
    const core::ProjectData& project,
    std::string& out_error) {
    if (project.project_dir.empty()) {
        out_error = "Project directory is empty.";
        return false;
    }

    const std::filesystem::path dir(project.project_dir);
    std::error_code ec;
    std::filesystem::create_directories(dir / "assets", ec);
    std::filesystem::create_directories(dir / "checkpoints", ec);

    return core::WriteProjectFiles(project, dir, out_error);
}

bool LoadProjectFromDisk(
    const std::filesystem::path& dir_or_file,
    core::ProjectData& out_project,
    std::string& out_error) {
    std::error_code ec;
    std::filesystem::path project_dir = dir_or_file;
    std::filesystem::path json_path = dir_or_file;

    if (std::filesystem::is_directory(dir_or_file, ec) && !ec) {
        json_path = dir_or_file / "project.json";
    } else {
        project_dir = dir_or_file.parent_path();
    }

    if (!std::filesystem::exists(json_path, ec) || ec) {
        out_error = "No project.json found in: " + project_dir.string();
        return false;
    }

    core::ProjectData proj;
    if (!core::ReadProjectFiles(json_path, proj, out_error)) {
        return false;
    }
    const auto canon = std::filesystem::weakly_canonical(project_dir, ec);
    proj.project_dir = (!ec && !canon.empty()) ? canon.string() : project_dir.string();

    UncenterMeshes(proj);
    out_project = std::move(proj);
    return true;
}

bool RenameProjectOnDisk(
    const std::filesystem::path& project_dir,
    std::string_view new_name,
    std::string& out_error) {
    const std::string name = core::TrimName(new_name);
    if (name.empty()) {
        out_error = "Please enter a project name.";
        return false;
    }
    core::ProjectData project;
    if (!LoadProjectFromDisk(project_dir, project, out_error)) {
        return false;
    }
    project.name = name;
    return SaveProjectToDisk(project, out_error);
}

}  // namespace boron::studio
