#pragma once

#include "core/device.h"
#include "core/speed_test.h"

#include <optional>
#include <string>
#include <vector>

namespace boron::core {

inline constexpr uint32_t kMaxRobots = 256;

enum class CheckLevel : uint8_t { Ok, Warning, Error };

struct CheckNote {
    CheckLevel level = CheckLevel::Ok;
    std::string text;            // in plain words, for the user
};

// A planned training, and the computer it would run on.
struct TrainingPlan {
    uint32_t robots = 1;
    bool has_engines = true;     // that the network controls
    std::string network_problem = {};  // why the blueprint is not a network yet
    bool has_dropout = false;
    std::string algorithm = "PPO";
    bool has_goal = true;        // a Goal Zone, or points for staying alive
    std::string early_crash = {};  // CrashWithoutDriving()
    bool already_training = false;
    uint32_t other_trainings = 0;
    uint64_t memory_per_robot = 0;           // 0 = not known yet
    const SpeedResult* speed = nullptr;      // null = not tested
    DeviceInfo device;
};

// What speaks against it, errors first. Only an error means that it cannot work; a warning is up to the
// user. To add a rule, add one function to the list in the .cpp file.
std::vector<CheckNote> CheckTraining(const TrainingPlan& plan);

// "3.4 GB", the way each is sold: memory counts in 1024s, disks in 1000s.
std::string MemoryText(uint64_t bytes);
std::string DiskText(uint64_t bytes);

}  // namespace boron::core
