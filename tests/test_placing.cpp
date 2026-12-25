#include "core/placing.h"
#include "core/scene_compiler.h"
#include "core/simulation.h"
#include "studio/panels/content_browser.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/view/viewport.h"
#include "tests/robot_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

using namespace boron;
using namespace boron::studio;
using core::Direction;
using core::Vec3;
using core::operator-;

namespace {

void CheckNear(const Vec3& a, const Vec3& b, float within = 1e-3f) {
    CAPTURE(a[0]);
    CAPTURE(a[1]);
    CAPTURE(a[2]);
    CHECK(core::Length(a - b) < within);
}

// A box of 1 x 1 x 1 m, 1 m above flat ground, with a sensor and an engine of each kind.
struct Rig {
    core::ProjectData p;
    std::string body, sensor, thruster, arm, hinge, piston;

    Rig() {
        p.terrain_width = p.terrain_height = 65;
        p.terrain_heights.assign(65 * 65, 0.0f);
        body = tests::AddPart(p);
        p.robot_pose.pos = {0, 0, 1.5f};
        Shape(body, {0.5f, 0.5f, 0.5f});
        arm = tests::AddPart(p, body);
        Shape(arm, {0.4f, 0.1f, 0.1f});
        core::FindPart(p, arm)->transform.pos = {0, 2, 0};
        core::FindPart(p, arm)->proxy_center = {0.4f, 0, 0};
        sensor = core::AddSensor(p, core::SensorKind::RayFan, body);
        thruster = core::AddEngine(p, core::EngineKind::Thruster, body);
        hinge = core::AddEngine(p, core::EngineKind::Hinge, arm);
        piston = core::AddEngine(p, core::EngineKind::Piston, arm);
    }
    void Shape(const std::string& id, const Vec3& half) {
        auto& part = *core::FindPart(p, id);
        part.half_extents = half;
        part.proxy_center = {0, 0, 0};
    }
    Vec3 WorldDirection(const std::string& id) const { return core::operator*(core::EntityFrame(p, id)->rot, Vec3{1, 0, 0}); }
};

}  // namespace

TEST_CASE("Engines and sensors point along the robot's directions, however their part is turned") {
    Rig r;
    core::FindPart(r.p, r.body)->transform.rot_deg = {30, 20, 70};
    r.p.robot_pose.rot_deg = {0, 0, 90};
    for (const auto& id : {r.sensor, r.thruster, r.hinge}) {
        const Vec3 before = core::EntityFrame(r.p, id)->pos;
        for (int i = 0; i < 6; ++i) {
            const auto d = static_cast<Direction>(i);
            core::PointAlong(r.p, id, core::VectorOf(d));
            CHECK(core::DirectionOf(r.p, id) == d);
        }
        core::PointAlong(r.p, id, core::VectorOf(Direction::Forward));
        CheckNear(r.WorldDirection(id), {0, 1, 0});  // the robot faces +Y
        core::TurnAround(r.p, id);
        CHECK(core::DirectionOf(r.p, id) == Direction::Back);
        CheckNear(core::EntityFrame(r.p, id)->pos, before);
    }
    // A fan of rays stays level.
    for (const auto d : {Direction::Forward, Direction::Left, Direction::Back, Direction::Right}) {
        core::PointAlong(r.p, r.sensor, core::VectorOf(d));
        CheckNear(core::operator*(core::EntityFrame(r.p, r.sensor)->rot, Vec3{0, 0, 1}), {0, 0, 1});
    }
    core::PointAlong(r.p, "gone", {1, 0, 0});
    CHECK(core::AnglesOf(r.p, "gone").turn == 0);
}

