#pragma once

#include "core/scene_data.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace boron::core {

// How fast this computer simulates one scene, for several numbers of robots. Physics only.
struct SpeedResult {
    struct Point {
        uint32_t robots = 1;
        double times_real_time = 0;  // all robots together
    };
    std::vector<Point> points;       // by number of robots
    uint64_t memory_per_robot = 0;   // bytes
    uint64_t scene = 0;              // SceneFingerprint() of what was tested

    double At(uint32_t robots) const;  // between the measured points
    // From here on, four times as many add less than 40 % speed.
    uint32_t BestRobots() const;
};

// Changes with everything that decides how fast a scene runs, not with names, the network or training settings.
uint64_t SceneFingerprint(const ProjectData& p);

// Empty and without an error when `cancel` was set. Takes a few seconds and uses as many threads as a training.
std::optional<SpeedResult> TestSpeed(const ProjectData& p, uint32_t robots, const std::atomic<bool>& cancel, std::string& out_error);

// Runs the test beside the caller.
class SpeedTester {
public:
    ~SpeedTester() { Cancel(); }
    void Start(const ProjectData& p, uint32_t robots);
    void Cancel();
    bool Running() const { return job_ && !job_->done; }
    // Of the last finished test. A failed one leaves only the error.
    const SpeedResult* Result() const { return job_ && job_->done && job_->result ? &*job_->result : nullptr; }
    std::string Error() const { return job_ && job_->done ? job_->error : std::string(); }

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::optional<SpeedResult> result;
        std::string error;
        std::thread thread;
    };
    std::unique_ptr<Job> job_;
};

}  // namespace boron::core
