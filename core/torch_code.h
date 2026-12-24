#pragma once

#include "core/scene_data.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace boron::core {

// The blueprint as a Python module that needs nothing but PyTorch. It defines
//   class Policy(nn.Module)
//     inputs, outputs, memory            sizes; `memory` has one number per remembered list
//     start(robots)                      the memory of robots that just started, all zeros
//     forward(obs, memory)               (actions, new memory), one row per robot
// `obs` holds every signal chosen on the robot's input node, in the order of its pins, connected or not.
// `actions` holds one value per engine of the network; -1 to 1 is its whole range, more counts as 1.
struct TorchCode {
    std::string code;
    int inputs = 0, outputs = 0;
    std::vector<int64_t> memory;  // sizes of the remembered lists
    int64_t weights = 0;       // numbers that are learned
};
// Nodes that lead nowhere are left out. Fails on a blueprint with problems.
std::optional<TorchCode> WriteTorchCode(const ProjectData& p, std::string& out_error);

struct NetworkTest {
    std::string error;         // empty = it works
    std::string torch;         // the version it ran with
    int64_t weights = 0;
    double decision_ms = 0;    // for all robots together
    bool learned = false;      // came much closer to a made-up task
};
// Builds the network in that Python, lets it decide and learn a little, saves and loads it. Takes a few
// seconds. `folder` is for a file that is deleted again.
NetworkTest TestNetwork(const std::filesystem::path& python, const TorchCode& net, uint32_t robots, const std::filesystem::path& folder,
                        const std::atomic<bool>* cancel = nullptr);
// The same with a small network that must learn. Shows whether a Python can train at all.
NetworkTest TestPython(const std::filesystem::path& python, const std::filesystem::path& folder, const std::atomic<bool>* cancel = nullptr);

}  // namespace boron::core