TEST_CASE("Angles say where it points, and keep how a sensor is rolled") {
    Rig r;
    for (const auto& id : {r.sensor, r.thruster}) {
        for (const core::TurnTilt want : {core::TurnTilt{0, 0}, {45, 30}, {-120, -60}, {180, 0}, {10, 89}}) {
            core::SetAngles(r.p, id, want);
            CHECK(core::AnglesOf(r.p, id).turn == doctest::Approx(want.turn).epsilon(0.001));
            CHECK(core::AnglesOf(r.p, id).tilt == doctest::Approx(want.tilt).epsilon(0.001));
        }
        core::SetAngles(r.p, id, {90, 0});
        CHECK(core::DirectionOf(r.p, id) == Direction::Left);
        core::SetAngles(r.p, id, {0, 90});
        CHECK(core::DirectionOf(r.p, id) == Direction::Up);
        CHECK(core::AnglesOf(r.p, id).turn == 0);
    }
    r.p.sensors[0].rot_deg = {25, 0, 0};
    core::SetAngles(r.p, r.sensor, {40, 0});
    CHECK(r.p.sensors[0].rot_deg[0] == doctest::Approx(25).epsilon(0.01));
    CHECK(r.p.sensors[0].rot_deg[2] == doctest::Approx(40).epsilon(0.01));
}

TEST_CASE("Trying an engine moves what the physics would move") {
    Rig r;
    const auto still = EditPoses(r.p).parts;
    auto parts = still;
    core::MoveByEngine(r.p, r.thruster, 10, parts);
    core::MoveByEngine(r.p, "gone", 10, parts);
    CheckNear(parts[1].pos, still[1].pos);

    // The hinge turns around Y: its arm, which reaches forward, goes down.
    core::MoveByEngine(r.p, r.hinge, 90, parts);
    CheckNear(parts[0].pos, still[0].pos);
    CheckNear(parts[1].Apply({0.8f, 0, 0}), core::operator+(still[1].pos, Vec3{0, 0, -0.8f}));
    parts = still;
    core::MoveByEngine(r.p, r.piston, 0.1f, parts);
    CheckNear(parts[1].pos, core::operator+(still[1].pos, Vec3{0, 0, 0.1f}));

    // The same way round as MuJoCo.
    core::RemoveEntity(r.p, r.piston);
    r.p.sim.gravity = {0, 0, 0};
    r.p.engines.back().range_min = -170;
    r.p.engines.back().range_max = 170;
    std::string err;
    auto sim = core::Simulation::Create(r.p, core::Driver::Hand, err);
    REQUIRE_MESSAGE(sim, err);
    sim->SetCommand(1, 45);
    for (const double end = sim->Time() + 2; sim->Time() < end;) REQUIRE(sim->Step());
    const float angle = sim->Engine(1).position;
    REQUIRE(std::abs(angle) > 10);
    auto tried = EditPoses(r.p).parts;
    core::MoveByEngine(r.p, r.hinge, angle, tried);
    const auto between = [](const core::Rigid& a, const core::Rigid& b) { return core::Inverse(a) * b; };
    const core::Rigid real = between(sim->PartPose(0), sim->PartPose(1)), shown = between(tried[0], tried[1]);
    CheckNear(real.Apply({1, 0, 0}), shown.Apply({1, 0, 0}), 0.02f);
}

TEST_CASE("A ray finds the surface of a part and which way it faces") {
    Rig r;
    const auto poses = EditPoses(r.p);
    const auto hit = [&](const Ray& ray) { return RaycastPart(r.p, 0, poses.parts[0], ray, nullptr); };
    const Ray down{{0.2f, 0.1f, 9}, {0, 0, -1}}, side{{0.2f, 9, 1.4f}, {0, -1, 0}};
    CHECK(hit(down).distance == doctest::Approx(7));
    CheckNear(FromGlm(hit(down).normal), {0, 0, 1});
    CheckNear(FromGlm(hit(side).normal), {0, 1, 0});
    CHECK(hit({{3, 0, 9}, {0, 0, -1}}).distance < 0);

    auto& part = r.p.parts[0];
    for (const auto shape : {core::ProxyShape::Sphere, core::ProxyShape::Cylinder, core::ProxyShape::Capsule}) {
        part.shape = shape;
        CheckNear(FromGlm(hit({{0, 0, 9}, {0, 0, -1}}).normal), {0, 0, 1});
        CheckNear(FromGlm(hit({{0, 9, 1.5f}, {0, -1, 0}}).normal), {0, 1, 0});
    }
    part.shape = core::ProxyShape::Box;

    core::PlaceOnSurface(r.p, r.sensor, {0.2f, 0.1f, 2}, {0, 0, 1}, true);
    CheckNear(core::EntityFrame(r.p, r.sensor)->pos, {0.2f, 0.1f, 2});
    CHECK(core::DirectionOf(r.p, r.sensor) == Direction::Up);
    core::PlaceOnSurface(r.p, r.sensor, {0, 0.5f, 1.5f}, {0, 1, 0}, false);
    CHECK(core::DirectionOf(r.p, r.sensor) == Direction::Up);
}

