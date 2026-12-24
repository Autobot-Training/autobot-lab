#include "studio/preview.h"

#include <algorithm>
#include <chrono>

namespace boron::studio {

namespace {
constexpr double kBudgetSeconds = 0.012;  // of each frame, for physics
}

void PreviewSession::Start(const core::ProjectData& p, uint64_t revision) {
    problems_ = core::CheckPhysics(p);
    std::string err;
    sim_ = core::Simulation::Create(p, core::Driver::Hand, err);
    const bool explained = std::any_of(problems_.begin(), problems_.end(), [](const auto& problem) { return problem.blocks; });
    if (!sim_ && !explained) problems_.push_back({true, "", "The physics could not start: " + err});
    revision_ = revision;
    due_ = 0;
    started_ = playing = true;
    broke_down_ = false;
}

void PreviewSession::Stop() {
    sim_.reset();
    problems_.clear();
    started_ = false;
}

void PreviewSession::Reset() {
    if (sim_) sim_->Reset();
    due_ = 0;
}

void PreviewSession::Advance(double real_seconds) {
    if (!sim_ || !playing) return;
    due_ += std::clamp(real_seconds, 0.0, 0.1) * static_cast<double>(speed);
    const auto start = std::chrono::steady_clock::now();
    while (due_ >= sim_->TimeStep()) {
        due_ -= sim_->TimeStep();
        if (!sim_->Step()) {
            playing = false;
            broke_down_ = true;
            due_ = 0;
            return;
        }
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > kBudgetSeconds) {
            due_ = 0;
            return;
        }
    }
}

ScenePoses PreviewSession::Poses(const core::ProjectData& p) const {
    ScenePoses out = EditPoses(p);
    if (!sim_) return out;
    for (size_t i = 0; i < out.parts.size(); ++i) out.parts[i] = sim_->PartPose(i);
    for (size_t i = 0; i < out.obstacles.size(); ++i) out.obstacles[i] = sim_->ObstaclePose(i);
    return out;
}

}  // namespace boron::studio
