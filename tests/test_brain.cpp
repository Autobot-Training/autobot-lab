#include "core/brain.h"
#include "core/brain_connections.h"
#include "core/brain_export.h"
#include "core/file_io.h"
#include "core/learner.h"
#include "core/success_test.h"
#include "core/training.h"
#include "studio/file_dialogs.h"
#include "studio/panels/brain_panel.h"
#include "studio/panels/export_brain_panel.h"
#include "studio/preview.h"
#include "studio/workspace.h"
#include "tests/graph_helpers.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <fstream>

using namespace boron;
using namespace boron::core;
using tests::Puck;
using tests::TempFolder;
using tests::TorchPython;
using tests::WaitFor;
namespace fs = std::filesystem;

namespace {

void Touch(const fs::path& file, const std::string& text = "x") {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << text;
}

// A robot that has learned to reach its goal, once for all tests here. Null without PyTorch.
struct Trained {
    TempFolder dir;
    ProjectData p = Puck(dir.path / u8"puck \u00e4");
    fs::path run;
};
const Trained* TrainedPuck() {
    static const std::unique_ptr<Trained> trained = [] {
        if (TorchPython().empty()) return std::unique_ptr<Trained>();
        auto t = std::make_unique<Trained>();
        t->p.trainer.checkpoint_every = 5;
        const TrainingOptions options{.project_name = "Puck", .project_dir = t->p.project_dir, .python = TorchPython(), .robots = 8, .seed = 1};
        const fs::path folder = TrainingFolder(t->dir.Trainings(), t->p.project_dir);
        std::string err;
        REQUIRE_MESSAGE(StartTraining(t->dir.Trainings(), BORON_TRAINER, t->p, options, err), err);
        const auto now = [&] { return ReadTraining(folder)->status; };
        CHECK(WaitFor([&] { return now().recent_goals > 0.97 || !ReadTraining(folder)->Active(); }, 90));
        REQUIRE(SendCommand(folder, TrainingCommand::Stop, err));
        REQUIRE(WaitFor([&] { return now().state == TrainingState::Stopped; }, 30));
        t->run = ReadTraining(folder)->options.run;
        return t;
    }();
    return trained.get();
}

// Everything a preview needs of a brain.
std::unique_ptr<Brain> Wake(const Trained& t, const ProjectData& p, const BrainFile& file, uint32_t robots = 1) {
    std::string err;
    const auto net = NetOfBrain(file, p, t.dir.Trainings(), err);
    REQUIRE_MESSAGE(net, err);
    auto brain = Brain::Start(TorchPython(), file.file, *net, robots, t.dir.path / "work", err);
    REQUIRE_MESSAGE(brain, err);
    return brain;
}

}  // namespace

TEST_CASE("Trained brains are found and named") {
    const TempFolder dir;
    CHECK(FindBrains(dir.path).empty());
    const fs::path all = dir.path / "checkpoints", old = all / "2026-01-02_10-20-30", last = all / "2026-02-03_11-22-33";
    fs::create_directories(all / "2026-03-04_00-00-00");  // it never saved anything
    for (const char* f : {"best.pt", "update_000010.pt", "update_000020.pt", "best_until_000005.pt", "progress.csv"}) Touch(old / f);
    for (const char* f : {"update_000100.pt", "update_000090.pt", "update_000090.pt.tmp"}) Touch(last / f);
    Touch(last / "scores.json", R"({"update_000100.pt": [100, 12.5], "update_000090.pt": "?", "gone.pt": [1, 2]})");
    auto brains = FindBrains(dir.path);
    std::string names;
    for (const auto& b : brains) names += BrainName(b) + "\n";
    CHECK(names == "Newest\nUpdate 90\nBest, 2026-01-02 10:20\nNewest, 2026-01-02 10:20\nBest Before Changes, 2026-01-02 10:20\n");
    CHECK(brains[0].score == 12.5);
    CHECK_FALSE(brains[1].score);
    Touch(old / "progress.csv", "time,update,episodes,score,goals\n1700,10,0,9,0\n1701,20,40,-3.5,0\n1702,30");
    CHECK(FindBrains(dir.path)[3].score == -3.5);  // from before scores.json
    Touch(last / "scores.json", "{broken");
    CHECK_FALSE(FindBrains(dir.path)[0].score);

    // "Newest" follows the newest one, any other choice stays with its file.
    studio::BrainChoice choice;
    ProjectData p;
    p.project_dir = dir.path.string();
    choice.Refresh(p);
    REQUIRE(choice.Chosen());
    CHECK(choice.Chosen()->file == last / "update_000100.pt");
    choice.Choose(0);
    Touch(last / "update_000110.pt");
    choice.Refresh(p, true);
    CHECK(choice.Chosen()->file == last / "update_000110.pt");
    choice.Choose(1);
    CHECK(choice.Chosen()->file == last / "update_000100.pt");
    fs::remove(last / "update_000100.pt");
    choice.Refresh(p, true);
    CHECK(choice.Chosen()->file == last / "update_000110.pt");
}

