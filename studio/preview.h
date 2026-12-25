#pragma once

#include "core/brain.h"
#include "core/scene_ops.h"
#include "core/scoring.h"
#include "core/simulation.h"
#include "studio/view/viewport.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace boron::studio {

// One running copy of the open project, for Preview Mode. It keeps time with the real clock. The user drives,
// or a trained brain, and they can take over from each other while the robot moves.
class PreviewSession {
public:
    // Starts over from the project as it is now. When the scene cannot run, Sim() stays null and
    // Problems() says why.
    void Start(const core::ProjectData& p, uint64_t revision);
    void Stop();
    bool Started() const noexcept { return started_; }
    uint64_t Revision() const noexcept { return revision_; }  // of the project it was made from

    void Reset();
    // Moves time forward by `real_seconds`, at the chosen speed. A computer that cannot keep up gets slow
    // motion rather than a frozen window.
    void Advance(double real_seconds);
    // The physics broke down since the last call. It is then paused, back at the start.
    bool TakeBreakdown() { return std::exchange(broke_down_, false); }

    // Lets a brain drive, or the user again with null. The robot goes on from where it is. Time waits until the
    // brain is ready, and whenever it needs longer than usual. When an episode ends, the next one starts by itself
    // after a moment, from another place around the spawn point. `robot` is BrainNet::robot; null = the project itself.
    void Drive(std::unique_ptr<core::Brain> brain, const core::ProjectData* robot = nullptr);
    bool BrainDrives() const noexcept { return brain_ != nullptr; }
    bool BrainReady() const noexcept { return brain_ && brain_ready_; }
    // Why the brain stopped since the last call. The user is then driving again.
    std::string TakeBrainError() { return std::exchange(brain_error_, {}); }

    core::Simulation* Sim() const noexcept { return sim_.get(); }
    // What is simulated: the project without its hidden things. Indices of Sim() and Poses() are those of its lists.
    const core::ProjectData& Project() const noexcept { return project_; }
    const std::vector<core::PhysicsProblem>& Problems() const noexcept { return problems_; }
    // The score of this run. It stays as it was when the episode ended, while the robot can still be driven.
    const core::Judge& Score() const noexcept { return judge_; }
    ScenePoses Poses() const;

    // Records one value of an entity over time: a part's speed, an engine's force or a sensor's nearest
    // reading. Watching something else starts a new recording.
    void Watch(const std::string& id);
    static constexpr size_t kHistory = 250;       // samples kept
    static constexpr double kSampleEvery = 0.02;  // simulated seconds
    const std::vector<float>& History() const noexcept { return history_; }  // oldest first

    bool playing = true;
    float speed = 1;  // 1 = real time

private:
    void Sample();
    void Begin(uint32_t start);
    bool Decide();                      // false = the brain is not done yet, or has just stopped
    void ChangeDriver(core::Driver driver, const core::ProjectData& robot);

    core::ProjectData project_;
    std::unique_ptr<core::Simulation> sim_;
    std::vector<core::PhysicsProblem> problems_;
    core::Judge judge_;
    uint32_t steps_ = 0;  // since the last decision
    uint32_t start_ = 0;  // see Simulation::Reset()
    std::unique_ptr<core::Brain> brain_;
    std::vector<size_t> brain_engines_;  // that it controls, as project indices
    std::vector<float> perceived_;
    std::string brain_error_;
    bool brain_ready_ = false, fresh_ = true;
    bool asked_ = false, outdated_ = false;  // a question is open; its answer is of no use any more
    double over_for_ = 0;                // real seconds since the episode ended
    uint64_t revision_ = 0;
    std::string watched_;
    std::optional<core::EntityRef> watched_ref_;
    std::vector<float> history_;
    double next_sample_ = 0;
    double due_ = 0;  // simulated seconds not stepped yet
    bool started_ = false, broke_down_ = false;
};

}  // namespace boron::studio
