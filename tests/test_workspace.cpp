#include "studio/serializer.h"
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

    using Exit = studio::StudioWorkspace::Exit;
    ws.State().Changed();
    ws.RequestExit(Exit::ToHub);
    CHECK(ws.AskingToSave());
    CHECK(ws.ExitRequested() == Exit::None);
    ui.RunRootFrame(draw);
    ws.State().Save();
    ws.RequestExit(Exit::ToHub);
    CHECK(ws.ExitRequested() == Exit::ToHub);
    std::filesystem::remove_all(dir);
}
