#include "core/robot_pool.h"

#include "core/graph.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace boron::core {

namespace {

constexpr size_t kMinFrames = 300, kMaxFrames = 6000;  // the latter are two minutes at 50 decisions a second
constexpr size_t kMaxRecordingBytes = size_t{512} << 20;  // of all robots together

}  // namespace

std::unique_ptr<RobotPool> RobotPool::Create(const ProjectData& p, uint32_t robots, uint32_t threads, std::string& out_error) {
    const auto scene = PrepareScene(p, Driver::Network, out_error);
    if (!scene) return nullptr;
    robots = std::max(1u, robots);
    std::unique_ptr<RobotPool> pool(new RobotPool(std::clamp(threads, 1u, robots)));
    const auto& sim = scene->project.sim;
    pool->physics_steps_ = StepsPerDecision(sim);
    for (const EngineMount* e : NetworkEngines(scene->project)) pool->engines_.push_back(static_cast<size_t>(e - scene->project.engines.data()));
    for (size_t i = 0; i < scene->compiled.obstacles.size(); ++i) {
        if (scene->compiled.obstacles[i].body != 0) pool->movable_.push_back(static_cast<uint32_t>(i));
    }
    const size_t frame_bytes = 28 * std::max<size_t>(1, scene->project.parts.size() + pool->movable_.size());
    const size_t frames = std::clamp(kMaxRecordingBytes / (frame_bytes * robots), kMinFrames, kMaxFrames);
    pool->steps_per_frame_ = 1 + (DecisionsPerEpisode(sim) - 1) / static_cast<uint32_t>(frames);
    pool->robots_.resize(robots);
    pool->results_.resize(robots);
    for (size_t i = 0; i < robots; ++i) {
        pool->robots_[i].sim = Simulation::Create(scene, out_error);
        if (!pool->robots_[i].sim) return nullptr;
        pool->inputs_ = pool->robots_[i].sim->ObservationSize();
        if (i == 0) {
            pool->observations_.resize(robots * pool->inputs_);
            pool->last_.resize(robots * pool->inputs_);
        }
        pool->Begin(i);
    }
    return pool;
}

void RobotPool::Begin(size_t index) {
    Slot& slot = robots_[index];
    slot.sim->Reset(Seed(static_cast<uint32_t>(index + 1), slot.episodes + 1));
    slot.judge.Start(*slot.sim);
    Observe(index, observations_);
    slot.recording = slot.watched || find_extremes_;
    if (!slot.recording) return;
    slot.episode = {};
    slot.episode.robot = static_cast<uint32_t>(index + 1);
    slot.episode.number = slot.episodes + 1;
    slot.episode.frame_seconds = static_cast<float>(steps_per_frame_ * physics_steps_ * slot.sim->TimeStep());
    slot.episode.parts = static_cast<uint32_t>(slot.sim->Scene().project.parts.size());
    slot.episode.objects = movable_;
    Record(slot);
}

void RobotPool::Observe(size_t index, std::vector<float>& to) {
    robots_[index].sim->Observe(std::span(to).subspan(index * inputs_, inputs_));
}

void RobotPool::Record(Slot& slot) {
    for (size_t i = 0; i < slot.episode.parts; ++i) slot.episode.Add(slot.sim->PartPose(i));
    for (const uint32_t i : movable_) slot.episode.Add(slot.sim->ObstaclePose(i));
}

void RobotPool::StepOne(size_t index, std::span<const float> actions) {
    Slot& slot = robots_[index];
    for (size_t i = 0; i < engines_.size(); ++i) slot.sim->SetCommand(engines_[i], 100 * actions[index * engines_.size() + i]);
    bool stable = true;
    for (uint32_t i = 0; i < physics_steps_ && stable && !slot.judge.Event(); ++i) {
        stable = slot.sim->Step();
        if (stable) slot.judge.Look(*slot.sim);
    }
    Result& result = results_[index];
    result = {slot.judge.Decide(*slot.sim, stable).Total(), slot.judge.Over()};
    if (slot.recording && stable && (result.ended || slot.judge.Decisions() % steps_per_frame_ == 0)) Record(slot);
    if (!result.ended) {
        Observe(index, observations_);
        return;
    }
    Observe(index, last_);

    result.end = slot.judge.Event()->end;
    const float score = slot.judge.Sum().Total();
    const bool goal = result.end == EpisodeEnd::Goal;
    ++slot.episodes;
    {
        const std::lock_guard lock(mutex_);
        ++totals_.episodes;
        totals_.goals += goal;
        totals_.crashes += IsCrash(result.end);
        totals_.breakdowns += !stable;
        recent_.emplace_back(score, goal);
        if (recent_.size() > kRecent) recent_.pop_front();
        if (slot.recording) {
            slot.episode.end = result.end;
            slot.episode.score = score;
            if (find_extremes_) Compare(slot.episode);
            if (slot.watched) {
                std::erase_if(finished_, [&](const Episode& e) { return e.robot == slot.episode.robot; });
                finished_.push_back(std::move(slot.episode));
            }
        }
    }
    Begin(index);
}

void RobotPool::Step(std::span<const float> actions) {
    if (actions.size() != robots_.size() * engines_.size()) return;
    pool_.ForEach(robots_.size(), [&](size_t i) { StepOne(i, actions); });
}

RobotPool::Totals RobotPool::Sum() const {
    const std::lock_guard lock(mutex_);
    Totals out = totals_;
    for (const auto& [score, goal] : recent_) {
        out.recent_score += static_cast<double>(score) / static_cast<double>(recent_.size());
        out.recent_goals += (goal ? 1.0 : 0.0) / static_cast<double>(recent_.size());
    }
    return out;
}

void RobotPool::Watch(std::span<const uint32_t> ids) {
    for (size_t i = 0; i < robots_.size(); ++i) {
        robots_[i].watched = std::find(ids.begin(), ids.end(), static_cast<uint32_t>(i + 1)) != ids.end();
    }
    const bool extremes = std::any_of(ids.begin(), ids.end(), [](uint32_t id) { return id == kBestEpisode || id == kWorstEpisode; });
    if (extremes != find_extremes_) {
        find_extremes_ = extremes;
        first_round_ = true;
        round_ = 0;
        round_extremes_ = extremes_ = {};
    }
    for (Slot& slot : robots_) if (!slot.watched && !extremes) slot.recording = false;
}

void RobotPool::Compare(const Episode& e) {
    auto& [best, worst] = round_extremes_;
    const bool better = !best || e.score > best->score, worse = !worst || e.score < worst->score;
    if (better) best = e;
    if (worse) worst = e;
    if (first_round_ && better) extremes_.best = e;
    if (first_round_ && worse) extremes_.worst = e;
    if (++round_ < kRecent) return;
    extremes_ = std::exchange(round_extremes_, {});
    first_round_ = false;
    round_ = 0;
}

RobotPool::Extremes RobotPool::TakeExtremes() {
    const std::lock_guard lock(mutex_);
    return std::exchange(extremes_, {});
}

std::vector<Episode> RobotPool::TakeRecordings() {
    const std::lock_guard lock(mutex_);
    return std::exchange(finished_, {});
}

}  // namespace boron::core
