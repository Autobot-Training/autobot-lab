#include "studio/serializer.h"
#include "studio/view/viewport.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

using namespace boron;
using namespace boron::studio;

TEST_CASE("Rays hit each proxy shape at the expected distance") {
    const Ray down{{0, 0, 10}, {0, 0, -1}};
    const glm::mat4 id(1.0f);
    CHECK(RaycastShape(core::ProxyShape::Box, {1, 1, 2}, id, down) == doctest::Approx(8));
    CHECK(RaycastShape(core::ProxyShape::Sphere, {1.5f, 0, 0}, id, down) == doctest::Approx(8.5));
    CHECK(RaycastShape(core::ProxyShape::Cylinder, {1, 1, 2}, id, down) == doctest::Approx(8));
    CHECK(RaycastShape(core::ProxyShape::Capsule, {1, 1, 2}, id, down) == doctest::Approx(7));
    CHECK(RaycastShape(core::ProxyShape::Box, {1, 1, 1}, id, {{5, 0, 10}, {0, 0, -1}}) < 0);
}

TEST_CASE("Terrain raycast, camera rays and picking agree with the scene") {
    core::ProjectData p;
    p.terrain_width = p.terrain_height = 11;
    p.terrain_heights.assign(121, 2.0f);
    CHECK(TerrainHeightAt(p, 0.3f, -1.7f) == doctest::Approx(2));
    CHECK(RaycastTerrain(p, {{0, 0, 10}, {0, 0, -1}}) == doctest::Approx(8).epsilon(0.001));
    CHECK(RaycastTerrain(p, {{50, 0, 10}, {0, 0, -1}}) < 0);

    const auto id = core::AddObstacle(p, core::ProxyShape::Box, {0, 0, 2});
    OrbitCamera cam;
    cam.target = {0, 0, 3};
    cam.distance = 12;
    const Ray center = cam.RayAt({0, 0}, 1.5f);
    CHECK(glm::length(glm::cross(center.dir, glm::normalize(cam.target - center.origin))) < 1e-3f);
    CHECK(Viewport::Pick(p, EditPoses(p), center) == id);
    CHECK(Viewport::Pick(p, EditPoses(p), cam.RayAt({0.95f, 0.95f}, 1.5f)).empty());
}

