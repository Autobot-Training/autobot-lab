#include "core/process.h"
#include "core/training.h"
#include "core/graph.h"
#include "studio/panels/touch_rules_panel.h"
#include "studio/panels/device_panel.h"
#include "studio/serializer.h"
#include "studio/panels/content_browser.h"
#include "studio/panels/blueprint_panel.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/panels/scene_panels.h"
#include "studio/workspace.h"
#include "tests/hierarchy_helpers.h"
#include "tests/ui_test_harness.h"

#include <SDL3/SDL_timer.h>
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>

using namespace boron;

namespace {
core::ProjectData MakeProject(const std::filesystem::path& dir) {
    core::ProjectData p;
    std::string err;
    REQUIRE(studio::CreateNewProjectOnDisk(dir, "Test", core::ProjectTemplateKind::StarterRcPlane, 2, p, err));
    // The tests click on rows and wire the blueprint themselves: five trees in no group, and nothing connected yet.
    p.containers.clear();
    std::erase_if(p.obstacles, [](const auto& o) { return o.id.starts_with("obs_crown"); });
    for (auto& o : p.obstacles) o.parent_id.clear();
    p.blueprint = {};
    core::SetUpRobotNodes(p);
    return p;
}
std::filesystem::path TempPath() {
    return std::filesystem::temp_directory_path() /
        ("boron_ws_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
}
}  // namespace

TEST_CASE("Editor merges held edits into one undo step and tracks unsaved changes") {
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    CHECK(!ed.Dirty());
    ed.project.sim.brain_hz = 40;
    ed.Changed();
    ed.TickHistory(true);
    ed.project.sim.brain_hz = 25;
    ed.Changed();
    ed.TickHistory(false);
    CHECK(ed.Dirty());
    ed.Undo();
    CHECK(ed.project.sim.brain_hz == 50);
    CHECK(!ed.CanUndo());
    ed.Redo();
    CHECK(ed.project.sim.brain_hz == 25);
    CHECK(ed.Save());
    CHECK(!ed.Dirty());

    core::ProjectData back;
    std::string err;
    REQUIRE(studio::LoadProjectFromDisk(dir, back, err));
    CHECK(back.sim.brain_hz == 25);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Workspace renders every view and guards unsaved changes on exit") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    const auto draw = [&] { ws.Render(nullptr, "headless"); };

    for (const auto view : {studio::WorkspaceView::Scene, studio::WorkspaceView::Blueprint}) {
        ws.State().view = view;
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
    }
    CHECK(ui.TotalRenderedVertices() > 500);

    ws.State().view = studio::WorkspaceView::Scene;
    ws.OpenExportModal();
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);
    CHECK(ws.ExportModalOpen());
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));

    using Exit = studio::StudioWorkspace::Exit;
    ws.State().Changed();
    ws.RequestExit(Exit::ToHub);
    CHECK(ws.AskingToSave());
    CHECK(ws.ExitRequested() == Exit::None);
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);
    CHECK(!ws.ExportModalOpen());  // the prompt replaces the export window
    ws.State().Save();
    ws.RequestExit(Exit::ToHub);
    CHECK(ws.ExitRequested() == Exit::ToHub);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Every asset can be added, inspected, deleted and undone") {
    studio::DevicePanel device(TempPath());
    tests::HeadlessUiHarness ui(ImVec2(400, 2000));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    core::RemoveEntity(ed.project, core::kRobotId);
    for (const int kind : {7, 10, 14}) {  // an engine, a sensor, the Robot
        ed.Select(studio::kSelectEnvironment);
        studio::AddAsset(ed, {kind, {}});
    }
    CHECK(ed.project.engines.empty());  // no robot yet
    CHECK(ed.project.sensors.empty());
    CHECK(ed.selected == studio::kSelectRobot);
    ed.TickHistory(false);
    ed.Undo();
    REQUIRE(ed.project.engines.size() == 5);
    for (int kind = 0; kind < 17; ++kind) {
        if (kind == 14) continue;  // the Robot, which is there already
        const std::string before = ed.selected;
        ed.Select(studio::kSelectEnvironment);
        studio::AddAsset(ed, {kind, {}});
        CHECK(ed.selected != before);
        ui.RunFrame([&] { studio::RenderDetailsPanel(ed); });
        ui.RunFrame([&] { studio::RenderHierarchyPanel(ed); });
        ed.TickHistory(false);
    }
    CHECK(ed.project.obstacles.size() == 8);
    CHECK(ed.project.engines.size() == 8);
    CHECK(ed.project.sensors.size() == 8);
    const uint64_t rev = ed.Revision();
    ui.RunFrame([&] { studio::RenderSettingsPanel(ed, device); });
    CHECK(ed.Revision() == rev);  // drawing alone must not mark the project changed
    studio::DeleteSelected(ed);
    CHECK(ed.project.sensors.size() == 7);
    ed.TickHistory(false);
    ed.Undo();
    CHECK(ed.project.sensors.size() == 8);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Hierarchy rows can be dragged, collapsed and added to") {
    tests::HeadlessUiHarness ui(ImVec2(300, 2000));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    auto& p = ed.project;
    const auto draw = [&] { studio::RenderHierarchyPanel(ed); };
    auto& io = ImGui::GetIO();

    p.triggers.clear();
    p.obstacles.clear();
    p.containers.clear();
    const auto a = core::AddObstacle(p, core::ProxyShape::Box, {1, 0, 0});
    const auto b = core::AddObstacle(p, core::ProxyShape::Box, {2, 0, 0});
    ed.selected = studio::kSelectEnvironment;
    studio::AddAsset(ed, {6, {}});  // the Container tile
    const std::string box = ed.selected;
    REQUIRE(p.containers.size() == 1);
    ed.TickHistory(false);

    // Rows: 0 Environment, 1 Terrain, then a, b, box.
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    const float top = tests::TreeTop();
    const auto row = [&](int i, float f = 0.5f) { return ImVec2(150, top + static_cast<float>(i) * 28 + 27 * f); };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ui.RunFrame(draw);
        io.AddMousePosEvent(from.x + 20, from.y);
        ui.RunFrame(draw);
        for (int i = 0; i < 2; ++i) {
            io.AddMousePosEvent(to.x, to.y);
            ui.RunFrame(draw);
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        ed.TickHistory(false);
    };
    using Ids = std::vector<std::string>;
    drag(row(3), row(2, 0.1f));  // b above a
    CHECK(core::ChildrenOf(p, "") == Ids{b, a, box});
    drag(row(2), row(4));  // b into the container
    CHECK(core::ChildrenOf(p, "") == Ids{a, box});
    CHECK(core::ChildrenOf(p, box) == Ids{b});
    CHECK(ed.selected == b);
    drag(row(2), row(4, 0.9f));  // a below b, inside the container
    CHECK(core::ChildrenOf(p, box) == Ids{b, a});
    ed.Undo();
    CHECK(core::ChildrenOf(p, "") == Ids{a, box});
    ed.Redo();

    // Rows now: 0 Environment, 1 Terrain, 2 box, 3 b, 4 a. The arrow hides the children.
    ui.RunFrame(draw);
    const ImVec2 arrow(8 + 8 + 20 + 1, row(2).y);
    ui.ClickAt(arrow, draw);
    CHECK(ed.collapsed.contains(box));
    ed.selected = studio::kSelectTerrain;
    ui.RunFrame(draw);
    CHECK(ed.collapsed.contains(box));
    ed.selected = a;  // selecting something hidden opens it again
    ui.RunFrame(draw);
    CHECK(!ed.collapsed.contains(box));

    // Dropped on the robot (row 5), a becomes a part. Its first child row is the old fuselage.
    const size_t parts = p.parts.size();
    drag(row(4), row(5));
    CHECK(core::ChildrenOf(p, box) == Ids{b});
    CHECK(p.parts.size() == parts + 1);
    CHECK(core::ParentOf(p, a) == core::kRobotId);

    // Taking out something that carries engines asks first. Rows: 3 b, 4 robot, 5 fuselage.
    const std::string body = core::ChildrenOf(p, core::kRobotId).front();
    const size_t engines = p.engines.size();
    REQUIRE(!core::MountsWithin(p, body).empty());
    drag(row(5), row(0));
    CHECK(ed.pending_move);
    CHECK(core::InRobot(p, body));
    CHECK(p.engines.size() == engines);
    const auto prompt = [&] { studio::RenderMovePrompt(ed); };
    ui.RunFrame(prompt);
    ui.RunFrame(prompt);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
    io.AddKeyEvent(ImGuiKey_Escape, true);
    for (int i = 0; i < 3; ++i) ui.RunFrame(prompt);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    ed.pending_move.reset();
    ui.RunFrame(draw);
    CHECK(core::InRobot(p, body));

    // An asset dropped on a robot row joins the robot there.
    studio::PlaceAsset(ed, {1, {}}, {body, {}, {}});
    CHECK(core::ParentOf(p, ed.selected) == body);
    CHECK(core::EntityFrame(p, ed.selected)->pos == core::EntityFrame(p, body)->pos);
    CHECK(!core::FindPart(p, ed.selected)->parent_id.empty());

    // A double-clicked tile lands under the selected part.
    const std::string part = p.parts.back().id;
    ed.selected = part;
    studio::AddAsset(ed, {8, {}});
    CHECK(p.engines.back().kind == core::EngineKind::Hinge);
    CHECK(p.engines.back().part_id == part);
    CHECK(core::ChildrenOf(p, part).back() == p.engines.back().id);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Right-click > Rename edits a hierarchy name in place") {
    tests::HeadlessUiHarness ui(ImVec2(300, 2000));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    auto& p = ed.project;
    const auto draw = [&] { studio::RenderHierarchyPanel(ed); };
    auto& io = ImGui::GetIO();
    p.triggers.clear();
    p.obstacles.clear();
    const auto box = core::AddObstacle(p, core::ProxyShape::Box, {1, 0, 0});
    const auto other = core::AddObstacle(p, core::ProxyShape::Box, {2, 0, 0});
    const std::string other_name = p.obstacles[1].name;
    ed.Changed();
    ed.TickHistory(false);
    ui.RunFrame(draw);

    // Rows: 0 Environment, 1 Terrain, 2 box, 3 other, 4 robot.
    const float top = tests::TreeTop();
    const auto start = [&](int row) {
        io.AddMousePosEvent(150, top + static_cast<float>(row) * 28 + 13);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        ui.RunFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        for (int i = 0; i < 3; ++i) ui.RunFrame(draw);
        REQUIRE(!ImGui::GetCurrentContext()->OpenPopupStack.empty());
        const ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        const float line = ImGui::GetTextLineHeight();
        // Add and Focus come before Rename.
        ui.ClickAt({menu->Pos.x + 20, menu->Pos.y + studio::ui::tokens::SpaceSm + line * 0.5f + 2 * (line + studio::ui::tokens::SpaceSm)}, draw);
        for (int i = 0; i < 3; ++i) ui.RunFrame(draw);
        REQUIRE(io.WantTextInput);
    };
    const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        ui.RunFrame(draw);
        io.AddKeyEvent(key, false);
        for (int i = 0; i < 3; ++i) ui.RunFrame(draw);
    };

    start(2);
    CHECK(ed.renaming == box);
    io.AddInputCharactersUTF8("  Gate A ");
    ui.RunFrame(draw);
    press(ImGuiKey_Enter);
    CHECK(p.obstacles[0].name == "Gate A");
    CHECK(ed.renaming.empty());
    CHECK(ed.Dirty());
    ed.TickHistory(false);
    ed.Undo();
    CHECK(p.obstacles[0].name != "Gate A");

    start(3);
    io.AddInputCharactersUTF8("nope");
    ui.RunFrame(draw);
    press(ImGuiKey_Escape);
    CHECK(p.obstacles[1].name == other_name);
    CHECK(ed.renaming.empty());

    start(4);  // clicking elsewhere keeps what was typed
    io.AddInputCharactersUTF8("Rover Two");
    ui.RunFrame(draw);
    ui.ClickAt({150, top + 13}, draw);
    ui.RunFrame(draw);
    CHECK(p.robot_name == "Rover Two");
    CHECK(!core::RenameEntity(p, other, "   "));
    std::filesystem::remove_all(dir);
}

