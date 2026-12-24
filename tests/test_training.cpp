#include "core/file_io.h"
#include "core/graph.h"
#include "core/process.h"
#include "core/robot_pool.h"
#include "core/training.h"
#include "core/speed_test.h"
#include "core/learner.h"
#include "core/python_env.h"
#include "core/torch_code.h"
#include "core/training_check.h"
#include "studio/serializer.h"
#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/train_panel.h"
#include "tests/robot_helpers.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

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
using tests::Rover;
using tests::TempFolder;
using tests::WaitFor;
namespace fs = std::filesystem;

namespace {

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

#if !defined(_WIN32)  // which does not delete the folder of a running program
TEST_CASE("A training whose folder is deleted ends") {
    const TempFolder dir;
    const ProjectData p = Rover(dir.path / "p", 1.0f);
    const TrainingOptions options{.project_name = "p", .project_dir = p.project_dir, .robots = 1, .threads = 1};
    std::string err;
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    const fs::path folder = TrainingFolder(dir.Trainings(), p.project_dir);
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Running; }));
    const auto process = static_cast<pid_t>(ReadTraining(folder)->status.process);
    REQUIRE(process > 1);
    std::error_code ec;
    // A report may be written in between, so once may not be enough.
    REQUIRE(WaitFor([&] { fs::remove_all(folder, ec); return !fs::exists(folder); }));
    CHECK(WaitFor([&] { return kill(process, 0) != 0; }));
}
#endif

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

namespace {

int PinIn(const ProjectData& p, int node) {
    for (const auto& pin : p.blueprint.pins) if (pin.node_id == node && pin.kind == PinKind::Input) return pin.id;
    return 0;
}

// A box in the air that can push itself ahead and to the side, with a goal in the middle. Easy to learn.
ProjectData Puck(const fs::path& dir) {
    ProjectData p;
    p.name = "Puck";
    p.project_dir = dir.string();
    fs::create_directories(dir);
    p.terrain_heights.assign(static_cast<size_t>(p.terrain_width) * p.terrain_height, 0.0f);
    AddTrigger(p, TriggerKind::SpawnPoint, {0, 0, 5});
    p.triggers[0].half_extents = {3, 3, 0};
    AddTrigger(p, TriggerKind::GoalZone, {0, 0, 5});
    p.triggers[1].half_extents = {0.5f, 0.5f, 0.5f};
    const std::string body = tests::AddPart(p);
    p.parts[0].mass = 1;
    p.parts[0].half_extents = {0.2f, 0.2f, 0.2f};
    for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}}) {
        AddEngine(p, EngineKind::Thruster, body);
        p.engines.back().axis = axis;
        p.engines.back().pos = {0, 0, 0};
        p.engines.back().max_force = 4;
    }
    p.sim.gravity = {0, 0, 0};
    p.sim.max_episode_sec = 6;
    p.sim.brain_hz = 20;
    p.sim.parallel_instances = 8;
    for (auto& part : p.parts) part.touch_ground = TouchRule::Allowed;
    AddSignal(p, kRobotId, "goal_dir");
    AddSignal(p, kRobotId, "goal_dist");
    AddSignal(p, body, "velocity");
    auto& g = p.blueprint;
    int from = AllSignalsPin(g);
    const auto add = [&](NodeType type, float size) {
        const int id = AddNode(g, type, {0, 0});
        for (auto& n : g.nodes) if (n.id == id && size > 0) n.params["out_features"] = size;
        REQUIRE(Connect(g, from, PinIn(p, id)) != 0);
        for (const auto& pin : g.pins) if (pin.node_id == id && pin.kind == PinKind::Output) from = pin.id;
    };
    add(NodeType::RunningNorm, 0);
    add(NodeType::Linear, 64);
    add(NodeType::Activation, 0);
    add(NodeType::Linear, 2);
    for (const auto& n : g.nodes) if (n.type == NodeType::EngineOutput) from = Connect(g, from, PinIn(p, n.id));
    REQUIRE(from != 0);
    return p;
}

// One that can train, or an empty path on computers without PyTorch.
std::string TorchPython() {
    static const std::string path = [] {
        for (const auto& info : FindPythons({})) if (info.Ready()) return info.path.string();
        return std::string();
    }();
    return path;
}

size_t Checkpoints(const fs::path& run) {
    size_t n = 0;
    for (const auto& entry : fs::directory_iterator(run)) n += entry.path().filename().string().starts_with("update_");
    return n;
}

}  // namespace