TEST_CASE("The surface of an imported model faces the ray, also when it is turned and stretched") {
    GlbModel model;
    GlbNode node;
    GlbPrimitive triangle;
    for (const glm::vec3& at : {glm::vec3(0, 0, 0), glm::vec3(1, 0, 0), glm::vec3(0, 1, 1)}) triangle.mesh.vertices.push_back({at, {0, 0, 1}});
    triangle.mesh.indices = {0, 1, 2};
    node.primitives.push_back(triangle);
    model.nodes.push_back(node);
    const glm::mat4 place = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), {3, 0, 0}), 1.0f, glm::vec3(1, 0, 0)), {1, 2, 0.5f});
    const auto corner = [&](int i) { return glm::vec3(place * glm::vec4(triangle.mesh.vertices[static_cast<size_t>(i)].pos, 1)); };
    const glm::vec3 middle = (corner(0) + corner(1) + corner(2)) / 3.0f;
    const glm::vec3 real = glm::normalize(glm::cross(corner(1) - corner(0), corner(2) - corner(0)));
    glm::vec3 normal(0.0f);
    CHECK(RaycastModel(model, -1, glm::inverse(place), {middle + real * 5.0f, -real}, &normal) == doctest::Approx(5));
    CHECK(std::abs(glm::dot(glm::normalize(normal), real)) == doctest::Approx(1));
}

TEST_CASE("In Edit Mode a sensor sees the same as in the simulation") {
    Rig r;
    r.p.obstacles.clear();
    core::AddObstacle(r.p, core::ProxyShape::Box, {4, 0, 0});
    core::AddObstacle(r.p, core::ProxyShape::Cylinder, {3, 3, 0});
    r.p.triggers.clear();
    auto& s = r.p.sensors[0];
    s.num_rays = 24;
    s.fov_deg = 200;
    s.rot_deg = {0, 15, 0};
    s.noise_std = s.dropout = 0;
    s.max_range = 20;
    s.min_range = 0.2f;
    std::string err;
    auto sim = core::Simulation::Create(r.p, core::Driver::Hand, err);
    REQUIRE_MESSAGE(sim, err);
    r.p.robot_pose.pos = sim->PartPose(0).pos;  // it starts at the spawn point, not where it was built
    const core::Rigid start = core::EntityFrame(r.p, r.body).value();
    REQUIRE(core::Length(sim->PartPose(0).pos - start.pos) < 0.05f);
    const auto poses = EditPoses(r.p);
    const auto mounts = MountsOf(r.p, poses.parts);
    const auto at = std::find_if(mounts.begin(), mounts.end(), [&](const auto& m) { return m.id == r.sensor; });
    REQUIRE(at != mounts.end());
    const auto seen = LookAround(r.p, poses.parts, poses.obstacles, poses.triggers, *at);
    const auto& real = sim->Sensor(0);
    REQUIRE(seen.rays.size() == real.rays.size());
    int hits = 0;
    for (size_t i = 0; i < seen.rays.size(); ++i) {
        CAPTURE(i);
        CHECK(seen.rays[i].hit == real.rays[i].hit);
        CHECK(seen.rays[i].distance == doctest::Approx(real.rays[i].distance).epsilon(0.02));
        hits += seen.rays[i].hit;
    }
    CHECK(hits > 5);
    // Never more than can be drawn quickly.
    s.num_rays = 1000;
    CHECK(LookAround(r.p, poses.parts, poses.obstacles, poses.triggers, *at).rays.size() == kEditRays);
}

