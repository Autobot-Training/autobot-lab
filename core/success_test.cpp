#include "core/success_test.h"

#include "core/device.h"
#include "core/robot_pool.h"
#include "core/scene_ops.h"
#include "core/text.h"

#include <algorithm>

namespace boron::core {
namespace {

// Every robot does the same number of episodes. Counting whichever end first would favour short ones.
uint32_t RobotsFor(uint64_t memory_each, uint64_t memory_free) {
    for (const uint32_t n : {100u, 50u, 25u, 10u, 5u}) if (memory_free == 0 || n * memory_each < memory_free / 2) return n;
    return 1;
}

std::optional<SuccessResult> Test(const ProjectData& p, const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net,
                                  const std::filesystem::path& folder, const std::atomic<bool>& cancel, std::atomic<uint32_t>& finished, std::string& out_error) {
    uint64_t memory = 0;
    {
        const auto one = Simulation::Create(p, Driver::Network, out_error);
        if (!one) return std::nullopt;
        memory = one->Memory();
    }
    const uint32_t robots = RobotsFor(memory, ReadDevice(folder).memory_free), each = SuccessTester::kEpisodes / robots;
    const auto brain = Brain::Start(python, file, net, robots, folder, out_error);
    if (!brain) return std::nullopt;
    const auto pool = RobotPool::Create(p, robots, GetBuildInfo().recommended_instances, out_error);
    if (!pool) return std::nullopt;
    if (brain->Inputs() != pool->Inputs() || brain->Actions().size() != robots * pool->Actions()) {
        out_error = Say("brain.does_not_fit");
        return std::nullopt;
    }

    const auto wait = [&](auto&& step) {
        Worker::Got got;
        while ((got = step()) == Worker::Got::NotYet && !cancel) {}
        if (got == Worker::Got::Ended) out_error = brain->Error();
        return got == Worker::Got::All && !cancel;
    };
    if (!wait([&] { return brain->Ready(0.05); })) return std::nullopt;

    SuccessResult out;
    out.has_goal = std::any_of(p.triggers.begin(), p.triggers.end(), [](const auto& t) { return t.kind == TriggerKind::GoalZone; });
    std::vector<uint32_t> left(robots, each);
    std::vector<double> score(robots, 0.0);
    std::vector<float> fresh(robots, 1.0f);
    while (out.episodes < robots * each) {
        if (!brain->Ask(pool->Observations(), fresh)) {
            out_error = brain->Error();
            return std::nullopt;
        }
        if (!wait([&] { return brain->Answer(0.05); })) return std::nullopt;
        pool->Step(brain->Actions());
        for (uint32_t i = 0; i < robots; ++i) {
            const auto& r = pool->Results()[i];
            fresh[i] = r.ended ? 1.0f : 0.0f;
            if (left[i] == 0) continue;
            score[i] += static_cast<double>(r.reward);
            if (!r.ended) continue;
            --left[i];
            ++out.ends[static_cast<size_t>(r.end)];
            finished = ++out.episodes;
        }
    }
    for (const double s : score) out.score += s / out.episodes;
    return out;
}

}  // namespace

void SuccessTester::Start(const ProjectData& p, const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net, const std::filesystem::path& folder) {
    Cancel();
    job_ = std::make_unique<Job>();
    job_->thread = std::thread([job = job_.get(), p = WithoutHidden(p), python, file, net, folder] {
        try {
            job->result = Test(p, python, file, net, folder, job->cancel, job->finished, job->error);
        } catch (const std::exception& ex) {
            job->error = ex.what();
        }
        job->done = true;
    });
}

void SuccessTester::Cancel() {
    if (!job_) return;
    job_->cancel = true;
    job_->thread.join();
    job_.reset();
}

}  // namespace boron::core
