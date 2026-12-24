#pragma once

#include "core/episode.h"
#include "core/scoring.h"
#include "core/simulation.h"
#include "core/thread_pool.h"

#include <deque>
#include <memory>
#include <mutex>
#include <optional>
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

    // What the last Step() brought each robot. One that ended has started over since.
    struct Result {
        float reward = 0;
        bool ended = false;
        EpisodeEnd end = EpisodeEnd::TimeUp;
    };
    std::span<const Result> Results() const noexcept { return results_; }

    // What every robot perceives now, for its next decision: Inputs() values each, see Simulation::Observe().
    size_t Inputs() const noexcept { return inputs_; }
    std::span<const float> Observations() const noexcept { return observations_; }
    // The same at the end of an episode, before the robot started over. Only for robots whose Result has ended.
    std::span<const float> LastObservations() const noexcept { return last_; }

    // Finished episodes of all robots together.
    struct Totals {
        uint64_t episodes = 0, goals = 0, crashes = 0;
        uint64_t breakdowns = 0;      // of the crashes, by unstable physics
        double recent_score = 0;      // average of the last kRecent episodes
        double recent_goals = 0;      // share of them that reached the goal
    };
    static constexpr size_t kRecent = 100;
    Totals Sum() const;

    // What Reset() gets for an episode of a robot, both counted from 1.
    static uint32_t Seed(uint32_t robot, uint64_t episode) { return robot * 7919u + static_cast<uint32_t>(episode) * 104729u; }

    // Records these robots, by ID, from their next episode on. Unknown IDs are ignored. With kBestEpisode or
    // kWorstEpisode every robot is recorded, as nobody knows beforehand who will do best.
    void Watch(std::span<const uint32_t> ids);
    // The newest finished recording of each watched robot, once.
    std::vector<Episode> TakeRecordings();
    // The best and the worst of every kRecent episodes, once. The first ones come at once and may still change.
    struct Extremes {
        std::optional<Episode> best, worst;
    };
    Extremes TakeExtremes();

    const Simulation& Robot(uint32_t id) const { return *robots_[id - 1].sim; }

private:
    struct Slot {
        std::unique_ptr<Simulation> sim;
        Judge judge;
        uint64_t episodes = 0;
        bool watched = false;    // by its ID
        bool recording = false;
        Episode episode;
    };
    explicit RobotPool(size_t threads) : pool_(threads) {}
    void Begin(size_t index);
    void Record(Slot& slot);
    void Compare(const Episode& e);   // with the best and the worst
    void Observe(size_t index, std::vector<float>& to);
    void StepOne(size_t index, std::span<const float> actions);

    std::vector<Slot> robots_;
    std::vector<size_t> engines_;     // project indices of the network's engines
    std::vector<uint32_t> movable_;   // obstacles that can move
    uint32_t physics_steps_ = 1;
    uint32_t steps_per_frame_ = 1;    // more in very long episodes, so a recording stays small
    std::vector<Result> results_;
    size_t inputs_ = 0;
    std::vector<float> observations_, last_;
    mutable std::mutex mutex_;        // guards what follows
    std::vector<Episode> finished_;
    bool find_extremes_ = false, first_round_ = true;
    size_t round_ = 0;                // episodes looked at in this round of kRecent
    Extremes round_extremes_, extremes_;
    Totals totals_;
    std::deque<std::pair<float, bool>> recent_;  // score, and whether it reached the goal
    ThreadPool pool_;                 // last, so its threads end first
};

}  // namespace boron::core
