#include "core/robot_pool.h"

#include "core/graph.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace boron::core {

namespace {

constexpr uint32_t kMaxFrames = 6000;  // two minutes at 50 decisions a second

}  // namespace

std::unique_ptr<RobotPool> RobotPool::Create(const ProjectData& p, uint32_t robots, uint32_t threads, std::string& out_error) {
    const auto scene = PrepareScene(p, Driver::Network, out_error);
    if (!scene) return nullptr;
    robots = std::max(1u, robots);
    std::unique_ptr<RobotPool> pool(new RobotPool(std::clamp(threads, 1u, robots)));
    const auto& sim = scene->project.sim;
    const double brain_hz = std::max(1u, sim.brain_hz);
    pool->physics_steps_ = std::max(1u, static_cast<uint32_t>(std::lround(sim.physics_hz / brain_hz)));
    pool->episode_steps_ = std::max(1u, static_cast<uint32_t>(std::ceil(static_cast<double>(sim.max_episode_sec) * brain_hz)));
    pool->steps_per_frame_ = 1 + (pool->episode_steps_ - 1) / kMaxFrames;
    for (const EngineMount* e : NetworkEngines(scene->project)) pool->engines_.push_back(static_cast<size_t>(e - scene->project.engines.data()));
    for (size_t i = 0; i < scene->compiled.obstacles.size(); ++i) {
        if (scene->compiled.obstacles[i].body != 0) pool->movable_.push_back(static_cast<uint32_t>(i));
    }
    pool->robots_.resize(robots);
    for (size_t i = 0; i < robots; ++i) {
        pool->robots_[i].sim = Simulation::Create(scene, out_error);
        if (!pool->robots_[i].sim) return nullptr;
        pool->Begin(i);
    }
    return pool;
}

void RobotPool::Begin(size_t index) {
    Slot& slot = robots_[index];
    slot.step = 0;
    // A different seed for every robot and episode, and the same ones in every run.
    slot.sim->Reset(static_cast<uint32_t>(index) * 7919u + static_cast<uint32_t>(slot.episodes) * 104729u);
    slot.recording = slot.watched;
    if (!slot.recording) return;
    slot.episode = {};
    slot.episode.robot = static_cast<uint32_t>(index + 1);
    slot.episode.number = slot.episodes + 1;
    slot.episode.frame_seconds = static_cast<float>(steps_per_frame_ * physics_steps_ * slot.sim->TimeStep());
    slot.episode.parts = static_cast<uint32_t>(slot.sim->Scene().project.parts.size());
    slot.episode.objects = movable_;
    Record(slot);
}

void RobotPool::Record(Slot& slot) {
    for (size_t i = 0; i < slot.episode.parts; ++i) slot.episode.Add(slot.sim->PartPose(i));
    for (const uint32_t i : movable_) slot.episode.Add(slot.sim->ObstaclePose(i));
}

void RobotPool::StepOne(size_t index, std::span<const float> actions) {
    Slot& slot = robots_[index];
    for (size_t i = 0; i < engines_.size(); ++i) slot.sim->SetCommand(engines_[i], 100 * actions[index * engines_.size() + i]);
    bool stable = true;
    for (uint32_t i = 0; i < physics_steps_ && stable; ++i) stable = slot.sim->Step();
    ++slot.step;
    if (slot.recording && stable && slot.step % steps_per_frame_ == 0) Record(slot);
    if (stable && slot.step < episode_steps_) return;

    ++slot.episodes;
    if (!stable) ++slot.breakdowns;
    if (slot.recording) {
        slot.episode.end = stable ? EpisodeEnd::TimeUp : EpisodeEnd::Unstable;
        const std::lock_guard lock(mutex_);
        std::erase_if(finished_, [&](const Episode& e) { return e.robot == slot.episode.robot; });
        finished_.push_back(std::move(slot.episode));
    }
    Begin(index);
}

void RobotPool::Step(std::span<const float> actions) {
    if (actions.size() != robots_.size() * engines_.size()) return;
    pool_.ForEach(robots_.size(), [&](size_t i) { StepOne(i, actions); });
}

uint64_t RobotPool::Episodes() const {
    uint64_t n = 0;
    for (const auto& slot : robots_) n += slot.episodes;
    return n;
}

uint64_t RobotPool::Breakdowns() const {
    uint64_t n = 0;
    for (const auto& slot : robots_) n += slot.breakdowns;
    return n;
}

void RobotPool::Watch(std::span<const uint32_t> ids) {
    for (size_t i = 0; i < robots_.size(); ++i) {
        robots_[i].watched = std::find(ids.begin(), ids.end(), static_cast<uint32_t>(i + 1)) != ids.end();
        if (!robots_[i].watched) robots_[i].recording = false;
    }
}

std::vector<Episode> RobotPool::TakeRecordings() {
    const std::lock_guard lock(mutex_);
    return std::exchange(finished_, {});
}

}  // namespace boron::core
