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

    for (const auto view : {studio::WorkspaceView::Scene, studio::WorkspaceView::Blueprint, studio::WorkspaceView::Tokens}) {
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