TEST_CASE("Someone else can take over the driving at any moment") {
    const TempFolder dir;
    ProjectData p = tests::Rover(dir.path / "p", 5);
    p.engines[0].range_min = -20;  // the user moves it to a position, a brain by force
    p.engines[0].range_max = 20;
    std::string err;
    auto hand = Simulation::Create(p, Driver::Hand, err), brain = Simulation::Create(p, Driver::Network, err);
    REQUIRE(hand);
    REQUIRE(brain);
    hand->SetCommand(0, 15);
    hand->SetCommand(1, 60);
    for (int i = 0; i < 300; ++i) hand->Step();
    brain->ContinueFrom(*hand);
    CHECK(brain->Time() == doctest::Approx(hand->Time()));
    for (size_t i = 0; i < p.parts.size(); ++i) CHECK(Length(brain->PartPose(i).pos - hand->PartPose(i).pos) < 0.01f);  // one step ahead
    CHECK(brain->Engine(1).command == doctest::Approx(60));
    CHECK(brain->Engine(0).control == EngineControl::Power);
    CHECK(brain->Engine(0).force == doctest::Approx(hand->Engine(0).force).epsilon(0.01));
    CHECK(brain->Sensor(0).nearest == hand->Sensor(0).nearest);
    for (int i = 0; i < 50; ++i) brain->Step();
    const float position = brain->Engine(0).position;
    hand->ContinueFrom(*brain);
    CHECK(hand->Engine(0).command == doctest::Approx(std::clamp(position, -20.0f, 20.0f)));  // it stays where it is
    CHECK(hand->Part(0).speed == doctest::Approx(brain->Part(0).speed).epsilon(0.01));
}

namespace {
const ProjectData& WithEngines(ProjectData& p, size_t engines) {
    p.engines.assign(engines, EngineMount{});
    return p;
}
}  // namespace

TEST_CASE("The manifest names every input and engine with its unit and limits") {
    const TempFolder dir;
    ProjectData p = tests::Rover(dir.path / "p", 5);
    std::string err;
    REQUIRE(p.engines.size() >= 2);
    p.engines[0].safe_power = 25;
    p.engines[0].lag_alpha = 0.05f;
    p.engines[0].power_min = 10;
    p.engines[0].power_max = 80;
    p.engines[1].power_min = 0;
    p.engines[1].safe_power = -50;  // from before the limit
    p.engines[1].max_speed = 200;
    SetUpRobotNodes(p);
    const int layer = tests::Add(p, NodeType::Linear);
    FindNode(p.blueprint, layer)->params["out_features"] = static_cast<float>(NetworkEngines(p).size());
    tests::Wire(p, AllSignalsPin(p.blueprint), layer);
    tests::Wire(p, tests::PinOf(p, layer, "out"), tests::Outputs(p));
    const auto text = WriteManifest(p, err);
    REQUIRE_MESSAGE(text, err);
    const auto j = nlohmann::json::parse(*text);
    const auto net = WriteTorchCode(p, err);
    REQUIRE(net);
    int inputs = 0;
    for (const auto& i : j["inputs"]) {
        inputs += i["count"].get<int>();
        CHECK_MESSAGE(!i["meaning"].get<std::string>().empty(), i["name"].get<std::string>());
        CHECK_FALSE(i["unit"].get<std::string>().empty());
    }
    CHECK(inputs == net->inputs);
    CHECK(j["outputs"].size() == static_cast<size_t>(net->outputs));
    CHECK(j["outputs"].size() + j["other_engines"].size() == p.engines.size());
    CHECK(j["outputs"][0]["name"] == p.engines[0].name);
    CHECK(j["outputs"][0]["safe_power"] == 0.25);
    CHECK(j["outputs"][0]["power_range"] == nlohmann::json({0.1, 0.8}));
    CHECK(j["outputs"][1]["power_range"] == nlohmann::json({0.0, 1.0}));
    CHECK(j["outputs"][1]["safe_power"] == 0.0);
    CHECK(j["outputs"][1]["max_speed_rpm"] == 200);
    CHECK_FALSE(j["outputs"][0].contains("max_speed_rpm"));
    CHECK(text->find("\"response_lag_seconds\": 0.05,") != std::string::npos);
    CHECK(text->find(dir.path.string()) == std::string::npos);
    CHECK(j["decisions_per_second"].get<double>() > 0);

    // Every signal that exists has a meaning.
    for (auto& part : p.parts) part.aero.enabled = true;
    for (const auto& s : RobotSignals(p)) AddSignal(p, s.source_id, s.key);
    if (const auto all = WriteManifest(p, err)) {
        for (const auto& i : nlohmann::json::parse(*all)["inputs"]) CHECK_MESSAGE(!i["meaning"].get<std::string>().empty(), i["name"].get<std::string>());
    } else FAIL(err);

    ProjectData robot;
    CHECK(studio::SafePowerText(WithEngines(robot, 1)) == "the engine is off");
    CHECK(studio::SafePowerText(WithEngines(robot, 3)) == "all engines off");
    robot.engines[1].safe_power = 40;
    CHECK(studio::SafePowerText(robot) == "1 of 3 engines keeps running");
    robot.engines[0].safe_power = -5;
    CHECK(studio::SafePowerText(robot) == "2 of 3 engines keep running");
    robot.engines[2].in_network = false;  // not the brain's
    CHECK(studio::SafePowerText(robot) == "all engines keep running");

    // A servo needs no safe power, and one that follows is not the brain's.
    robot.engines[0].kind = robot.engines[1].kind = EngineKind::Hinge;
    robot.engines[0].to_position = robot.engines[1].to_position = true;
    robot.engines[1].safe_power = robot.engines[0].safe_power = 0;
    CHECK(studio::SafePowerText(robot) == "everything stays where it is");

    CHECK(studio::FolderUrl("/a b/\xC3\xA4%#") == "file:///a%20b/%C3%A4%25%23");
}