TEST_CASE("Changes since a training are found and named") {
    const TempFolder dir;
    ProjectData old = Rover(dir.path / "p", 5);
    CHECK_FALSE(NetworkMisfit(old, old).empty());  // it has no layers yet
    auto& g = old.blueprint;
    const int layer = AddNode(g, NodeType::Linear, {0, 0});
    for (auto& n : g.nodes) if (n.id == layer) n.params["out_features"] = static_cast<float>(old.engines.size());
    REQUIRE(Connect(g, AllSignalsPin(g), PinIn(old, layer)) != 0);
    for (const auto& n : g.nodes) {
        if (n.type != NodeType::EngineOutput) continue;
        const auto out = std::find_if(g.pins.begin(), g.pins.end(), [&](const auto& pin) { return pin.node_id == layer && pin.kind == PinKind::Output; });
        REQUIRE(Connect(g, out->id, PinIn(old, n.id)) != 0);
    }
    const auto texts = [&](const ProjectData& p, ChangeKind kind) {
        std::vector<std::string> out;
        for (const auto& c : ChangesSince(old, p)) if (c.kind == kind) out.push_back(c.text);
        return ListText(out, 10);
    };
    CHECK(ChangesSince(old, old).empty());
    ProjectData p = old;
    p.obstacles[0].name = "Oak";  // names, order and look do not matter
    std::swap(p.obstacles[0].order, p.obstacles[1].order);
    p.sim.ui_friendly_priority = !p.sim.ui_friendly_priority;
    p.robot_pose.pos[0] += 3;
    CHECK(ChangesSince(old, p).empty());
    CHECK(NetworkMisfit(old, p).empty());

    p = old;
    p.trainer.learning_rate = 0.001f;
    CHECK(texts(p, ChangeKind::Learning) == "Learn Rate from 0.0003 to 0.001");
    CHECK(SameRules(ChangesSince(old, p)));
    p.rewards.crash_penalty = 60;
    p.parts[0].touch_objects = TouchRule::LosePoints;
    p.parts[1].touch_objects = TouchRule::Crash;  // as it was, only by hand
    CHECK(texts(p, ChangeKind::Rewards) == "Crash Pen from 35 to 60, " + p.parts[0].name + ": Touches Objects from Crash to Lose Points");
    CHECK_FALSE(SameRules(ChangesSince(old, p)));
    const std::string gone = p.obstacles.back().name;
    p.obstacles.pop_back();
    p.obstacles[0].transform.pos[0] += 1;
    p.terrain_heights[7] += 1;
    CHECK(texts(p, ChangeKind::Scene) == p.obstacles[0].name + ": Position, Removed " + gone + ", Terrain");
    p.parts[0].mass = old.parts[0].mass * 2;
    CHECK(texts(p, ChangeKind::Robot).find(p.parts[0].name + ": Mass from ") == 0);
    CHECK(NetworkMisfit(old, p).empty());

    // What the network reads and controls.
    ProjectData q = old;
    for (auto& n : q.blueprint.nodes) if (n.id == layer) n.title = "Last Layer";
    CHECK(NetworkMisfit(old, q).empty());
    for (auto& n : q.blueprint.nodes) if (n.id == layer) n.params["bias"] = 0;
    CHECK(NetworkMisfit(old, q).find("the layers") != std::string::npos);
    q = old;
    for (auto& s : q.sensors) if (s.kind == SensorKind::RayFan) s.num_rays = 32;
    CHECK(NetworkMisfit(old, q).find("it reads 16 values from ") != std::string::npos);
    q = old;
    q.engines[0].in_network = false;
    CHECK(NetworkMisfit(old, q).find("it still controls " + old.engines[0].name) != std::string::npos);
    const std::vector<std::string> five = {"a", "b", "c", "d", "e"};
    CHECK(ListText(five, 3) == "a, b, c and 2 more");
    CHECK(ListText(five, 4) == "a, b, c, d, e");
}

