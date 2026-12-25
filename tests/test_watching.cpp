#include "core/file_io.h"
#include "core/progress.h"
#include "core/robot_pool.h"
#include "studio/panels/running_trainings.h"
#include "studio/panels/training_look.h"
#include "studio/panels/welcome_panel.h"
#include "studio/watch.h"
#include "studio/workspace.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

#include <cmath>
#include <cstdlib>

using namespace boron;
using namespace boron::core;
using studio::WatchSession;
using tests::Rover;
using tests::TempFolder;
using tests::WaitFor;
namespace fs = std::filesystem;

namespace {

fs::path Trainer() { return BORON_TRAINER; }

// Nobody learns: the engines wander about, so no Python is needed.
fs::path StartWandering(const TempFolder& dir, const ProjectData& p, uint32_t robots) {
    TrainingOptions options;
    options.project_name = p.name;
    options.project_dir = p.project_dir;
    options.robots = robots;
    std::string err;
    REQUIRE_MESSAGE(StartTraining(dir.Trainings(), Trainer(), p, options, err), err);
    const fs::path folder = TrainingFolder(dir.Trainings(), p.project_dir);
    REQUIRE(WaitFor([&] { return ReadTraining(folder)->status.state == TrainingState::Running; }));
    return folder;
}

Training Read(const fs::path& folder) {
    const auto t = ReadTraining(folder);
    REQUIRE(t);
    return *t;
}

// The app's settings in a folder of the test.
struct ConfigFolder {
    explicit ConfigFolder(const fs::path& path) : old(std::getenv("BORON_CONFIG_DIR") ? std::getenv("BORON_CONFIG_DIR") : "") { Set(path.string()); }
    ~ConfigFolder() { Set(old); }
    static void Set(const std::string& value) {
#if defined(_WIN32)
        _putenv_s("BORON_CONFIG_DIR", value.c_str());
#else
        value.empty() ? unsetenv("BORON_CONFIG_DIR") : setenv("BORON_CONFIG_DIR", value.c_str(), 1);
#endif
    }
    std::string old;
};

}  // namespace

TEST_CASE("A recording plays smoothly between its frames and takes the short way round") {
    Episode e;
    e.frame_seconds = 0.5f;
    e.parts = 1;
    e.Add({MatFromEulerDeg({0, 0, 170}), {0, 0, 0}});
    e.Add({MatFromEulerDeg({0, 0, -170}), {1, 2, 3}});
    const Rigid half = e.PoseAt(0.25, 0);
    CHECK(half.pos[1] == doctest::Approx(1));
    CHECK(half.rot[0][0] == doctest::Approx(-1).epsilon(0.001));  // 180 degrees, not 0
    CHECK(e.PoseAt(-1, 0).pos[0] == 0);
    CHECK(e.PoseAt(99, 0).pos[0] == 1);
    e.poses.resize(7);  // a single frame
    CHECK(e.PoseAt(0.3, 0).pos[0] == 0);
}

