#include "studio/panels/content_browser.h"
#include "studio/serializer.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace autobot;
using studio::ContentBrowser;

namespace {

struct TempProject {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
        ("autobot_cb_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    core::ProjectData data;

    TempProject() {
        std::string err;
        REQUIRE(studio::CreateNewProjectOnDisk(dir, "Test", core::ProjectTemplateKind::StarterRcPlane, 2, data, err));
    }
    ~TempProject() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    void Put(const std::string& rel, size_t bytes) const {
        std::filesystem::create_directories((dir / rel).parent_path());
        std::ofstream(dir / rel, std::ios::binary) << std::string(bytes, 'x');
    }
};

std::vector<std::string> Names(const ContentBrowser& b) {
    std::vector<std::string> out;
    for (const auto& i : b.VisibleItems()) out.push_back(i.name);
    return out;
}

using Strings = std::vector<std::string>;

}  // namespace

TEST_CASE("Content Browser groups built-in assets and project files into folders") {
    TempProject t;
    t.Put("assets/Plane.glb", 10);
    t.Put("assets/props/trees/Oak.glb", 3000);
    t.Put("assets/notes.txt", 5);
    t.Put("checkpoints/best.pt", 7);
    ContentBrowser b;
    b.Refresh(t.data);

    b.Open("Content/Sensors");
    CHECK(Names(b) == Strings{"Altimeter", "Cone_Sonar", "Doppler_Radar", "RayFan_LiDAR"});
    b.Open("Content/Engines");
    CHECK(Names(b) == Strings{"Hinge_Engine", "Piston_Engine", "Thruster_Engine"});
    b.Open("Content/Triggers");
    CHECK(b.VisibleItems().size() == 3);
    b.Open("Content/Checkpoints");
    CHECK(Names(b) == Strings{"best.pt"});

    // Real folders inside assets/ appear under Imported.
    b.Open("Content/Imported");
    CHECK(Names(b) == Strings{"Plane.glb"});
    REQUIRE(b.VisibleFolders().size() == 1);
    CHECK(b.VisibleFolders()[0].Name() == "props");
    CHECK(b.CountIn("Content/Imported") == 2);
    b.recursive = true;
    CHECK(Names(b) == Strings{"Oak.glb", "Plane.glb"});
    b.SetSort(ContentBrowser::SortBy::Size, true);
    CHECK(Names(b) == Strings{"Plane.glb", "Oak.glb"});

    b.Reveal("assets/props/trees/Oak.glb");
    CHECK(b.Folder() == "Content/Imported/props/trees");
    CHECK(b.Selected() == "Content/Imported/props/trees/Oak.glb");

    // A folder deleted outside the app sends the browser back to the root.
    std::filesystem::remove_all(t.dir / "assets/props");
    b.Refresh(t.data);
    CHECK(b.Folder() == "Content");
    b.Back();  // skips the folder that is gone
    CHECK(b.Folder() == "Content/Imported");
}

TEST_CASE("Content Browser navigation, search and type filter") {
    ContentBrowser b;
    CHECK(b.VisibleFolders().size() == 8);
    b.Open("Content/Sensors");
    b.Open("Content/Engines");
    b.Back();
    CHECK(b.Folder() == "Content/Sensors");
    b.Forward();
    CHECK(b.Folder() == "Content/Engines");
    b.Up();
    CHECK(b.Folder() == "Content");
    b.Up();
    CHECK(b.Folder() == "Content");
    b.Open("Content/Nope");
    CHECK(b.Folder() == "Content");

    CHECK(!b.recursive);
    CHECK(b.VisibleItems().empty());
    b.SetSearch("RADAR");  // looks in subfolders even when Recursive is off
    CHECK(Names(b) == Strings{"Doppler_Radar"});
    CHECK(b.VisibleFolders().empty());
    b.SetSearch("");
    b.SetTypeFilter("Engine");
    CHECK(b.VisibleItems().size() == 3);
    CHECK(b.VisibleFolders().empty());
}

TEST_CASE("Tiles select on click, add on double-click, and keep Delete away from the scene") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    TempProject t;
    studio::AppConfigManager config;
    studio::StudioWorkspace ws(t.data, config, core::GetBuildInfo());
    auto& ed = ws.State();
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    auto& io = ImGui::GetIO();
    ws.Browser().Open("Content/Sensors");
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);

    using namespace studio::ui;
    // First tile of the grid: Altimeter.
    const ImVec2 tile(tokens::HierarchyWidth + 1 + tokens::ContentTreeWidth + 1 + 8 + 40,
                      880 - tokens::StatusBarHeight - tokens::ContentBrowserHeight + tokens::PanelHeaderHeight +
                          tokens::ContentToolbarHeight + 8 + 30);
    const size_t sensors = ed.project.sensors.size();
    const std::string scene_selection = ed.project.sensors.front().id;
    ed.selected = scene_selection;
    const auto press_delete = [&] {
        io.AddKeyEvent(ImGuiKey_Delete, true);
        ui.RunRootFrame(draw);
        io.AddKeyEvent(ImGuiKey_Delete, false);
        ui.RunRootFrame(draw);
    };

    ui.ClickAtRoot(tile, draw);
    CHECK(ws.Browser().Selected() == "Content/Sensors/Altimeter");
    CHECK(ed.project.sensors.size() == sensors);
    CHECK(ed.selected == scene_selection);
    press_delete();
    CHECK(ed.project.sensors.size() == sensors);

    ui.ClickAtRoot(tile, draw);  // second click within the double-click time
    CHECK(ed.project.sensors.size() == sensors + 1);
    CHECK(ed.project.sensors.back().kind == core::SensorKind::Altimeter);
    CHECK(ed.selected == ed.project.sensors.back().id);
    press_delete();  // the new sensor is the selection now
    CHECK(ed.project.sensors.size() == sensors);

    // Both views draw every folder.
    for (const bool list : {false, true}) {
        ws.Browser().list_view = list;
        for (const auto& f : std::vector(ws.Browser().Folders())) {
            ws.Browser().Open(f.path);
            ui.RunRootFrame(draw);
            ui.RunRootFrame(draw);
        }
    }
}