TEST_CASE("Double-clicked assets go under the selected row, one after the other") {
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    auto& p = ed.project;
    core::RemoveEntity(p, core::kRobotId);
    using Ids = std::vector<std::string>;
    const auto add = [&](int kind) {
        studio::AddAsset(ed, {kind, {}});
        return ed.selected;
    };
    const auto parent = [&](const std::string& id) { return core::ParentOf(p, id); };

    // Nothing selected: everything goes to the top, even right after another object.
    for (const char* none : {studio::kSelectEnvironment, studio::kSelectTerrain}) {
        ed.Select(none);
        CHECK(parent(add(1)).empty());
        CHECK(parent(add(0)).empty());
        CHECK(parent(add(4)).empty());
    }

    // A new robot is filled right away. Objects go side by side in it, engines on the object just added.
    REQUIRE(add(14) == core::kRobotId);
    const auto body = add(1), wheel = add(0);
    CHECK(core::ChildrenOf(p, core::kRobotId) == Ids{body, wheel});
    const auto hinge = add(8), eye = add(10);
    CHECK(parent(hinge) == wheel);
    CHECK(parent(eye) == wheel);
    const auto third = add(2);
    CHECK(parent(third) == core::kRobotId);
    CHECK(core::EntityFrame(p, third)->pos == core::EntityFrame(p, core::kRobotId)->pos);
    CHECK(parent(add(5)).empty());  // a trigger cannot be in the robot

    // The user picks a row: that row gets the next things, even if it is the one just added.
    ed.Select(third);
    const auto bolt = add(1);
    CHECK(parent(bolt) == third);
    CHECK(parent(add(1)) == third);

    // Containers are filled, but do not end up inside each other.
    ed.Select(studio::kSelectEnvironment);
    const auto c1 = add(6), c2 = add(6);
    CHECK(parent(c1).empty());
    CHECK(parent(c2).empty());
    const auto tree = add(0);
    CHECK(parent(tree) == c2);
    CHECK(parent(add(3)) == c2);
    ed.Select(c1);
    CHECK(parent(add(6)) == c1);

    // In the 3D view it stays where it was dropped, and never hangs below a selected object.
    ed.Select(tree);
    studio::DropAssetInView(ed, {1, {}}, {7, 8, 0});
    CHECK(parent(ed.selected).empty());
    CHECK(core::EntityFrame(p, ed.selected)->pos == core::Vec3{7, 8, 1});
    ed.Select(c1);
    studio::DropAssetInView(ed, {1, {}}, {3, 4, 0});
    CHECK(parent(ed.selected) == c1);
    CHECK(core::EntityFrame(p, ed.selected)->pos == core::Vec3{3, 4, 1});
    std::filesystem::remove_all(dir);
}

