#include "studio/serializer.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace autobot::studio {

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
    out_heights.assign(expected_count, 0.0f);
    std::ifstream in(bin_path, std::ios::binary);
    if (!in.is_open() || expected_count == 0) {
        return false;
    }
    in.read(
        reinterpret_cast<char*>(out_heights.data()),
        static_cast<std::streamsize>(expected_count * sizeof(float)));
    return in.gcount() == static_cast<std::streamsize>(expected_count * sizeof(float));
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

    switch (template_kind) {
        case core::ProjectTemplateKind::EmptyArena:
            proj.template_id = "empty_arena";
            break;
        case core::ProjectTemplateKind::BlankImportGlb:
            proj.template_id = "blank_import_glb";
            proj.pending_glb_import = true;
            break;
        case core::ProjectTemplateKind::StarterRcPlane:
            proj.template_id = "starter_rc_plane";
            proj.robot_glb_relpath = "starter_rc_plane.glb";
            proj.sim.base_wind = {-2.5f, 0.4f, 0.0f};
            proj.sim.wind_gust_amplitude = 1.2f;
            proj.engines = {
                {"eng_nose_thruster", "Nose_Thruster", "Thruster", 28.0f, 0.06f},
                {"eng_aileron_l", "Aileron_L", "Hinge", 4.5f, 0.03f},
                {"eng_aileron_r", "Aileron_R", "Hinge", 4.5f, 0.03f},
                {"eng_elevator", "Elevator", "Hinge", 5.0f, 0.03f},
            };
            proj.sensors = {
                {"sens_nose_rayfan", "Nose_RayFan", "RayFan", 21, 50.0f, 50},
                {"sens_belly_alt", "Belly_Altimeter", "Altimeter", 1, 30.0f, 50},
            };
            break;
        case core::ProjectTemplateKind::GroundRoverMaze:
            proj.template_id = "ground_rover_maze";
            proj.robot_glb_relpath = "ground_rover.glb";
            proj.engines = {
                {"eng_wheel_l", "DriveWheel_L", "Hinge", 12.0f, 0.04f},
                {"eng_wheel_r", "DriveWheel_R", "Hinge", 12.0f, 0.04f},
            };
            proj.sensors = {
                {"sens_front_rayfan", "RayFan_LiDAR", "RayFan", 16, 35.0f, 40},
                {"sens_chassis_alt", "Altimeter", "Altimeter", 1, 10.0f, 40},
            };
            break;
    }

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

    if (!WriteHeightfieldBinary(dir / "terrain.bin", project.terrain_heights, out_error)) {
        return false;
    }

    nlohmann::json j;
    j["schema_version"] = 1;
    j["metadata"] = {
        {"name", project.name},
        {"template_id", project.template_id},
        {"pending_glb_import", project.pending_glb_import},
    };

    j["simulation_settings"] = {
        {"parallel_instances", project.sim.parallel_instances},
        {"ui_friendly_priority", project.sim.ui_friendly_priority},
        {"physics_hz", project.sim.physics_hz},
        {"brain_hz", project.sim.brain_hz},
        {"max_episode_sec", project.sim.max_episode_sec},
    };

    // Clean separation between Environment and Robot Rig blocks for cross-project import
    j["environment"] = {
        {"terrain", {
            {"file", "terrain.bin"},
            {"width", project.terrain_width},
            {"height", project.terrain_height},
            {"cell_size", project.terrain_cell_size},
        }},
        {"gravity", project.sim.gravity},
        {"base_wind", project.sim.base_wind},
        {"wind_gust_amplitude", project.sim.wind_gust_amplitude},
        {"ambient_temp_celsius", project.sim.ambient_temp_celsius},
        {"triggers", nlohmann::json::array({
            {{"id", "spawn_a"}, {"kind", "SpawnPoint"}, {"pos", {-40.0f, 0.0f, 12.0f}}},
            {{"id", "goal_b"}, {"kind", "GoalZone"}, {"pos", {45.0f, 0.0f, 12.0f}}, {"radius", 6.0f}},
        })},
    };

    nlohmann::json engines_json = nlohmann::json::array();
    for (const auto& e : project.engines) {
        engines_json.push_back({
            {"id", e.id},
            {"name", e.name},
            {"kind", e.kind},
            {"max_force", e.max_force},
            {"lag_alpha", e.lag_alpha},
        });
    }

    nlohmann::json sensors_json = nlohmann::json::array();
    for (const auto& s : project.sensors) {
        sensors_json.push_back({
            {"id", s.id},
            {"name", s.name},
            {"kind", s.kind},
            {"num_rays", s.num_rays},
            {"max_range", s.max_range},
            {"update_hz", s.update_hz},
        });
    }

    j["robot_rig"] = {
        {"glb_relpath", project.robot_glb_relpath},
        {"engines", std::move(engines_json)},
        {"sensors", std::move(sensors_json)},
    };

    j["blueprint"] = {
        {"nodes", nlohmann::json::array()},
        {"links", nlohmann::json::array()},
        {"groups", nlohmann::json::array()},
    };

    j["rewards"] = {
        {"tier1_goal_progress_weight", 1.0f},
        {"tier1_goal_reached_bonus", 50.0f},
        {"tier1_alive_weight", 0.05f},
        {"tier1_effort_penalty", 0.01f},
        {"tier1_crash_penalty", 25.0f},
        {"tier2_custom_enabled", false},
        {"tier2_custom_python", ""},
    };

    const std::filesystem::path json_path = dir / "project.json";
    std::ofstream out(json_path, std::ios::trunc);
    if (!out.is_open()) {
        out_error = "Failed to write project file: " + json_path.string();
        return false;
    }
    out << j.dump(2) << "\n";
    if (!out.good()) {
        out_error = "I/O error writing project file: " + json_path.string();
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
    const auto canon = std::filesystem::weakly_canonical(project_dir, ec);
    proj.project_dir = (!ec && !canon.empty()) ? canon.string() : project_dir.string();

    if (j.contains("metadata") && j["metadata"].is_object()) {
        const auto& meta = j["metadata"];
        proj.name = meta.value("name", project_dir.filename().string());
        proj.template_id = meta.value("template_id", "empty_arena");
        proj.pending_glb_import = meta.value("pending_glb_import", false);
    } else {
        proj.name = project_dir.filename().string();
    }

    if (j.contains("simulation_settings") && j["simulation_settings"].is_object()) {
        const auto& s = j["simulation_settings"];
        proj.sim.parallel_instances = std::max(1u, s.value("parallel_instances", 4u));
        proj.sim.ui_friendly_priority = s.value("ui_friendly_priority", true);
        proj.sim.physics_hz = std::max(10u, s.value("physics_hz", 500u));
        proj.sim.brain_hz = std::clamp(s.value("brain_hz", 50u), 1u, proj.sim.physics_hz);
        proj.sim.max_episode_sec = std::max(1.0f, s.value("max_episode_sec", 30.0f));
    }

    std::string terrain_filename = "terrain.bin";
    if (j.contains("environment") && j["environment"].is_object()) {
        const auto& env = j["environment"];
        if (env.contains("terrain") && env["terrain"].is_object()) {
            const auto& t = env["terrain"];
            terrain_filename = t.value("file", "terrain.bin");
            proj.terrain_width = std::max(2u, t.value("width", 128u));
            proj.terrain_height = std::max(2u, t.value("height", 128u));
            proj.terrain_cell_size = std::max(0.05f, t.value("cell_size", 1.0f));
        }
        if (env.contains("gravity") && env["gravity"].is_array() && env["gravity"].size() == 3) {
            proj.sim.gravity = {env["gravity"][0], env["gravity"][1], env["gravity"][2]};
        }
        if (env.contains("base_wind") && env["base_wind"].is_array() && env["base_wind"].size() == 3) {
            proj.sim.base_wind = {env["base_wind"][0], env["base_wind"][1], env["base_wind"][2]};
        }
        proj.sim.wind_gust_amplitude = env.value("wind_gust_amplitude", 0.0f);
        proj.sim.ambient_temp_celsius = env.value("ambient_temp_celsius", 20.0f);
    }

    const size_t expected_cells =
        static_cast<size_t>(proj.terrain_width) * proj.terrain_height;
    ReadHeightfieldBinary(project_dir / terrain_filename, expected_cells, proj.terrain_heights);

    if (j.contains("robot_rig") && j["robot_rig"].is_object()) {
        const auto& rig = j["robot_rig"];
        proj.robot_glb_relpath = rig.value("glb_relpath", "");

        if (rig.contains("engines") && rig["engines"].is_array()) {
            for (const auto& item : rig["engines"]) {
                if (!item.is_object()) continue;
                core::EngineSpecSummary e;
                e.id = item.value("id", "");
                e.name = item.value("name", "Engine");
                e.kind = item.value("kind", "Thruster");
                e.max_force = item.value("max_force", 20.0f);
                e.lag_alpha = item.value("lag_alpha", 0.05f);
                proj.engines.push_back(std::move(e));
            }
        }

        if (rig.contains("sensors") && rig["sensors"].is_array()) {
            for (const auto& item : rig["sensors"]) {
                if (!item.is_object()) continue;
                core::SensorSpecSummary s;
                s.id = item.value("id", "");
                s.name = item.value("name", "Sensor");
                s.kind = item.value("kind", "RayFan");
                s.num_rays = item.value("num_rays", 16u);
                s.max_range = item.value("max_range", 40.0f);
                s.update_hz = item.value("update_hz", 50u);
                proj.sensors.push_back(std::move(s));
            }
        }
    }

    out_project = std::move(proj);
    return true;
}

}  // namespace autobot::studio
