#include "core/speed_test.h"

#include "core/robot_pool.h"
#include "core/scene_json.h"
#include "core/scene_ops.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <chrono>

namespace boron::core {
namespace {

using Clock = std::chrono::steady_clock;
constexpr double kWarmUp = 0.1, kMeasure = 0.35;  // seconds for each number of robots
constexpr uint32_t kMostRobots = 128;

// Simulated seconds per real second. Negative when cancelled.
double Measure(RobotPool& pool, const std::atomic<bool>& cancel) {
    const std::vector<float> actions(pool.Robots() * pool.Actions(), 0.2f);
    const auto run = [&](double seconds) {
        const auto start = Clock::now();
        uint64_t steps = 0;
        double took = 0;
        for (; took < seconds && !cancel; took = std::chrono::duration<double>(Clock::now() - start).count(), ++steps) pool.Step(actions);
        return cancel ? -1.0 : static_cast<double>(steps * pool.Robots() * pool.PhysicsSteps()) * pool.Robot(1).TimeStep() / took;
    };
    run(kWarmUp);
    // Other programs can only slow it down, so the fastest of a few tries is the truest.
    double best = -1;
    for (int i = 0; i < 3; ++i) best = std::max(best, run(kMeasure / 3));
    return best;
}

}  // namespace

double SpeedResult::At(uint32_t robots) const {
    if (points.empty()) return 0;
    const auto after = std::find_if(points.begin(), points.end(), [&](const Point& a) { return a.robots >= robots; });
    if (after == points.end()) return points.back().times_real_time;
    if (after == points.begin() || after->robots == robots) return after->times_real_time;
    const Point& before = *(after - 1);
    const double share = static_cast<double>(robots - before.robots) / (after->robots - before.robots);
    return before.times_real_time + share * (after->times_real_time - before.times_real_time);
}

uint32_t SpeedResult::BestRobots() const {
    // Only the fixed steps count. With the user's own number in it, the answer would depend on the question.
    std::vector<Point> steps;
    for (const Point& a : points) if (std::has_single_bit(a.robots)) steps.push_back(a);
    for (size_t i = 0; i < steps.size(); ++i) {
        const Point& more = steps[std::min(i + 2, steps.size() - 1)];
        if (more.times_real_time < 1.4 * steps[i].times_real_time) return steps[i].robots;
    }
    return 1;
}

uint64_t SceneFingerprint(const ProjectData& p) {
    ProjectData plain = WithoutHidden(p);
    plain.name.clear();
    plain.template_id.clear();
    plain.blueprint = {};
    plain.trainer = {};
    plain.rewards = {};
    plain.sim.parallel_instances = 1;
    plain.sim.ui_friendly_priority = true;
    plain.sim.max_episode_sec = 0;
    for (auto& e : plain.engines) e.safe_power = 0;
    return std::hash<std::string>{}(ProjectToJson(plain).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

std::optional<SpeedResult> TestSpeed(const ProjectData& p, uint32_t robots, const std::atomic<bool>& cancel, std::string& out_error) {
    SpeedResult out;
    out.scene = SceneFingerprint(p);
    const uint32_t threads = GetBuildInfo().recommended_instances;
    std::vector<uint32_t> counts{std::max(1u, robots)};
    for (uint32_t n = 1; n <= kMostRobots; n *= 2) counts.push_back(n);
    std::sort(counts.begin(), counts.end());
    counts.erase(std::unique(counts.begin(), counts.end()), counts.end());
    for (const uint32_t n : counts) {
        const auto pool = RobotPool::Create(p, n, threads, out_error);
        if (!pool) return std::nullopt;
        out.memory_per_robot = pool->Robot(1).Memory();
        const double speed = Measure(*pool, cancel);
        if (cancel) return std::nullopt;
        out.points.push_back({n, speed});
    }
    return out;
}

void SpeedTester::Start(const ProjectData& p, uint32_t robots) {
    Cancel();
    job_ = std::make_unique<Job>();
    job_->thread = std::thread([job = job_.get(), p, robots] {
        try {
            job->result = TestSpeed(p, robots, job->cancel, job->error);
        } catch (const std::exception& ex) {
            job->error = ex.what();
        }
        job->done = true;
    });
}

void SpeedTester::Cancel() {
    if (!job_) return;
    job_->cancel = true;
    job_->thread.join();
    job_.reset();
}

}  // namespace boron::core
