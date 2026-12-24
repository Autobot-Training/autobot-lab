#include "core/training.h"

#include "core/file_io.h"
#include "core/graph.h"
#include "core/process.h"
#include "core/project_files.h"
#include "core/robot_pool.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <random>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace boron::core {

NLOHMANN_JSON_SERIALIZE_ENUM(TrainingState, {
    {TrainingState::Interrupted, "Interrupted"}, {TrainingState::Starting, "Starting"}, {TrainingState::Running, "Running"},
    {TrainingState::Paused, "Paused"}, {TrainingState::Stopped, "Stopped"}, {TrainingState::TimeUp, "TimeUp"}, {TrainingState::Failed, "Failed"}})
NLOHMANN_JSON_SERIALIZE_ENUM(TrainingCommand, {
    {TrainingCommand::Run, "Run"}, {TrainingCommand::Pause, "Pause"}, {TrainingCommand::Stop, "Stop"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TrainingOptions, project_name, project_dir, python, robots, threads, max_hours, low_priority)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TrainingStatus, state, error, process, threads, started, updated, active_seconds,
                                                decisions, episodes, goals, crashes, breakdowns, recent_score, recent_goals, times_real_time)

namespace fs = std::filesystem;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kStartSeconds = 15;  // that a new program may take before it holds the lock
std::atomic<bool> g_interrupted{false};

int64_t Now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

template <typename T>
bool Read(const fs::path& file, T& out) {
    std::string text, error;
    if (!ReadFile(file, text, error)) return false;
    try {
        out = json::parse(text).get<T>();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

template <typename T>
bool Write(const fs::path& file, const T& value, std::string& out_error) {
    // Names may hold broken text. That is no reason to fail.
    return ReplaceFile(file, json(value).dump(2, ' ', false, json::error_handler_t::replace), out_error);
}

bool SaysCommand(const fs::path& folder, TrainingCommand& out) {
    json j;
    if (!Read(folder / "command.json", j) || !j.is_object()) return false;
    out = j.value("command", TrainingCommand::Run);
    return true;
}

// Empty when nobody has asked lately.
std::vector<uint32_t> Watched(const fs::path& folder) {
    std::error_code ec;
    const auto written = fs::last_write_time(folder / "watch.json", ec);
    std::vector<uint32_t> ids;
    if (!ec && fs::file_time_type::clock::now() - written < std::chrono::seconds(kWatchSeconds)) Read(folder / "watch.json", ids);
    return ids;
}

// Stands in for the brain until there is one: every engine wanders about.
class Wander {
public:
    explicit Wander(size_t values) : values_(values, 0.0f) {}
    std::span<const float> Next() {
        for (float& v : values_) v = std::clamp(0.95f * v + step_(random_), -1.0f, 1.0f);
        return values_;
    }

private:
    std::vector<float> values_;
    std::mt19937 random_;
    std::normal_distribution<float> step_{0.0f, 0.15f};
};

// Saves the newest recording of each robot, but not before the last one could be watched to its end.
class Recorder {
public:
    explicit Recorder(fs::path folder) : folder_(std::move(folder)) {}
    void Take(std::vector<Episode> episodes) {
        for (auto& e : episodes) {
            auto& next = next_save_[e.robot];
            if (Clock::now() < next) continue;
            std::string error;
            SaveEpisode(e, RecordingFile(folder_, e.robot), error);  // a full disk must not end the training
            next = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(std::max(1.0, e.Seconds())));
        }
    }

private:
    fs::path folder_;
    std::map<uint32_t, Clock::time_point> next_save_;
};

}  // namespace

fs::path TrainingFolder(const fs::path& root, const fs::path& project_dir) {
    std::error_code ec;
    fs::path full = fs::weakly_canonical(project_dir, ec);
    if (ec || full.empty()) full = project_dir;
    if (!full.has_filename()) full = full.parent_path();
    uint64_t hash = 14695981039346656037ull;  // FNV-1a: std::hash may differ between versions of the app
    for (const char8_t c : full.generic_u8string()) hash = (hash ^ static_cast<uint8_t>(c)) * 1099511628211ull;
    std::string name;
    for (int i = 15; i >= 0; --i) name += "0123456789abcdef"[(hash >> (4 * i)) & 15];
    return root / name;
}

fs::path RecordingFile(const fs::path& folder, uint32_t robot) { return folder / ("robot_" + std::to_string(robot) + ".episode"); }

bool StartTraining(const fs::path& root, const fs::path& program, const ProjectData& p, const TrainingOptions& options, std::string& out_error) {
    TrainingPlan plan;
    plan.robots = options.robots;
    plan.has_engines = !NetworkEngines(p).empty();
    plan.device = ReadDevice(root);
    {
        const auto one = Simulation::Create(p, Driver::Network, out_error);
        if (!one) return false;
        plan.memory_per_robot = one->Memory();
    }
    if (const auto notes = CheckTraining(plan); !notes.empty() && notes.front().level == CheckLevel::Error) {
        out_error = notes.front().text;
        return false;
    }

    const fs::path folder = TrainingFolder(root, options.project_dir);
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        out_error = "Could not create " + folder.string() + ": " + ec.message();
        return false;
    }
    {
        const auto old = ReadTraining(folder);
        const auto lock = FileLock::Take(folder / "lock");
        if (!lock || (old && old->Active())) {
            out_error = "This project is already training.";
            return false;
        }
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            if (entry.path().extension() == ".episode") fs::remove(entry.path(), ec);
        }
        fs::remove(folder / "command.json", ec);
        fs::remove(folder / "watch.json", ec);
        TrainingStatus status;
        status.started = status.updated = Now();
        if (!WriteProjectFiles(p, folder, out_error) || !Write(folder / "options.json", options, out_error) ||
            !Write(folder / "status.json", status, out_error)) return false;
    }
    if (StartDetached(program, {folder}, out_error)) return true;
    TrainingStatus status;
    status.state = TrainingState::Failed;
    status.error = out_error;
    status.started = status.updated = Now();
    std::string ignored;
    Write(folder / "status.json", status, ignored);
    return false;
}

