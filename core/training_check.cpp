#include "core/training_check.h"

#include <algorithm>
#include <cstdio>

namespace boron::core {
namespace {

constexpr uint64_t kMB = 1000 * 1000, kGB = 1000 * kMB;
constexpr uint64_t kProgramMemory = 200 * kMB;  // of a training, before its robots
constexpr uint64_t kLeastDisk = 200 * kMB, kGoodDisk = 2 * kGB;

std::string Amount(double mega, double per_giga) {
    char text[32];
    const double giga = mega / per_giga;
    if (giga >= 1) std::snprintf(text, sizeof(text), "%.*f GB", giga >= 10 ? 0 : 1, giga);
    else std::snprintf(text, sizeof(text), "%.0f MB", mega);
    return text;
}

using Note = std::optional<CheckNote>;
Note Error(std::string text) { return CheckNote{CheckLevel::Error, std::move(text)}; }
Note Warning(std::string text) { return CheckNote{CheckLevel::Warning, std::move(text)}; }

Note InstanceLimit(const TrainingPlan& p) {
    if (p.robots >= 1 && p.robots <= kMaxRobots) return {};
    return Error("Choose between 1 and " + std::to_string(kMaxRobots) + " instances.");
}

Note NeedsEngine(const TrainingPlan& p) {
    if (p.has_engines) return {};
    return Error("The robot needs at least one engine that the network controls.");
}

Note NeedsNetwork(const TrainingPlan& p) {
    if (p.network_problem.empty() || !p.has_engines) return {};
    return Error("The blueprint is not finished. " + p.network_problem + ".");
}

Note KnownAlgorithm(const TrainingPlan& p) {
    if (p.algorithm == "PPO") return {};
    return Error(p.algorithm + " does not work yet. Choose PPO under Trainer.");
}

Note Dropout(const TrainingPlan& p) {
    if (!p.has_dropout) return {};
    return Warning("Dropout keeps PPO from learning, so it is switched off while training. You can remove it from the blueprint.");
}

Note NeedsGoal(const TrainingPlan& p) {
    if (p.has_goal) return {};
    return Warning("Nothing gives points yet. Add a Goal Zone, or set Alive above 0 in the Reward Tuner.");
}

Note EarlyCrash(const TrainingPlan& p) {
    if (p.early_crash.empty()) return {};
    return Warning("Without driving, the robot crashes: " + p.early_crash + ". Most episodes may end there.");
}

Note OnceAtATime(const TrainingPlan& p) {
    if (!p.already_training) return {};
    return Error("This project is already training.");
}

Note Memory(const TrainingPlan& p) {
    if (!p.memory_per_robot || !p.device.memory) return {};
    const uint64_t need = kProgramMemory + p.memory_per_robot * p.robots;
    const std::string about = std::to_string(p.robots) + " instances need about " + MemoryText(need) + " of memory. ";
    if (need > p.device.memory) return Error(about + "This computer has " + MemoryText(p.device.memory) + ".");
    if (p.device.memory_free && need > p.device.memory_free) {
        return Warning(about + "Only " + MemoryText(p.device.memory_free) + " is free, so the computer may freeze. Close other programs or use fewer.");
    }
    return {};
}

Note Disk(const TrainingPlan& p) {
    if (!p.device.disk_free || p.device.disk_free >= kGoodDisk) return {};
    const std::string left = "Only " + DiskText(p.device.disk_free) + " of disk space is free.";
    return p.device.disk_free < kLeastDisk ? Error(left + " Free some before training.") : Warning(left);
}

Note MoreThanUseful(const TrainingPlan& p) {
    const std::string count = std::to_string(p.robots) + " instances";
    if (p.speed) {
        const uint32_t best = p.speed->BestRobots();
        if (p.robots <= best) return {};
        return Warning("More than " + std::to_string(best) + (best == 1 ? " instance adds" : " instances add") + " little speed on this computer.");
    }
    if (p.robots <= p.device.threads) return {};
    return Warning(count + " are more than this computer can run at the same moment (" + std::to_string(p.device.threads) + "). Test the speed to see if they help.");
}

Note OtherTrainings(const TrainingPlan& p) {
    if (p.other_trainings == 0) return {};
    return Warning((p.other_trainings == 1 ? "1 other training is" : std::to_string(p.other_trainings) + " other trainings are") +
                   " running. They share this computer, so each one can get slower.");
}

Note Battery(const TrainingPlan& p) {
    if (!p.device.on_battery) return {};
    return Warning("This computer runs on battery. Training empties it quickly.");
}

constexpr Note (*kRules[])(const TrainingPlan&) = {
    InstanceLimit, NeedsEngine, NeedsNetwork, KnownAlgorithm, OnceAtATime, Dropout, NeedsGoal, EarlyCrash, Memory, Disk, MoreThanUseful, OtherTrainings, Battery};

}  // namespace

std::vector<CheckNote> CheckTraining(const TrainingPlan& plan) {
    std::vector<CheckNote> out;
    for (const auto rule : kRules) if (auto note = rule(plan)) out.push_back(std::move(*note));
    std::stable_sort(out.begin(), out.end(), [](const CheckNote& a, const CheckNote& b) { return a.level > b.level; });
    return out;
}

std::string MemoryText(uint64_t bytes) { return Amount(static_cast<double>(bytes) / (1024.0 * 1024.0), 1024); }
std::string DiskText(uint64_t bytes) { return Amount(static_cast<double>(bytes) / 1e6, 1000); }

}  // namespace boron::core
