#include "core/brain_export.h"
#include "core/robot_pool.h"
#include "core/scene_compiler.h"
#include "core/scene_json.h"
#include "core/speed_test.h"
#include "core/torch_code.h"
#include "core/touch_rules.h"
#include "core/training_changes.h"
#include "studio/preview.h"
#include "studio/view/viewport.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

using namespace boron;
using namespace boron::core;
using Ids = std::vector<std::string>;

namespace {

// The puck, which can learn as it is, with a tree, a sensor and an engine that the network leaves alone.
struct Scene {
    tests::TempFolder dir;
    ProjectData p = tests::Puck(dir.path / "p");
    std::string body = p.parts[0].id, shelf, tree, eye, spare;
    std::string err;

    Scene() {
        shelf = AddContainer(p, "");
        tree = AddObstacle(p, ProxyShape::Box, {4, 0, 0});
        REQUIRE(MoveEntity(p, tree, shelf));
        eye = AddSensor(p, SensorKind::Altimeter, body);
        spare = AddEngine(p, EngineKind::Thruster, body);
        p.engines.back().in_network = false;
        for (const auto& s : SignalsOf(p, eye)) RemoveSignal(p, s.source_id, s.key);
    }
};

}  // namespace

TEST_CASE("Hiding something hides what is inside it, and is saved") {
    Scene s;
    CHECK_FALSE(AnyHidden(s.p));
    CHECK(&*ActiveScene(s.p) == &s.p);  // no copy
    CHECK_FALSE(SetHidden(s.p, Ids{kRobotId, "gone"}, true));
    CHECK(SetHidden(s.p, Ids{s.shelf}, true));
    CHECK_FALSE(SetHidden(s.p, Ids{s.shelf}, true));
    CHECK(IsHidden(s.p, s.shelf));
    CHECK(IsHidden(s.p, s.tree));
    CHECK_FALSE(HidesItself(s.p, s.tree));
    CHECK_FALSE(IsHidden(s.p, s.body));

    ProjectData read;
    REQUIRE(ProjectFromJson(ProjectToJson(s.p), read, s.err));
    CHECK(IsHidden(read, s.tree));
    const ProjectData without = WithoutHidden(read);
    CHECK(without.containers.empty());
    CHECK(without.obstacles.empty());
    CHECK(without.parts.size() == 1);
    CHECK(read.obstacles.size() == 1);

    CHECK(SetHidden(s.p, Ids{s.shelf}, false));
    CHECK_FALSE(AnyHidden(s.p));

    // Older projects do not say.
    auto old = ProjectToJson(s.p);
    for (auto& o : old["environment"]["obstacles"]) o.erase("hidden");
    REQUIRE(ProjectFromJson(old, read, s.err));
    CHECK_FALSE(AnyHidden(read));
}

TEST_CASE("The robot's totals leave out hidden things") {
    Scene s;
    const std::string wheel = AddObstacle(s.p, ProxyShape::Sphere, {1, 0, 0});
    REQUIRE(MoveEntity(s.p, wheel, s.body));  // now a part of the robot
    REQUIRE(FindPart(s.p, wheel));
    FindPart(s.p, wheel)->mass = 0.5f;
    AddSensor(s.p, SensorKind::Altimeter, wheel);
    const RobotTotals all = TotalsOf(s.p);
    CHECK(all.parts == s.p.parts.size());
    CHECK(all.engines == s.p.engines.size());
    CHECK(all.sensors == s.p.sensors.size());

    SetHidden(s.p, Ids{wheel, s.spare}, true);  // the sensor on the wheel goes with it
    const RobotTotals shown = TotalsOf(s.p);
    CHECK(shown.parts == all.parts - 1);
    CHECK(shown.engines == all.engines - 1);
    CHECK(shown.sensors == all.sensors - 1);
    CHECK(shown.mass == doctest::Approx(all.mass - 0.5f));
}

TEST_CASE("Every kind can be hidden and comes back as it was") {
    Scene s;
    const auto before = ProjectToJson(s.p);
    for (const auto& id : Ids{s.shelf, s.p.triggers[0].id, s.tree, s.body, s.eye, s.spare}) {
        CAPTURE(id);
        CHECK(SetHidden(s.p, Ids{id}, true));
        CHECK_FALSE(FindEntity(WithoutHidden(s.p), id));
        CHECK(SetHidden(s.p, Ids{id}, false));
        CHECK(ProjectToJson(s.p) == before);
    }
}

