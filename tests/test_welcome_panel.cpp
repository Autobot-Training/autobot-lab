#include "core/scene_data.h"
#include "studio/app_config.h"
#include "studio/panels/welcome_panel.h"
#include "studio/package.h"
#include "studio/serializer.h"
#include "studio/ui/components.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {

void SetEnvPortable(const char* name, const std::string& val) {
#if defined(BORON_PLATFORM_WINDOWS)
    _putenv_s(name, val.c_str());
#else
    setenv(name, val.c_str(), 1);
#endif
}

}  // namespace

TEST_CASE("ProjectCard and AppLogo render and respond to clicks") {
    using namespace boron::studio::ui;
    boron::tests::HeadlessUiHarness ui;

    int project_clicks = 0;
    int template_clicks = 0;
    ImVec2 proj_center{};
    ImVec2 tpl_center{};

    const std::vector<ProjectCardChip> chips = {
        {".brn", ChipTone::Neutral},
        {"16 Forks", ChipTone::Blue},
        {"PPO", ChipTone::Neutral},
    };

    auto render = [&] {
        AppLogo(24.0f);

        int card_idx = 0;
        for (; card_idx < 2;) {
            if (card_idx > 0) {
                ImGui::SameLine(0.0f, 8.0f);
            }
            const std::string cid = "card_" + std::to_string(card_idx);
            if (ProjectCard(cid.c_str(), ProjectCardProps{
                    .title = "RC Plane Forest A-to-B",
                    .description = "1 Thruster, 3 Hinges • RayFan[16]",
                    .status_chip_text = "+742.5",
                    .status_chip_tone = ChipTone::Green,
                    .meta_chips = chips,
                })) {
                ++project_clicks;
            }
            if (card_idx == 0) {
                proj_center = ImVec2(
                    (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
                    (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
            }
            ++card_idx;
        }

        if (ProjectCard("starter", {.title = "Aerial RC Flight", .description = "A description that is far too long for one line of a small card",
                                    .meta_chips = chips, .stamp = {"Starter", ChipTone::Blue}})) {
            ++template_clicks;
        }
        tpl_center = ImVec2(
            (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f,
            (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
    };

    ui.RunFrame(render);
    CHECK(ui.TotalRenderedVertices() > 150);

    ui.ClickAt(proj_center, render);
    CHECK(project_clicks == 1);

    ui.ClickAt(tpl_center, render);
    CHECK(template_clicks == 1);
}

TEST_CASE("WelcomePanel renders Frame 1 Project Hub, opens projects, and switches sidebar views headlessly") {
    using namespace boron;
    tests::HeadlessUiHarness ui(ImVec2(1240.0f, 760.0f));

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path temp_root =
        std::filesystem::temp_directory_path() / ("boron_hub_test_" + std::to_string(stamp));
    const std::filesystem::path cfg_dir = temp_root / "config";
    const std::filesystem::path proj1_dir = temp_root / "rc_plane_proj";
    const std::filesystem::path proj2_dir = temp_root / "imported_rover_proj";

    SetEnvPortable("BORON_CONFIG_DIR", cfg_dir.string());

    core::ProjectData p1, p2;
    std::string err;
    REQUIRE(studio::CreateNewProjectOnDisk(
        proj1_dir, "RC Plane Forest A-to-B", core::ProjectTemplateKind::StarterRcPlane, 10u, p1, err));
    REQUIRE(studio::CreateNewProjectOnDisk(
        proj2_dir, "Ground Rover Maze", core::ProjectTemplateKind::GroundRoverMaze, 8u, p2, err));

    studio::AppConfigManager config;
    config.SetDefaultProjectsDir(temp_root.string());
    config.TouchRecentProject(p2.name, p2.project_dir, p2.RigSummaryLabel(), p2.template_id, 8u, true, "SAC");
    config.TouchRecentProject(p1.name, p1.project_dir, p1.RigSummaryLabel(), p1.template_id, 10u, false, "PPO");
    REQUIRE(config.RecentProjects().size() == 2);

    const auto build_info = core::GetBuildInfo();
    studio::WelcomePanel hub(config, build_info);

    std::optional<core::ProjectData> opened;
    auto render_hub = [&] {
        if (auto res = hub.Render(nullptr, "headless")) {
            opened = std::move(res);
        }
    };

    // 1. Initial Frame 1 render with 2 recent project cards + 2 dashed cards
    ui.RunRootFrame(render_hub);
    CHECK(ui.TotalRenderedVertices() > 300);
    CHECK(!opened.has_value());
    CHECK(!hub.IsNewProjectModalOpen());

    // Verify sidebar child window never overflows or becomes scrollable (even at minimum 960x600 window size)
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (w && std::string_view(w->Name).find("##HubSidebar") != std::string_view::npos) {
            CHECK(w->ScrollMax.y == doctest::Approx(0.0f));
            CHECK((w->Flags & ImGuiWindowFlags_NoScrollbar) != 0);
        }
    }

    ImGui::GetIO().DisplaySize = ImVec2(
        static_cast<float>(studio::ui::tokens::MinLauncherWindowWidth),
        static_cast<float>(studio::ui::tokens::MinLauncherWindowHeight));
    ui.RunRootFrame(render_hub);
    ui.RunRootFrame(render_hub);
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        if (w && std::string_view(w->Name).find("##HubSidebar") != std::string_view::npos) {
            CHECK(w->ScrollMax.y == doctest::Approx(0.0f));
        }
    }
    ImGui::GetIO().DisplaySize = ImVec2(1240.0f, 760.0f);
    ui.RunRootFrame(render_hub);

    // 2. Click sidebar "+ New Project" button near bottom-left of 220px sidebar -> opens Create New Project modal
    ui.ClickAtRoot(ImVec2(110.0f, 650.0f), render_hub);
    CHECK(hub.IsNewProjectModalOpen());

    // Switch sidebar sections on a fresh hub instance
    studio::WelcomePanel hub2(config, build_info);
    std::optional<core::ProjectData> opened2;
    auto render_hub2 = [&] {
        if (auto res = hub2.Render(nullptr, "headless")) {
            opened2 = std::move(res);
        }
    };

    ui.RunRootFrame(render_hub2);
    // Click "Settings" nav item in left sidebar
    ui.ClickAtRoot(ImVec2(90.0f, 120.0f), render_hub2);
    CHECK(ui.TotalRenderedVertices() > 150);

    // Click "Recent Projects" nav item to return to Project Grid
    ui.ClickAtRoot(ImVec2(90.0f, 56.0f), render_hub2);

    // Click first ProjectCard in the 3-column grid (top-left of .proj-grid is around x=340, y=180) -> opens project!
    ui.ClickAtRoot(ImVec2(340.0f, 180.0f), render_hub2);
    REQUIRE(opened2.has_value());
    CHECK(opened2->name == "RC Plane Forest A-to-B");

    // Under "Starter Templates" the first card is a template, which opens the dialog instead of a project.
    studio::WelcomePanel hub3(config, build_info);
    const auto render_hub3 = [&] { CHECK(!hub3.Render(nullptr, "headless").has_value()); };
    ui.RunRootFrame(render_hub3);
    ui.ClickAtRoot(ImVec2(90.0f, 88.0f), render_hub3);
    CHECK(!hub3.IsNewProjectModalOpen());
    ui.ClickAtRoot(ImVec2(340.0f, 180.0f), render_hub3);
    CHECK(hub3.IsNewProjectModalOpen());

    std::error_code ec;
    std::filesystem::remove_all(temp_root, ec);
}

TEST_CASE("The hub imports an exported package and lists it as a project") {
    using namespace boron;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("boron_hub_import_" + std::to_string(stamp));
    SetEnvPortable("BORON_CONFIG_DIR", (root / "config").string());
    studio::AppConfigManager config;
    config.SetDefaultProjectsDir((root / "projects").string());
    studio::WelcomePanel panel(config, core::GetBuildInfo());

    core::ProjectData made;
    std::string err;
    REQUIRE(studio::CreateNewProjectOnDisk(root / "made", "Shared Plane", core::ProjectTemplateKind::StarterRcPlane, 2, made, err));
    REQUIRE_MESSAGE(studio::ExportBrnPackage(made.project_dir, root / "shared.brn", err), err);

    std::optional<core::ProjectData> opened;
    REQUIRE(panel.ImportPackage((root / "shared.brn").string(), opened));
    REQUIRE(opened);
    CHECK(opened->name == "Shared Plane");
    CHECK(opened->parts.size() == made.parts.size());
    CHECK(opened->terrain_heights == made.terrain_heights);
    CHECK(std::filesystem::equivalent(std::filesystem::path(opened->project_dir).parent_path(), root / "projects"));
    REQUIRE(!config.RecentProjects().empty());
    CHECK(config.RecentProjects().front().name == "Shared Plane");

    opened.reset();
    CHECK(!panel.ImportPackage((root / "nothing.brn").string(), opened));
    CHECK(!opened);
    std::filesystem::remove_all(root);
}

TEST_CASE("A project can be renamed from its card without moving its folder") {
    using namespace boron;
    tests::HeadlessUiHarness ui(ImVec2(1240.0f, 760.0f));
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("boron_hub_rename_" + std::to_string(stamp));
    SetEnvPortable("BORON_CONFIG_DIR", (root / "config").string());
    core::ProjectData made, loaded;
    std::string err;
    REQUIRE(studio::CreateNewProjectOnDisk(root / "rover", "Rover", core::ProjectTemplateKind::GroundRoverMaze, 2, made, err));
    studio::AppConfigManager config;
    config.TouchRecentProject(made.name, made.project_dir, made.RigSummaryLabel(), made.template_id);
    studio::WelcomePanel hub(config, core::GetBuildInfo());
    const auto draw = [&] { CHECK(!hub.Render(nullptr, "headless").has_value()); };
    auto& io = ImGui::GetIO();

    // Right-click the card, then the second entry of the menu.
    ui.RunRootFrame(draw);
    io.AddMousePosEvent(340, 180);
    ui.RunRootFrame(draw);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    ui.RunRootFrame(draw);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
    REQUIRE(!ImGui::GetCurrentContext()->OpenPopupStack.empty());
    const ImGuiWindow* menu = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
    const float row = menu->Size.y / 4.4f;
    ui.ClickAtRoot(ImVec2(menu->Pos.x + 30, menu->Pos.y + row * 1.6f), draw);
    for (int i = 0; i < 4; ++i) ui.RunRootFrame(draw);
    REQUIRE(hub.IsRenameModalOpen());
    REQUIRE(io.WantTextInput);
    io.AddInputCharactersUTF8("Maze Runner");
    ui.RunRootFrame(draw);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    ui.RunRootFrame(draw);
    ui.RunRootFrame(draw);

    CHECK(!hub.IsRenameModalOpen());
    CHECK(config.RecentProjects().front().name == "Maze Runner");
    REQUIRE_MESSAGE(studio::LoadProjectFromDisk(root / "rover", loaded, err), err);
    CHECK(loaded.name == "Maze Runner");
    CHECK(loaded.parts.size() == made.parts.size());
    CHECK(loaded.terrain_heights == made.terrain_heights);

    CHECK(!studio::RenameProjectOnDisk(root / "rover", "  ", err));
    CHECK(!studio::RenameProjectOnDisk(root / "missing", "X", err));
    std::filesystem::remove_all(root);
}

TEST_CASE("Items in a wrap layout keep their size and move to the next line") {
    using namespace boron::studio::ui;
    const auto check = [](float room, const std::vector<ImVec2>& sizes, const std::vector<ImVec2>& expected) {
        CAPTURE(room);
        boron::tests::HeadlessUiHarness ui(ImVec2(1400.0f, 1600.0f));
        ui.RunFrame([&] {
            ImGui::BeginChild("room", ImVec2(room, 0));
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            WrapLayout wrap(10.0f);
            for (size_t i = 0; i < sizes.size(); ++i) {
                wrap.Next(sizes[i].x);
                ImGui::PushID(static_cast<int>(i));
                ImGui::InvisibleButton("item", sizes[i]);
                ImGui::PopID();
                CAPTURE(i);
                CHECK(ImGui::GetItemRectMin().x - origin.x == doctest::Approx(expected[i].x));
                CHECK(ImGui::GetItemRectMin().y - origin.y == doctest::Approx(expected[i].y));
                CHECK(ImGui::GetItemRectSize().x == sizes[i].x);
            }
            ImGui::EndChild();
        });
    };
    const std::vector<ImVec2> four(4, ImVec2(100, 50));
    check(1000, four, {{0, 0}, {110, 0}, {220, 0}, {330, 0}});
    check(320, four, {{0, 0}, {110, 0}, {220, 0}, {0, 60}});  // just enough for three
    check(319, four, {{0, 0}, {110, 0}, {0, 60}, {110, 60}});
    check(60, four, {{0, 0}, {0, 60}, {0, 120}, {0, 180}});   // too narrow even for one
    // Different sizes: the next line starts below the tallest.
    check(200, {{50, 20}, {100, 80}, {60, 20}, {30, 20}}, {{0, 0}, {60, 0}, {0, 90}, {70, 90}});
}

TEST_CASE("The suggested project name follows the template until the user types one") {
    using namespace boron;
    tests::HeadlessUiHarness ui(ImVec2(1240.0f, 760.0f));
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("boron_hub_name_" + std::to_string(stamp));
    SetEnvPortable("BORON_CONFIG_DIR", root.string());
    studio::AppConfigManager config;
    studio::WelcomePanel hub(config, core::GetBuildInfo());
    const auto draw = [&] { CHECK(!hub.Render(nullptr, "headless").has_value()); };
    const auto click = [&](float x, float y) {  // from the middle of the window
        ui.ClickAtRoot(ImVec2(620 + x, 380 + y), draw);
        ui.RunRootFrame(draw);
    };
    ui.RunRootFrame(draw);
    click(-502, 269);  // + New Project
    for (int i = 0; i < 4; ++i) ui.RunRootFrame(draw);
    CHECK(std::string(hub.NewProjectName()) == "RC_Plane_Forest_A_to_B");
    click(-104, 110);
    CHECK(std::string(hub.NewProjectName()) == "Ground_Rover_Maze");

    click(0, -65);
    REQUIRE(ImGui::GetIO().WantTextInput);
    ImGui::GetIO().AddInputCharactersUTF8("2");
    ui.RunRootFrame(draw);
    const std::string typed = hub.NewProjectName();
    CHECK(typed != "Ground_Rover_Maze");
    click(18, 110);
    CHECK(hub.NewProjectName() == typed);
    std::filesystem::remove_all(root);
}
