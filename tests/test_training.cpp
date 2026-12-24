#include "core/file_io.h"
#include "core/graph.h"
#include "core/process.h"
#include "core/robot_pool.h"
#include "core/training.h"
#include "core/speed_test.h"
#include "core/training_check.h"
#include "studio/serializer.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <functional>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace boron;
using namespace boron::core;
namespace fs = std::filesystem;

namespace {

// Removes itself, and stops whatever still trains in it.
struct TempFolder {
    fs::path path = fs::temp_directory_path() / ("boron_train_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempFolder() { fs::create_directories(path); }
    ~TempFolder() {
        std::string err;
        for (const auto& t : FindTrainings(Trainings())) SendCommand(t.folder, TrainingCommand::Stop, err);
        for (int i = 0; i < 500; ++i) {
            const auto all = FindTrainings(Trainings());
            if (std::none_of(all.begin(), all.end(), [](const Training& t) { return IsLocked(t.folder / "lock"); })) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    fs::path Trainings() const { return path / u8"trainings \u00e4"; }  // as awkward as a user's folder can be
};

ProjectData Rover(const fs::path& dir, float episode_seconds) {
    ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Rover", ProjectTemplateKind::GroundRoverMaze, 2, p, err), err);
    p.sim.max_episode_sec = episode_seconds;
    return p;
}

bool WaitFor(const std::function<bool()>& what, int seconds = 15) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds); std::chrono::steady_clock::now() < end;) {
        if (what()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return what();
}

TrainingState State(const fs::path& folder) {
    const auto t = ReadTraining(folder);
    REQUIRE(t);
    return t->status.state;
}

void Kill(int64_t process) {
#if defined(_WIN32)
    const HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(process));
    TerminateProcess(h, 1);
    CloseHandle(h);
#else
    REQUIRE(process > 1);
    kill(static_cast<pid_t>(process), SIGKILL);
#endif
}

}  // namespace

TEST_CASE("A thread pool does every piece of work exactly once") {
    for (const size_t threads : {1, 2, 7}) {
        ThreadPool pool(threads);
        CHECK(pool.Threads() == threads);
        for (const size_t count : {0, 1, 3, 100}) {
            std::vector<std::atomic<int>> done(count);
            for (int round = 0; round < 50; ++round) pool.ForEach(count, [&](size_t i) { ++done[i]; });
            for (const auto& n : done) CHECK(n == 50);
        }
    }
}

TEST_CASE("Many robots move exactly like one, on any number of threads") {
    const TempFolder dir;
    const ProjectData p = Rover(dir.path / "p", 1.0f);
    std::string err;
    const auto one = RobotPool::Create(p, 6, 1, err), many = RobotPool::Create(p, 6, 4, err);
    REQUIRE_MESSAGE(one, err);
    REQUIRE(many);
    REQUIRE(one->Actions() == 2);
    CHECK(one->PhysicsSteps() == p.sim.physics_hz / p.sim.brain_hz);
    const auto single = Simulation::Create(p, Driver::Network, err);
    single->Reset(RobotPool::Seed(3, 1));
    // Robot 3 drives, the others stand.
    std::vector<float> actions(12, 0.0f);
    actions[4] = actions[5] = 0.3f;
    for (size_t i = 0; i < 2; ++i) single->SetCommand(i, 100 * 0.3f);
    for (int i = 0; i < 40; ++i) {
        one->Step(actions);
        many->Step(actions);
        for (uint32_t k = 0; k < one->PhysicsSteps(); ++k) single->Step();
    }
    for (uint32_t id = 1; id <= 6; ++id) CHECK(one->Robot(id).PartPose(0).pos == many->Robot(id).PartPose(0).pos);
    CHECK(one->Robot(3).PartPose(0).pos == single->PartPose(0).pos);
    CHECK(Length(one->Robot(3).PartPose(0).pos - one->Robot(1).PartPose(0).pos) > 0.3f);
    CHECK(one->Sum().episodes == 0);
    for (int i = 0; i < 10; ++i) one->Step(actions);  // one second is over
    CHECK(one->Sum().episodes == 6);
    CHECK(one->Sum().breakdowns == 0);
    CHECK(one->Robot(3).Time() == 0);
}

TEST_CASE("Any robot can be watched by its ID, and its recording survives the file") {
    const TempFolder dir;
    ProjectData p = Rover(dir.path / "p", 1.0f);
    for (auto& o : p.obstacles) o.mass = 0;
    const std::string ball = AddObstacle(p, ProxyShape::Sphere, {3, 3, 2});
    p.obstacles.back().mass = 1;
    std::string err;
    const auto pool = RobotPool::Create(p, 16, 4, err);
    REQUIRE_MESSAGE(pool, err);
    const std::vector<float> actions(pool->Robots() * pool->Actions(), 0.2f);
    const uint32_t ids[] = {15, 1, 99};
    const auto run_episode = [&] { for (int i = 0; i < 50; ++i) pool->Step(actions); };
    pool->Step(actions);
    pool->Watch(ids);
    for (int i = 0; i < 49; ++i) pool->Step(actions);
    CHECK(pool->TakeRecordings().empty());  // it joined in the middle
    for (int i = 0; i < 49; ++i) pool->Step(actions);
    const Rigid before_end = pool->Robot(15).PartPose(0);
    pool->Step(actions);
    auto episodes = pool->TakeRecordings();
    REQUIRE(episodes.size() == 2);
    CHECK(pool->TakeRecordings().empty());
    const Episode& e = episodes[0].robot == 15 ? episodes[0] : episodes[1];
    CHECK(e.robot == 15);
    CHECK(e.number == 2);
    CHECK(e.end == EpisodeEnd::TimeUp);
    CHECK(e.Frames() == 51);
    CHECK(e.Seconds() == doctest::Approx(1));
    CHECK(e.parts == p.parts.size());
    REQUIRE(e.objects.size() == 1);
    CHECK(p.obstacles[e.objects[0]].id == ball);
    CHECK(e.Pose(0, e.parts).pos[2] > e.Pose(50, e.parts).pos[2]);  // it falls
    const Rigid pose = e.Pose(49, 0);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(pose.pos[i] == doctest::Approx(before_end.pos[i]));
        for (size_t k = 0; k < 3; ++k) CHECK(pose.rot[i][k] == doctest::Approx(before_end.rot[i][k]).epsilon(0.001));
    }

