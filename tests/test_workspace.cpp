#include "studio/serializer.h"
#include "studio/panels/content_browser.h"
#include "studio/panels/scene_panels.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>

using namespace autobot;

namespace {
core::ProjectData MakeProject(const std::filesystem::path& dir) {
    core::ProjectData p;
    std::string err;
    REQUIRE(studio::CreateNewProjectOnDisk(dir, "Test", core::ProjectTemplateKind::StarterRcPlane, 2, p, err));
    return p;
}
std::filesystem::path TempPath() {
    return std::filesystem::temp_directory_path() /
        ("autobot_ws_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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
    tests::HeadlessUiHarness ui(ImVec2(400, 2000));
    const auto dir = TempPath();
    studio::Editor ed(MakeProject(dir));
    core::RemoveEntity(ed.project, core::kRobotId);
    for (const int kind : {7, 10, 14}) {  // an engine, a sensor, the Robot
        studio::PlaceAsset(ed, {kind, {}}, {1, 2, 0});
    }
    CHECK(ed.project.engines.empty());  // no robot yet
    CHECK(ed.project.sensors.empty());
    CHECK(ed.selected == studio::kSelectRobot);
    ed.TickHistory(false);
    ed.Undo();
    REQUIRE(ed.project.engines.size() == 4);
    for (int kind = 0; kind < 14; ++kind) {
        const std::string before = ed.selected;
        studio::PlaceAsset(ed, {kind, {}}, {1, 2, 0});
        CHECK(ed.selected != before);
        ui.RunFrame([&] { studio::RenderDetailsPanel(ed); });
        ui.RunFrame([&] { studio::RenderHierarchyPanel(ed); });
        ed.TickHistory(false);
    }
    CHECK(ed.project.obstacles.size() == 8);
    CHECK(ed.project.engines.size() == 7);
    CHECK(ed.project.sensors.size() == 6);
    const uint64_t rev = ed.Revision();
    ui.RunFrame([&] { studio::RenderSettingsPanel(ed); });
    CHECK(ed.Revision() == rev);  // drawing alone must not mark the project changed
    studio::DeleteSelected(ed);
    CHECK(ed.project.sensors.size() == 5);
    ed.TickHistory(false);
    ed.Undo();
    CHECK(ed.project.sensors.size() == 6);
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
    studio::PlaceAsset(ed, {6, {}}, {0, 0, 0});  // the Container tile
    const std::string box = ed.selected;
    REQUIRE(p.containers.size() == 1);
    ed.TickHistory(false);

    // Rows: 0 Environment, 1 Terrain, then a, b, box.
    ui.RunFrame(draw);
    ui.RunFrame(draw);
    float top = 0;
    ui.RunFrame([&] {
        top = ImGui::GetCursorScreenPos().y + studio::ui::tokens::PanelHeaderHeight + ImGui::GetStyle().ItemSpacing.y + 8;
        draw();
    });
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
    studio::PlaceAsset(ed, {1, {}}, {50, 50, 0}, body);
    CHECK(core::ParentOf(p, ed.selected) == body);
    CHECK(core::EntityFrame(p, ed.selected)->pos == core::EntityFrame(p, body)->pos);
    CHECK(!core::FindPart(p, ed.selected)->parent_id.empty());

    // A double-clicked tile lands under the selected part.
    const std::string part = p.parts.back().id;
    ed.selected = part;
    studio::PlaceAsset(ed, {8, {}}, {0, 0, 0});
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
    const float top = 8 + studio::ui::tokens::PanelHeaderHeight + 8;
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
        ui.ClickAt({menu->Pos.x + 20, menu->Pos.y + ImGui::GetStyle().WindowPadding.y + line * 0.5f}, draw);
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