TEST_CASE("Hidden things stay hidden when they change sides, and each side of a pair has its own") {
    Scene s;
    SetHidden(s.p, Ids{s.tree}, true);
    REQUIRE(MoveEntity(s.p, s.tree, s.body));
    CHECK(FindPart(s.p, s.tree)->hidden);
    REQUIRE(MoveEntity(s.p, s.tree, ""));
    CHECK(IsHidden(s.p, s.tree));
    CHECK(IsHidden(s.p, DuplicateEntities(s.p, Ids{s.tree}).at(0)));

    const auto twin = MirrorEntity(s.p, s.spare, 1);
    SetHidden(s.p, Ids{s.spare}, true);
    SyncPartner(s.p, s.spare, 1);
    CHECK_FALSE(IsHidden(s.p, twin));
    SyncPartner(s.p, twin, 1);
    CHECK(IsHidden(s.p, s.spare));
}

TEST_CASE("Hidden things are not in the physics") {
    Scene s;
    const auto sim = [&] {
        auto made = Simulation::Create(s.p, Driver::Network, s.err);
        REQUIRE_MESSAGE(made, s.err);
        return made;
    };
    CHECK(sim()->Scene().project.obstacles.size() == 1);
    SetHidden(s.p, Ids{s.shelf, s.eye, s.spare}, true);
    const auto now = sim();
    CHECK(now->Scene().project.obstacles.empty());
    CHECK(now->Sensors().empty());
    CHECK(now->Scene().compiled.engines.size() == 2);

    // The simulation is the same as if they had been deleted.
    ProjectData deleted = s.p;
    RemoveEntities(deleted, Ids{s.shelf, s.eye, s.spare});
    const auto other = Simulation::Create(deleted, Driver::Network, s.err);
    REQUIRE(other);
    CHECK(now->Memory() == other->Memory());
    CHECK(SceneFingerprint(s.p) == SceneFingerprint(deleted));

    // What is wrong with a hidden thing does not matter.
    s.p.parts.push_back({.id = "bad", .name = "Bad", .parent_id = s.body, .mass = 0});
    CHECK(CheckPhysics(s.p).front().blocks);
    SetHidden(s.p, Ids{"bad"}, true);
    CHECK(CheckPhysics(s.p).empty());
    sim();
    CHECK(ExportMjz(s.p, s.dir.path / "hidden.mjz", s.err));

    // The list is as long as the project's, also for the hidden ones.
    CHECK(MovingParts(s.p).size() == 2);
    CHECK(TouchRulesOf(s.p).size() == 2);
}

TEST_CASE("The brain neither reads nor controls hidden things") {
    Scene s;
    for (const auto& signal : SignalsOf(s.p, s.eye)) AddSignal(s.p, signal.source_id, signal.key);
    const auto with = WriteTorchCode(s.p, s.err);
    REQUIRE_MESSAGE(with, s.err);
    CHECK(WriteManifest(s.p, s.err)->find("Altimeter") != std::string::npos);
    const ProjectData trained = s.p;
    const size_t pins = s.p.blueprint.pins.size();

    SetHidden(s.p, Ids{s.eye, s.shelf}, true);
    const auto without = WriteTorchCode(s.p, s.err);
    REQUIRE_MESSAGE(without, s.err);
    CHECK(without->inputs == with->inputs - 1);
    CHECK(ChosenSignals(s.p).size() == ChosenSignals(trained).size() - 1);
    const auto manifest = WriteManifest(s.p, s.err);
    REQUIRE(manifest);
    CHECK(manifest->find("Altimeter") == std::string::npos);
    const auto pool = RobotPool::Create(s.p, 2, 1, s.err);
    REQUIRE_MESSAGE(pool, s.err);
    CHECK(pool->Inputs() == static_cast<size_t>(without->inputs));
    CHECK(s.p.blueprint.pins.size() == pins);  // its wires are back when it is shown again

    // The old brain expects it, and the reason is given.
    CHECK(NetworkMisfit(trained, s.p).find("it still reads") != std::string::npos);
    SetHidden(s.p, Ids{s.eye}, false);
    CHECK(NetworkMisfit(trained, s.p).empty());
    const auto texts = [](const ProjectData& a, const ProjectData& b) {
        Ids out;
        for (const auto& c : ChangesSince(a, b)) out.push_back(c.text);
        return out;
    };
    const std::string tree = s.p.obstacles[0].name, shelf = s.p.containers[0].name;
    CHECK(texts(trained, s.p) == Ids{"Hidden: " + tree, "Hidden: " + shelf});
    CHECK(texts(s.p, trained) == Ids{"Shown again: " + tree, "Shown again: " + shelf});
    CHECK(texts(s.p, s.p).empty());

    // One less engine is one less output, so the layers have to follow.
    SetHidden(s.p, Ids{s.p.engines[0].id}, true);
    CHECK(NetworkEngines(s.p).size() == 1);
    CHECK_FALSE(CheckGraph(s.p).issues.empty());
    SetHidden(s.p, Ids{s.p.engines[0].id}, false);
    SetHidden(s.p, Ids{s.p.triggers[1].id}, true);
    CHECK(CheckGraph(s.p).issues.front().text.find("needs a Goal Zone") != std::string::npos);
}