TEST_CASE("Assets are dragged with the mouse from the Content Browser into the hierarchy") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    auto& ed = ws.State();
    auto& p = ed.project;
    auto& io = ImGui::GetIO();
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    p.triggers.clear();
    p.obstacles.clear();
    core::RemoveEntity(p, core::kRobotId);
    ed.Select(studio::kSelectEnvironment);
    ui.RunRootFrame(draw);

    const ImVec2 tile(461, 740);  // the only one left after searching
    const auto show = [&](const char* name) {
        ws.Browser().SetSearch(name);
        REQUIRE(ws.Browser().VisibleItems().size() == 1);
        for (int i = 0; i < 2; ++i) ui.RunRootFrame(draw);
    };
    const auto row = [&](int i, float f = 0.5f) { return ImVec2(150, tests::TreeTop() + static_cast<float>(i) * 28 + 27 * f); };
    const auto drag = [&](ImVec2 to) {
        for (int i = 0; i < 40; ++i) ui.RunRootFrame(draw);  // else it counts as a double-click
        io.AddMousePosEvent(tile.x, tile.y);
        ui.RunRootFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ui.RunRootFrame(draw);
        io.AddMousePosEvent(tile.x - 30, tile.y);
        ui.RunRootFrame(draw);
        io.AddMousePosEvent(to.x, to.y);
        for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
        return ed.selected;
    };
    const auto twice = [&] {
        for (int i = 0; i < 2; ++i) ui.ClickAtRoot(tile, draw);
        for (int i = 0; i < 40; ++i) ui.RunRootFrame(draw);  // not a third click
        return ed.selected;
    };
    using Ids = std::vector<std::string>;

    // Rows: 0 Environment, 1 Terrain.
    show("Box_Proxy");
    const auto a = drag(row(0));
    CHECK(core::ChildrenOf(p, "") == Ids{a});
    const auto b = drag(row(2, 0.1f));  // above a
    CHECK(core::ChildrenOf(p, "") == Ids{b, a});
    const auto c = drag(row(2));  // inside b
    CHECK(core::ChildrenOf(p, b) == Ids{c});
    const auto d = drag(ImVec2(150, 700));  // the empty space
    CHECK(core::ChildrenOf(p, "") == Ids{b, a, d});

    // The robot has one place, wherever it is dropped. Rows: 2 b, 3 c, 4 a, 5 d, 6 robot.
    show("Robot");
    CHECK(drag(row(3)) == core::kRobotId);
    REQUIRE(p.has_robot);
    show("Cylinder_Proxy");
    const auto body = drag(row(6));
    CHECK(core::ChildrenOf(p, core::kRobotId) == Ids{body});

    // Row 7 is the body now. Engines only fit there.
    show("Hinge_Engine");
    drag(row(2));
    CHECK(p.engines.empty());
    drag(row(7));
    REQUIRE(p.engines.size() == 1);
    CHECK(p.engines[0].part_id == body);
    show("Kill_Zone");
    drag(row(6));
    CHECK(p.triggers.empty());

    // Click a row, then double-click a tile.
    show("Box_Proxy");
    ui.ClickAtRoot(row(6), draw);
    REQUIRE(ed.selected == core::kRobotId);
    const auto second = twice();
    CHECK(core::ChildrenOf(p, core::kRobotId) == Ids{body, second});
    const auto fourth = twice();  // beside the last one, not inside it
    CHECK(core::ChildrenOf(p, core::kRobotId) == Ids{body, second, fourth});
    ui.ClickAtRoot(ImVec2(150, 800), draw);  // the empty space selects nothing
    CHECK(ed.selected == studio::kSelectEnvironment);
    CHECK(core::ParentOf(p, twice()).empty());

    // Holding a drag over a closed row opens it.
    ed.Select(studio::kSelectEnvironment);
    ed.collapsed.insert(b);
    ui.RunRootFrame(draw);
    io.AddMousePosEvent(tile.x, tile.y);
    ui.RunRootFrame(draw);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ui.RunRootFrame(draw);
    io.AddMousePosEvent(row(2).x, row(2).y);
    for (int i = 0; i < 20; ++i) ui.RunRootFrame(draw);
    CHECK(ed.collapsed.contains(b));
    for (int i = 0; i < 40; ++i) ui.RunRootFrame(draw);
    CHECK(!ed.collapsed.contains(b));
    const auto before = core::ChildrenOf(p, b);
    io.AddMousePosEvent(tile.x, tile.y);
    ui.RunRootFrame(draw);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ui.RunRootFrame(draw);
    CHECK(core::ChildrenOf(p, b) == before);
    std::filesystem::remove_all(dir);
}