TEST_CASE("The best and the worst episode of all robots are found") {
    const TempFolder dir;
    const ProjectData p = Rover(dir.path / "p", 0.2f);
    std::string err;
    const auto pool = RobotPool::Create(p, 10, 4, err);
    REQUIRE_MESSAGE(pool, err);
    std::vector<float> actions(pool->Robots() * pool->Actions(), 0.0f);
    for (size_t i = 0; i < actions.size(); ++i) actions[i] = static_cast<float>(i / pool->Actions()) / 10.0f - 0.4f;  // everyone differs
    const uint32_t both[] = {kBestEpisode, kWorstEpisode};
    pool->Watch(both);
    std::vector<float> score(11, 0.0f);
    const auto episode = [&] {
        const uint64_t before = pool->Sum().episodes;
        std::fill(score.begin(), score.end(), 0.0f);
        while (pool->Sum().episodes < before + 10) {
            pool->Step(actions);
            for (size_t i = 0; i < 10; ++i) score[i + 1] += pool->Results()[i].reward;
        }
    };
    episode();  // nobody was recorded from its start
    CHECK_FALSE(pool->TakeExtremes().best);
    episode();
    auto found = pool->TakeExtremes();
    REQUIRE(found.best);
    REQUIRE(found.worst);
    const auto low = std::min_element(score.begin() + 1, score.end()), high = std::max_element(score.begin() + 1, score.end());
    CHECK(found.best->score == doctest::Approx(*high));
    CHECK(found.worst->score == doctest::Approx(*low));
    CHECK(found.best->Frames() > 1);
    CHECK(pool->TakeRecordings().empty());  // nobody is watched by ID
    for (int i = 0; i < 9; ++i) episode();
    CHECK(pool->TakeExtremes().best);       // the first 100 are full
    for (int i = 0; i < 9; ++i) episode();
    CHECK_FALSE(pool->TakeExtremes().best); // and the next ones are not yet
    episode();
    CHECK(pool->TakeExtremes().best);
    pool->Watch({});
    for (int i = 0; i < 11; ++i) episode();
    CHECK_FALSE(pool->TakeExtremes().best);
}

TEST_CASE("Progress is read while it is written") {
    const TempFolder dir;
    const fs::path file = dir.path / "progress.csv";
    std::string err;
    ProgressReader reader;
    CHECK_FALSE(reader.Update(file));
    const std::string head = "time,update,episodes,score,goals,policy_loss,value_loss,exploration\n";
    const std::string one = "100,1,8,-5,0,0.1,2,0.6\n", two = "101,2,16,5,0.5,0.1,1,0.5\n";
    REQUIRE(ReplaceFile(file, head + one + two.substr(0, 9), err));
    CHECK(reader.Update(file));
    CHECK(reader.Points().size() == 1);
    CHECK_FALSE(reader.Update(file));
    REQUIRE(ReplaceFile(file, head + one + two + "nonsense\n", err));
    CHECK(reader.Update(file));
    REQUIRE(reader.Points().size() == 2);
    CHECK(reader.Points()[1].episodes == 16);
    CHECK(reader.Points()[1].goals == 0.5f);
    CHECK(reader.Points()[1].value_loss == 1);
    CHECK(reader.Curve(&ProgressPoint::score, 10) == std::vector<float>{-5, 5});
    CHECK(reader.Curve(&ProgressPoint::score, 1) == std::vector<float>{0});
    CHECK(reader.Update(""));  // no training any more
    CHECK(reader.Points().empty());
}

TEST_CASE("Views fill their area in even rows") {
    using Grid = std::pair<size_t, size_t>;
    CHECK(studio::ui::GridFor(1, {900, 600}) == Grid{1, 1});
    CHECK(studio::ui::GridFor(2, {1100, 700}) == Grid{2, 1});
    CHECK(studio::ui::GridFor(2, {500, 900}) == Grid{1, 2});
    CHECK(studio::ui::GridFor(4, {1100, 700}) == Grid{2, 2});
    CHECK(studio::ui::GridFor(8, {1100, 700}) == Grid{4, 2});
    CHECK(studio::ui::GridFor(8, {700, 1000}) == Grid{2, 4});
}

