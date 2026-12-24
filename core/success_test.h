#pragma once

#include "core/brain.h"
#include "core/episode.h"
#include "core/scene_data.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace boron::core {

// How a trained brain did in many episodes, each from another start.
struct SuccessResult {
    uint32_t episodes = 0;
    std::array<uint32_t, 7> ends{};  // by EpisodeEnd
    double score = 0;                // average
    bool has_goal = false;           // the scene has one to reach
    uint32_t Count(EpisodeEnd end) const { return ends[static_cast<size_t>(end)]; }
};

// Runs them beside the caller, as fast as the computer allows. The starts are the same every time, so two
// brains can be compared.
class SuccessTester {
public:
    static constexpr uint32_t kEpisodes = 100;
    ~SuccessTester() { Cancel(); }
    // `folder` is for short-lived files.
    void Start(const ProjectData& p, const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net, const std::filesystem::path& folder);
    void Cancel();                   // also forgets the last result
    bool Running() const { return job_ && !job_->done; }
    uint32_t Finished() const { return job_ ? job_->finished.load() : 0; }  // episodes so far
    const SuccessResult* Result() const { return job_ && job_->done && job_->result ? &*job_->result : nullptr; }
    std::string Error() const { return job_ && job_->done ? job_->error : std::string(); }

private:
    struct Job {
        std::atomic<bool> cancel{false}, done{false};
        std::atomic<uint32_t> finished{0};
        std::optional<SuccessResult> result;
        std::string error;
        std::thread thread;
    };
    std::unique_ptr<Job> job_;
};

}  // namespace boron::core