TEST_CASE("The NN Blueprint tab selects, moves and deletes nodes without touching the scene") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    auto& ed = ws.State();
    auto& io = ImGui::GetIO();
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) ui.RunRootFrame(draw); };
    const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frames(1);
        io.AddKeyEvent(key, false);
        frames(2);
    };
    const auto click = [&](ImVec2 at) {
        ui.ClickAtRoot(at, draw);
        frames(2);
    };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        frames(2);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(1);
        for (const float t : {0.5f, 1.0f}) {
            io.AddMousePosEvent(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            frames(2);
        }
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(3);
    };
    const auto node = [&](int id) { return core::FindNode(ed.project.blueprint, id); };
    const auto header = [&](int id) { return ws.Blueprint().HeaderOf(id); };

    const int layer = core::AddNode(ed.project.blueprint, core::NodeType::Linear, {250, 200});
    const int fan = core::FindSignalPin(ed.project, "sens_nose_rayfan", "reading");
    REQUIRE(core::Connect(ed.project.blueprint, fan, ed.project.blueprint.pins.end()[-2].id));
    ed.Changed();
    frames(2);
    click(ImVec2(studio::ui::tokens::HierarchyWidth + 130, studio::ui::tokens::MenuBarHeight + 15));
    REQUIRE(ed.view == studio::WorkspaceView::Blueprint);
    frames(3);
    CHECK(ws.Blueprint().Zoom() == doctest::Approx(1));

    // Delete removes the clicked node, not the part selected in the scene.
    ed.Select("part_fin");
    click(header(layer));
    CHECK(ed.graph_focus);
    CHECK(ed.graph_nodes == std::vector<int>{layer});
    CHECK(ed.selected == "part_fin");
    press(ImGuiKey_Delete);
    CHECK(!node(layer));
    CHECK(ed.project.blueprint.links.empty());
    CHECK(core::FindPart(ed.project, "part_fin"));
    ed.Undo();
    frames(3);
    REQUIRE(node(layer));
    CHECK(ed.project.blueprint.links.size() == 1);

    // Dragging a node is one undo step, and undo moves it back on the canvas too.
    const ImVec2 before = header(layer);
    drag(before, ImVec2(before.x + 60, before.y + 40));
    const auto moved = node(layer)->editor_pos;  // snaps in steps of 16, so pins line up
    CHECK(std::abs(moved[0] - 310) < 16);
    CHECK(std::abs(moved[1] - 240) < 16);
    CHECK(header(layer).x == doctest::Approx(before.x + moved[0] - 250));
    ed.Undo();
    frames(3);
    CHECK(node(layer)->editor_pos == std::array<float, 2>{250, 200});
    CHECK(header(layer).x == doctest::Approx(before.x));

    // The robot's own nodes stay.
    const int inputs = ed.project.blueprint.nodes[0].id;
    click(header(inputs));
    CHECK(ed.graph_nodes == std::vector<int>{inputs});
    press(ImGuiKey_Delete);
    CHECK(node(inputs));
    CHECK(ed.toast.CurrentMessage().find("belongs to the robot") != std::string::npos);

    // Clicking a hierarchy row moves the focus back: now Delete is about the part.
    ed.Select("part_fin");
    frames(2);
    CHECK(ed.graph_nodes.empty());
    press(ImGuiKey_Delete);
    CHECK(!core::FindPart(ed.project, "part_fin"));
    CHECK(node(layer));

    // A focused node is forgotten when its tab is left.
    click(header(layer));
    CHECK(ed.graph_focus);
    ed.view = studio::WorkspaceView::Scene;
    frames(2);
    CHECK(!ed.graph_focus);
    press(ImGuiKey_Delete);
    CHECK(node(layer));

    // Without the robot only the layer is left, and drawing goes on.
    ed.view = studio::WorkspaceView::Blueprint;
    core::RemoveEntity(ed.project, core::kRobotId);
    ed.Changed();
    frames(3);
    CHECK(ed.project.blueprint.nodes.size() == 1);
    ed.Undo();
    frames(3);
    CHECK(ed.project.blueprint.nodes.size() == 3);
    std::filesystem::remove_all(dir);
}

