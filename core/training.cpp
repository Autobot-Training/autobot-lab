#include "core/training.h"

#include "core/brain.h"
#include "core/file_io.h"
#include "core/graph.h"
#include "core/learner.h"
#include "core/process.h"
#include "core/project_files.h"
#include "core/robot_pool.h"
#include "core/torch_code.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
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
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TrainingOptions, project_name, project_dir, python, run, robots, threads, max_hours, low_priority, go_on, rules, seed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TrainingStatus, state, error, process, threads, started, updated, active_seconds, decisions, episodes, goals,
                                                crashes, breakdowns, recent_score, recent_goals, updates, exploration, checkpoint, best_score, has_best, warning, times_real_time)

namespace fs = std::filesystem;
using nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

constexpr uint32_t kLearnerThreads = 4;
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

// Without a Python nobody learns: every engine wanders about.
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
    void Take(RobotPool& pool) {
        for (auto& e : pool.TakeRecordings()) {
            const uint32_t id = e.robot;
            views_[id].waiting = std::move(e);
        }
        auto [best, worst] = pool.TakeExtremes();
        if (best) views_[kBestEpisode].waiting = std::move(best);
        if (worst) views_[kWorstEpisode].waiting = std::move(worst);
        Save(false);
    }
    void Save(bool at_once) {
        for (auto& [id, view] : views_) {
            if (!view.waiting || (!at_once && Clock::now() < view.next)) continue;
            std::string error;
            SaveEpisode(*view.waiting, RecordingFile(folder_, id), error);  // a full disk must not end the training
            const double seconds = std::max(1.0, view.waiting->Seconds() / static_cast<double>(kMaxWatchSpeed));
            view.next = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
            view.waiting.reset();
        }
    }

private:
    struct View {
        std::optional<Episode> waiting;
        Clock::time_point next{};
    };
    fs::path folder_;
    std::map<uint32_t, View> views_;
};

std::string DateAndTime() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof(text), "%Y-%m-%d_%H-%M-%S", &local);
    return text;
}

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

fs::path RecordingFile(const fs::path& folder, uint32_t robot) {
    const std::string name = robot == kBestEpisode ? "best" : robot == kWorstEpisode ? "worst" : std::to_string(robot);
    return folder / ("robot_" + name + ".episode");
}

bool HasRecordings(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec)) if (entry.path().extension() == ".episode") return true;
    return false;
}

bool StartTraining(const fs::path& root, const fs::path& program, const ProjectData& p, const TrainingOptions& options, std::string& out_error) {
    TrainingPlan plan;
    plan.robots = options.robots;
    plan.has_engines = !NetworkEngines(p).empty();
    if (!options.python.empty()) plan.algorithm = p.trainer.algo;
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
    TrainingOptions chosen = options;
    std::optional<TorchCode> net;
    TrainingStatus status;
    if (!options.python.empty()) {
        if (!(net = WriteTorchCode(p, out_error))) return false;
        if (options.go_on) {
            const auto old = ReadTraining(folder);
            if (!old) {
                out_error = "There is no training to go on with.";
                return false;
            }
            const auto trained = TrainedProject(*old, out_error);
            if (!trained) return false;
            const auto check = CheckGoOn(*old, *trained, p);
            if (!(out_error = check.problem).empty()) return false;
            chosen.run = old->options.run;
            chosen.rules = old->options.rules;
            status = old->status;  // the counters go on as well
            status.state = TrainingState::Starting;
            status.error.clear();
            status.warning.clear();
            if (!SameRules(check.changes)) {
                ++chosen.rules;
                status.has_best = false;
                status.best_score = 0;
            }
        } else {
            const fs::path all = fs::path(options.project_dir) / "checkpoints";
            fs::path run = all / DateAndTime();
            std::error_code ignored;
            for (int i = 2; fs::exists(run, ignored); ++i) run = all / (DateAndTime() + "_" + std::to_string(i));
            chosen.run = run.string();
        }
    }
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        out_error = "Could not create " + folder.string() + ": " + ec.message();
        return false;
    }
    {
        const auto old = ReadTraining(folder);
        auto lock = FileLock::Take(folder / "lock");
        // One that has just been stopped needs a moment to close.
        for (int i = 0; i < 100 && !lock && old && !old->Active(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            lock = FileLock::Take(folder / "lock");
        }
        if (!lock || (old && old->Active())) {
            out_error = "This project is already training.";
            return false;
        }
        for (const auto& entry : fs::directory_iterator(folder, ec)) {
            if (entry.path().extension() == ".episode") fs::remove(entry.path(), ec);
        }
        fs::remove(folder / "command.json", ec);
        fs::remove(folder / "watch.json", ec);
        if (net) {
            fs::create_directories(chosen.run, ec);
            if (ec) {
                out_error = "Could not create " + chosen.run + ": " + ec.message();
                return false;
            }
            if (!ReplaceFile(folder / "policy.py", net->code, out_error) || !KeepTrainedProject(p, chosen.run, out_error)) return false;
        }
        status.started = status.updated = Now();
        if (!WriteProjectFiles(p, folder, out_error) || !Write(folder / "options.json", chosen, out_error) ||
            !Write(folder / "status.json", status, out_error)) return false;
    }
    if (StartDetached(program, {folder}, out_error)) return true;
    status.state = TrainingState::Failed;
    status.error = out_error;
    status.started = status.updated = Now();
    std::string ignored;
    Write(folder / "status.json", status, ignored);
    return false;
}