#if !defined(_WIN32)
TEST_CASE("A trained brain reaches the goal, in every way it can be asked") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const auto brains = FindBrains(t->p.project_dir);
    REQUIRE(brains.size() >= 3);
    CHECK(brains[0].kind == BrainFile::Kind::Best);
    CHECK(brains[1].kind == BrainFile::Kind::Newest);
    REQUIRE(brains[0].score);
    CHECK(*brains[0].score > 50);
    CHECK(brains[0].update > 0);
    CHECK(fs::exists(t->run / "trained" / "project.json"));
    std::string err;

    // The test: other starts every time, the same ones for everybody.
    const auto net = NetOfBrain(brains[0], t->p, t->dir.Trainings(), err);
    REQUIRE_MESSAGE(net, err);
    CHECK(net->known);
    SuccessTester tester;
    const auto test = [&](const ProjectData& p, const BrainNet& n) {
        tester.Start(p, TorchPython(), brains[0].file, n, t->dir.path / "work");
        CHECK(WaitFor([&] { return !tester.Running(); }, 60));
        CHECK_MESSAGE(tester.Error().empty(), tester.Error());
        REQUIRE(tester.Result());
        return *tester.Result();
    };
    const auto result = test(t->p, *net);
    CHECK(result.episodes == 100);
    CHECK(tester.Finished() == 100);
    CHECK(result.has_goal);
    CHECK(result.Count(EpisodeEnd::Goal) > 90);
    CHECK(result.score > 50);
    CHECK(test(t->p, *net).ends == result.ends);
    // A changed scene: the goal somewhere else, and out of reach in the time there is.
    ProjectData moved = t->p;
    moved.triggers[1].pos = {3, 0, 5};
    CHECK(test(moved, *net).Count(EpisodeEnd::Goal) > 80);
    moved.triggers[1].pos = {60, 0, 5};
    const auto far = test(moved, *net);
    CHECK(far.Count(EpisodeEnd::Goal) == 0);
    CHECK(far.Count(EpisodeEnd::TimeUp) == 100);
    tester.Start(t->p, TorchPython(), brains[0].file, *net, t->dir.path / "work");
    tester.Cancel();
    CHECK_FALSE(tester.Result());

    // Several robots at once decide like each one alone.
    const auto both = Wake(*t, t->p, brains[0], 2), one = Wake(*t, t->p, brains[0]);
    const std::vector<float> a = {1, 0, 0, 3, 0.5f, 0, 0}, b = {0, -1, 0, 1, 0, 0, 0};
    REQUIRE(a.size() == one->Inputs());
    std::vector<float> ab = a;
    ab.insert(ab.end(), b.begin(), b.end());
    const std::vector<float> fresh = {1, 1};
    REQUIRE(both->Ready(30) == Worker::Got::All);
    REQUIRE(one->Ready(30) == Worker::Got::All);
    CHECK_FALSE(one->Ask(ab, fresh));  // not what it was started for
    REQUIRE(both->Ask(ab, fresh));
    REQUIRE(both->Answer(5) == Worker::Got::All);
    REQUIRE(one->Ask(b, std::span(fresh).first(1)));
    REQUIRE(one->Answer(5) == Worker::Got::All);
    CHECK(both->Actions()[2] == doctest::Approx(one->Actions()[0]).epsilon(1e-4));
    CHECK(both->Actions()[0] > 0);  // the goal is ahead
    CHECK(both->Actions()[3] < 0);  // and there to the right
}

