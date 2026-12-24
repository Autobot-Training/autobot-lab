#pragma once

#include "core/scene_data.h"
#include "core/training_changes.h"
#include "core/training_check.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A training is a program of its own. It and the studio only share a folder, one per project:
//   project.json, terrain.bin   the project as it was when the training started
//   options.json, status.json   how it runs, and how far it is
//   command.json, watch.json    what the studio wants: pause, stop, record these robots
//   policy.py, learner.*        the network, and the Python program that teaches it, see core/learner.h
//   robot_<id>.episode          the latest recording of a watched robot; also robot_best and robot_worst
//   lock                        held while the program is alive
// Checkpoints go into the project itself: checkpoints/<date and time>/ with the newest ones, best.pt,
// progress.csv, scores.json and trained/, a copy of the project. Every training that starts from nothing gets a new folder, so it never replaces an older brain.
namespace boron::core {

struct TrainingOptions {
    std::string project_name;
    std::string project_dir;    // where the project itself is
    std::string python;         // the Python that learns; empty = nobody learns and the engines wander about
    std::string run;            // the folder of its checkpoints; set by StartTraining
    uint32_t robots = 4;
    uint32_t threads = 0;       // 0 = as many as this computer should spare
    float max_hours = 0;        // 0 = until it is stopped
    bool low_priority = true;   // the studio and other programs go first
    bool go_on = false;         // from the last checkpoint of the project's previous training
    uint32_t rules = 0;         // set by StartTraining: one more whenever scores can no longer be compared with those before
    uint32_t seed = 0;          // 0 = different every time
};

enum class TrainingState : uint8_t {
    Starting, Running, Paused,
    Stopped,      // by the user
    TimeUp,       // max_hours are over
    Failed,       // `error` says why
    Interrupted,  // the program ended without a reason: a crash, or the computer was switched off
};

struct TrainingStatus {
    TrainingState state = TrainingState::Starting;
    std::string error;
    int64_t process = 0;
    uint32_t threads = 0;
    int64_t started = 0, updated = 0;   // seconds since 1970
    double active_seconds = 0;          // without pauses
    uint64_t decisions = 0;             // of all robots together
    uint64_t episodes = 0, goals = 0, crashes = 0, breakdowns = 0;
    double recent_score = 0, recent_goals = 0;  // of the last episodes, see RobotPool::Totals
    uint64_t updates = 0;               // how often the network has learned
    double exploration = 0;             // how far it strays from its best guess to try things out, 1 = an engine's full power
    std::string checkpoint;             // name of the newest one
    double best_score = 0;              // of best.pt
    bool has_best = false;
    std::string warning;                // something the user should know while it goes on
    double times_real_time = 0;         // simulated seconds per second lately, all robots together
};

struct Training {
    std::filesystem::path folder;
    TrainingOptions options;
    TrainingStatus status;
    bool Active() const { return status.state <= TrainingState::Paused; }
};

enum class TrainingCommand : uint8_t { Run, Pause, Stop };

// The folder of a project's training. `root` holds the trainings of all projects.
std::filesystem::path TrainingFolder(const std::filesystem::path& root, const std::filesystem::path& project_dir);

// Starts training a copy of `p` in the background. `program` is boron_trainer. A project trains only once
// at a time; an earlier, finished training of it is replaced. Refuses what CheckTraining() calls an error.
bool StartTraining(const std::filesystem::path& root, const std::filesystem::path& program, const ProjectData& p,
                   const TrainingOptions& options, std::string& out_error);

// Whether a training can go on from its last checkpoint.
struct GoOnCheck {
    std::string problem;                 // why not with the project as it is now; empty = it can
    bool as_before = false;              // whether it can with TrainedProject()
    std::vector<ProjectChange> changes;  // since it started; empty when there is a problem
};
GoOnCheck CheckGoOn(const Training& last, const ProjectData& trained, const ProjectData& p);
// The project as it was when the training started.
std::optional<ProjectData> TrainedProject(const Training& t, std::string& out_error);

std::vector<Training> FindTrainings(const std::filesystem::path& root);  // newest first
std::optional<Training> ReadTraining(const std::filesystem::path& folder);

bool SendCommand(const std::filesystem::path& folder, TrainingCommand command, std::string& out_error);

// Asks for recordings of these robots, or of kBestEpisode and kWorstEpisode. Repeat it every few seconds while someone watches: the training
// stops recording when it has not heard anything for kWatchSeconds, so a crashed studio costs it nothing.
inline constexpr int kWatchSeconds = 10;
// How fast recordings may be played. New ones are not saved more often than they can be watched like this.
inline constexpr float kMaxWatchSpeed = 4;
bool WatchRobots(const std::filesystem::path& folder, std::span<const uint32_t> ids, std::string& out_error);
bool HasRecordings(const std::filesystem::path& folder);
std::filesystem::path RecordingFile(const std::filesystem::path& folder, uint32_t robot);

// The whole life of a training, inside its own program. Returns the program's exit code.
int RunTraining(const std::filesystem::path& folder);
// Ends it from a signal handler, to be marked as interrupted.
void InterruptTraining() noexcept;

}  // namespace boron::core
