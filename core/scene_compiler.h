#pragma once

#include "core/math3d.h"
#include "core/scene_data.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct mjModel_;
struct mjSpec_;

namespace boron::core {

std::string_view PhysicsVersion() noexcept;  // of MuJoCo, such as "4.2.0"

struct PhysicsProblem {
    bool blocks = false;     // the scene cannot run until it is fixed
    std::string entity_id;
    std::string text;
};
// Setups that would not work, or not the way they look. In plain words, for the user.
std::vector<PhysicsProblem> CheckPhysics(const ProjectData& p);

// For every part, whether it or something that carries it moves against the body of the robot.
std::vector<bool> MovingParts(const ProjectData& p);

// Who gives the engines their commands. A person drives a hinge or piston with limits by position,
// which is far easier than by force.
enum class Driver : uint8_t { Network, Hand };
// Power: -1 to 1, a share of the engine's max force. Position: radians or metres, reached with up to
// the max force.
enum class EngineControl : uint8_t { Power, Position };

// The scene as a MuJoCo model. How it is built:
//   - Flat terrain is a box, any other a height field.
//   - The robot starts at the spawn point, raised if that would put it in the ground. Its parts are held
//     together, except where a hinge or piston moves one or it rolls freely. Parts that overlap from the start never collide.
//   - An object with mass moves freely. One without is fixed to the nearest object above it in the
//     hierarchy that has mass, or else to the world.
//   - Triggers are shapes nothing collides with, in their own geom group.
// Wind, lift and drag are not in it: they change all the time, so Simulation adds them (core/air.h).
struct CompiledScene {
    struct Deleter {
        void operator()(mjModel_* m) const;
        void operator()(mjSpec_* s) const;
    };
    struct Placement {
        int body = 0;
        Rigid local;  // in that body
    };
    struct Engine {
        int actuator = -1;    // -1 = it has nothing to move
        std::array<int, 2> governor = {-1, -1};  // actuators that hold a wheel back at its top speed, forward and backward
        int joint = -1;       // hinges and pistons
        EngineControl control = EngineControl::Power;
    };

    std::unique_ptr<mjSpec_, Deleter> spec;
    std::unique_ptr<mjModel_, Deleter> model;  // keyframe 0 is the start of an episode
    // In the order of the project's lists.
    int robot = -1;            // the body that carries all parts, -1 = no robot
    std::vector<int> parts;
    std::vector<int> rollers;  // the joint each part rolls on, -1 = none
    std::vector<Placement> obstacles;
    std::vector<Engine> engines;
};
// `p` must be without hidden things, see WithoutHidden().
bool CompileScene(const ProjectData& p, Driver driver, CompiledScene& out, std::string& out_error);

// The robot raised just enough that no part starts in the ground.
Rigid ClearOfGround(const ProjectData& p, Rigid start);

// Writes the scene for other MuJoCo programs. Imported meshes are not in it, only their collision shapes.
bool ExportMjz(const ProjectData& p, const std::filesystem::path& file, std::string& out_error);

}  // namespace boron::core
