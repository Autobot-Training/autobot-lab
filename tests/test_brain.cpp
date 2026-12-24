#include "core/brain.h"
#include "core/file_io.h"
#include "core/learner.h"
#include "core/success_test.h"
#include "core/training.h"
#include "studio/panels/brain_panel.h"
#include "studio/preview.h"
#include "studio/workspace.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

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
#endif