TEST_CASE("The Inspector picks what the network reads") {
    tests::HeadlessUiHarness ui(ImVec2(300, 2000));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    const auto draw = [&] { studio::RenderNodeDetails(ed); };
    ed.graph_nodes = {ed.project.blueprint.nodes[0].id};
    ed.graph_focus = true;
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    CHECK(studio::GraphSelectionName(ed) == "State & Sensors");
    CHECK(!ed.Dirty());

    // Clicking down the right edge reaches the first few boxes, the goal's direction first.
    CHECK(!core::FindSignalPin(ed.project, core::kRobotId, "goal_dir"));
    for (float y = 20; y < 160 && !ed.Dirty(); y += 6) {
        ui.ClickAt({265, y}, draw);
        if (!ed.Dirty()) ui.ClickAt({265, y}, draw);  // that was the group's row: open it again
    }
    CHECK(core::FindSignalPin(ed.project, core::kRobotId, "goal_dir"));

    for (const auto type : {core::NodeType::Linear, core::NodeType::Dropout, core::NodeType::GRU, core::NodeType::Activation,
                            core::NodeType::MathOp, core::NodeType::Split, core::NodeType::EngineOutput}) {
        core::AddNode(ed.project.blueprint, type, {0, 0});
    }
    const uint64_t rev = ed.Revision();
    const auto nodes = ed.project.blueprint.nodes;
    for (const auto& n : nodes) {
        ed.graph_nodes = {n.id};
        ui.RunFrame(draw);
    }
    CHECK(ed.Revision() == rev);
    std::filesystem::remove_all(dir);
}

TEST_CASE("The blueprint editor adds nodes, draws wires and shows problems") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    auto& ed = ws.State();
    auto& g = ed.project.blueprint;
    auto& io = ImGui::GetIO();
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    const auto frames = [&](int n) { for (int i = 0; i < n; ++i) ui.RunRootFrame(draw); };
    const auto hold = [&](ImVec2 from, ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        frames(2);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        frames(1);
        for (const float t : {0.3f, 0.7f, 1.0f}) {
            io.AddMousePosEvent(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            frames(2);
        }
    };
    const auto release = [&] {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        frames(4);
    };
    const auto pick = [&](const char* name) {
        io.AddInputCharactersUTF8(name);
        frames(2);
        io.AddKeyEvent(ImGuiKey_Enter, true);
        frames(1);
        io.AddKeyEvent(ImGuiKey_Enter, false);
        frames(4);
    };
    const auto pin = [&](int node, core::PinKind kind) {
        for (const auto& q : g.pins) if (q.node_id == node && q.kind == kind) return q.id;
        return 0;
    };
    const auto at = [&](int id) { return ws.Blueprint().PinOf(id); };
    const auto undo_step = [&] {
        ed.Undo();
        frames(3);
    };
    ed.view = studio::WorkspaceView::Blueprint;
    frames(5);
    const int inputs = g.nodes[0].id, outputs = g.nodes[1].id;
    const int fan = core::FindSignalPin(ed.project, "sens_nose_rayfan", "reading");
    REQUIRE(ws.Blueprint().Zoom() == doctest::Approx(1));

    // Right-click on the canvas opens the list; the picked node appears there, selected.
    const ImVec2 spot(690, 300);
    io.AddMousePosEvent(spot.x, spot.y);
    frames(2);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    frames(1);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    frames(4);
    pick("relu");
    REQUIRE(g.nodes.size() == 3);
    const int relu = g.nodes[2].id;
    CHECK(g.nodes[2].op == "ReLU");
    CHECK(ed.graph_focus);
    CHECK(ed.graph_nodes == std::vector<int>{relu});
    CHECK(std::abs(ws.Blueprint().HeaderOf(relu).x - 30 - spot.x) <= 16);

    // A wire from the ray fan to the new node, dragged backwards. One undo step.
    hold(at(pin(relu, core::PinKind::Input)), at(fan));
    CHECK(g.links.empty());
    release();
    REQUIRE(g.links.size() == 1);
    CHECK(g.links[0].start_pin_id == fan);
    CHECK(g.links[0].end_pin_id == pin(relu, core::PinKind::Input));
    undo_step();
    CHECK(g.links.empty());
    CHECK(g.nodes.size() == 3);
    ed.Redo();
    frames(3);
    CHECK(g.links.size() == 1);

    // The dot in the header connects everything, in place of the single wire.
    const int all = core::AllSignalsPin(g);
    hold(at(all), at(pin(relu, core::PinKind::Input)));
    release();
    REQUIRE(g.links.size() == 1);
    CHECK(g.links[0].start_pin_id == all);
    CHECK(core::CheckGraph(ed.project).SizeOf(pin(relu, core::PinKind::Input)) == 22);

    // Output to output is refused.
    hold(at(pin(relu, core::PinKind::Output)), at(fan));
    release();
    CHECK(g.links.size() == 1);

    // Dropping a wire on empty space adds a node that is already connected, in one undo step.
    const ImVec2 out = at(pin(relu, core::PinKind::Output));
    hold(out, ImVec2(out.x + 40, out.y + 320));
    release();
    pick("linear");
    REQUIRE(g.nodes.size() == 4);
    const int linear = g.nodes[3].id;
    CHECK(g.nodes[3].type == core::NodeType::Linear);
    const ImVec2 landed = at(pin(linear, core::PinKind::Input));
    CHECK(std::abs(landed.x - out.x - 40) <= 16);
    CHECK(std::abs(landed.y - out.y - 320) <= 16);
    REQUIRE(g.links.size() == 2);
    CHECK(g.links[1].start_pin_id == pin(relu, core::PinKind::Output));
    undo_step();
    CHECK(g.nodes.size() == 3);
    CHECK(g.links.size() == 1);
    ed.Redo();
    frames(3);
    REQUIRE(g.nodes.size() == 4);

    // 64 values for 4 engines: Validate goes to the engine node.
    hold(at(pin(linear, core::PinKind::Output)), at(pin(outputs, core::PinKind::Input)));
    release();
    REQUIRE(g.links.size() == 3);
    const ImVec2 validate(studio::ui::tokens::HierarchyWidth + 215, studio::ui::tokens::MenuBarHeight + studio::ui::tokens::DockTabBarHeight + 19);
    ui.ClickAtRoot(validate, draw);
    frames(3);
    CHECK(ed.graph_nodes == std::vector<int>{outputs});
    CHECK(ed.toast.CurrentMessage().find("one value per engine") != std::string::npos);
    core::FindNode(g, linear)->params["out_features"] = 4;
    ed.Changed();
    frames(2);
    ui.ClickAtRoot(validate, draw);
    frames(3);
    CHECK(ed.toast.CurrentMessage() == "No problems found");

    // Auto-layout is one undo step.
    const auto before = core::FindNode(g, linear)->editor_pos;
    ui.ClickAtRoot(ImVec2(studio::ui::tokens::HierarchyWidth + 125, validate.y), draw);
    frames(3);
    CHECK(core::FindNode(g, linear)->editor_pos != before);
    CHECK(core::FindNode(g, inputs)->editor_pos[0] < core::FindNode(g, relu)->editor_pos[0]);
    CHECK(core::FindNode(g, linear)->editor_pos[0] < core::FindNode(g, outputs)->editor_pos[0]);
    undo_step();
    CHECK(core::FindNode(g, linear)->editor_pos == before);
    std::filesystem::remove_all(dir);
}

