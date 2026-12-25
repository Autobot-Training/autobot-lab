#pragma once

#include "core/graph.h"
#include "core/process.h"
#include "core/python_env.h"
#include "core/training.h"
#include "studio/serializer.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

namespace boron::tests {

using namespace boron::core;
namespace fs = std::filesystem;

// Removes itself, and stops whatever still trains in it.
struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("boron_train_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::string err;
        const auto all = [&] {
            auto found = FindTrainings(Trainings());
            for (auto& t : FindTrainings(path / "config" / "trainings")) found.push_back(std::move(t));  // started by the app
            return found;
        };
        for (const auto& t : all()) SendCommand(t.folder, TrainingCommand::Stop, err);
        for (int i = 0; i < 500; ++i) {
            const auto left = all();
            if (std::none_of(left.begin(), left.end(), [](const Training& t) { return IsLocked(t.folder / "lock"); })) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path Trainings() const { return path / u8"trainings \u00e4"; }  // as awkward as a user's folder can be
};

inline ProjectData Rover(const fs::path& dir, float episode_seconds) {
    ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Rover", ProjectTemplateKind::GroundRoverMaze, 2, p, err), err);
    p.sim.max_episode_sec = episode_seconds;
    // The tests build their own network, and compare with what a project usually starts with.
    p.blueprint = {};
    SetUpRobotNodes(p);
    p.rewards = {};
    p.trainer = {};
    p.sim.brain_hz = 50;
    return p;
}

inline bool WaitFor(const std::function<bool()>& what, int seconds = 15) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds); std::chrono::steady_clock::now() < end;) {
        if (what()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return what();
}

inline int PinIn(const ProjectData& p, int node) {
    for (const auto& pin : p.blueprint.pins) if (pin.node_id == node && pin.kind == PinKind::Input) return pin.id;
    return 0;
}

// A box in the air that can push itself ahead and to the side, with a goal in the middle. Easy to learn.
inline ProjectData Puck(const fs::path& dir) {
    ProjectData p;
    p.name = "Puck";
    p.project_dir = dir.string();
    fs::create_directories(dir);
    p.terrain_heights.assign(static_cast<size_t>(p.terrain_width) * p.terrain_height, 0.0f);
    AddTrigger(p, TriggerKind::SpawnPoint, {0, 0, 5});
    p.triggers[0].half_extents = {3, 3, 0};
    AddTrigger(p, TriggerKind::GoalZone, {0, 0, 5});
    p.triggers[1].half_extents = {0.5f, 0.5f, 0.5f};
    const std::string body = AddPart(p);
    p.parts[0].mass = 1;
    p.parts[0].half_extents = {0.2f, 0.2f, 0.2f};
    for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}}) {
        AddEngine(p, EngineKind::Thruster, body);
        p.engines.back().axis = axis;
        p.engines.back().pos = {0, 0, 0};
        p.engines.back().max_force = 4;
        p.engines.back().power_min = -100;  // it brakes by pushing backward
    }
    p.sim.gravity = {0, 0, 0};
    p.sim.max_episode_sec = 6;
    p.sim.brain_hz = 20;
    p.sim.parallel_instances = 8;
    for (auto& part : p.parts) part.touch_ground = TouchRule::Allowed;
    AddSignal(p, kRobotId, "goal_dir");
    AddSignal(p, kRobotId, "goal_dist");
    AddSignal(p, body, "velocity");
    auto& g = p.blueprint;
    int from = AllSignalsPin(g);
    const auto add = [&](NodeType type, float size) {
        const int id = AddNode(g, type, {0, 0});
        for (auto& n : g.nodes) if (n.id == id && size > 0) n.params["out_features"] = size;
        REQUIRE(Connect(g, from, PinIn(p, id)) != 0);
        for (const auto& pin : g.pins) if (pin.node_id == id && pin.kind == PinKind::Output) from = pin.id;
    };
    add(NodeType::RunningNorm, 0);
    add(NodeType::Linear, 64);
    add(NodeType::Activation, 0);
    add(NodeType::Linear, 2);
    for (const auto& n : g.nodes) if (n.type == NodeType::EngineOutput) from = Connect(g, from, PinIn(p, n.id));
    REQUIRE(from != 0);
    return p;
}

// One that can train, or an empty path on computers without PyTorch.
inline std::string TorchPython() {
    static const std::string path = [] {
        for (const auto& info : FindPythons({})) if (info.Ready()) return info.path.string();
        return std::string();
    }();
    return path;
}

}  // namespace boron::tests
