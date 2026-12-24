#pragma once

#include "core/episode.h"
#include "core/scene_compiler.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace boron::core {

struct EngineState {
    bool works = false;       // false = it has nothing to move
    EngineControl control = EngineControl::Power;
    // In the user's units. Power: % of the max force. Position: degrees or metres.
    float command = 0, lowest = -100, highest = 100;
    float force = 0;          // N or N*m, after the lag
    float position = 0;       // degrees or metres; hinges and pistons only
    float speed = 0;          // per second
};

struct PartState {
    float speed = 0;          // m/s
    float height = 0;         // of its origin above the ground, m
    bool touching = false;    // anything but the robot itself
    float contact_force = 0;  // N
    std::optional<float> spin;  // degrees per second against what holds it, of a part that rolls freely
};

struct RobotMotion {
    float lean = 0;           // away from how it was built: 0 = upright, 1 = upside down
    float spin = 0;           // rad/s
};

// Something that ends an episode.
struct RobotEvent {
    EpisodeEnd end = EpisodeEnd::TimeUp;
    std::string part = {}, other = {};  // names: what of the robot, and what it touched
};

struct SensorReading {
    struct Ray {
        Vec3 dir;             // in the world
        float distance = 0;   // what the sensor reports, with noise; max range when it sees nothing
        float closing = 0;    // DopplerRadar: speed towards the sensor, m/s
        bool hit = false;
    };
    Vec3 origin;
    std::vector<Ray> rays;    // RayFan and DopplerRadar: right to left. The others may use several for one value
    float nearest = 0;        // the single value of a ConeSonar or Altimeter
};
// Directions of a sensor's rays in its own frame, where it looks along +X.
std::vector<Vec3> SensorRays(const SensorMount& s);

// A project's scene, ready to run. Any number of simulations can share one, also across threads.
struct PreparedScene {
    ProjectData project;
    CompiledScene compiled;
};
// Null when the scene cannot run; `out_error` then says why.
std::shared_ptr<const PreparedScene> PrepareScene(const ProjectData& p, Driver driver, std::string& out_error);

// One running copy of a project's scene. Later edits to the project do not reach it.
class Simulation {
public:
    // Null when the scene cannot run; `out_error` then says why.
    static std::unique_ptr<Simulation> Create(const ProjectData& p, Driver driver, std::string& out_error);
    static std::unique_ptr<Simulation> Create(std::shared_ptr<const PreparedScene> scene, std::string& out_error);
    ~Simulation();
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    // Back to the start, commands included. 0 starts exactly at the middle of the spawn point. Any other seed
    // picks a place inside it, turned by up to its yaw jitter, and always the same one with the same noise.
    void Reset(uint32_t seed = 0);
    const PreparedScene& Scene() const;
    // One physics step. False when the physics broke down; it is then back at the start.
    bool Step();
    double Time() const;      // seconds since the start
    double TimeStep() const;
    uint64_t Memory() const;  // bytes this copy takes, at most

    // World poses, in the order of the project's lists.
    Rigid PartPose(size_t i) const;
    Rigid ObstaclePose(size_t i) const;

    void SetCommand(size_t engine, float value);  // clamped to its limits
    void ReleaseEngines();                        // every command back to where it started
    EngineState Engine(size_t i) const;
    PartState Part(size_t i) const;
    // How much of its power an engine is told to use and does use, -1 to 1. 0 when it has nothing to move.
    struct Share { float command = 0, force = 0; };
    Share PowerShare(size_t engine) const;

    // About the whole robot. With several goals, the nearest counts.
    std::optional<RobotEvent> Event() const;       // a crash or the goal, by the project's reward settings
    std::optional<float> GoalDistance() const;     // from its first part to the goal's middle, m
    RobotMotion Motion() const;
    // 0 = no object within one robot length, 1 = touching one.
    float Crowding() const;
    // As of its last update, which follows the sensor's own rate.
    const SensorReading& Sensor(size_t i) const { return readings_[i]; }
    std::span<const SensorReading> Sensors() const { return readings_; }

private:
    struct State;
    Simulation();
    void ScatterStart();
    void UpdateSensors(bool all);
    void Read(size_t sensor);

    std::unique_ptr<State> s_;
    std::vector<SensorReading> readings_;
};

}  // namespace boron::core
