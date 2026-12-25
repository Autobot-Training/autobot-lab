#include "studio/panels/content_browser.h"
#include "studio/serializer.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace boron;
using studio::ContentBrowser;

namespace {

struct TempProject {
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
        ("boron_cb_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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
    CHECK(Names(b) == Strings{"Altimeter", "Cone_Sonar", "Depth_Grid", "Doppler_Radar", "Object_Tracker", "RayFan_LiDAR"});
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
    CHECK(!b.recursive);  // off until the user turns it on
    CHECK(b.VisibleFolders().size() == 7);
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
    CHECK(Names(b) == Strings{"Container", "Robot"});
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

TEST_CASE("The Content Browser is resized by its top edge and the height is remembered") {
    TempProject t;
    const std::string config_dir = (t.dir / "config").string();
    const char* const set = std::getenv("BORON_CONFIG_DIR");
    const std::string before = set ? set : "";
#if defined(_WIN32)
    _putenv_s("BORON_CONFIG_DIR", config_dir.c_str());
#else
    setenv("BORON_CONFIG_DIR", config_dir.c_str(), 1);
#endif
    using namespace studio::ui;
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    studio::AppConfigManager config;
    REQUIRE(config.ContentBrowserHeight() == tokens::ContentBrowserHeight);
    studio::StudioWorkspace ws(t.data, config, core::GetBuildInfo());
    const auto draw = [&] { ws.Render(nullptr, "headless"); };
    auto& io = ImGui::GetIO();
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);

    const float bottom = 880 - tokens::StatusBarHeight;
    const auto edge = [&](float height) { return ImVec2(600, bottom - height - tokens::SplitterHeight * 0.5f); };
    const auto drag = [&](ImVec2 from, ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        ui.RunRootFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ui.RunRootFrame(draw);
        io.AddMousePosEvent(to.x, to.y);
        ui.RunRootFrame(draw);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
    };
    drag(edge(220), edge(400));
    CHECK(config.ContentBrowserHeight() == doctest::Approx(400));
    studio::AppConfigManager reopened;
    REQUIRE(reopened.Load());
    CHECK(reopened.ContentBrowserHeight() == doctest::Approx(400));
    CHECK(!ws.State().Dirty());

    drag(edge(400), ImVec2(600, 5));  // stops while the 3D view is still usable
    const float tallest = config.ContentBrowserHeight();
    CHECK(tallest == doctest::Approx(bottom - tokens::MenuBarHeight - tokens::DockTabBarHeight - 160));
    drag(edge(tallest), ImVec2(600, 878));
    CHECK(config.ContentBrowserHeight() == doctest::Approx(tokens::ContentBrowserMinHeight));

    for (int i = 0; i < 30; ++i) ui.RunRootFrame(draw);  // let the double-click time pass
    ui.ClickAtRoot(edge(tokens::ContentBrowserMinHeight), draw);
    ui.ClickAtRoot(edge(tokens::ContentBrowserMinHeight), draw);
    CHECK(config.ContentBrowserHeight() == doctest::Approx(tokens::ContentBrowserHeight));
#if defined(_WIN32)
    _putenv_s("BORON_CONFIG_DIR", before.c_str());
#else
    setenv("BORON_CONFIG_DIR", before.c_str(), 1);
#endif
}