TEST_CASE("Viewport mouse input selects, places, orbits, pans and zooms") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    core::ProjectData p;
    p.terrain_width = p.terrain_height = 65;
    p.terrain_heights.assign(65 * 65, 0.0f);
    const auto box = core::AddObstacle(p, core::ProxyShape::Box, {0, 0, 0});
    Editor ed(p);
    Viewport view(nullptr);
    const auto draw = [&] { view.EditFrame(ed); };
    ui.RunFrame(draw);  // the first frame picks a starting camera
    view.camera.target = {0, 0, 1};
    view.camera.distance = 15;
    ui.RunFrame(draw);

    ui.ClickAt({450, 300}, draw);
    CHECK(ed.selected == box);
    ui.ClickAt({450, 580}, draw);
    CHECK(ed.selected == kSelectTerrain);

    // With Shift or Cmd/Ctrl a click adds to the selection or takes out, and a miss changes nothing.
    ImGui::GetIO().ConfigMacOSXBehaviors = false;
    const auto far = core::AddObstacle(ed.project, core::ProxyShape::Box, {20, 20, 0});
    ed.Select(far);
    for (const ImGuiKey mod : {ImGuiMod_Shift, ImGuiMod_Ctrl}) {
        ImGui::GetIO().AddKeyEvent(mod, true);
        ui.ClickAt({450, 300}, draw);
        CHECK(ed.Selection() == std::vector<std::string>{far, box});
        ui.ClickAt({450, 580}, draw);
        CHECK(ed.Selection().size() == 2);
        ed.Select(far);
        ImGui::GetIO().AddKeyEvent(mod, false);
        ui.RunFrame(draw);
    }
    // Focus frames all of them.
    ed.SelectSeveral({box}, far);
    ed.focus_view = true;
    for (int i = 0; i < 120; ++i) ui.RunFrame(draw);
    CHECK(view.camera.target.x == doctest::Approx(10).epsilon(0.05));
    CHECK(view.camera.distance > 40);
    core::RemoveEntity(ed.project, far);
    ed.Select(kSelectTerrain);
    view.camera.target = {0, 0, 1};
    view.camera.distance = 15;
    ui.RunFrame(draw);

    ed.tool = EditTool::PlaceTree;
    ui.ClickAt({300, 450}, draw);
    CHECK(ed.project.obstacles.size() == 2);
    ed.tool = EditTool::Trigger;
    ui.ClickAt({600, 450}, draw);
    CHECK(ed.project.triggers.size() == 1);
    ed.tool = EditTool::Move;

    ImGuiIO& io = ImGui::GetIO();
    const auto drag = [&](int button) {
        io.AddMousePosEvent(450, 300);
        io.AddMouseButtonEvent(button, true);
        ui.RunFrame(draw);
        io.AddMousePosEvent(520, 340);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(button, false);
        ui.RunFrame(draw);
    };
    OrbitCamera before = view.camera;
    drag(ImGuiMouseButton_Right);
    CHECK(view.camera.yaw != before.yaw);
    CHECK(view.camera.pitch != before.pitch);
    CHECK(view.camera.target == before.target);
    before = view.camera;
    drag(ImGuiMouseButton_Middle);
    CHECK(view.camera.target != before.target);
    CHECK(view.camera.yaw == before.yaw);
    before = view.camera;
    io.AddMouseWheelEvent(0, 1);
    ui.RunFrame(draw);
    CHECK(view.camera.distance < before.distance);

    ed.selected = box;
    io.AddKeyEvent(ImGuiKey_F, true);
    ui.RunFrame(draw);
    // F glides there, getting closer every frame, and arrives within the set time.
    const auto off = [&] { return glm::length(view.camera.target - glm::vec3(0, 0, 1)); };
    const float start = off();
    ui.RunFrame(draw);
    CHECK(off() < start);
    CHECK(off() > 0.01f);
    for (int i = 0; i < 16; ++i) ui.RunFrame(draw);
    CHECK(off() < 1e-4f);

    // Taking the camera part way stops the glide where it is.
    view.camera.target = {20, 0, 1};
    io.AddKeyEvent(ImGuiKey_F, false);
    ui.RunFrame(draw);
    io.AddKeyEvent(ImGuiKey_F, true);
    for (int i = 0; i < 3; ++i) ui.RunFrame(draw);
    drag(ImGuiMouseButton_Right);
    const float stopped = off();
    CHECK(stopped > 0.01f);
    for (int i = 0; i < 20; ++i) ui.RunFrame(draw);
    CHECK(off() == stopped);
}

TEST_CASE("A camera glide turns the short way round") {
    OrbitCamera from, to;
    from.yaw = 3.0f + 4 * glm::pi<float>();
    to.yaw = -3.0f;
    CameraGlide glide;
    glide.Start(from, to);
    OrbitCamera cam = from;
    glide.Step(cam, 0.05f);
    CHECK(std::abs(cam.yaw - to.yaw) < 0.3f);
    glide.Step(cam, 1.0f);
    CHECK(cam.yaw == to.yaw);
    CHECK(!glide.Active());
}

TEST_CASE("The ground is drawn again after a moment without one") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    core::ProjectData p;
    p.terrain_width = p.terrain_height = 65;
    p.terrain_heights.assign(65 * 65, 0.0f);
    Editor ed(p);
    Viewport view(nullptr);
    ui.RunFrame([&] { view.WatchFrame(p, uint64_t{1} << 63, EditPoses(p), 0); });
    CHECK(view.ShowsTerrainOf(p));
    const core::ProjectData empty;
    ui.RunFrame([&] { view.PreviewFrame(ed, empty, {}); });
    ui.RunFrame([&] { view.PreviewFrame(ed, p, EditPoses(p)); });  // the project itself has not changed
    CHECK(view.ShowsTerrainOf(p));
}