GoOnCheck CheckGoOn(const Training& last, const ProjectData& trained, const ProjectData& p) {
    GoOnCheck out;
    if (last.options.run.empty() || NewestCheckpoint(last.options.run).empty()) {
        out.problem = "There is no checkpoint to go on from.";
    } else if (last.Active()) {
        out.problem = "This project is already training.";
    } else {
        out.as_before = true;
        out.problem = NetworkMisfit(trained, p);
        if (out.problem.empty()) out.changes = ChangesSince(trained, p);
    }
    return out;
}

std::optional<ProjectData> TrainedProject(const Training& t, std::string& out_error) {
    ProjectData p;
    if (!ReadProjectFiles(t.folder / "project.json", p, out_error)) return std::nullopt;
    p.project_dir = t.options.project_dir;
    return p;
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
        TrainingStatus before;  // what an earlier part of this training did
        if (options.go_on && Read(folder / "status.json", before)) {
            const auto fresh = status;
            status = before;
            status.state = TrainingState::Starting;
            status.process = fresh.process;
            status.started = status.updated = fresh.started;
        }
        if (options.low_priority) LowerPriority();
        const auto pool = RobotPool::Create(p, std::clamp(options.robots, 1u, kMaxRobots),
                                            options.threads ? options.threads : GetBuildInfo().recommended_instances, error);
        if (!pool) return fail(error);
        status.threads = pool->Threads();

        Wander wander(pool->Robots() * pool->Actions());
        std::unique_ptr<Learner> learner;
        if (!options.python.empty()) {
            // The network and the physics take turns, so they do not compete for the processor.
            const Learner::Setup setup{.trainer = p.trainer, .robots = pool->Robots(), .threads = std::min(pool->Threads(), kLearnerThreads),
                                       .run = options.run, .resume = options.go_on ? NewestCheckpoint(options.run) : fs::path(), .rules = options.rules, .seed = options.seed};
            learner = Learner::Start(options.python, folder, setup, pool->Actions(), error);
            if (!learner) return fail(error);
        }
        std::vector<float> actions;
        bool ready = !learner, waiting = !ready;  // for an answer of the learner
        bool saved = false;                       // since the pause began
        TrainingCommand command = TrainingCommand::Run;
        const auto learned = [&](const json& info) {
            if (info.value("ready", false)) {
                ready = true;
                learner->Send(Learner::Command::Moved, *pool);  // where everyone starts
                waiting = true;
            }
            status.updates = info.value("updates", status.updates);
            status.exploration = info.value("exploration", status.exploration);
            status.checkpoint = info.value("checkpoint", status.checkpoint);
            status.has_best = status.has_best || info.contains("best_score");
            status.best_score = info.value("best_score", status.best_score);
            status.warning = info.value("save_error", status.warning);
            if (info.value("disk_full", false)) {
                command = TrainingCommand::Pause;
                saved = true;
                std::string ignored;
                SendCommand(folder, command, ignored);
            }
        };
        // Lets it save. An answer that is still open comes first.
        const auto finish = [&](double seconds) {
            const auto until = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
            const auto answer = [&] {
                json info;
                const double left = std::chrono::duration<double>(until - Clock::now()).count();
                if (learner->Receive(std::max(0.0, left), info) != Worker::Got::All) return false;
                info.erase("ready");
                learned(info);
                return true;
            };
            if (!learner || !ready || (waiting && !answer())) return;
            if (learner->Send(Learner::Command::End, *pool)) answer();
        };

        Recorder recorder(folder);
        const double decision_seconds = pool->PhysicsSteps() * pool->Robot(1).TimeStep();
        auto last = Clock::now(), next_report = last, next_look = last;
        double active_reported = status.active_seconds;
        uint64_t decisions_reported = status.decisions;
        while (true) {
            const auto now = Clock::now();
            if (now >= next_look) {
                next_look = now + std::chrono::milliseconds(100);
                SaysCommand(folder, command);
                std::error_code ec;
                // Without its folder nobody could see or stop it any more.
                if (!fs::exists(folder / "options.json", ec) && !ec) command = TrainingCommand::Stop;
                pool->Watch(Watched(folder));
            }
            const bool paused = command == TrainingCommand::Pause;
            const bool time_up = options.max_hours > 0 && status.active_seconds - before.active_seconds >= options.max_hours * 3600.0;
            const TrainingState state = g_interrupted ? TrainingState::Interrupted
                                      : command == TrainingCommand::Stop ? TrainingState::Stopped
                                      : time_up ? TrainingState::TimeUp
                                      : !ready ? TrainingState::Starting
                                      : paused ? TrainingState::Paused : TrainingState::Running;
            const bool over = state > TrainingState::Paused;
            // The system does not wait long for a program that it wants to end.
            if (over) {
                recorder.Save(true);
                finish(g_interrupted ? 4 : 60);
                learner.reset();
            }
            if (state != status.state || now >= next_report) {
                next_report = now + std::chrono::seconds(1);
                const auto sum = pool->Sum();
                status.episodes = before.episodes + sum.episodes;
                status.goals = before.goals + sum.goals;
                status.crashes = before.crashes + sum.crashes;
                status.breakdowns = before.breakdowns + sum.breakdowns;
                if (sum.episodes) {
                    status.recent_score = sum.recent_score;
                    status.recent_goals = sum.recent_goals;
                }
                if (const double seconds = status.active_seconds - active_reported; seconds > 0.05) {
                    status.times_real_time = static_cast<double>(status.decisions - decisions_reported) * decision_seconds / seconds;
                    active_reported = status.active_seconds;
                    decisions_reported = status.decisions;
                }
                report(state);
            }
            if (over) return 0;
            if (waiting) {
                json info;
                const auto got = learner->Receive(0.05, info);
                if (got == Worker::Got::Ended) return fail(learner->Error());
                if (got == Worker::Got::All) {
                    waiting = false;
                    // The answer to `Save` brings none: those from before are still to be used.
                    if (!learner->Actions().empty()) actions.assign(learner->Actions().begin(), learner->Actions().end());
                    learned(info);
                }
            } else if (paused) {
                recorder.Save(true);
                if (learner && !saved) saved = waiting = learner->Send(Learner::Command::Save, *pool);
                else std::this_thread::sleep_for(std::chrono::milliseconds(50));
            } else {
                saved = false;
                pool->Step(learner ? actions : wander.Next());
                status.decisions += pool->Robots();
                recorder.Take(*pool);
                if (learner && !learner->Send(Learner::Command::Moved, *pool)) return fail(learner->Error());
                waiting = learner != nullptr;
            }
            const auto end = Clock::now();
            // A computer that slept in between did not train.
            if (ready && !paused) status.active_seconds += std::min(5.0, std::chrono::duration<double>(end - last).count());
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