TEST_CASE("A brain that does not fit or is damaged says so, and code in its file never runs") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    std::string err;
    const auto brains = FindBrains(t->p.project_dir);
    const fs::path trainings = t->dir.Trainings();
    ProjectData other = t->p;
    other.name = "Other name";
    other.engines[0].name = "Renamed";
    other.obstacles.clear();
    CHECK(NetOfBrain(brains[0], other, trainings, err));
    AddEngine(other, EngineKind::Thruster, other.parts[0].id);
    CHECK_FALSE(NetOfBrain(brains[0], other, trainings, err));
    CHECK(err.find("it cannot control " + other.engines.back().name) != std::string::npos);

    // Brains from before copies were kept, whose training is no longer there: the file itself is compared.
    const TempFolder dir;
    const auto why = [&](const fs::path& file, const BrainNet& net) {
        const auto brain = Brain::Start(TorchPython(), file, net, 1, dir.path, err);
        REQUIRE(brain);
        return brain->Ready(30) == Worker::Got::All ? std::string() : brain->Error();
    };
    BrainFile alone = brains[0];
    alone.file = dir.path / "run" / "best.pt";
    fs::create_directories(alone.Run());
    fs::copy_file(brains[0].file, alone.file);
    other = t->p;
    other.engines[1].name = "Said \"differently\"";
    auto net = NetOfBrain(alone, other, dir.path, err);
    REQUIRE(net);
    CHECK_FALSE(net->known);
    CHECK(why(alone.file, *net).empty());
    for (auto& n : other.blueprint.nodes) if (n.type == NodeType::Activation) n.op = "ReLU";  // no other sizes, but another brain
    net = NetOfBrain(alone, other, dir.path, err);
    CHECK(why(alone.file, *net) == "This brain was trained with another robot or network.");
    CHECK(why(dir.path / "none.pt", *net) == "The file of this brain is damaged or missing.");
    Touch(dir.path / "bad.pt", "not a brain");
    CHECK(why(dir.path / "bad.pt", *net) == "The file of this brain is damaged or missing.");

    // However slowly it writes why it ends, Boron does not read that too early.
    BrainNet slow = *net;
    slow.known = true;
    slow.net.code = "import sys, time\nclass Slow:\n    def __init__(self, real): self.real = real\n"
                    "    def write(self, text): time.sleep(0.1); return self.real.write(text)\n    def flush(self): self.real.flush()\n"
                    "sys.stderr = Slow(sys.stderr)\nraise SystemExit('The reason.')\n";
    CHECK(why(alone.file, slow) == "The reason.");

    // Someone else's project may bring anything.
    const fs::path script = dir.path / "evil.py", mark = dir.path / "ran";
    Touch(script, "import torch, sys\ns = torch.load(sys.argv[1], weights_only=True)\ns['code'] = 'open(' + repr(sys.argv[3]) + ', \"w\")\\n' + s['code']\ntorch.save(s, sys.argv[2])\n");
    REQUIRE(Run(TorchPython(), {"-B", script, alone.file, dir.path / "evil.pt", mark}, 60).exit_code == 0);
    net = NetOfBrain(brains[0], t->p, trainings, err);
    CHECK(why(dir.path / "evil.pt", *net).empty());
    CHECK_FALSE(fs::exists(mark));
    size_t left = 0;
    for (const auto& entry : fs::directory_iterator(dir.path)) left += entry.path().filename().string().starts_with("work_");
    CHECK(left == 0);
}

TEST_CASE("In Preview the user and the brain take turns while the robot moves") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const auto brains = FindBrains(t->p.project_dir);
    ProjectData p = t->p;
    p.triggers[1].pos = {3, 1, 5};
    studio::PreviewSession session;
    session.Start(p, 1);
    REQUIRE(session.Sim());
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) session.Advance(1.0 / 60); };
    session.Sim()->SetCommand(0, 40);
    frames(30);
    const double before = session.Sim()->Time();
    const Vec3 at = session.Sim()->PartPose(0).pos;
    CHECK(at[0] > 0.1f);
    session.Drive(Wake(*t, p, brains[0]));
    CHECK(session.BrainDrives());
    CHECK(session.Sim()->Time() == doctest::Approx(before));  // the world waits for it
    CHECK(Length(session.Sim()->PartPose(0).pos - at) < 0.01f);
    CHECK(WaitFor([&] { frames(1); return session.BrainReady(); }, 60));
    frames(20);
    CHECK(session.Sim()->Time() > before);
    CHECK(std::abs(session.Sim()->Engine(0).command) > 0.01f);
    const double later = session.Sim()->Time();
    session.Drive(nullptr);
    CHECK_FALSE(session.BrainDrives());
    CHECK(session.Sim()->Time() == doctest::Approx(later));
    session.Sim()->ReleaseEngines();
    frames(10);
    CHECK(session.Sim()->Engine(0).command == 0);

    // It starts again by itself, from other places, and Reset goes back to the first one.
    session.Reset();
    session.Drive(Wake(*t, p, brains[0]));
    bool over = false;
    std::vector<Vec3> starts;
    CHECK(WaitFor([&] {
        for (int i = 0; i < 8 && starts.size() < 3; ++i) {
            frames(1);
            const bool now = session.Score().Over();
            if (over && !now) starts.push_back(session.Sim()->PartPose(0).pos);
            over = now;
            if (now) CHECK(session.Score().Event()->end == EpisodeEnd::Goal);
        }
        return starts.size() == 3;
    }, 60));
    REQUIRE(starts.size() == 3);
    CHECK(Length(starts[0] - starts[1]) > 0.01f);
    CHECK(Length(starts[1] - starts[2]) > 0.01f);
    session.Reset();
    frames(20);  // an answer to the question from before must not count
    CHECK(session.TakeBrainError().empty());
    CHECK(session.BrainDrives());

    // One that cannot work gives the wheel back.
    std::string err;
    const auto net = NetOfBrain(brains[0], t->p, t->dir.Trainings(), err);
    session.Drive(Brain::Start(TorchPython(), t->dir.path / "gone.pt", *net, 1, t->dir.path / "work", err));
    std::string why;
    CHECK(WaitFor([&] { frames(1); return !(why = session.TakeBrainError()).empty(); }, 60));
    CHECK(why == "The file of this brain is damaged or missing.");
    CHECK_FALSE(session.BrainDrives());
    CHECK(session.Sim()->Engine(0).works);
}