    const fs::path file = dir.path / "a.episode";
    REQUIRE_MESSAGE(SaveEpisode(e, file, err), err);
    Episode back;
    REQUIRE_MESSAGE(LoadEpisode(file, back, err), err);
    CHECK(back.robot == 15);
    CHECK(back.objects == e.objects);
    CHECK(back.poses == e.poses);
    // Damaged files are refused.
    std::string bytes;
    REQUIRE(ReadFile(file, bytes, err));
    for (const size_t size : {size_t{0}, size_t{10}, size_t{32}, bytes.size() - 1, bytes.size() - 4}) {
        REQUIRE(ReplaceFile(file, bytes.substr(0, size), err));
        CHECK_FALSE(LoadEpisode(file, back, err));
    }

    pool->Watch({});
    run_episode();
    CHECK(pool->TakeRecordings().empty());

    p.sim.max_episode_sec = 1000;
    const auto lengthy = RobotPool::Create(p, 1, 1, err);
    const uint32_t first[] = {1};
    lengthy->Watch(first);
    CHECK(lengthy->TakeRecordings().empty());
}

TEST_CASE("A lock has one owner at a time") {
    const TempFolder dir;
    const fs::path file = dir.path / "lock";
    CHECK_FALSE(IsLocked(file));
    CHECK_FALSE(fs::exists(file));
    {
        const auto lock = FileLock::Take(file);
        REQUIRE(lock);
        CHECK(IsLocked(file));
        CHECK_FALSE(FileLock::Take(file));
    }
    CHECK_FALSE(IsLocked(file));
    CHECK(FileLock::Take(file));
}

TEST_CASE("Training runs in its own program: start, pause, watch, stop, and start again") {
    const TempFolder dir;
    const ProjectData p = Rover(dir.path / "p", 1.0f);
    const TrainingOptions options{.project_name = p.name, .project_dir = p.project_dir, .robots = 8, .threads = 2};
    const fs::path folder = TrainingFolder(dir.Trainings(), p.project_dir);
    std::string err;
    CHECK(FindTrainings(dir.Trainings()).empty());
    CHECK_FALSE(ReadTraining(folder));
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    CHECK(ReadTraining(folder)->Active());  // from the first moment on
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));
    CHECK(err == "This project is already training.");
    REQUIRE(WaitFor([&] { return ReadTraining(folder)->status.episodes > 0; }));
    auto t = *ReadTraining(folder);
    CHECK(t.status.state == TrainingState::Running);
    CHECK(t.options.project_name == "Rover");
    CHECK(t.status.threads == 2);
    CHECK(t.status.breakdowns == 0);
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));

    CHECK_FALSE(fs::exists(RecordingFile(folder, 7)));
    const uint32_t ids[] = {7};
    REQUIRE(WatchRobots(folder, ids, err));
    REQUIRE(WaitFor([&] { return fs::exists(RecordingFile(folder, 7)); }));
    Episode e;
    REQUIRE_MESSAGE(LoadEpisode(RecordingFile(folder, 7), e, err), err);
    CHECK(e.robot == 7);
    CHECK_FALSE(fs::exists(RecordingFile(folder, 1)));

    REQUIRE(SendCommand(folder, TrainingCommand::Pause, err));
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Paused; }));
    const uint64_t at = ReadTraining(folder)->status.decisions;
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    CHECK(ReadTraining(folder)->status.decisions == at);
    REQUIRE(SendCommand(folder, TrainingCommand::Run, err));
    REQUIRE(WaitFor([&] { return ReadTraining(folder)->status.decisions > at; }));

    REQUIRE(SendCommand(folder, TrainingCommand::Stop, err));
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Stopped && !IsLocked(folder / "lock"); }));

    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    CHECK_FALSE(fs::exists(RecordingFile(folder, 7)));
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Running; }));
    CHECK(FindTrainings(dir.Trainings()).size() == 1);
}