TEST_CASE("Likely mistakes in placing are found, and right places are not") {
    Rig r;
    const auto problems = [&] { return MountProblems(r.p, EditPoses(r.p).parts, nullptr); };
    CHECK(problems().contains(r.sensor));  // in the middle of the box
    CHECK(problems().size() == 1);
    StartOnSurface(r.p, r.sensor);
    CheckNear(r.p.sensors[0].pos, {0.5f, 0, 0});
    CHECK(problems().empty());
    core::TurnAround(r.p, r.sensor);  // now into the robot
    CHECK(problems().contains(r.sensor));
    core::PointAlong(r.p, r.sensor, {0, 1, 0});
    r.p.sensors[0].pos = {0.2f, 0.5f, 0};  // at the arm beside it
    CHECK(problems()[r.sensor].find(core::FindPart(r.p, r.arm)->name) != std::string::npos);
    core::PointAlong(r.p, r.sensor, {0, 0, 1});
    r.p.sensors[0].pos = {0, 0, 0.5f};
    r.p.engines[0].pos = {0, 0, 5};
    CHECK(problems().size() == 1);
    CHECK(problems().contains(r.thruster));
}

TEST_CASE("Put on Surface moves a sensor out where it looks, and a thruster to the nearer end") {
    Rig r;
    auto& s = r.p.sensors[0];
    s.pos = {0.1f, 0.2f, 0.3f};
    CHECK(PutOnSurface(r.p, r.sensor, nullptr));
    CheckNear(s.pos, {0.5f, 0.2f, 0.3f});  // along its own line, not through the middle
    CHECK_FALSE(PutOnSurface(r.p, r.sensor, nullptr));
    s.pos = {4, 0.2f, 0.3f};  // far in front
    CHECK(PutOnSurface(r.p, r.sensor, nullptr));
    CheckNear(s.pos, {0.5f, 0.2f, 0.3f});
    s.pos = {0, 9, 0};  // its line misses the part
    CHECK(PutOnSurface(r.p, r.sensor, nullptr));
    CheckNear(s.pos, {0.5f, 0, 0});
    CHECK(core::DirectionOf(r.p, r.sensor) == Direction::Forward);
    CHECK_FALSE(MountProblems(r.p, EditPoses(r.p).parts, nullptr).contains(r.sensor));

    r.p.engines[0].axis = {1, 0, 0};
    r.p.engines[0].pos = {-5, 0.1f, 0};  // pushes forward from behind
    CHECK(PutOnSurface(r.p, r.thruster, nullptr));
    CheckNear(r.p.engines[0].pos, {-0.5f, 0.1f, 0});
    CHECK_FALSE(PutOnSurface(r.p, "gone", nullptr));
}

