#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace autobot::core {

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
    float wind_gust_amplitude = 0.0f;
    float ambient_temp_celsius = 20.0f;
};

struct EngineSpecSummary {
    std::string id;
    std::string name;
    std::string kind;  // "Thruster", "Hinge", "Piston"
    float max_force = 20.0f;
    float lag_alpha = 0.05f;
};

struct SensorSpecSummary {
    std::string id;
    std::string name;
    std::string kind;  // "RayFan", "ConeSonar", "DopplerRadar", "Altimeter"
    uint32_t num_rays = 16;
    float max_range = 40.0f;
    uint32_t update_hz = 50;
};

struct ProjectData {
    std::string name = "Untitled_Bot";
    std::string project_dir;
    std::string template_id = "empty_arena";
    std::string robot_glb_relpath;
    bool pending_glb_import = false;

    uint32_t terrain_width = 128;
    uint32_t terrain_height = 128;
    float terrain_cell_size = 1.0f;
    std::vector<float> terrain_heights;

    SimulationSettings sim;
    std::vector<EngineSpecSummary> engines;
    std::vector<SensorSpecSummary> sensors;

    std::string RigSummaryLabel() const {
        const std::string model_tag =
            robot_glb_relpath.empty() ? "No Mesh" : robot_glb_relpath;
        return model_tag + " • " +
               std::to_string(engines.size()) +
               (engines.size() == 1 ? " Engine • " : " Engines • ") +
               std::to_string(sensors.size()) +
               (sensors.size() == 1 ? " Sensor" : " Sensors");
    }
};

}  // namespace autobot::core