TEST_CASE("The Inspector picks which engines the network controls") {
    tests::HeadlessUiHarness ui(ImVec2(300, 600));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    const auto draw = [&] { studio::RenderNodeDetails(ed); };
    ed.graph_nodes = {ed.project.blueprint.nodes[1].id};
    ed.graph_focus = true;
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    REQUIRE(ed.project.engines.size() == 5);
    CHECK(core::NetworkEngines(ed.project).size() == 4);  // one aileron follows the other one
    float y = 20;
    for (; y < 200 && !ed.Dirty(); y += 6) ui.ClickAt({275, y}, draw);
    CHECK(ed.Dirty());
    CHECK(!ed.project.engines[0].in_network);
    CHECK(core::NetworkEngines(ed.project).size() == 3);

    // Its fixed value appears right below and takes typing.
    ui.ClickAt({270, y + 20}, draw);
    ImGui::GetIO().AddInputCharactersUTF8("50");
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    CHECK(ed.project.engines[0].hold == 50);
    CHECK(core::NetworkEngines(ed.project).size() == 3);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Preview runs a copy of the scene and leaves the project alone") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    auto& ed = ws.State();
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    const auto press = [&](std::initializer_list<ImGuiKey> keys) {
        for (const ImGuiKey k : keys) ImGui::GetIO().AddKeyEvent(k, true);
        ui.RunRootFrame(draw);
        for (const ImGuiKey k : keys) ImGui::GetIO().AddKeyEvent(k, false);
        ui.RunRootFrame(draw);
    };
    ed.project.sim.brain_hz = 40;
    ed.Changed();
    ui.RunRootFrame(draw);
    REQUIRE(ed.CanUndo());
    const auto before = ed.Revision();

    ed.mode = studio::ui::StudioMode::Preview;
    for (int i = 0; i < 30; ++i) ui.RunRootFrame(draw);
    auto& preview = ws.Preview();
    REQUIRE(preview.Sim());
    const double after = preview.Sim()->Time();
    CHECK(after == doctest::Approx(0.5).epsilon(0.1));  // it keeps real time
    press({ImGuiKey_P});
    CHECK(!preview.playing);
    const double paused = preview.Sim()->Time();
    press({ImGuiMod_Ctrl, ImGuiKey_Z});  // no editing while it runs
    press({ImGuiKey_Delete});
    CHECK(preview.Sim()->Time() == paused);
    CHECK(ed.Revision() == before);
    press({ImGuiKey_P});
    preview.speed = 0.1f;
    const double slow = preview.Sim()->Time();
    for (int i = 0; i < 30; ++i) ui.RunRootFrame(draw);
    CHECK(preview.Sim()->Time() - slow == doctest::Approx(0.05).epsilon(0.1));
    CHECK(!preview.History().empty());
    ed.selected = ed.project.engines[0].id;  // watching something else starts over
    ui.RunRootFrame(draw);
    CHECK(preview.History().size() <= 1);
    preview.Sim()->SetCommand(0, 10);
    CHECK(preview.Sim()->Engine(0).command == doctest::Approx(10));
    preview.Sim()->ReleaseEngines();
    CHECK(preview.Sim()->Engine(0).command == 0);
    for (const auto& s : ed.project.sensors) {
        ed.selected = s.id;
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
    }
    preview.Reset();
    CHECK(preview.Sim()->Time() == 0);

    ed.project.parts[0].mass = 0;  // replaced from outside, for example by an import
    ed.Changed();
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);
    CHECK(!preview.Sim());
    REQUIRE(!preview.Problems().empty());
    CHECK(preview.Problems()[0].blocks);

    ed.mode = studio::ui::StudioMode::Edit;
    ui.RunRootFrame(draw);
    CHECK(!preview.Started());
    std::filesystem::remove_all(dir);
}