TEST_CASE("Preview runs without hidden things, and what comes after them in the lists stays right") {
    Scene s;
    const auto second = AddObstacle(s.p, ProxyShape::Box, {0, 7, 0});
    SetHidden(s.p, Ids{s.tree, s.p.engines[0].id}, true);
    studio::PreviewSession session;
    session.Start(s.p, 1);
    REQUIRE(session.Sim());
    CHECK(session.Project().obstacles.size() == 1);
    const auto poses = session.Poses();
    REQUIRE(poses.obstacles.size() == 1);
    CHECK(poses.obstacles[0].pos[1] == doctest::Approx(EntityFrame(s.p, second)->pos[1]));
    CHECK(poses.engine_power.size() == 2);
    session.Sim()->SetCommand(0, 100);  // the first engine that is left pushes to the side
    for (int i = 0; i < 30; ++i) session.Advance(1.0 / 60);
    const Vec3 moved = session.Sim()->PartPose(0).pos - poses.parts[0].pos;
    CHECK(std::abs(moved[1]) > 0.05f);
    CHECK(std::abs(moved[0]) < 0.01f);
    session.Watch(s.tree);
    for (int i = 0; i < 5; ++i) session.Advance(1.0 / 60);
    CHECK(session.History().empty());
}

TEST_CASE("The 3D view lets clicks through hidden and locked things, and shows no handles for them") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    ProjectData p;
    p.terrain_width = p.terrain_height = 65;
    p.terrain_heights.assign(65 * 65, 0.0f);
    const auto shelf = AddContainer(p, "");
    const auto box = AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    REQUIRE(MoveEntity(p, box, shelf));
    studio::Editor ed(p);
    studio::Viewport view(nullptr);
    const auto draw = [&] { view.EditFrame(ed); };
    ui.RunFrame(draw);
    view.camera.target = {0, 0, 1};
    view.camera.distance = 15;
    ui.RunFrame(draw);
    const auto click = [&] {
        ed.Select(studio::kSelectEnvironment);
        ui.ClickAt({450, 300}, draw);
        return ed.selected;
    };
    CHECK(click() == box);
    CHECK(ed.CanUseHandles());

    for (const auto& id : {box, shelf}) {
        SetHidden(ed.project, Ids{id}, true);
        ed.Changed();
        CHECK(click() == studio::kSelectTerrain);
        ed.Select(box);
        CHECK_FALSE(ed.CanUseHandles());
        ui.RunFrame(draw);
        SetHidden(ed.project, Ids{id}, false);
        ed.Changed();

        ed.locked = {id};
        CHECK(ed.IsLocked(box));
        CHECK(click() == studio::kSelectTerrain);
        ed.Select(box);
        CHECK_FALSE(ed.CanUseHandles());
        ed.locked.clear();
        CHECK(click() == box);
    }

    // The same in Preview.
    const ProjectData shown = WithoutHidden(ed.project);
    const auto preview = [&] { view.PreviewFrame(ed, shown, studio::EditPoses(shown)); };
    ed.locked = {box};
    ui.RunFrame(preview);
    ui.ClickAt({450, 300}, preview);
    CHECK(ed.selected == studio::kSelectTerrain);
    ed.locked.clear();
    ui.ClickAt({450, 300}, preview);
    CHECK(ed.selected == box);
}