TEST_CASE("Preview offers the brains of the project, drives with one and tests it") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const TempFolder dir;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", dir.path.c_str(), 1);
    {
        tests::HeadlessUiHarness ui(ImVec2(1440, 880));
        studio::AppConfigManager config;
        studio::StudioWorkspace ws(t->p, config, GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        auto& ed = ws.State();
        ed.mode = studio::ui::StudioMode::Preview;
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.Preview().BrainDrives());
        ws.Brain().LetBrainDrive(true);
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.Preview().BrainDrives());  // no Python yet
        config.Python().Find();
        config.Python().Wait();
        CHECK(WaitFor([&] { ui.RunRootFrame(draw); return ws.Preview().BrainReady(); }, 60));
        CHECK(ws.Brain().Choice().Chosen()->kind == BrainFile::Kind::Best);
        ws.Brain().StartTest(ed, config);
        CHECK(WaitFor([&] { ui.RunRootFrame(draw); return !ws.Brain().Test().Running(); }, 60));
        ui.RunRootFrame(draw);
        REQUIRE(ws.Brain().Test().Result());
        CHECK(ws.Brain().Test().Result()->Count(EpisodeEnd::Goal) > 90);

        // Another scene: the old result no longer counts, and the brain drives in the new one.
        ed.project.triggers[1].pos = {3, 3, 5};
        ed.Changed();
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.Brain().Test().Result());
        CHECK(WaitFor([&] { ui.RunRootFrame(draw); return ws.Preview().BrainReady(); }, 60));
        // A robot it does not know.
        AddEngine(ed.project, EngineKind::Thruster, ed.project.parts[0].id);
        ed.Changed();
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.Preview().BrainDrives());
        CHECK(ws.Brain().Choice().Problem().find("it cannot control") != std::string::npos);
        ed.mode = studio::ui::StudioMode::Edit;
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.Preview().Started());
    }
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}

TEST_CASE("After an engine was replaced, a connected brain decides exactly as before") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    std::string err;
    const auto brains = FindBrains(t->p.project_dir);
    const fs::path trainings = t->dir.Trainings(), run = brains[0].Run();
    struct Cleanup {
        fs::path file;
        ~Cleanup() { std::error_code ec; fs::remove(file, ec); }
    } cleanup{WiresFile(run)};

    // The pusher ahead is taken away and an identical one added, which is then the last engine.
    ProjectData p = t->p;
    const EngineMount old = p.engines[0];
    REQUIRE(RemoveEntity(p, old.id));
    AddEngine(p, old.kind, old.part_id);
    const std::string id = "new_engine";  // it could get the old id again
    p.engines.back() = old;
    p.engines.back().id = id;
    p.engines.back().name = "New Thruster";
    p.engines.back().safe_power = 40;
    CHECK_FALSE(NetOfBrain(brains[0], p, trainings, err));
    const auto trained = TrainedProjectOf(brains[0], p.project_dir, trainings);
    REQUIRE(trained);
    REQUIRE(SaveWires(run, *trained, SuggestWires(*trained, p), err));
    const auto net = NetOfBrain(brains[0], p, trainings, err);
    REQUIRE_MESSAGE(net, err);
    REQUIRE(net->engine_order == std::vector<size_t>{1, 0});

    const auto before = Wake(*t, t->p, brains[0], 2), after = Wake(*t, p, brains[0], 2);
    const std::vector<float> seen = {1, 0, 0, 3, 0.5f, 0, 0, 0, -1, 0, 1, 0, 0, 0}, fresh = {1, 1};
    for (const auto* b : {before.get(), after.get()}) {
        REQUIRE(const_cast<Brain*>(b)->Ready(30) == Worker::Got::All);
        REQUIRE(const_cast<Brain*>(b)->Ask(seen, fresh));
        REQUIRE(const_cast<Brain*>(b)->Answer(5) == Worker::Got::All);
    }
    for (size_t r = 0; r < 2; ++r) {
        CHECK(before->Actions()[2 * r] == after->Actions()[2 * r + 1]);
        CHECK(before->Actions()[2 * r + 1] == after->Actions()[2 * r]);
    }

    SuccessTester tester;
    tester.Start(net->robot, TorchPython(), brains[0].file, *net, t->dir.path / "work");
    CHECK(WaitFor([&] { return !tester.Running(); }, 60));
    REQUIRE_MESSAGE(tester.Result(), tester.Error());
    CHECK(tester.Result()->Count(EpisodeEnd::Goal) > 90);

    // The exported files list the engines in the order of the brain.
    BrainExporter exporter;
    exporter.Start(net->robot, TorchPython(), brains[0].file, *net);
    CHECK(WaitFor([&] { return !exporter.Running(); }, 60));
    REQUIRE_MESSAGE(exporter.Result(), exporter.Error());
    std::string text;
    REQUIRE(ReadFile(exporter.Result()->folder / "io_manifest.json", text, err));
    const auto manifest = nlohmann::json::parse(text);
    CHECK(manifest["outputs"][0]["name"] == "New Thruster");
    CHECK(manifest["outputs"][0]["safe_power"] == 0.4);
    CHECK(manifest["outputs"][1]["name"] == t->p.engines[1].name);
    fs::remove_all(exporter.Result()->folder);

    // Undo brings the old engine back: the connections lead nowhere, and it fits by itself.
    const auto undone = NetOfBrain(brains[0], t->p, trainings, err);
    REQUIRE_MESSAGE(undone, err);
    CHECK(undone->engine_order.empty());
}