TEST_CASE("This Computer: test the speed, then use the best number of instances") {
    tests::HeadlessUiHarness ui(ImVec2(400, 900));
    const auto dir = TempPath();
    core::ProjectData p = MakeProject(dir);
    p.sim.parallel_instances = 200;
    studio::Editor ed(std::move(p));
    studio::DevicePanel panel(dir / "trainings");
    const auto draw = [&] { panel.Render(ed); };
    // Presses down a column until something happens.
    const auto press = [&](float x, const auto& done) {
        for (float y = 40; y < 400 && !done(); y += 8) ui.ClickAt(ImVec2(x, y), draw);
        return done();
    };
    ui.RunFrame(draw);
    REQUIRE(press(50, [&] { return panel.Tester().Running(); }));
    for (int i = 0; i < 3000 && panel.Tester().Running(); ++i) SDL_Delay(10);
    REQUIRE_MESSAGE(panel.Tester().Result(), panel.Tester().Error());
    const uint32_t best = panel.Tester().Result()->BestRobots();
    REQUIRE(best < 200);
    const auto warns = [&] {
        for (const auto& note : panel.Check(ed)) if (note.text.starts_with("More than")) return true;
        return false;
    };
    CHECK(warns());
    REQUIRE(press(130, [&] { return ed.project.sim.parallel_instances != 200; }));
    CHECK(ed.project.sim.parallel_instances == best);
    CHECK(ed.Dirty());
    CHECK(!warns());
    CHECK(panel.Tester().Result()->scene == core::SceneFingerprint(ed.project));
    std::filesystem::remove_all(dir);
}

