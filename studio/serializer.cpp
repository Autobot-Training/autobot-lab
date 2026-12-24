#include "studio/serializer.h"

#include "core/graph.h"
#include "core/scene_json.h"
#include "core/scene_ops.h"
#include "studio/model_import.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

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

bool WriteHeightfieldBinary(
    const std::filesystem::path& bin_path,
    const std::vector<float>& heights,
    std::string& out_error) {
    std::ofstream out(bin_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        out_error = "Failed to write terrain heightfield: " + bin_path.string();
        return false;
    }
    if (!heights.empty()) {
        out.write(
            reinterpret_cast<const char*>(heights.data()),
            static_cast<std::streamsize>(heights.size() * sizeof(float)));
    }
    out.flush();
    if (!out.good()) {
        out_error = "I/O error writing terrain heightfield: " + bin_path.string();
        return false;
    }
    return true;
}

bool ReadHeightfieldBinary(
    const std::filesystem::path& bin_path,
    size_t expected_count,
    std::vector<float>& out_heights) {
    std::error_code ec;
    const auto bytes = std::filesystem::file_size(bin_path, ec);
    if (ec || bytes != expected_count * sizeof(float)) {
        return false;
    }
    out_heights.resize(expected_count);
    std::ifstream in(bin_path, std::ios::binary);
    in.read(reinterpret_cast<char*>(out_heights.data()), static_cast<std::streamsize>(bytes));
    return in.good() && std::all_of(out_heights.begin(), out_heights.end(), [](float h) { return std::isfinite(h); });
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
    e.lag_alpha = lag;
    e.range_min = -range;
    e.range_max = range;
    return e;
}