std::optional<Training> ReadTraining(const fs::path& folder) {
    Training t;
    t.folder = folder;
    // Before the status: a training that ends in between has then already written how.
    const bool alive = IsLocked(folder / "lock");
    if (!Read(folder / "options.json", t.options) || !Read(folder / "status.json", t.status)) return std::nullopt;
    const bool starting = t.status.state == TrainingState::Starting && Now() - t.status.started < kStartSeconds;
    if (!alive && t.Active() && !starting) t.status.state = TrainingState::Interrupted;
    return t;
}

std::vector<Training> FindTrainings(const fs::path& root) {
    std::vector<Training> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (auto t = ReadTraining(entry.path())) out.push_back(std::move(*t));
    }
    std::sort(out.begin(), out.end(), [](const Training& a, const Training& b) { return a.status.started > b.status.started; });
    return out;
}

bool SendCommand(const fs::path& folder, TrainingCommand command, std::string& out_error) {
    return Write(folder / "command.json", json{{"command", command}}, out_error);
}

bool WatchRobots(const fs::path& folder, std::span<const uint32_t> ids, std::string& out_error) {
    return Write(folder / "watch.json", std::vector<uint32_t>(ids.begin(), ids.end()), out_error);
}

void InterruptTraining() noexcept { g_interrupted = true; }

int RunTraining(const fs::path& folder) {
    std::unique_ptr<FileLock> lock;
    // Someone who only looks whether it is free may hold it for a moment.
    for (int i = 0; i < 50 && !(lock = FileLock::Take(folder / "lock")); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (!lock) return 1;

    std::string error;
    TrainingStatus status;
    status.started = status.updated = Now();
    status.process = getpid();
    const auto report = [&](TrainingState state) {
        status.state = state;
        status.updated = Now();
        std::string ignored;  // the next one may work
        Write(folder / "status.json", status, ignored);
    };
    const auto fail = [&](std::string why) {
        status.error = std::move(why);
        report(TrainingState::Failed);
        return 1;
    };

    const auto run = [&]() -> int {
        TrainingOptions options;
        ProjectData p;
        if (!Read(folder / "options.json", options)) return fail("options.json is missing or damaged.");
        if (!ReadProjectFiles(folder / "project.json", p, error)) return fail(error);
        if (options.low_priority) LowerPriority();
        const auto pool = RobotPool::Create(p, std::clamp(options.robots, 1u, kMaxRobots),
                                            options.threads ? options.threads : GetBuildInfo().recommended_instances, error);
        if (!pool) return fail(error);
        status.threads = pool->Threads();

        Wander brain(pool->Robots() * pool->Actions());
        Recorder recorder(folder);
        const double decision_seconds = pool->PhysicsSteps() * pool->Robot(1).TimeStep();
        TrainingCommand command = TrainingCommand::Run;
        auto last = Clock::now(), next_report = last, next_look = last;
        double active_reported = 0;
        uint64_t decisions_reported = 0;
        while (true) {
            const auto now = Clock::now();
            if (now >= next_look) {
                next_look = now + std::chrono::milliseconds(100);
                SaysCommand(folder, command);
                pool->Watch(Watched(folder));
            }
            const bool paused = command == TrainingCommand::Pause;
            const bool time_up = options.max_hours > 0 && status.active_seconds >= options.max_hours * 3600.0;
            const TrainingState state = g_interrupted ? TrainingState::Interrupted
                                      : command == TrainingCommand::Stop ? TrainingState::Stopped
                                      : time_up ? TrainingState::TimeUp
                                      : paused ? TrainingState::Paused : TrainingState::Running;
            if (state != status.state || now >= next_report) {
                next_report = now + std::chrono::seconds(1);
                const auto sum = pool->Sum();
                status.episodes = sum.episodes;
                status.goals = sum.goals;
                status.crashes = sum.crashes;
                status.breakdowns = sum.breakdowns;
                status.recent_score = sum.recent_score;
                status.recent_goals = sum.recent_goals;
                if (const double seconds = status.active_seconds - active_reported; seconds > 0.05) {
                    status.times_real_time = static_cast<double>(status.decisions - decisions_reported) * decision_seconds / seconds;
                    active_reported = status.active_seconds;
                    decisions_reported = status.decisions;
                }
                report(state);
            }
            if (state > TrainingState::Paused) return 0;
            if (paused) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                last = Clock::now();
                continue;
            }
            pool->Step(brain.Next());
            status.decisions += pool->Robots();
            recorder.Take(pool->TakeRecordings());
            const auto end = Clock::now();
            // A computer that slept in between did not train.
            status.active_seconds += std::min(5.0, std::chrono::duration<double>(end - last).count());
            last = end;
        }
    };
    try {
        return run();
    } catch (const std::exception& ex) {  // out of memory, most likely
        return fail(ex.what());
    }
}

}  // namespace boron::core