TEST_CASE("A project reopens the way it was left, without counting as changed") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    const core::ProjectData p = MakeProject(dir);
    const std::string part = p.parts.back().id;
    config.TouchRecentProject(p.name, p.project_dir, "");
    {
        studio::StudioWorkspace ws(p, config, core::GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        ui.RunRootFrame(draw);
        auto& ed = ws.State();
        ed.Select(part);
        ui.RunRootFrame(draw);
        ed.collapsed = {studio::kSelectRobot, "gone"};
        ed.locked = {part, "gone"};
        ed.view = studio::WorkspaceView::Blueprint;
        ws.ShowSettings();
        ws.View().show_icons = false;
        ws.View().camera.yaw = 1.25f;
        ws.View().camera.distance = 7;
        // Leaving from Preview keeps the camera of Edit Mode.
        ed.mode = studio::ui::StudioMode::Preview;
        for (int i = 0; i < 20; ++i) ui.RunRootFrame(draw);
        CHECK(ws.View().camera.distance != 7);
        CHECK(!ed.Dirty());
        ws.RememberView();
    }
    config.TouchRecentProject(p.name, p.project_dir, "");  // as opening it does
    studio::AppConfigManager later;
    REQUIRE(later.Load());
    {
        studio::StudioWorkspace ws(p, later, core::GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
        const auto& ed = ws.State();
        CHECK(ed.selected == part);
        CHECK(ed.collapsed == std::set<std::string>{studio::kSelectRobot});
        CHECK(ed.locked == std::set<std::string>{part});
        CHECK(ed.view == studio::WorkspaceView::Blueprint);
        CHECK(ed.mode == studio::ui::StudioMode::Edit);
        CHECK(ws.View().camera.yaw == 1.25f);
        CHECK_FALSE(ws.View().show_icons);
        CHECK(ws.View().camera.distance == 7);
        CHECK(!ed.Dirty());
        // Saving the project remembers the view as well.
        ws.View().camera.distance = 9;
        ws.State().Changed();
        ui.RunRootFrame(draw);
        REQUIRE(ws.State().Save());
        ui.RunRootFrame(draw);
        CHECK(later.ViewOf(p.project_dir)->camera_distance == 9);
    }
    core::ProjectData other = p;  // something selected that no longer exists
    std::erase_if(other.parts, [&](const auto& e) { return e.id == part; });
    CHECK(studio::StudioWorkspace(other, later, core::GetBuildInfo()).State().selected == studio::kSelectEnvironment);
    later.RemoveRecentProject(p.project_dir);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Touch rules are set in the table and in the details of a part") {
    core::ProjectData p;
    std::string err;
    const auto dir = TempPath();
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Rover", core::ProjectTemplateKind::GroundRoverMaze, 2, p, err), err);
    tests::HeadlessUiHarness ui(ImVec2(300, 600));
    bool changed = false;
    float top = 0, right = 0, step = 0;
    const auto table = [&] {
        top = ImGui::GetCursorScreenPos().y;
        right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        step = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
        changed |= studio::TouchRulesTable(p);
    };
    ui.RunFrame(table);
    // The right column of the first row, then the last entry of its list.
    const float head = ImGui::GetTextLineHeightWithSpacing();
    ui.ClickAt(ImVec2(right - 20, top + head + step * 0.4f), table);
    ui.RunFrame(table);
    REQUIRE(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1);
    const ImGuiWindow* list = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
    REQUIRE(list);
    ui.ClickAt(ImVec2(list->Pos.x + 20, list->Pos.y + list->Size.y - 14), table);
    CHECK(changed);
    CHECK(p.parts[0].touch_objects == core::TouchRule::Crash);
    CHECK(p.parts[0].touch_ground == core::TouchRule::Automatic);
    CHECK(p.parts[1].touch_objects == core::TouchRule::Automatic);

    // Many parts, none, and the card of one part.
    while (p.parts.size() < 30) {
        p.parts.push_back(p.parts[1]);
        p.parts.back().id += std::to_string(p.parts.size());
    }
    ui.RunFrame(table);
    ui.RunFrame([&] { CHECK_FALSE(studio::TouchRulesCard(p, p.parts[29])); });
    p.parts.clear();
    ui.RunFrame(table);
    std::filesystem::remove_all(dir);
}

TEST_CASE("About Boron opens and closes with Esc") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    const auto dir = TempPath();
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(MakeProject(dir), config, core::GetBuildInfo());
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    const auto popups = [] { return ImGui::GetCurrentContext()->OpenPopupStack.Size; };
    ui.RunRootFrame(draw);
    CHECK(popups() == 0);
    ws.OpenAbout();
    for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
    CHECK(popups() == 1);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    ui.RunRootFrame(draw);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
    CHECK(popups() == 0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("The top bar shows the training of the open project, with its numbers below the mouse") {
    const auto root = TempPath(), dir = TempPath() / "a";
    core::ProjectData p;
    p.name = "A";
    p.project_dir = dir.string();
    const auto folder = core::TrainingFolder(root, dir);
    std::filesystem::create_directories(folder);
    const auto write = [&](const char* state, const char* error = "") {
        std::ofstream(folder / "options.json") << "{\"project_name\": \"A\"}";
        std::ofstream(folder / "status.json") << "{\"state\": \"" << state << "\", \"error\": \"" << error << "\", \"episodes\": 567, \"times_real_time\": 292}";
    };
    auto alive = core::FileLock::Take(folder / "lock");  // as a running training holds it
    REQUIRE(alive);
    write("Running");

    studio::Editor ed(p);
    studio::TrainPanel train(root);
    tests::HeadlessUiHarness ui(ImVec2(1000, 600));
    bool clicked = false;
    ImVec2 chip;
    const auto draw = [&] {
        const auto bar = studio::ui::DrawBar(48);
        clicked = train.Indicator(bar, bar.Right() - 100);
        chip = ImVec2(bar.Right() - 100 - train.IndicatorWidth() * 0.5f, bar.CenterY(0));
    };
    const auto card = [] {
        const ImGuiWindow* w = ImGui::FindWindowByName("##training_card");
        return w && w->Active ? w : nullptr;
    };
    const auto move = [&](ImVec2 to, int frames = 3) {
        ImGui::GetIO().AddMousePosEvent(to.x, to.y);
        for (int i = 0; i < frames; ++i) ui.RunFrame(draw);
    };
    const ImVec2 away(20, 500);

    // Another project has nothing to do with it.
    core::ProjectData other = p;
    other.project_dir = (dir.parent_path() / "b").string();
    train.Refresh(studio::Editor(other), false);
    CHECK_FALSE(train.HasIndicator());
    CHECK(train.IndicatorWidth() == 0);
    ui.RunFrame(draw);

    train.Refresh(ed, false);
    CHECK(train.HasIndicator());
    move(away);
    CHECK_FALSE(card());
    move(chip);
    REQUIRE(card());
    // The way from the chip to the buttons leaves it open. Leaving closes it a moment later.
    const ImVec2 min = card()->Pos, size = card()->Size;
    CHECK(min.x + size.x <= 1000);
    move(ImVec2(chip.x, min.y - 2), 5);
    CHECK(card());
    move(ImVec2(min.x + 30, min.y + size.y * 0.5f), 60);
    CHECK(card());
    const ImVec2 pause(min.x + 30, min.y + size.y - 22);
    move(pause);
    ui.ClickAt(pause, draw);
    CHECK(std::filesystem::exists(folder / "command.json"));
    CHECK_FALSE(clicked);
    move(away, 60);
    CHECK_FALSE(card());

    // A click asks for Train mode, and the card is out of the way until the mouse comes back.
    bool opened = false;
    ui.ClickAt(chip, [&] { draw(); opened |= clicked; });
    CHECK(opened);
    move(chip, 60);
    CHECK_FALSE(card());
    move(away);
    move(chip);
    CHECK(card());
    move(away, 60);

    write("Paused");
    train.Refresh(ed, false);
    CHECK(train.HasIndicator());

    // Ended by itself: it says so until Train mode has shown it.
    write("Failed", "It broke");
    alive.reset();
    train.Refresh(ed, false);
    CHECK(train.HasIndicator());
    move(chip);
    CHECK(card());
    studio::AppConfigManager config;
    studio::DevicePanel device(root);
    ui.RunFrame([&] { train.Render(ed, config, device); });
    CHECK_FALSE(train.HasIndicator());

    // Stopped by the user, who knows. Neither is one that had ended before the project was opened.
    alive = core::FileLock::Take(folder / "lock");
    write("Running");
    train.Refresh(ed, false);
    CHECK(train.HasIndicator());
    write("Stopped");
    train.Refresh(ed, false);
    CHECK_FALSE(train.HasIndicator());
    write("Failed", "It broke");
    studio::TrainPanel later(root);
    later.Refresh(ed, false);
    CHECK_FALSE(later.HasIndicator());
    alive.reset();
    std::filesystem::remove_all(root);
}