TEST_CASE("Engines and sensors can be clicked, focused and dragged over their part") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    Rig r;
    Editor ed(r.p);
    Viewport view(nullptr);
    const auto draw = [&] { view.EditFrame(ed); };
    ui.RunFrame(draw);
    const auto look = [&] {
        view.camera.target = {0, 0, 1.5f};
        view.camera.distance = 8;
        view.camera.yaw = 0.6f;
        view.camera.pitch = 0.6f;
        ui.RunFrame(draw);
        ui.RunFrame(draw);
    };
    look();

    SUBCASE("every icon can be clicked, also in the same place") {
        for (const auto& id : {r.sensor, r.thruster, r.hinge, r.piston}) {
            ed.Select(kSelectTerrain);
            ui.RunFrame(draw);
            REQUIRE(view.IconAt(id));
            ui.ClickAt(*view.IconAt(id), draw);
            CHECK(ed.selected == id);
        }
        // The icon of what is selected lies clear of its handles, and can still be clicked.
        ui.RunFrame(draw);
        ui.ClickAt(*view.IconAt(r.sensor), draw);
        CHECK(ed.selected == r.sensor);
        ed.locked.insert(r.thruster);
        ed.Select(kSelectTerrain);
        ui.RunFrame(draw);
        ui.ClickAt(*view.IconAt(r.thruster), draw);
        CHECK(ed.selected != r.thruster);
        view.show_icons = false;
        ui.RunFrame(draw);
        CHECK_FALSE(view.IconAt(r.sensor));
    }
    SUBCASE("hidden ones have no icon") {
        core::SetHidden(ed.project, std::vector{r.sensor}, true);
        ed.Changed();
        ui.RunFrame(draw);
        CHECK_FALSE(view.IconAt(r.sensor));
        CHECK(view.IconAt(r.thruster));
    }
    SUBCASE("F moves close to it") {
        for (const auto& id : {r.sensor, r.hinge}) {
            look();
            ed.Select(id);
            ed.focus_view = true;
            for (int i = 0; i < 30; ++i) ui.RunFrame(draw);
            CheckNear(FromGlm(view.camera.target), core::EntityFrame(ed.project, id)->pos);
            CHECK(view.camera.distance < 5);
            CHECK(view.camera.yaw == doctest::Approx(0.6f));  // from the same side
        }
    }
    SUBCASE("dragging sticks to the surface") {
        ImGuiIO& io = ImGui::GetIO();
        const auto drag = [&](ImVec2 to) {
            const ImVec2 from = *view.IconAt(r.sensor);
            io.AddMousePosEvent(from.x, from.y);
            ui.RunFrame(draw);
            io.AddMouseButtonEvent(0, true);
            ui.RunFrame(draw);
            for (const float t : {0.3f, 0.7f, 1.0f, 1.0f}) {
                io.AddMousePosEvent(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
                ui.RunFrame(draw);
            }
            io.AddMouseButtonEvent(0, false);
            ui.RunFrame(draw);
            ui.RunFrame(draw);
        };
        // The middle of the view is the middle of the box, so the ray ends on one of its sides.
        const uint64_t before = ed.Revision();
        CHECK(ed.mount_problems.contains(r.sensor));
        drag({450, 300});
        CHECK(ed.Revision() > before);
        const Vec3 at = ed.project.sensors[0].pos;
        CHECK(std::max({std::abs(at[0]), std::abs(at[1]), std::abs(at[2])}) == doctest::Approx(0.5f));
        CHECK(core::DirectionOf(ed.project, r.sensor));  // straight out of that side
        CheckNear(core::PointsAlong(ed.project, r.sensor), core::VectorOf(*core::DirectionOf(ed.project, r.sensor)));
        CHECK(ed.mount_problems.empty());

        // Beside its part it stays on the edge it came to, and with Shift it keeps its direction.
        const auto facing = core::DirectionOf(ed.project, r.sensor);
        io.AddKeyEvent(ImGuiMod_Shift, true);
        drag({450, 300});
        io.AddKeyEvent(ImGuiMod_Shift, false);
        ui.RunFrame(draw);
        CHECK(core::DirectionOf(ed.project, r.sensor) == facing);
        ed.locked.insert(r.sensor);
        const uint64_t locked = ed.Revision();
        drag({470, 320});
        CHECK(ed.Revision() == locked);
    }
    SUBCASE("a sensor or thruster can be dragged onto another part") {
        ImGuiIO& io = ImGui::GetIO();
        // Straight from above, so that every part can be reached.
        view.camera.pitch = 1.5f;
        view.camera.yaw = 0;
        view.camera.distance = 9;
        core::AddSensor(ed.project, core::SensorKind::Altimeter, r.body);
        ed.Changed();
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        const auto on_screen = [&](const Vec3& at) {
            const glm::vec4 clip = view.camera.Projection(1.5f) * view.camera.View() * glm::vec4(ToGlm(at), 1);
            return ImVec2((clip.x / clip.w * 0.5f + 0.5f) * 900, (0.5f - clip.y / clip.w * 0.5f) * 600);
        };
        const auto press = [&](const std::string& id) {
            const ImVec2 from = *view.IconAt(id);
            io.AddMousePosEvent(from.x, from.y);
            ui.RunFrame(draw);
            io.AddMouseButtonEvent(0, true);
            ui.RunFrame(draw);
            REQUIRE(ed.selected == id);
        };
        const auto to = [&](const std::string& part) {
            const Vec3 middle = core::EntityFrame(ed.project, part)->Apply(core::FindPart(ed.project, part)->proxy_center);
            const ImVec2 at = on_screen(middle);
            for (int i = 0; i < 2; ++i) {
                io.AddMousePosEvent(at.x + static_cast<float>(i), at.y);
                ui.RunFrame(draw);
            }
        };
        const auto release = [&] {
            io.AddMouseButtonEvent(0, false);
            ui.RunFrame(draw);
            ui.RunFrame(draw);
        };
        const auto order = core::ChildrenOf(ed.project, r.body);
        for (const auto& id : {r.sensor, r.thruster}) {
            const std::string name = id == r.sensor ? ed.project.sensors[0].name : ed.project.engines[0].name;
            press(id);
            to(r.arm);
            CHECK(core::ParentOf(ed.project, id) == r.arm);
            CHECK(core::DirectionOf(ed.project, id) == Direction::Up);
            CHECK(core::EntityFrame(ed.project, id)->pos[2] == doctest::Approx(1.6f).epsilon(0.01));  // on top of the arm
            to(r.body);  // on its way back it takes its old place again
            CHECK(core::ChildrenOf(ed.project, r.body) == order);
            to(r.arm);
            release();
            CHECK(core::ParentOf(ed.project, id) == r.arm);
            CHECK((id == r.sensor ? ed.project.sensors[0].name : ed.project.engines[0].name) == name);
            press(id);
            to(r.body);
            release();
            CHECK(core::ParentOf(ed.project, id) == r.body);
            // As it was, for the next one.
            ed.project = r.p;
            core::AddSensor(ed.project, core::SensorKind::Altimeter, r.body);
            ed.Changed();
            ui.RunFrame(draw);
            ui.RunFrame(draw);
        }
        // A hinge moves the part it is on, so it stays there.
        press(r.hinge);
        to(r.body);
        release();
        CHECK(core::ParentOf(ed.project, r.hinge) == r.arm);
        // Nothing goes onto a locked part.
        ed.locked.insert(r.arm);
        press(r.sensor);
        to(r.arm);
        release();
        CHECK(core::ParentOf(ed.project, r.sensor) == r.body);
    }
    SUBCASE("its mirrored partner goes to the other side") {
        ImGuiIO& io = ImGui::GetIO();
        view.camera.pitch = 1.5f;
        view.camera.yaw = 0;
        view.camera.distance = 12;
        const std::string left = r.arm, right = core::MirrorEntity(ed.project, r.arm, 1);
        ed.project.sensors[0].pos = {0, 0.2f, 0};
        const std::string twin = core::MirrorEntity(ed.project, r.sensor, 1);
        REQUIRE(!right.empty());
        REQUIRE(!twin.empty());
        REQUIRE(core::ParentOf(ed.project, twin) == r.body);
        ed.Changed();
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        const ImVec2 from = *view.IconAt(r.sensor);
        const glm::vec4 clip = view.camera.Projection(1.5f) * view.camera.View() * glm::vec4(ToGlm(core::EntityFrame(ed.project, left)->Apply({0.4f, 0, 0})), 1);
        const ImVec2 at((clip.x / clip.w * 0.5f + 0.5f) * 900, (0.5f - clip.y / clip.w * 0.5f) * 600);
        io.AddMousePosEvent(from.x, from.y);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(0, true);
        ui.RunFrame(draw);
        io.AddMousePosEvent(at.x, at.y);
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(0, false);
        ui.RunFrame(draw);
        CHECK(core::ParentOf(ed.project, r.sensor) == left);
        CHECK(core::ParentOf(ed.project, twin) == right);
        const Vec3 a = core::EntityFrame(ed.project, r.sensor)->pos, b = core::EntityFrame(ed.project, twin)->pos;
        CheckNear(b, {a[0], -a[1], a[2]});
    }
    SUBCASE("trying an engine changes nothing in the project") {
        ed.Select(r.hinge);
        ui.RunFrame(draw);
        const uint64_t before = ed.Revision();
        ed.Try(30);
        CHECK(ed.Tried() == 30);
        ui.RunFrame(draw);
        CHECK(ed.Revision() == before);
        ed.Changed();
        CHECK(ed.Tried() == 0);
        ed.Try(30);
        ed.Select(r.piston);
        CHECK(ed.Tried() == 0);
    }
}

TEST_CASE("A new sensor starts on the surface it looks out of") {
    Rig r;
    Editor ed(r.p);
    ed.Select(r.body);
    int altimeter = -1;
    for (int i = 0; i < 40 && altimeter < 0; ++i) {
        if (AssetKind({i, {}}) != core::EntityKind::Sensor) continue;
        const size_t before = ed.project.sensors.size();
        ed.Select(r.body);
        AddAsset(ed, {i, {}});
        REQUIRE(ed.project.sensors.size() == before + 1);
        const auto& s = ed.project.sensors.back();
        if (s.kind == core::SensorKind::Altimeter) altimeter = i;
        CheckNear(s.pos, s.kind == core::SensorKind::Altimeter ? Vec3{0, 0, -0.5f} : Vec3{0.5f, 0, 0});
    }
    CHECK(altimeter >= 0);
}