TEST_CASE("The network learns, is saved, and goes on where it stopped") {
    if (TorchPython().empty()) return;
    const TempFolder dir;
    ProjectData p = Puck(dir.path / u8"puck \u00e4");
    p.trainer.checkpoint_every = 1;
    TrainingOptions options{.project_name = p.name, .project_dir = p.project_dir, .python = TorchPython(), .robots = 8, .seed = 1};
    const fs::path folder = TrainingFolder(dir.Trainings(), p.project_dir);
    std::string err;
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    const auto now = [&] { return ReadTraining(folder)->status; };
    CHECK(WaitFor([&] { return now().recent_goals > 0.9 || now().state > TrainingState::Paused; }, 90));
    CHECK_MESSAGE(now().state == TrainingState::Running, now().error);
    CHECK(now().recent_goals > 0.9);
    CHECK(now().warning.empty());
    CHECK(now().has_best);

    // A pause saves what was learned so far.
    REQUIRE(SendCommand(folder, TrainingCommand::Pause, err));
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Paused; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    const auto paused = now();
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    CHECK(now().decisions == paused.decisions);
    REQUIRE(SendCommand(folder, TrainingCommand::Run, err));
    CHECK(WaitFor([&] { return now().updates > paused.updates; }));
    REQUIRE(SendCommand(folder, TrainingCommand::Stop, err));
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Stopped; }, 30));
    const auto stopped = now();
    const fs::path run = ReadTraining(folder)->options.run;
    CHECK(run.parent_path() == fs::path(p.project_dir) / "checkpoints");
    CHECK(fs::exists(run / "best.pt"));
    CHECK(fs::exists(run / "progress.csv"));
    CHECK(Checkpoints(run) == 10);  // the newest ones
    CHECK(NewestCheckpoint(run).filename() == stopped.checkpoint);

    // It goes on, at once, with everything it knows.
    options.go_on = true;
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    REQUIRE(WaitFor([&] { return now().updates > stopped.updates; }, 60));
    CHECK(now().episodes > stopped.episodes);
    CHECK(ReadTraining(folder)->options.run == run.string());
    CHECK(WaitFor([&] { return now().episodes > stopped.episodes + 100; }, 30));
    CHECK(now().recent_goals > 0.9);

    // The trainer dies: Python ends with it, and the training can go on from the last checkpoint.
    Kill(now().process);
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Interrupted; }));
    const auto check = [&](const ProjectData& project) {
        const auto last = ReadTraining(folder);
        const auto trained = TrainedProject(*last, err);
        REQUIRE_MESSAGE(trained, err);
        return CheckGoOn(*last, *trained, project);
    };
    CHECK(check(p).problem.empty());
    CHECK(check(p).changes.empty());
    ProjectData changed = p;
    changed.name = "Other";
    changed.engines[0].name = "Renamed";
    CHECK(check(changed).problem.empty());
    CHECK(check(changed).changes.empty());
    ProjectData more = changed;
    AddSignal(more, more.parts[0].id, "altitude");
    CHECK(check(more).problem.find("it cannot read") != std::string::npos);
    CHECK(check(more).as_before);
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, more, options, err));

    // Other rewards: it keeps what it knows, but the best score starts anew and the old best brain stays.
    const auto until = [&] {
        size_t n = 0;
        for (const auto& entry : fs::directory_iterator(run)) n += entry.path().filename().string().starts_with("best_until_");
        return n;
    };
    changed.rewards.goal_bonus = 1;
    changed.rewards.progress = 0.1f;
    CHECK(check(changed).changes.size() == 2);
    const auto rich = now();
    CHECK(rich.best_score > 50);
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, changed, options, err), err);
    CHECK_FALSE(now().has_best);
    CHECK(now().episodes == rich.episodes);
    CHECK(WaitFor([&] { return now().has_best && now().episodes > rich.episodes + 300; }, 60));
    CHECK(now().recent_goals > 0.9);
    CHECK(now().best_score < 10);
    CHECK(until() == 1);
    CHECK(fs::exists(run / "best.pt"));
    CHECK(ReadTraining(folder)->options.run == run.string());
    REQUIRE(SendCommand(folder, TrainingCommand::Stop, err));
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Stopped; }, 30));
    // Without further changes the best score stays.
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, changed, options, err), err);
    CHECK(now().has_best);
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Running; }, 60));
    CHECK(until() == 1);
    REQUIRE(SendCommand(folder, TrainingCommand::Stop, err));
    REQUIRE(WaitFor([&] { return now().state == TrainingState::Stopped; }, 30));

    // From scratch: a folder of its own, and the old brain stays.
    options.go_on = false;
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    CHECK(ReadTraining(folder)->options.run != run.string());
    CHECK(Checkpoints(run) == 10);
    CHECK(now().episodes == 0);
}

TEST_CASE("A learner that ends takes the training with it and says why") {
    const TempFolder dir;
    ProjectData p = Puck(dir.path / "puck");
    TrainingOptions options{.project_dir = p.project_dir, .python = (dir.path / "no python").string(), .robots = 2};
    const fs::path folder = TrainingFolder(dir.Trainings(), p.project_dir);
    std::string err;
    p.trainer.algo = "SAC";
    CHECK_FALSE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err));
    CHECK(err.find("SAC does not work yet") == 0);
    p.trainer.algo = "PPO";
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Failed; }));
    CHECK(ReadTraining(folder)->status.error.find("no python") != std::string::npos);
    if (TorchPython().empty()) return;
    options.python = TorchPython();
    p.trainer.learning_rate = 1e30f;  // ruins the network with the first update
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), BORON_TRAINER, p, options, err), err);
    REQUIRE(WaitFor([&] { return State(folder) == TrainingState::Failed; }, 60));
    CHECK(ReadTraining(folder)->status.error.find("Learn Rate") != std::string::npos);
}