TEST_CASE("Several robots of a training are watched side by side") {
    const TempFolder dir;
    ProjectData p = Rover(dir.path / "p", 1.0f);
    // A hidden thing is not in the training. The one after it moves, so recordings say which one it is.
    p.obstacles.resize(3);
    p.obstacles[1].mass = 5;
    SetHidden(p, std::vector<std::string>{p.obstacles[0].id}, true);
    const fs::path folder = StartWandering(dir, p, 3);
    WatchSession watch;
    CHECK(watch.Open(Read(folder)));
    CHECK_FALSE(watch.Open(Read(folder)));
    CHECK(watch.Error().empty());
    watch.SetViews(4);
    CHECK(watch.At(2).id == 3);
    CHECK(watch.At(3).id == kBestEpisode);  // there are only three robots
    CHECK(watch.Poses(0).parts.size() == p.parts.size());
    REQUIRE(WaitFor([&] {
        watch.Advance(0);
        for (size_t i = 0; i < 4; ++i) if (!watch.At(i).episode) return false;
        return true;
    }));
    for (size_t i = 0; i < 3; ++i) CHECK(watch.At(i).episode->robot == i + 1);
    CHECK(watch.Project().obstacles.size() == 2);
    REQUIRE(watch.At(0).episode->objects.size() == 1);
    CHECK(watch.At(0).episode->objects[0] == 0);
    CHECK(watch.Poses(0).obstacles.size() == 2);

    // It plays to its end, waits a moment and goes on with a newer one.
    const uint64_t first = watch.At(1).episode->number;
    watch.speed = 2;
    watch.Advance(0.1);
    CHECK(watch.At(1).at == doctest::Approx(0.2));
    watch.playing = false;
    watch.Advance(0.1);
    CHECK(watch.At(1).at == doctest::Approx(0.2));
    watch.Seek(1, 99);
    CHECK(watch.At(1).at == doctest::Approx(watch.At(1).episode->Seconds()));
    watch.playing = true;
    CHECK(WaitFor([&] { watch.Advance(0.02); return watch.At(1).episode->number > first; }));

    watch.Show(1, kWorstEpisode);
    CHECK_FALSE(watch.At(1).episode);
    CHECK(WaitFor([&] { watch.Advance(0.02); return watch.At(1).episode.has_value(); }));

    // Afterwards the last recordings can still be watched. A new training starts over.
    std::string err;
    SendCommand(folder, TrainingCommand::Stop, err);
    REQUIRE(WaitFor([&] { return !Read(folder).Active(); }));
    CHECK(HasRecordings(folder));
    CHECK_FALSE(watch.Open(Read(folder)));
    CHECK(watch.At(0).episode);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));  // starts are told apart by the second
    p.parts.front().name = "Renamed";
    StartWandering(dir, p, 1);
    CHECK_FALSE(watch.Open(Read(folder)) == false);
    CHECK(watch.Project().parts.front().name == "Renamed");
    CHECK_FALSE(watch.At(0).episode);
    for (size_t i = 0; i < watch.Views(); ++i) CHECK((watch.At(i).id == 1 || watch.At(i).id >= kWorstEpisode));
}

TEST_CASE("Damaged recordings and scenes are not shown") {
    const TempFolder dir;
    const ProjectData p = Rover(dir.path / "p", 1.0f);
    const fs::path folder = StartWandering(dir, p, 1);
    std::string err;
    SendCommand(folder, TrainingCommand::Stop, err);
    REQUIRE(WaitFor([&] { return !Read(folder).Active(); }));
    Episode other;  // of a robot with more parts
    other.robot = 1;
    other.frame_seconds = 0.1f;
    other.parts = static_cast<uint32_t>(p.parts.size()) + 1;
    for (uint32_t i = 0; i < other.parts; ++i) other.Add({});
    REQUIRE(SaveEpisode(other, RecordingFile(folder, 1), err));
    WatchSession watch;
    watch.Open(Read(folder));
    watch.SetViews(1);
    watch.Advance(0.1);
    CHECK_FALSE(watch.At(0).episode);
    REQUIRE(ReplaceFile(folder / "project.json", "{", err));
    WatchSession broken;
    broken.Open(Read(folder));
    broken.SetViews(1);
    broken.Advance(0.1);
    CHECK_FALSE(broken.Error().empty());
}

TEST_CASE("Watching nothing yet leaves no file behind") {
    const TempFolder dir;
    fs::create_directories(dir.path);
    const fs::path before = fs::current_path();
    fs::current_path(dir.path);  // where a file without a folder would end up
    WatchSession watch;
    watch.SetViews(1);
    watch.Advance(0.1);
    fs::current_path(before);
    CHECK(fs::is_empty(dir.path));
}

