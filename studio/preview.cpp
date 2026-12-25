#include "studio/preview.h"

#include "core/graph.h"
#include "core/text.h"

#include <algorithm>
#include <chrono>

namespace boron::studio {

namespace {
constexpr double kBudgetSeconds = 0.012;  // of each frame, for physics and the brain
constexpr double kPatience = 0.005;       // that a frame waits for one decision
constexpr double kNextEpisode = 1.5;      // seconds to see how the last one ended
}

void PreviewSession::Start(const core::ProjectData& p, uint64_t revision) {
    project_ = core::WithoutHidden(p);
    problems_ = core::CheckPhysics(project_);
    std::string err;
    sim_ = core::Simulation::Create(project_, core::Driver::Hand, err);
    const bool explained = std::any_of(problems_.begin(), problems_.end(), [](const auto& problem) { return problem.blocks; });
    if (!sim_ && !explained) problems_.push_back({true, "", core::Say("physics.could_not_start", {{"error", err}})});
    revision_ = revision;
    brain_.reset();
    brain_error_.clear();
    watched_.clear();
    watched_ref_.reset();
    Reset();
    started_ = playing = true;
    broke_down_ = false;
}

void PreviewSession::Stop() {
    brain_.reset();
    sim_.reset();
    problems_.clear();
    started_ = false;
}

void PreviewSession::Reset() { Begin(0); }

void PreviewSession::Begin(uint32_t start) {
    start_ = start;
    fresh_ = true;
    outdated_ = asked_;
    over_for_ = 0;
    if (sim_) {
        sim_->Reset(start);
        judge_.Start(*sim_);
    }
    steps_ = 0;
    due_ = 0;
    history_.clear();
    next_sample_ = 0;
}

void PreviewSession::ChangeDriver(core::Driver driver, const core::ProjectData& robot) {
    std::string error;
    auto next = core::Simulation::Create(robot, driver, error);
    if (!next) {
        brain_.reset();
        brain_error_ = core::Say("physics.could_not_start", {{"error", error}});
        return;
    }
    next->ContinueFrom(*sim_);
    sim_ = std::move(next);
}

void PreviewSession::Drive(std::unique_ptr<core::Brain> brain, const core::ProjectData* robot) {
    if (!sim_ || (!brain && !brain_)) return;
    brain_ = std::move(brain);
    brain_error_.clear();
    brain_ready_ = asked_ = outdated_ = false;
    fresh_ = true;
    steps_ = 0;
    over_for_ = 0;
    ChangeDriver(brain_ ? core::Driver::Network : core::Driver::Hand, brain_ && robot ? *robot : project_);
    if (!brain_) return;
    const auto& p = sim_->Scene().project;
    brain_engines_.clear();
    for (const auto* e : core::NetworkEngines(p)) brain_engines_.push_back(static_cast<size_t>(e - p.engines.data()));
    perceived_.resize(sim_->ObservationSize());
    if (brain_->Inputs() == perceived_.size() && brain_->Actions().size() == brain_engines_.size()) return;
    brain_.reset();
    ChangeDriver(core::Driver::Hand, project_);
    brain_error_ = core::Say("brain.does_not_fit");
}

bool PreviewSession::Decide() {
    using Got = core::Worker::Got;
    const auto wait = [&](Got got) {
        if (got == Got::Ended) {
            const std::string error = brain_->Error();
            brain_.reset();
            ChangeDriver(core::Driver::Hand, project_);
            brain_error_ = error;
        }
        return got == Got::All;
    };
    if (!brain_ready_) {
        if (!wait(brain_->Ready(0))) return false;
        brain_ready_ = true;
    }
    if (outdated_) {
        if (!wait(brain_->Answer(kPatience))) return false;
        outdated_ = asked_ = false;
    }
    if (!asked_) {
        sim_->Observe(perceived_);
        const float fresh = fresh_ ? 1.0f : 0.0f;
        if (!brain_->Ask(perceived_, {&fresh, 1})) return wait(Got::Ended);
        fresh_ = false;
        asked_ = true;
    }
    if (!wait(brain_->Answer(kPatience))) return false;
    asked_ = false;
    for (size_t i = 0; i < brain_engines_.size(); ++i) sim_->SetCommand(brain_engines_[i], 100 * brain_->Actions()[i]);
    return true;
}

void PreviewSession::Watch(const std::string& id) {
    if (id == watched_) return;
    watched_ = id;
    watched_ref_ = core::FindEntity(project_, id);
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
    if (brain_ && judge_.Over()) {
        over_for_ += real_seconds;
        if (over_for_ >= kNextEpisode) Begin(start_ + 1);
        return;
    }
    due_ += std::clamp(real_seconds, 0.0, 0.1) * static_cast<double>(speed);
    const auto start = std::chrono::steady_clock::now();
    while (due_ >= sim_->TimeStep()) {
        if (steps_ == 0 && brain_ && !Decide()) {
            due_ = 0;
            return;
        }
        due_ -= sim_->TimeStep();
        if (!sim_->Step()) {
            playing = false;
            broke_down_ = true;
            Reset();
            return;
        }
        bool decision = ++steps_ >= core::StepsPerDecision(sim_->Scene().project.sim);
        if (!judge_.Over()) {
            judge_.Look(*sim_);
            decision |= judge_.Event().has_value();
            if (decision) judge_.Decide(*sim_);
        }
        if (decision) steps_ = 0;
        Sample();
        if (brain_ && judge_.Over()) {
            due_ = 0;
            return;
        }
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > kBudgetSeconds) {
            due_ = 0;
            return;
        }
    }
}

ScenePoses PreviewSession::Poses() const {
    const auto& p = project_;
    ScenePoses out = EditPoses(p);
    if (!sim_) return out;
    for (size_t i = 0; i < out.parts.size(); ++i) out.parts[i] = sim_->PartPose(i);
    for (size_t i = 0; i < out.obstacles.size(); ++i) out.obstacles[i] = sim_->ObstaclePose(i);
    out.readings = sim_->Sensors();
    for (size_t i = 0; i < p.engines.size(); ++i) out.engine_power.push_back(sim_->Engine(i).force / std::max(p.engines[i].max_force, 1e-6f));
    for (size_t i = 0; i < p.parts.size(); ++i) out.air.push_back(sim_->Air(i));
    out.wind = sim_->Wind();
    return out;
}

}  // namespace boron::studio
