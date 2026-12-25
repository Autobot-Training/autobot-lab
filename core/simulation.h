#pragma once

#include "core/air.h"
#include "core/episode.h"
#include "core/scene_compiler.h"
#include "core/way_map.h"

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
                              // DepthGrid: every row right to left, from the top row down. ObjectTracker: one, to its target
    float nearest = 0;        // the single value of a ConeSonar or Altimeter
    Vec3 toward = {0, 0, 0};  // ObjectTracker: direction of its target seen from the sensor, 0 while it does not see it
};
// Directions of a sensor's rays in its own frame, where it looks along +X.
std::vector<Vec3> SensorRays(const SensorMount& s);
// What an ObjectTracker at `at` reads when its target is at `target`, without noise. Nothing blocks its view.
SensorReading TrackerReading(const SensorMount& s, const Rigid& at, const std::optional<Vec3>& target);

// A project's scene, ready to run. Any number of simulations can share one, also across threads.
struct PreparedScene {
    ProjectData project;
    CompiledScene compiled;
    struct Input {
        enum class Kind : uint8_t {
            GoalDirection, GoalDistance, Velocity, TurnRate, Acceleration, Gravity, Altitude, Contact, ContactForce,
            Airflow, AttackAngle, Sideslip, Pressure, EngineForce, EnginePosition, EngineSpeed, Reading,
        } kind;
        size_t index = 0;        // of the part, engine or sensor
        size_t size = 1;
    };
    std::vector<Input> inputs;   // of the network, in order
    std::shared_ptr<const WayMap> ways;  // for the Progress reward, when it goes around objects and there is a way
};
// Null when the scene cannot run; `out_error` then says why.
// `project` in it is without the hidden things.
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
    // Goes on where another simulation of the same project is, so that someone else can take over the driving. An
    // engine that is now told a position stays where it is; one that is told its power keeps the force it has.
    void ContinueFrom(const Simulation& other);
    const PreparedScene& Scene() const;
    // One physics step. False when the physics broke down; it is then back at the start.
    bool Step();
    double Time() const;      // seconds since the start
    double TimeStep() const;
    uint64_t Memory() const;  // bytes this copy takes, at most

    // World poses, in the order of the project's lists.
    Rigid PartPose(size_t i) const;
    Rigid ObstaclePose(size_t i) const;

    // Both also reach the engines that follow this one, with their share.
    void SetCommand(size_t engine, float value);  // clamped to its limits
    void SetAction(size_t engine, float value);   // -1 to 1, as the network says it
    void ReleaseEngines();                        // every command back to where it started
    EngineState Engine(size_t i) const;
    PartState Part(size_t i) const;
    // How much of its power an engine is told to use and does use, -1 to 1. 0 when it has nothing to move.
    struct Share { float command = 0, force = 0; };
    Share PowerShare(size_t engine) const;

    // The wind right now, with its gust, and what the air does to a part, in world directions. A part that is no
    // wing only has drag.
    Vec3 Wind() const;
    AirForce Air(size_t part) const;

    // About the whole robot. With several goals, the nearest counts.
    std::optional<RobotEvent> Event() const;       // a crash, by the touch rules of the parts, or the goal
    // How many parts touch something that costs them points.
    int CostlyTouches() const;
    std::optional<float> GoalDistance() const;     // from its first part to the goal's middle, m
    // What the Progress reward counts: the same, or the way around objects. Nothing where the robot cannot go on.
    std::optional<float> WayToGoal() const;
    RobotMotion Motion() const;
    // 0 = no object within one robot length, 1 = touching one. Leaves out parts that may touch objects.
    float Crowding() const;
    // Every signal chosen in the blueprint, as the network gets it. Directions and speeds are seen from the part
    // they belong to: x ahead, y left, z up.
    //   distances of sensors   share of the sensor's range, 1 = nothing seen; closing speed in m/s
    //   Velocity, Turn Rate    m/s, rad/s
    //   Acceleration           m/s2, as a real accelerometer feels it: 9.81 upwards while standing
    //   Altitude               m above the ground, m above zero
    //   Contact Force          1 = the robot's weight on Earth
    //   Current Force          share of the engine's force, -1 to 1
    //   Position, Speed        rad or m; a wheel without limits starts over after half a turn, at -pi
    //   Goal                   direction, then metres, from the robot's first part
    //   Airflow                m/s of the air against the wing, wind included; angles in rad, pressure in kPa
    size_t ObservationSize() const;
    void Observe(std::span<float> out) const;
    // As of its last update, which follows the sensor's own rate.
    const SensorReading& Sensor(size_t i) const { return readings_[i]; }
    std::span<const SensorReading> Sensors() const { return readings_; }

private:
    struct State;
    Simulation();
    void ScatterStart();
    void ApplyAir();
    void UpdateSensors(bool all);
    void Read(size_t sensor);

    std::unique_ptr<State> s_;
    std::vector<SensorReading> readings_;
};

}  // namespace boron::core