TEST_CASE("The user may let a hinge do what a thruster did") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    std::string err;
    const auto brains = FindBrains(t->p.project_dir);
    const fs::path trainings = t->dir.Trainings(), run = brains[0].Run();
    struct Cleanup {
        fs::path file;
        ~Cleanup() { std::error_code ec; fs::remove(file, ec); }
    } cleanup{WiresFile(run)};
    ProjectData p = t->p;
    REQUIRE(RemoveEntity(p, p.engines[0].id));
    p.parts.push_back(p.parts[0]);  // something to turn
    p.parts.back().id = "arm";
    p.parts.back().name = "Arm";
    p.parts.back().parent_id = p.parts[0].id;
    p.parts.back().transform.pos = {0, 0, 1};
    const std::string hinge = AddEngine(p, EngineKind::Hinge, "arm");
    const auto trained = TrainedProjectOf(brains[0], p.project_dir, trainings);
    REQUIRE(trained);
    auto wires = SuggestWires(*trained, p);
    REQUIRE(wires[0].to.empty());
    SetWire(*trained, p, wires, 0, hinge);
    REQUIRE_MESSAGE(SaveWires(run, *trained, wires, err), err);
    const auto net = NetOfBrain(brains[0], p, trainings, err);
    REQUIRE_MESSAGE(net, err);

    SuccessTester tester;
    tester.Start(net->robot, TorchPython(), brains[0].file, *net, t->dir.path / "work");
    CHECK(WaitFor([&] { return !tester.Running(); }, 60));
    REQUIRE_MESSAGE(tester.Result(), tester.Error());
    CHECK(tester.Result()->episodes == SuccessTester::kEpisodes);

    BrainExporter exporter;
    exporter.Start(net->robot, TorchPython(), brains[0].file, *net);
    CHECK(WaitFor([&] { return !exporter.Running(); }, 60));
    REQUIRE_MESSAGE(exporter.Result(), exporter.Error());
    std::string text;
    REQUIRE(ReadFile(exporter.Result()->folder / "io_manifest.json", text, err));
    CHECK(nlohmann::json::parse(text)["outputs"][0]["name"] == p.engines.back().name);
    fs::remove_all(exporter.Result()->folder);

    // What the brain said to the thruster now goes to the hinge, which is the last engine.
    REQUIRE(net->engine_order == std::vector<size_t>{1, 0});
    const auto before = Wake(*t, t->p, brains[0], 1), after = Wake(*t, p, brains[0], 1);
    const std::vector<float> seen = {1, 0, 0, 3, 0.5f, 0, 0}, fresh = {1};
    for (Brain* b : {before.get(), after.get()}) {
        REQUIRE(b->Ready(30) == Worker::Got::All);
        REQUIRE(b->Ask(seen, fresh));
        REQUIRE(b->Answer(5) == Worker::Got::All);
    }
    CHECK(before->Actions()[0] == after->Actions()[1]);
    CHECK(before->Actions()[1] == after->Actions()[0]);
}

TEST_CASE("The error in Preview opens Connect Brain, and then the brain drives") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const TempFolder dir;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", dir.path.c_str(), 1);
    const fs::path wires = WiresFile(t->run);
    {
        tests::HeadlessUiHarness ui(ImVec2(1440, 880));
        studio::AppConfigManager config;
        config.Python().Find();
        config.Python().Wait();
        ProjectData p = t->p;
        const EngineMount gone = p.engines[0];
        REQUIRE(RemoveEntity(p, gone.id));
        AddEngine(p, gone.kind, gone.part_id);
        const std::string id = "new_engine";
        p.engines.back() = gone;
        p.engines.back().id = id;
        studio::StudioWorkspace ws(p, config, GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        auto& ed = ws.State();
        ed.mode = studio::ui::StudioMode::Preview;
        ws.Brain().LetBrainDrive(true);
        for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
        CHECK(ws.Brain().Choice().Problem().find("does not fit") != std::string::npos);
        CHECK(ws.Brain().Choice().CanConnect());
        auto& window = ws.Brain().Connections();
        // From the bottom of the right column up, until the box is hit.
        auto& io = ImGui::GetIO();
        for (float y = 820; y > 60 && !window.IsOpen(); y -= 12) {
            io.AddMousePosEvent(1300, y);
            ui.RunRootFrame(draw);
            io.AddMouseButtonEvent(0, true);
            ui.RunRootFrame(draw);
            io.AddMouseButtonEvent(0, false);
            ui.RunRootFrame(draw);
        }
        REQUIRE(window.IsOpen());
        ui.RunRootFrame(draw);
        CHECK(window.Ready());
        CHECK(window.Wires()[0].to == id);
        window.Choose(ed.project, 0, ed.project.engines[0].id);  // the other one is taken
        ui.RunRootFrame(draw);
        CHECK_FALSE(window.Ready());
        CHECK_FALSE(window.Connect());
        window.MatchAgain(ed.project);
        CHECK(window.Connect());
        CHECK(WaitFor([&] { ui.RunRootFrame(draw); return ws.Preview().BrainReady(); }, 60));
        CHECK(ws.Brain().Error().empty());
        CHECK(fs::exists(wires));
        // Opened again, it shows what was kept.
        ws.Brain().Choice().Connect(ed, config.TrainingsDir(), window);
        for (const auto& c : window.Checks()) CHECK_MESSAGE(c.state == WireCheck::State::Ok, c.text);
    }
    fs::remove(wires);
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}