#if !defined(_WIN32)
TEST_CASE("A worker answers in any pieces, and its end is noticed") {
    const TempFolder dir;
    std::string err;
    const auto echo = Worker::Start("/bin/cat", {}, dir.path / "log", err);
    REQUIRE_MESSAGE(echo, err);
    std::vector<int> sent(20000, 7), back(20000);
    char early = 0;
    CHECK(echo->Read(&early, 1, 0.02) == Worker::Got::NotYet);
    std::thread writer([&] { CHECK(echo->Write(sent.data(), sent.size() * sizeof(int))); });
    CHECK(echo->Read(back.data(), back.size() * sizeof(int), 10) == Worker::Got::All);
    writer.join();
    CHECK(back == sent);
    const auto brief = Worker::Start("/bin/sh", {"-c", "printf abc; echo broken >&2"}, dir.path / "log2", err);
    char text[4] = {};
    CHECK(brief->Read(text, 3, 10) == Worker::Got::All);
    CHECK(std::string(text) == "abc");
    CHECK(brief->Read(text, 1, 10) == Worker::Got::Ended);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK_FALSE((brief->Write("x", 1) && brief->Write("x", 1)));
    std::string log;
    REQUIRE(ReadFile(dir.path / "log2", log, err));
    CHECK(log == "broken\n");
    const auto stuck = Worker::Start("/bin/sleep", {"60"}, dir.path / "log3", err);
    CHECK(stuck != nullptr);  // and the end of this test does not wait for it
}

TEST_CASE("The Train screen starts, pauses, stops and goes on") {
    if (TorchPython().empty()) return;
    const TempFolder dir;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", dir.path.c_str(), 1);
    {
        studio::AppConfigManager config;
        studio::Editor ed(Puck(dir.path / "puck"));
        studio::DevicePanel device(dir.Trainings());
        studio::TrainPanel panel(dir.Trainings(), BORON_TRAINER);
        tests::HeadlessUiHarness ui;
        const auto frame = [&] { panel.Render(ed, config, device); };
        const auto show = [&] { panel.Refresh(ed); ui.RunFrame(frame); };
        show();
        CHECK_FALSE(panel.Current());
        CHECK_FALSE(panel.Start(ed, config, studio::TrainStart::Scratch));  // no Python yet
        CHECK(panel.Error() == "Training needs a Python with PyTorch.");
        config.Python().Find();
        config.Python().Wait();
        show();
        REQUIRE_MESSAGE(panel.Start(ed, config, studio::TrainStart::Scratch), panel.Error());
        const auto state = [&] { show(); return panel.Current()->status.state; };
        CHECK(WaitFor([&] { return state() == TrainingState::Running && panel.Current()->status.updates > 0; }, 60));
        panel.Send(TrainingCommand::Pause);
        CHECK(WaitFor([&] { return state() == TrainingState::Paused; }));
        panel.Send(TrainingCommand::Run);
        CHECK(WaitFor([&] { return state() == TrainingState::Running; }));
        panel.Send(TrainingCommand::Stop);
        CHECK(WaitFor([&] { return state() == TrainingState::Stopped; }, 30));
        CHECK_FALSE(panel.Current()->status.checkpoint.empty());
        REQUIRE_MESSAGE(panel.Start(ed, config, studio::TrainStart::GoOn), panel.Error());
        CHECK(panel.Current()->Active());
        panel.Send(TrainingCommand::Stop);
        CHECK(WaitFor([&] { return state() == TrainingState::Stopped; }, 60));

        // One more engine, which the old brain cannot control. The old robot can go on.
        const auto run = panel.Current()->options.run;
        AddEngine(ed.project, EngineKind::Thruster, ed.project.parts[0].id);
        ed.project.sim.parallel_instances = 4;
        show();
        CHECK(panel.GoOn().problem.find("it cannot control " + ed.project.engines.back().name) != std::string::npos);
        CHECK(panel.GoOn().as_before);
        CHECK_FALSE(panel.Start(ed, config, studio::TrainStart::GoOn));
        REQUIRE_MESSAGE(panel.Start(ed, config, studio::TrainStart::AsBefore), panel.Error());
        CHECK(panel.Current()->options.robots == 8);
        CHECK(panel.Current()->options.run == run);
        CHECK(ed.project.engines.size() == 3);
        CHECK(WaitFor([&] { return state() == TrainingState::Running; }, 60));
        panel.Send(TrainingCommand::Stop);
        CHECK(WaitFor([&] { return state() == TrainingState::Stopped; }, 60));
        // Kept out of the network it is only a change, and the last training is still the old robot.
        ed.project.engines.back().in_network = false;
        show();
        CHECK(panel.GoOn().problem.empty());
        CHECK(panel.GoOn().changes.size() == 2);
    }
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}
#endif
