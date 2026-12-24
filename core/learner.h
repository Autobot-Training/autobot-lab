#pragma once

#include "core/process.h"
#include "core/robot_pool.h"
#include "core/scene_data.h"

#include <nlohmann/json_fwd.hpp>

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace boron::core {

// The Python side of a training: trainer/learner.py with the network in the training's policy.py. It decides
// what the robots do and learns from what comes of it. The messages are described in that file.
class Learner {
public:
    struct Setup {
        TrainerSettings trainer;
        uint32_t robots = 1, threads = 1;
        std::filesystem::path run;      // where the checkpoints go
        std::filesystem::path resume;   // a checkpoint to go on from, or empty
        uint32_t rules = 0;             // see TrainingOptions; best.pt starts anew when the checkpoint has others
        uint32_t seed = 0;              // 0 = different every time
    };
    static std::unique_ptr<Learner> Start(const std::filesystem::path& python, const std::filesystem::path& folder, const Setup& setup, size_t actions,
                                          std::string& out_error);
    ~Learner();

    enum class Command : int32_t { Moved = 0, Save = 1, End = 2 };
    // `Moved` sends what the robots did and perceive now. Everything sent is answered once.
    bool Send(Command command, const RobotPool& pool);
    // The next answer. The very first comes without a question, once PyTorch is ready.
    //   ready; updates, policy_loss, value_loss, exploration after learning; checkpoint, best_score, save_error, disk_full
    Worker::Got Receive(double seconds, nlohmann::json& info);
    // One value per robot and engine, from the last answer. Empty when it brought none.
    std::span<const float> Actions() const noexcept { return actions_; }
    // Why it ended.
    std::string Error() const;

private:
    Learner() = default;
    std::unique_ptr<Worker> worker_;
    std::filesystem::path log_;
    size_t expected_ = 0;
    std::vector<float> actions_, message_;
    uint32_t header_[2] = {0, 0};
    bool in_message_ = false;
};

// The newest checkpoint in a run's folder, or an empty path.
std::filesystem::path NewestCheckpoint(const std::filesystem::path& run);

}  // namespace boron::core