TEST_CASE("Several projects train at once, and one that crashes leaves the others alone") {
    const TempFolder dir;
    std::string err;
    std::vector<fs::path> folders;
    for (const char* name : {"a", "b", "c"}) {
        const ProjectData p = Rover(dir.path / name, 5.0f);
        // The last one has a time limit of about a second.
        const TrainingOptions options{.project_name = name, .project_dir = p.project_dir, .robots = 2, .threads = 1,
                                      .max_hours = name[0] == 'c' ? 0.0003f : 0};
        REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
        folders.push_back(TrainingFolder(dir.Trainings(), p.project_dir));
    }
    CHECK(FindTrainings(dir.Trainings()).size() == 3);
    REQUIRE(WaitFor([&] { return State(folders[0]) == TrainingState::Running && State(folders[1]) == TrainingState::Running; }));
    Kill(ReadTraining(folders[0])->status.process);
    REQUIRE(WaitFor([&] { return State(folders[0]) == TrainingState::Interrupted; }));
    const uint64_t at = ReadTraining(folders[1])->status.decisions;
    CHECK(WaitFor([&] { return ReadTraining(folders[1])->status.decisions > at; }));
    CHECK(WaitFor([&] { return State(folders[2]) == TrainingState::TimeUp; }));
    CHECK(State(folders[1]) == TrainingState::Running);
}

TEST_CASE("A training that cannot run says why") {
    const TempFolder dir;
    ProjectData p = Rover(dir.path / "p", 1.0f);
    TrainingOptions options{.project_dir = p.project_dir, .robots = 0};
    std::string err;
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));
    options.robots = kMaxRobots + 1;
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));
    CHECK(err == "Choose between 1 and 256 instances.");
    options.robots = 1;
    for (auto& e : p.engines) e.in_network = false;
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));
    CHECK(err.find("engine") != std::string::npos);
    CHECK(FindTrainings(dir.Trainings()).empty());
    for (auto& e : p.engines) e.in_network = true;
    CHECK_FALSE(StartTraining(dir.Trainings(), dir.path / "missing", p, options, err));
    CHECK(err.find("missing") != std::string::npos);
    const auto t = ReadTraining(TrainingFolder(dir.Trainings(), p.project_dir));
    REQUIRE(t);
    CHECK(t->status.state == TrainingState::Failed);
    CHECK(t->status.error == err);
    // The same project, however its folder is written.
    CHECK(TrainingFolder(dir.path, dir.path / "p") == TrainingFolder(dir.path, dir.path / "x" / ".." / "p" / ""));
    CHECK(TrainingFolder(dir.path, dir.path / "p") != TrainingFolder(dir.path, dir.path / "q"));
}

TEST_CASE("The device is read, also for a folder that does not exist yet") {
    const DeviceInfo d = ReadDevice(fs::temp_directory_path() / "boron_no" / "such" / "folder");
    CHECK(d.threads >= 1);
    CHECK(d.cores >= 1);
    CHECK(d.cores <= d.threads);
    CHECK(d.memory > 500'000'000);
    CHECK(d.memory_free > 0);
    CHECK(d.memory_free <= d.memory);
    CHECK(d.disk_free > 0);
}

