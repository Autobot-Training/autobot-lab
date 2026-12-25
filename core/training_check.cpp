#include "core/training_check.h"

#include "core/text.h"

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
    return Error(Say("training.check.instance_limit", {{"most", kMaxRobots}}));
}

Note NeedsEngine(const TrainingPlan& p) {
    if (p.has_engines) return {};
    return Error(Say("training.check.no_engine"));
}

Note NeedsNetwork(const TrainingPlan& p) {
    if (p.network_problem.empty() || !p.has_engines) return {};
    return Error(Say("training.check.blueprint", {{"problem", p.network_problem}}));
}

Note KnownAlgorithm(const TrainingPlan& p) {
    if (p.algorithm == "PPO") return {};
    return Error(Say("training.check.algorithm", {{"algorithm", p.algorithm}}));
}

Note Dropout(const TrainingPlan& p) {
    if (!p.has_dropout) return {};
    return Warning(Say("training.check.dropout"));
}

Note NeedsGoal(const TrainingPlan& p) {
    if (p.has_goal) return {};
    return Warning(Say("training.check.no_goal"));
}

Note EarlyCrash(const TrainingPlan& p) {
    if (p.early_crash.empty()) return {};
    return Warning(Say("training.check.early_crash", {{"crash", p.early_crash}}));
}

Note OnceAtATime(const TrainingPlan& p) {
    if (!p.already_training) return {};
    return Error(Say("training.already_running"));
}

Note Memory(const TrainingPlan& p) {
    if (!p.memory_per_robot || !p.device.memory) return {};
    const uint64_t need = kProgramMemory + p.memory_per_robot * p.robots;
    if (need > p.device.memory) return Error(Say("training.check.too_little_memory", {{"count", p.robots}, {"needed", MemoryText(need)}, {"memory", MemoryText(p.device.memory)}}));
    if (p.device.memory_free && need > p.device.memory_free) {
        return Warning(Say("training.check.little_memory_free", {{"count", p.robots}, {"needed", MemoryText(need)}, {"free", MemoryText(p.device.memory_free)}}));
    }
    return {};
}

Note Disk(const TrainingPlan& p) {
    if (!p.device.disk_free || p.device.disk_free >= kGoodDisk) return {};
    const std::string free = DiskText(p.device.disk_free);
    if (p.device.disk_free < kLeastDisk) return Error(Say("training.check.too_little_disk", {{"free", free}}));
    return Warning(Say("training.check.little_disk", {{"free", free}}));
}

Note MoreThanUseful(const TrainingPlan& p) {
    if (p.speed) {
        const uint32_t best = p.speed->BestRobots();
        if (p.robots <= best) return {};
        return Warning(Say("training.check.little_gain", {{"count", best}}));
    }
    if (p.robots <= p.device.threads) return {};
    return Warning(Say("training.check.more_than_threads", {{"robots", p.robots}, {"threads", p.device.threads}}));
}

Note OtherTrainings(const TrainingPlan& p) {
    if (p.other_trainings == 0) return {};
    return Warning(Say("training.check.other_trainings", {{"count", p.other_trainings}}));
}

Note Battery(const TrainingPlan& p) {
    if (!p.device.on_battery) return {};
    return Warning(Say("training.check.battery"));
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