void AddTree(core::ProjectData& p, float x, float y, float ground_z) {
    core::Obstacle o;
    const std::string n = std::to_string(p.obstacles.size() + 1);
    o.id = "obs_" + n;
    o.name = "Tree_" + n;
    o.half_extents = {0.4f, 0.4f, 3.0f};
    o.transform.pos = {x, y, ground_z + 3.0f};
    p.obstacles.push_back(std::move(o));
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
            MakePart("part_fuselage", "Fuselage", core::kRobotId, {0, 0, 0}, {0.55f, 0.06f, 0.07f}, 0.9f),
            MakePart("part_wing_l", "Wing_L", "part_fuselage", {0.06f, 0.42f, 0.05f}, {0.12f, 0.36f, 0.01f}, 0.15f),
            MakePart("part_wing_r", "Wing_R", "part_fuselage", {0.06f, -0.42f, 0.05f}, {0.12f, 0.36f, 0.01f}, 0.15f),
            MakePart("part_aileron_l", "Aileron_L_Flap", "part_wing_l", {-0.15f, 0.12f, 0}, {0.03f, 0.2f, 0.006f}, 0.02f),
            MakePart("part_aileron_r", "Aileron_R_Flap", "part_wing_r", {-0.15f, -0.12f, 0}, {0.03f, 0.2f, 0.006f}, 0.02f),
            MakePart("part_elevator", "Elevator_Flap", "part_fuselage", {-0.6f, 0, 0.02f}, {0.06f, 0.24f, 0.006f}, 0.05f),
            MakePart("part_fin", "Fin", "part_fuselage", {-0.5f, 0, 0.16f}, {0.07f, 0.006f, 0.1f}, 0.03f),
        };
        SetAero(p.parts[1], 0.17f, up);
        SetAero(p.parts[2], 0.17f, up);
        p.parts[1].aero.cl0 = p.parts[2].aero.cl0 = 0.25f;
        SetAero(p.parts[3], 0.024f, up);
        SetAero(p.parts[4], 0.024f, up);
        SetAero(p.parts[5], 0.058f, up);
        SetAero(p.parts[6], 0.028f, {0, 1, 0});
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
                       {0.06f, 0, 0}, {0, 1, 0}, 5.0f, 0.03f, 25),
        };
        p.engines[1].symmetry_partner_id = "eng_aileron_r";
        p.engines[2].symmetry_partner_id = "eng_aileron_l";

        core::SensorMount fan;
        fan.id = "sens_nose_rayfan";
        fan.name = "Nose_RayFan";
        fan.part_id = "part_fuselage";
        fan.pos = {0.56f, 0, 0};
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

        for (const auto& [x, y] : {std::pair{-15.f, 6.f}, {-4.f, -7.f}, {8.f, 4.f}, {18.f, -5.f}, {28.f, 8.f}}) {
            AddTree(p, x, y, 0.0f);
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
        p.triggers[0].pos[2] = 0.3f;
        p.parts = {
            MakePart("part_chassis", "Chassis", core::kRobotId, {0, 0, 0}, {0.3f, 0.2f, 0.07f}, 4.0f),
            MakePart("part_wheel_l", "Wheel_L", "part_chassis", {0.12f, 0.25f, -0.05f}, {0.12f, 0.12f, 0.03f}, 0.4f),
            MakePart("part_wheel_r", "Wheel_R", "part_chassis", {0.12f, -0.25f, -0.05f}, {0.12f, 0.12f, 0.03f}, 0.4f),
            MakePart("part_caster", "Caster", "part_chassis", {-0.22f, 0, -0.11f}, {0.06f, 0.06f, 0.06f}, 0.2f),
        };
        for (int i : {1, 2}) {
            p.parts[i].shape = core::ProxyShape::Cylinder;
            p.parts[i].transform.rot_deg = {90, 0, 0};
        }
        p.parts[3].shape = core::ProxyShape::Sphere;
        p.parts[3].grip = core::kIceGrip;  // it slides instead of rolling
        p.parts[1].symmetry_partner_id = "part_wheel_r";
        p.parts[2].symmetry_partner_id = "part_wheel_l";
        // Wheels are rolled 90 degrees about X, so local -Z is the chassis +Y axle direction.
        p.engines = {
            MakeEngine("eng_wheel_l", "DriveWheel_L", EngineKind::Hinge, "part_wheel_l",
                       {0, 0, 0}, {0, 0, -1}, 12.0f, 0.04f, 0),
            MakeEngine("eng_wheel_r", "DriveWheel_R", EngineKind::Hinge, "part_wheel_r",
                       {0, 0, 0}, {0, 0, -1}, 12.0f, 0.04f, 0),
        };
        p.engines[0].symmetry_partner_id = "eng_wheel_r";
        p.engines[1].symmetry_partner_id = "eng_wheel_l";

        core::SensorMount fan;
        fan.id = "sens_front_rayfan";
        fan.name = "RayFan_LiDAR";
        fan.part_id = "part_chassis";
        fan.pos = {0.3f, 0, 0.08f};
        fan.max_range = 35.0f;
        fan.update_hz = 40;
        core::SensorMount alt;
        alt.id = "sens_chassis_alt";
        alt.name = "Altimeter";
        alt.kind = core::SensorKind::Altimeter;
        alt.part_id = "part_chassis";
        alt.pos = {0, 0, -0.07f};
        alt.rot_deg = {0, 90, 0};
        alt.num_rays = 1;
        alt.max_range = 10.0f;
        alt.update_hz = 40;
        p.sensors = {fan, alt};

        for (int row = 0; row < 5; ++row) {
            for (int col = -2; col <= 2; ++col) {
                AddTree(p, -12.0f + 6.0f * static_cast<float>(row),
                        4.0f * static_cast<float>(col) + (row % 2 ? 2.0f : 0.0f), 0.0f);
            }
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

    if (project.terrain_heights.size() != static_cast<size_t>(project.terrain_width) * project.terrain_height) {
        out_error = "Terrain size does not match its grid.";
        return false;
    }

    const std::filesystem::path dir(project.project_dir);
    std::error_code ec;
    std::filesystem::create_directories(dir / "assets", ec);
    std::filesystem::create_directories(dir / "checkpoints", ec);

    // Write to temporary files first so a failed save never truncates the previous one.
    const std::filesystem::path terrain_tmp = dir / "terrain.bin.tmp";
    if (!WriteHeightfieldBinary(terrain_tmp, project.terrain_heights, out_error)) {
        return false;
    }

    const std::filesystem::path json_tmp = dir / "project.json.tmp";
    {
        std::ofstream out(json_tmp, std::ios::trunc);
        try {
            out << core::ProjectToJson(project).dump(2) << "\n";
        } catch (const std::exception& ex) {
            out_error = std::string("Could not encode project: ") + ex.what();
            return false;
        }
        out.flush();
        if (!out.good()) {
            out_error = "Failed to write project file: " + json_tmp.string();
            return false;
        }
    }

    std::filesystem::rename(terrain_tmp, dir / "terrain.bin", ec);
    if (!ec) {
        std::filesystem::rename(json_tmp, dir / "project.json", ec);
    }
    if (ec) {
        out_error = "Could not replace project files: " + ec.message();
        return false;
    }
    return true;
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

    std::ifstream in(json_path);
    if (!in.is_open()) {
        out_error = "Could not open: " + json_path.string();
        return false;
    }

    nlohmann::json j;
    try {
        in >> j;
    } catch (const std::exception& ex) {
        out_error = std::string("Invalid project.json: ") + ex.what();
        return false;
    }

    core::ProjectData proj;
    if (!core::ProjectFromJson(j, proj, out_error)) {
        return false;
    }
    const auto canon = std::filesystem::weakly_canonical(project_dir, ec);
    proj.project_dir = (!ec && !canon.empty()) ? canon.string() : project_dir.string();

    const size_t expected_cells =
        static_cast<size_t>(proj.terrain_width) * proj.terrain_height;
    if (!ReadHeightfieldBinary(project_dir / "terrain.bin", expected_cells, proj.terrain_heights)) {
        // Opening it with flat ground would let the next save destroy the real terrain.
        out_error = "terrain.bin is missing or damaged in: " + project_dir.string();
        return false;
    }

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