TEST_CASE("Train mode shows the robots, enlarges one, and gives Edit Mode its camera back") {
    const TempFolder dir;
    const ConfigFolder settings(dir.path / "config");
    studio::AppConfigManager config;
    ProjectData p = Rover(dir.path / "p", 1.0f);
    tests::HeadlessUiHarness ui({1440, 880});
    studio::StudioWorkspace ws(p, config, GetBuildInfo());
    const auto frame = [&] { ws.Render(nullptr, "headless"); };
    ui.RunRootFrame(frame);
    const auto before = ws.View().camera;
    ws.State().mode = studio::ui::StudioMode::Train;
    ui.RunRootFrame(frame);
    CHECK_FALSE(ws.Train().CanWatch());

    TrainingOptions options;
    options.project_name = p.name;
    options.project_dir = p.project_dir;
    options.robots = 8;
    std::string err;
    REQUIRE_MESSAGE(StartTraining(config.TrainingsDir(), Trainer(), p, options, err), err);
    const fs::path folder = TrainingFolder(config.TrainingsDir(), p.project_dir);
    const auto stop = [&] {
        SendCommand(folder, TrainingCommand::Stop, err);
        CHECK(WaitFor([&] { return !Read(folder).Active(); }));
    };
    ws.Train().Refresh(ws.State());
    CHECK(ws.Train().CanWatch());
    config.SetTrainViews(8);
    auto& watch = ws.Watch();
    CHECK(WaitFor([&] {
        ui.RunRootFrame(frame);
        for (size_t i = 0; i < watch.Session().Views(); ++i) if (!watch.Session().At(i).episode) return false;
        return watch.Session().Views() == 8;
    }));

    // The first of 4 x 2 views; a double-click shows only this one, another one shows all again.
    const ImVec2 in_first(150, 200);
    const auto double_click = [&] {
        for (int i = 0; i < 40; ++i) ui.RunRootFrame(frame);
        ui.ClickAtRoot(in_first, frame);
        ui.ClickAtRoot(in_first, frame);
    };
    double_click();
    REQUIRE(watch.Enlarged());
    CHECK(*watch.Enlarged() == 0);
    double_click();
    CHECK_FALSE(watch.Enlarged());

    // Its name opens the list of whom to watch.
    ui.ClickAtRoot({30, 94}, frame);
    ui.RunRootFrame(frame);
    ImGui::GetIO().AddInputCharactersUTF8("worst");
    ui.RunRootFrame(frame);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    ui.RunRootFrame(frame);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    ui.RunRootFrame(frame);
    CHECK(watch.Session().At(0).id == kWorstEpisode);
    CHECK(watch.Session().At(1).id == 2);

    // Turning one view turns the shared camera once, not once per view.
    const float yaw = ws.View().camera.yaw;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(in_first.x, in_first.y);
    ui.RunRootFrame(frame);
    ui.RunRootFrame(frame);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    ui.RunRootFrame(frame);
    ui.RunRootFrame(frame);
    io.AddMousePosEvent(in_first.x + 400, in_first.y);  // over another view
    ui.RunRootFrame(frame);
    CHECK(ws.View().camera.yaw == doctest::Approx(yaw - 400 * 0.006f));
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    ui.RunRootFrame(frame);

    // Clicked in the top bar, no frame shows a mode that is not ready: the ground stays, and so does the camera of
    // Edit Mode.
    const auto top_bar = [&](float x, studio::ui::StudioMode mode) {
        ui.ClickAtRoot({x, 20}, frame);
        REQUIRE(ws.State().mode == mode);
        ui.RunRootFrame(frame);
        ui.RunRootFrame(frame);
        CHECK(ws.View().ShowsTerrainOf(p));
    };
    for (int i = 0; i < 2; ++i) {
        top_bar(715, studio::ui::StudioMode::Preview);
        CHECK(ws.Preview().Started());
        for (int k = 0; k < 30; ++k) ui.RunRootFrame(frame);
        ws.View().camera.target.x += 20;  // followed the robot there
        top_bar(782, studio::ui::StudioMode::Train);
    }

    top_bar(650, studio::ui::StudioMode::Edit);
    CHECK(ws.View().camera.target.x == before.target.x);
    CHECK(ws.View().camera.yaw == before.yaw);
    CHECK(ws.View().camera.distance == before.distance);
    studio::AppConfigManager again;
    again.Load();
    CHECK(again.TrainViews() == 8);
    stop();
}

