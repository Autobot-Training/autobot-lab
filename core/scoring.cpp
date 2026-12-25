#include "core/scoring.h"

#include "core/graph.h"
#include "core/text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace boron::core {

uint32_t StepsPerDecision(const SimulationSettings& s) {
    return std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(s.physics_hz) / std::max(1u, s.brain_hz))));
}

uint32_t DecisionsPerEpisode(const SimulationSettings& s) {
    return std::max(1u, static_cast<uint32_t>(std::ceil(static_cast<double>(s.max_episode_sec) * std::max(1u, s.brain_hz))));
}

Points& Points::operator+=(const Points& b) {
    progress += b.progress;
    goal += b.goal;
    alive += b.alive;
    time += b.time;
    attitude += b.attitude;
    effort += b.effort;
    smoothness += b.smoothness;
    clearance += b.clearance;
    touch += b.touch;
    crash += b.crash;
    return *this;
}

void Judge::Start(const Simulation& sim) {
    *this = {};
    goal_distance_ = sim.WayToGoal();
    const ProjectData& p = sim.Scene().project;
    for (size_t i = 0; i < p.engines.size(); ++i) {
        commands_.push_back(sim.PowerShare(i).command);
        driven_.push_back(InNetwork(p, p.engines[i]));
    }
}

void Judge::Look(const Simulation& sim) {
    if (event_) return;
    event_ = sim.Event();
    touch_seconds_ += sim.CostlyTouches() * sim.TimeStep();
}

Points Judge::Decide(const Simulation& sim, bool stable) {
    if (over_) return {};
    const ProjectData& p = sim.Scene().project;
    const RewardSettings& r = p.rewards;
    ++decisions_;
    Points now;
    if (!stable) {
        event_ = RobotEvent{.end = EpisodeEnd::Unstable};
    } else {
        // Where it is not known, the next place that is counts from the last one.
        if (const auto distance = sim.WayToGoal()) {
            if (goal_distance_) now.progress = r.progress * (*goal_distance_ - *distance);
            goal_distance_ = distance;
        }
        const RobotMotion motion = sim.Motion();
        now.attitude = -r.attitude_penalty * (motion.lean + std::min(1.0f, motion.spin / 10));
        for (size_t i = 0; i < p.engines.size(); ++i) {
            if (!driven_[i]) continue;
            const auto share = sim.PowerShare(i);
            const float change = share.command - std::exchange(commands_[i], share.command);
            now.effort -= r.effort_penalty * share.force * share.force;
            now.smoothness -= r.smoothness_penalty * change * change;
        }
        now.touch = -r.touch_penalty * static_cast<float>(touch_seconds_);
        if (r.clearance > 0) now.clearance = -r.clearance * sim.Crowding();
    }
    touch_seconds_ = 0;
    now.time = -r.time_penalty;
    if (!event_ && decisions_ >= DecisionsPerEpisode(p.sim)) event_ = RobotEvent{.end = EpisodeEnd::TimeUp};
    over_ = event_.has_value();
    const bool crashed = over_ && IsCrash(event_->end);
    if (crashed) now.crash = -r.crash_penalty;
    else now.alive = r.alive;
    if (over_ && event_->end == EpisodeEnd::Goal) now.goal = r.goal_bonus;
    sum_ += now;
    return now;
}

std::string EventText(const RobotEvent& e) {
    switch (e.end) {
        case EpisodeEnd::TimeUp: return Say("episode.end.time_up");
        case EpisodeEnd::Unstable: return Say("episode.end.unstable");
        case EpisodeEnd::Goal: return Say("episode.end.goal", {{"part", e.part}, {"other", e.other}});
        case EpisodeEnd::HitObject: return Say("episode.end.hit_object", {{"part", e.part}, {"other", e.other}});
        case EpisodeEnd::HitGround: return Say("episode.end.hit_ground", {{"part", e.part}});
        case EpisodeEnd::KillZone: return Say("episode.end.kill_zone", {{"part", e.part}, {"other", e.other}});
        case EpisodeEnd::Fell: return Say("episode.end.fell");
    }
    return {};
}

std::string CrashWithoutDriving(const ProjectData& p) {
    std::string ignored;
    const auto sim = Simulation::Create(p, Driver::Network, ignored);
    if (!sim) return {};
    for (auto event = sim->Event(); sim->Time() < 1; event = sim->Event()) {
        if (event && IsCrash(event->end)) {
            const std::string crash = EventText(*event);
            if (sim->Time() < 0.05) return Say("training.check.crash_at_start", {{"crash", crash}});
            char seconds[32];
            std::snprintf(seconds, sizeof(seconds), "%.1f", sim->Time());
            return Say("training.check.crash_after", {{"crash", crash}, {"seconds", seconds}});
        }
        if (event || !sim->Step()) return {};
    }
    return {};
}

}  // namespace boron::core
