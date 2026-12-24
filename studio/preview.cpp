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
    watched_.clear();
    watched_ref_.reset();
    Reset();
    started_ = playing = true;
    broke_down_ = false;
}

void PreviewSession::Stop() {
    sim_.reset();
    problems_.clear();
    started_ = false;
}

void PreviewSession::Reset() {
    if (sim_) {
        sim_->Reset();
        judge_.Start(*sim_);
    }
    steps_ = 0;
    due_ = 0;
    history_.clear();
    next_sample_ = 0;
}

void PreviewSession::Watch(const core::ProjectData& p, const std::string& id) {
    if (id == watched_) return;
    watched_ = id;
    watched_ref_ = core::FindEntity(p, id);
    history_.clear();
    next_sample_ = 0;
}

void PreviewSession::Sample() {
    if (!watched_ref_ || sim_->Time() < next_sample_) return;
    next_sample_ = sim_->Time() + kSampleEvery;
    const size_t i = watched_ref_->index;
    float value = 0;
    switch (watched_ref_->kind) {
        case core::EntityKind::Part: value = sim_->Part(i).speed; break;
        case core::EntityKind::Engine: value = sim_->Engine(i).force; break;
        case core::EntityKind::Sensor: value = sim_->Sensor(i).nearest; break;
        default: return;
    }
    if (history_.size() == kHistory) history_.erase(history_.begin());
    history_.push_back(value);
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
            Reset();
            return;
        }
        if (!judge_.Over()) {
            judge_.Look(*sim_);
            if (++steps_ >= core::StepsPerDecision(sim_->Scene().project.sim) || judge_.Event()) {
                judge_.Decide(*sim_);
                steps_ = 0;
            }
        }
        Sample();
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
    out.readings = sim_->Sensors();
    for (size_t i = 0; i < p.engines.size(); ++i) out.engine_power.push_back(sim_->Engine(i).force / std::max(p.engines[i].max_force, 1e-6f));
    return out;
}

}  // namespace boron::studio
