#pragma once

#include "core/episode.h"
#include "core/simulation.h"
#include "core/thread_pool.h"

#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace boron::core {

// Many copies of one scene, running at the same time and as fast as the computer allows. Every robot has an
// ID, counted from 1. When its episode ends it starts over at once.
class RobotPool {
public:
    // Null when the scene cannot run; `out_error` then says why.
    static std::unique_ptr<RobotPool> Create(const ProjectData& p, uint32_t robots, uint32_t threads, std::string& out_error);

    uint32_t Robots() const noexcept { return static_cast<uint32_t>(robots_.size()); }
    uint32_t Threads() const noexcept { return static_cast<uint32_t>(pool_.Threads()); }
    size_t Actions() const noexcept { return engines_.size(); }        // values each robot needs: one per network engine
    uint32_t PhysicsSteps() const noexcept { return physics_steps_; }  // in one Step()

    // Everyone moves on by one decision of the brain. `actions` holds Actions() values from -1 to 1 for
    // robot 1, then for robot 2 and so on.
    void Step(std::span<const float> actions);

    uint64_t Episodes() const;    // finished by all robots together
    uint64_t Breakdowns() const;  // of them, ended by unstable physics

    // Records these robots, by ID, from their next episode on. Unknown IDs are ignored.
    void Watch(std::span<const uint32_t> ids);
    // The newest finished recording of each watched robot, once.
    std::vector<Episode> TakeRecordings();

    const Simulation& Robot(uint32_t id) const { return *robots_[id - 1].sim; }

private:
    struct Slot {
        std::unique_ptr<Simulation> sim;
        uint64_t episodes = 0, breakdowns = 0;
        uint32_t step = 0;            // in this episode
        bool watched = false, recording = false;
        Episode episode;
    };
    explicit RobotPool(size_t threads) : pool_(threads) {}
    void Begin(size_t index);
    void Record(Slot& slot);
    void StepOne(size_t index, std::span<const float> actions);

    std::vector<Slot> robots_;
    std::vector<size_t> engines_;     // project indices of the network's engines
    std::vector<uint32_t> movable_;   // obstacles that can move
    uint32_t physics_steps_ = 1, episode_steps_ = 1;
    uint32_t steps_per_frame_ = 1;    // more in very long episodes, so a recording stays small
    std::mutex mutex_;
    std::vector<Episode> finished_;   // guarded by mutex_
    ThreadPool pool_;                 // last, so its threads end first
};

}  // namespace boron::core
