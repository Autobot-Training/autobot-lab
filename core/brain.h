#pragma once

#include "core/process.h"
#include "core/scene_data.h"
#include "core/torch_code.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Trained networks, to drive a robot with. Learning is in core/learner.h.
namespace boron::core {

// A folder for short-lived files. It is removed with this object.
class ScratchFolder {
public:
    static std::unique_ptr<ScratchFolder> Make(const std::filesystem::path& in, std::string& out_error);
    ~ScratchFolder();
    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;
    const std::filesystem::path& Path() const noexcept { return path_; }

private:
    explicit ScratchFolder(std::filesystem::path path) : path_(std::move(path)) {}
    std::filesystem::path path_;
};

// One checkpoint in a project.
struct BrainFile {
    enum class Kind : uint8_t {
        Best, Newest, Older,
        BestBefore,  // the best one until the robot, the rewards or the scene changed during its training
    };
    std::filesystem::path file;
    Kind kind = Kind::Best;
    uint64_t update = 0;           // how often it had learned; 0 = unknown
    std::optional<double> score;   // the average then
    bool last_run = true;          // from the newest training

    std::filesystem::path Run() const { return file.parent_path(); }
};
// The ones worth choosing, the most useful first: all of the newest training, then the best and the newest one
// of every earlier training.
std::vector<BrainFile> FindBrains(const std::filesystem::path& project_dir);
// "Best", "Newest", "Update 120", with the date for those of earlier trainings: "Best, 2026-12-24 14:05".
std::string BrainName(const BrainFile& brain);

// A copy of the project beside the checkpoints of a training, so that its brains can be used later, also when
// the project has changed or moved to another computer.
bool KeepTrainedProject(const ProjectData& p, const std::filesystem::path& run, std::string& out_error);

// The network of a brain.
struct BrainNet {
    TorchCode net;
    ProjectData trained;           // the project it learned with, as far as known
    bool known = false;            // false = no copy was kept, so the file itself must be compared with the project
    ProjectData robot;             // the project of now, reading and controlling what the brain does. It can only drive this one
    std::vector<size_t> engine_order;  // see ConnectedRobot, empty = the same order
};
// The project that a brain learned with. Nothing when no copy of it was kept.
std::optional<ProjectData> TrainedProjectOf(const BrainFile& brain, const std::string& project_dir, const std::filesystem::path& trainings);
// Connections that the user made for this training count first (core/brain_connections.h).
// Fails with a sentence for the user when the brain cannot drive the robot of `now`. `trainings` holds the
// trainings of all projects; brains from before the copies existed are looked up there.
std::optional<BrainNet> NetOfBrain(const BrainFile& brain, const ProjectData& now, const std::filesystem::path& trainings, std::string& out_error);

// A brain at work, in a Python program of its own. It ends with this object.
class Brain {
public:
    // Returns at once; the first answer takes a few seconds. `folder` is for short-lived files.
    static std::unique_ptr<Brain> Start(const std::filesystem::path& python, const std::filesystem::path& file, const BrainNet& net, uint32_t robots,
                                        const std::filesystem::path& folder, std::string& out_error);

    // Waits up to `seconds` for it to be ready.
    Worker::Got Ready(double seconds);
    // What every robot perceives, and which of them have just started. Needs an answer before the next question.
    bool Ask(std::span<const float> observations, std::span<const float> fresh);
    // Then Actions() has one value per robot and engine, in the order of NetworkEngines(); -1 to 1 is an engine's
    // whole range.
    Worker::Got Answer(double seconds);
    std::span<const float> Actions() const noexcept { return actions_; }
    std::string Error() const;     // why it ended

    size_t Inputs() const noexcept { return inputs_; }
    uint32_t Robots() const noexcept { return robots_; }

private:
    Brain() = default;
    std::unique_ptr<ScratchFolder> folder_;  // outlives the program
    std::unique_ptr<Worker> worker_;
    size_t inputs_ = 0;
    uint32_t robots_ = 1;
    bool ready_ = false;
    std::vector<float> actions_, message_, answer_;
    std::vector<size_t> engine_order_;
};

}  // namespace boron::core