TEST_CASE("The training check warns, and refuses only what cannot work") {
    TrainingPlan good;
    good.robots = 4;
    good.memory_per_robot = 10'000'000;
    good.device = {.cores = 4, .threads = 8, .memory = 8ull << 30, .memory_free = 4ull << 30, .disk_free = 50'000'000'000};
    CHECK(CheckTraining(good).empty());
    const auto only = [](const TrainingPlan& p, CheckLevel level, std::string_view part) {
        const auto notes = CheckTraining(p);
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].level == level);
        CHECK_MESSAGE(notes[0].text.find(part) != std::string::npos, notes[0].text);
    };
    const auto with = [&](auto change) { TrainingPlan p = good; change(p); return p; };
    only(with([](auto& p) { p.robots = 0; }), CheckLevel::Error, "between 1 and 256");
    only(with([](auto& p) { p.has_engines = false; }), CheckLevel::Error, "engine");
    only(with([](auto& p) { p.has_goal = false; }), CheckLevel::Warning, "Goal Zone");
    only(with([](auto& p) { p.early_crash = "Caster touched the ground after 0.2 s"; }), CheckLevel::Warning, "crashes: Caster");
    only(with([](auto& p) { p.already_training = true; }), CheckLevel::Error, "already");
    only(with([](auto& p) { p.memory_per_robot = 1ull << 30; }), CheckLevel::Warning, "4.2 GB");
    only(with([](auto& p) { p.memory_per_robot = 3ull << 30; }), CheckLevel::Error, "This computer has 8.0 GB");
    only(with([](auto& p) { p.device.disk_free = 1'000'000'000; }), CheckLevel::Warning, "1.0 GB");
    only(with([](auto& p) { p.device.disk_free = 100'000'000; }), CheckLevel::Error, "100 MB");
    only(with([](auto& p) { p.robots = 9; }), CheckLevel::Warning, "(8)");
    only(with([](auto& p) { p.other_trainings = 2; }), CheckLevel::Warning, "2 other trainings are");
    only(with([](auto& p) { p.device.on_battery = true; }), CheckLevel::Warning, "battery");
    // What the system does not say is no reason to complain.
    CHECK(CheckTraining(with([](auto& p) { p.device = {.threads = 8}; })).empty());

    // A measured speed replaces the guess from the number of cores.
    SpeedResult speed;
    speed.points = {{1, 100}, {2, 200}, {4, 380}, {8, 400}, {16, 410}};
    CHECK(speed.BestRobots() == 4);
    speed.points.push_back({200, 700});  // the user's own number does not change the answer
    CHECK(speed.BestRobots() == 4);
    speed.points.pop_back();
    CHECK(speed.At(4) == 380);
    CHECK(speed.At(3) == doctest::Approx(290));
    CHECK(speed.At(200) == 410);
    CHECK(CheckTraining(with([&](auto& p) { p.speed = &speed; })).empty());
    only(with([&](auto& p) { p.speed = &speed; p.robots = 8; }), CheckLevel::Warning, "More than 4 instances add");
    CHECK(MemoryText(32ull << 30) == "32 GB");
    CHECK(DiskText(212'000'000'000) == "212 GB");
    // Errors come first.
    const auto notes = CheckTraining(with([](auto& p) { p.robots = 300; p.device.on_battery = true; }));
    REQUIRE(notes.size() == 3);
    CHECK(notes[0].level == CheckLevel::Error);
    CHECK(notes[1].level == CheckLevel::Warning);
}

TEST_CASE("The speed test runs beside the app, can be cancelled, and knows its scene") {
    const TempFolder dir;
    ProjectData p = Rover(dir.path / "p", 5.0f);
    SpeedTester tester;
    tester.Start(p, 3);
    CHECK(tester.Running());
    CHECK_FALSE(tester.Result());
    REQUIRE(WaitFor([&] { return !tester.Running(); }, 60));
    REQUIRE_MESSAGE(tester.Result(), tester.Error());
    const SpeedResult& r = *tester.Result();
    CHECK(r.points.size() == 9);
    CHECK(r.points[2].robots == 3);
    CHECK(r.At(1) > 1);
    CHECK(r.memory_per_robot > 1000);
    CHECK(r.scene == SceneFingerprint(p));
    p.name = "Other";
    p.sim.parallel_instances = 77;
    CHECK(r.scene == SceneFingerprint(p));
    p.parts[0].mass += 1;
    CHECK(r.scene != SceneFingerprint(p));

    tester.Start(p, 3);
    tester.Cancel();
    CHECK_FALSE(tester.Running());
    CHECK_FALSE(tester.Result());
    p.parts[0].mass = 0;
    tester.Start(p, 3);
    REQUIRE(WaitFor([&] { return !tester.Running(); }));
    CHECK_FALSE(tester.Result());
    CHECK_FALSE(tester.Error().empty());
}