namespace {

// A checkpoint of a network that has learned nothing, as the learner writes it. Its RunningNorms have seen something.
void SaveUntrained(const ProjectData& p, const fs::path& file) {
    std::string err;
    const auto net = WriteTorchCode(p, err);
    REQUIRE_MESSAGE(net, err);
    const TempFolder dir;
    Touch(dir.path / "policy.py", net->code);
    Touch(dir.path / "make.py", "import sys, torch\ntorch.manual_seed(3)\nimport policy\np = policy.Policy()\n"
                                "for m in p.modules():\n    if hasattr(m, 'watching'):\n        m.mean.normal_()\n        m.var.uniform_(0.5, 4)\n"
                                "torch.save({'policy': p.state_dict(), 'code': open(sys.argv[1], encoding='utf-8').read()}, sys.argv[2])\n");
    fs::create_directories(file.parent_path());
    const auto run = Run(TorchPython(), {"-B", dir.path / "make.py", dir.path / "policy.py", file}, 60);
    REQUIRE_MESSAGE(run.exit_code == 0, run.output);
}

// Runs a few lines of Python beside an exported brain, as its user would.
RunResult UseExport(const fs::path& folder, const std::string& code) {
    const TempFolder dir;
    Touch(dir.path / "use.py", "import sys\nsys.path.insert(0, sys.argv[1])\nfrom run_brain import Brain\n" + code);
    return Run(TorchPython(), {"-B", dir.path / "use.py", folder}, 60);
}

}  // namespace

TEST_CASE("An exported brain runs without Boron, keeps its limits and falls back to safe powers") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const auto brains = FindBrains(t->p.project_dir);
    std::string err;
    ProjectData p = t->p;
    p.engines[0].safe_power = -30;
    p.engines[1].name = "New \"name\"";
    const auto net = NetOfBrain(brains[0], p, t->dir.Trainings(), err);
    REQUIRE_MESSAGE(net, err);
    BrainExporter exporter;
    exporter.Start(p, TorchPython(), brains[0].file, *net);
    CHECK(WaitFor([&] { return !exporter.Running(); }, 60));
    CHECK_MESSAGE(exporter.Error().empty(), exporter.Error());
    REQUIRE(exporter.Result());
    const BrainExport made = *exporter.Result();
    CHECK(made.onnx != BrainExport::Onnx::Missing);
    CHECK(made.folder.parent_path() == fs::path(p.project_dir) / "exports");
    std::vector<std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(made.folder)) {
        files.push_back(entry.path().filename().string());
        std::string bytes;
        REQUIRE(ReadFile(entry.path(), bytes, err));
        CHECK_MESSAGE(bytes.find(t->dir.path.filename().string()) == std::string::npos, files.back());  // no folders of this computer
        if (const char* user = std::getenv("USER"); user && std::string(user).size() > 3) CHECK_MESSAGE(bytes.find("/" + std::string(user) + "/") == std::string::npos, files.back());
    }
    std::sort(files.begin(), files.end());
    CHECK(files == std::vector<std::string>{"README.md", "io_manifest.json", "policy.onnx", "policy.py", "run_brain.py", "test_values.json", "weights.pt"});
    size_t left = 0;
    for (const auto& entry : fs::directory_iterator(made.folder.parent_path())) left += entry.path().filename().string().starts_with("work_");
    CHECK(left == 0);

    // Moved somewhere else, it still runs.
    const TempFolder away;
    const fs::path there = away.path / u8"some \u00e4 place";
    fs::copy(made.folder, there);
    const auto self = Run(TorchPython(), {"-B", there / "run_brain.py"}, 60);
    CHECK_MESSAGE(self.exit_code == 0, self.output);
    CHECK(self.output.find("OK: the brain decides as it did in Boron.") != std::string::npos);
    const auto used = UseExport(there, R"(
b = Brain(sys.argv[1], max_power=0.2)
far = [1.0, 0, 0, 50.0, 0, 0, 0]
assert b.count == len(far)
assert b.decide(far)[0] > 0 and not b.problem
assert all(abs(v) <= 0.2 for v in b.decide(far))
for bad in ([], far[:-1], far[:-1] + [None], far[:-1] + [float("inf")], far[:-1] + [float("nan")], None):
    assert b.decide(bad) == [-0.3, 0.0] and b.problem, bad
assert b.decide(far)[0] > 0 and not b.problem
b._run = lambda values, memory: ([float("nan"), 0.0], memory)
assert b.decide(far) == [-0.3, 0.0]
b._run = lambda values, memory: ([7.0, -7.0], memory)
assert Brain(sys.argv[1]).max_power == 1 and b.decide(far) == [0.2, -0.2]
assert b.outputs[1]["name"] == 'New "name"' and b.rate == 20
b.ranges = [(0.0, 1.0), (-0.1, 0.5)]
b._run = lambda values, memory: ([-7.0, -7.0], memory)
assert b.decide(far) == [0.0, -0.1]
# A servo is not weakened by max_power, and stays where it is when a sensor fails.
b.servo, b.ranges = [False, True], [(-1, 1), (-1, 1)]
b._run = lambda values, memory: ([0.9, -0.5], memory)
assert b.decide(far) == [0.2, -0.5]
assert b.decide([]) == [-0.3, -0.5]
assert Brain.position({"positions": [-10, 0, 30]}, 0.5) == 15 and Brain.position({"positions": [-10, 0, 30]}, -0.5) == -5
)");
    CHECK_MESSAGE(used.exit_code == 0, used.output);
    // A changed file is noticed.
    std::string values;
    REQUIRE(ReadFile(there / "test_values.json", values, err));
    auto j = nlohmann::json::parse(values);
    for (auto& row : j["actions"]) for (auto& v : row) v = -v.get<double>() + 0.5;
    REQUIRE(ReplaceFile(there / "test_values.json", j.dump(), err));
    CHECK(Run(TorchPython(), {"-B", there / "run_brain.py"}, 60).output.find("NOT OK: ") != std::string::npos);

    // Nothing is left behind by an export that fails or is cancelled.
    const std::atomic<bool> go{false}, stop{true};
    CHECK_FALSE(ExportBrain(p, TorchPython(), away.path / "none.pt", *net, go, err));
    CHECK(err == "The file of this brain is damaged or missing.");
    CHECK_FALSE(ExportBrain(p, TorchPython(), brains[0].file, *net, stop, err));
    size_t folders = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(made.folder.parent_path())) ++folders;
    CHECK(folders == 1);
}