TEST_CASE("The Project Hub shows what trains in the background and opens it") {
    const TempFolder dir;
    const ConfigFolder settings(dir.path / "config");
    studio::AppConfigManager config;
    const ProjectData p = Rover(dir.path / "p", 1.0f);
    tests::HeadlessUiHarness ui({1260, 780});
    studio::WelcomePanel hub(config, GetBuildInfo());
    std::optional<ProjectData> opened;
    const auto frame = [&] { if (auto project = hub.Render()) opened = std::move(project); };
    ui.RunRootFrame(frame);
    CHECK(hub.Trainings().Shown().empty());

    TrainingOptions options;
    options.project_name = p.name;
    options.project_dir = p.project_dir;
    std::string err;
    REQUIRE_MESSAGE(StartTraining(config.TrainingsDir(), Trainer(), p, options, err), err);
    const fs::path folder = TrainingFolder(config.TrainingsDir(), p.project_dir);
    REQUIRE(WaitFor([&] { return Read(folder).status.state == TrainingState::Running; }));
    hub.Trainings().Refresh();
    REQUIRE(hub.Trainings().Shown().size() == 1);
    for (int i = 0; i < 3; ++i) ui.RunRootFrame(frame);
    // The row's buttons end at the right edge: Watch, Pause, Stop.
    for (float x = 1000; x < 1200 && !opened; x += 12) ui.ClickAtRoot({x, 113}, frame);
    REQUIRE(opened);
    CHECK(opened->name == p.name);
    CHECK(hub.TakeWatchRequest());
    CHECK_FALSE(hub.TakeWatchRequest());

    // One that was stopped is gone from the list; one that failed stays for a day.
    SendCommand(folder, TrainingCommand::Stop, err);
    REQUIRE(WaitFor([&] { return !Read(folder).Active(); }));
    hub.Trainings().Refresh();
    CHECK(hub.Trainings().Shown().empty());
}

TEST_CASE("Objects in front of the robot become see-through, those behind it do not") {
    Obstacle tree;
    tree.shape = ProxyShape::Cylinder;
    tree.half_extents = {1, 1, 5};
    const Rigid at{MatFromEulerDeg({0, 0, 0}), {5, 0, 5}};
    const auto hides = [&](glm::vec3 eye) { return studio::Viewport::Hides(tree, at, {0, 0, 0.2f}, eye); };
    CHECK(hides({10, 0, 2}));
    CHECK(hides({5, 0, 2}));      // the camera is inside
    CHECK_FALSE(hides({3, 0, 2}));
    CHECK_FALSE(hides({-10, 0, 2}));
    CHECK_FALSE(hides({10, 0, 40}));  // looks over it
    tree.glb_relpath = "assets/hall.glb";
    CHECK_FALSE(hides({10, 0, 2}));
}

TEST_CASE("Scores and times read well") {
    CHECK(studio::ScoreText(26.14) == "+26.1");
    CHECK(studio::ScoreText(-3) == "-3.0");
    CHECK(studio::ScoreText(-0.01) == "0.0");
    CHECK(studio::GoalsText(0.5) == "50 %");
    CHECK(studio::TimeText(59) == "59 s");
    CHECK(studio::TimeText(3725) == "1 h 2 min");
}
