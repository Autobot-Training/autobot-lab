#pragma once

#include "core/simulation.h"
#include "studio/view/viewport.h"

#include <memory>
#include <string>
#include <vector>

namespace boron::studio {

// One running copy of the open project, for Preview Mode. It keeps time with the real clock.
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

    core::Simulation* Sim() const noexcept { return sim_.get(); }
    const std::vector<core::PhysicsProblem>& Problems() const noexcept { return problems_; }
    ScenePoses Poses(const core::ProjectData& p) const;

    bool playing = true;
    float speed = 1;  // 1 = real time

private:
    std::unique_ptr<core::Simulation> sim_;
    std::vector<core::PhysicsProblem> problems_;
    uint64_t revision_ = 0;
    double due_ = 0;  // simulated seconds not stepped yet
    bool started_ = false, broke_down_ = false;
};

}  // namespace boron::studio