// BORON_ONNX_PYTHON can name a Python with PyTorch and onnx or onnxruntime, to check the ONNX files as well.
TEST_CASE("Every kind of node can be exported") {
    if (TorchPython().empty()) return;
    const char* named = std::getenv("BORON_ONNX_PYTHON");
    const fs::path python = named ? fs::path(named) : fs::path(TorchPython());
    const TempFolder dir;
    ProjectData p = tests::Everything();
    p.project_dir = (dir.path / "everything").string();
    BrainFile brain{.file = dir.path / "everything" / "checkpoints" / "run" / "best.pt"};
    SaveUntrained(p, brain.file);
    std::string err;
    const auto net = NetOfBrain(brain, p, dir.Trainings(), err);
    REQUIRE_MESSAGE(net, err);
    CHECK_FALSE(net->known);
    const std::atomic<bool> go{false};
    const auto made = ExportBrain(p, python, brain.file, *net, go, err);
    REQUIRE_MESSAGE(made, err);
    CHECK(made->onnx != BrainExport::Onnx::Missing);
    if (named) CHECK(made->onnx == BrainExport::Onnx::Checked);
    // The brain remembers, and reset() makes it forget.
    const auto used = UseExport(made->folder, R"(
b = Brain(sys.argv[1])
x = [0.5] * b.count
first, second = b.decide(x), b.decide(x)
assert first != second
b.reset()
assert b.decide(x) == first
)");
    CHECK_MESSAGE(used.exit_code == 0, used.output);
}

TEST_CASE("The export window writes a brain and forgets the result when the robot changes") {
    const Trained* t = TrainedPuck();
    if (!t) return;
    const TempFolder dir;
    const char* before = std::getenv("BORON_CONFIG_DIR");
    const std::string old = before ? before : "";
    setenv("BORON_CONFIG_DIR", dir.path.c_str(), 1);
    {
        tests::HeadlessUiHarness ui(ImVec2(1440, 880));
        studio::AppConfigManager config;
        config.Python().Find();
        config.Python().Wait();
        studio::StudioWorkspace ws(t->p, config, GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        ws.OpenExportModal();
        ui.RunRootFrame(draw);
        ws.ExportBrain().Open(ws.State());
        ui.RunRootFrame(draw);
        const uint64_t revision = ws.State().Revision();
        ws.ExportBrain().Start(ws.State(), config);
        CHECK(WaitFor([&] { ui.RunRootFrame(draw); return !ws.ExportBrain().Exporter().Running(); }, 60));
        ui.RunRootFrame(draw);
        CHECK(ws.State().Revision() == revision);  // looking changes nothing
        REQUIRE_MESSAGE(ws.ExportBrain().Exporter().Result(), ws.ExportBrain().Exporter().Error());
        ws.ExportBrain().ShowSafePowers(true);
        ui.RunRootFrame(draw);
        CHECK(ws.State().Revision() == revision);
        ws.State().project.engines[0].safe_power = 10;
        ws.State().Changed();
        ui.RunRootFrame(draw);
        CHECK_FALSE(ws.ExportBrain().Exporter().Result());
        CHECK(ws.ExportBrain().Choice().Problem().empty());  // the brain still fits
    }
    if (before) setenv("BORON_CONFIG_DIR", old.c_str(), 1);
    else unsetenv("BORON_CONFIG_DIR");
}
#endif
