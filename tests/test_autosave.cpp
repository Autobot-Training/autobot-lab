#include "studio/autosave.h"
#include "studio/serializer.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace boron;
using studio::Autosave;
namespace fs = std::filesystem;

namespace {

struct Bench {
    fs::path dir = fs::temp_directory_path() / ("boron_autosave_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path copies = dir / "recovery";
    core::ProjectData p;
    Bench() {
        std::string err;
        REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir / "project", "Test", core::ProjectTemplateKind::StarterRcPlane, 2, p, err), err);
    }
    ~Bench() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    // An edit whose copy is written, by a studio that then ends without saving.
    void Crash(float gust, uint64_t revision = 2) {
        Autosave a(copies, p);
        if (a.Found()) a.Answer(true, revision);
        core::ProjectData edited = p;
        edited.sim.wind_gust_amplitude = gust;
        edited.terrain_heights[5] = gust;
        a.Update(edited, revision + 1, true, false, 0, 60);
        a.Update(edited, revision + 1, true, false, 60, 60);
        a.Wait();
        REQUIRE(a.TakeError().empty());
        REQUIRE(!a.CopyTime().empty());
    }
    // What is left on disk, locks aside.
    size_t Files() const {
        size_t n = 0;
        std::error_code ec;
        for (const auto& e : fs::recursive_directory_iterator(copies, ec)) n += e.is_regular_file() && e.path().filename() != "open.lock";
        return n;
    }
};

}  // namespace

TEST_CASE("A safety copy is written when changes are old enough, but not during a drag") {
    Bench b;
    Autosave a(b.copies, b.p);
    CHECK(!a.Found());
    a.Update(b.p, 1, false, false, 0, 60);
    a.Update(b.p, 1, false, false, 1000, 60);
    CHECK(b.Files() == 0);
    a.Update(b.p, 2, true, false, 1000, 60);
    a.Update(b.p, 3, true, false, 1059, 60);
    a.Wait();
    CHECK(b.Files() == 0);
    a.Update(b.p, 3, true, true, 1100, 60);  // still dragging
    a.Wait();
    CHECK(b.Files() == 0);
    a.Update(b.p, 4, true, false, 1101, 60);
    a.Wait();
    CHECK(b.Files() == 3);
    CHECK(a.CopyTime().size() == 5);

    // Nothing new: nothing to write. The project itself was never touched.
    a.Update(b.p, 4, true, false, 5000, 60);
    a.Update(b.p, 4, true, false, 9000, 60);
    a.Wait();
    CHECK(b.Files() == 3);
    core::ProjectData saved;
    std::string err;
    REQUIRE(studio::LoadProjectFromDisk(b.p.project_dir, saved, err));
    CHECK(saved.sim.wind_gust_amplitude == b.p.sim.wind_gust_amplitude);

    // Saving removes it.
    a.Update(b.p, 4, false, false, 9001, 60);
    CHECK(b.Files() == 0);
    CHECK(a.CopyTime().empty());

    // Off.
    a.Update(b.p, 5, true, false, 10000, 0);
    a.Update(b.p, 5, true, false, 99000, 0);
    a.Wait();
    CHECK(b.Files() == 0);
}

TEST_CASE("After a crash the newest changes are found, and can be restored or discarded") {
    Bench b;
    b.Crash(7);
    b.Crash(8);
    b.Crash(9);
    {
        Autosave a(b.copies, b.p);
        REQUIRE(a.Found());
        CHECK(a.Found()->time.size() == 16);
        CHECK_FALSE(a.Found()->saved_since);
        // Not answered: nothing is lost by closing, or by edits.
        a.Clear();
        a.Update(b.p, 9, true, false, 0, 60);
        a.Update(b.p, 9, true, false, 900, 60);
    }
    {
        Autosave a(b.copies, b.p);
        REQUIRE(a.Found());
        const auto p = a.Answer(true, 2);
        REQUIRE(p);
        CHECK(p->sim.wind_gust_amplitude == 9);
        CHECK(p->terrain_heights[5] == 9);
        CHECK(p->project_dir == b.p.project_dir);
        CHECK(!a.Found());
    }
    // Restored but not saved before the next crash: still there.
    {
        Autosave a(b.copies, b.p);
        REQUIRE(a.Found());
        CHECK(!a.Answer(false, 2));
        CHECK(b.Files() == 0);
    }
    CHECK(!Autosave(b.copies, b.p).Found());
    CHECK(fs::is_empty(b.copies));
}

TEST_CASE("A damaged copy falls back to the one before") {
    Bench b;
    b.Crash(7);
    b.Crash(8);
    std::vector<fs::path> newest;
    for (const auto& e : fs::recursive_directory_iterator(b.copies)) {
        if (e.path().filename() != "project.json") continue;
        std::ifstream in(e.path());
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        if (text.find("\"wind_gust_amplitude\": 8.0") != std::string::npos) newest.push_back(e.path());
    }
    REQUIRE(newest.size() == 1);
    std::ofstream(newest[0], std::ios::trunc) << "{ half a fi";
    {
        Autosave a(b.copies, b.p);
        REQUIRE(a.Found());
        CHECK(a.Found()->project.sim.wind_gust_amplitude == 7);
    }
    for (const auto& e : fs::recursive_directory_iterator(b.copies)) if (e.path().filename() == "terrain.bin") std::ofstream(e.path(), std::ios::trunc) << "x";
    Autosave a(b.copies, b.p);
    CHECK(!a.Found());
}

TEST_CASE("Copies that say nothing new are dropped, older ones are marked") {
    Bench b;
    b.Crash(7);
    core::ProjectData saved = b.p;
    saved.sim.wind_gust_amplitude = 7;
    saved.terrain_heights[5] = 7;
    std::string err;
    {
        Autosave a(b.copies, b.p);
        REQUIRE(a.Found());
        CHECK_FALSE(a.Found()->saved_since);
    }
    REQUIRE(studio::SaveProjectToDisk(saved, err));
    fs::last_write_time(fs::path(b.p.project_dir) / "project.json", fs::file_time_type::clock::now() + std::chrono::seconds(5));
    {
        Autosave a(b.copies, b.p);  // the open project is another state than the copy
        REQUIRE(a.Found());
        CHECK(a.Found()->saved_since);
    }
    CHECK(!Autosave(b.copies, saved).Found());  // the crash came right after saving
    CHECK(b.Files() == 0);
}

TEST_CASE("Only the first window with a project keeps copies, and projects do not mix") {
    Bench b, other;
    b.Crash(7);
    {
        Autosave first(b.copies, b.p), second(b.copies, b.p), elsewhere(b.copies, other.p);
        CHECK(first.Found());
        CHECK_FALSE(first.OpenElsewhere());
        CHECK(second.OpenElsewhere());
        CHECK(!second.Found());
        second.Clear();
        CHECK(!elsewhere.Found());
        CHECK_FALSE(elsewhere.OpenElsewhere());
    }
    CHECK(Autosave(b.copies, b.p).Found());
}

TEST_CASE("A copy that cannot be written is reported once and tried again") {
    Bench b;
    Autosave a(b.copies, b.p);
    core::ProjectData broken = b.p;
    broken.terrain_heights.pop_back();
    a.Update(broken, 2, true, false, 0, 30);
    a.Update(broken, 2, true, false, 30, 30);
    a.Wait();
    CHECK(!a.TakeError().empty());
    a.Update(broken, 2, true, false, 40, 30);
    a.Update(broken, 2, true, false, 70, 30);
    a.Wait();
    CHECK(a.TakeError().empty());
    CHECK(a.CopyTime().empty());
    a.Update(b.p, 2, true, false, 80, 30);
    a.Update(b.p, 2, true, false, 110, 30);
    a.Wait();
    CHECK(!a.CopyTime().empty());
}

TEST_CASE("Opening a project offers its unsaved changes, and Undo takes them back") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    Bench b;
    studio::AppConfigManager config;
    b.copies = config.RecoveryDir();
    b.Crash(7);
    const auto open = [&](auto check) {
        studio::StudioWorkspace ws(b.p, config, core::GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        for (int i = 0; i < 4; ++i) ui.RunRootFrame(draw);
        check(ws, draw);
    };
    const auto popup = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); };
    // Clicks along the buttons of the prompt until one of them answers. `from` is right of those to skip.
    const auto click = [&](studio::StudioWorkspace& ws, const auto& draw, float from) {
        const ImGuiWindow* modal = ImGui::GetTopMostPopupModal();
        REQUIRE(modal);
        const ImVec2 at(modal->Pos.x + from, modal->Pos.y + modal->Size.y - 24);
        for (float x = 0; x < 80 && ws.Copies().Found() && ws.ExitRequested() == studio::StudioWorkspace::Exit::None; x += 10) ui.ClickAtRoot({at.x + x, at.y}, draw);
    };
    open([&](auto& ws, const auto& draw) {
        CHECK(popup());
        CHECK(!ws.State().Dirty());
        ws.RequestExit(studio::StudioWorkspace::Exit::ToHub);  // leaves without answering
        ui.RunRootFrame(draw);
        CHECK(ws.ExitRequested() == studio::StudioWorkspace::Exit::ToHub);
    });
    open([&](auto& ws, const auto& draw) {
        REQUIRE(ws.Copies().Found());
        click(ws, draw, 25);
        CHECK(!ws.Copies().Found());
        auto& ed = ws.State();
        CHECK(ed.project.sim.wind_gust_amplitude == 7);
        CHECK(ed.Dirty());
        for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
        CHECK(!popup());
        REQUIRE(ed.CanUndo());
        ed.Undo();
        CHECK(ed.project.sim.wind_gust_amplitude == b.p.sim.wind_gust_amplitude);
        ed.Redo();
        CHECK(ed.project.sim.wind_gust_amplitude == 7);
        CHECK(!ws.Copies().CopyTime().empty());
        REQUIRE(ed.Save());
        ui.RunRootFrame(draw);
        CHECK(ws.Copies().CopyTime().empty());
    });
    b.p.sim.wind_gust_amplitude = 7;
    b.p.terrain_heights[5] = 7;
    open([&](auto& ws, const auto&) { CHECK(!ws.Copies().Found()); });
}

TEST_CASE("The autosave setting is remembered, and strange values are ignored") {
    studio::AppConfigManager config;
    CHECK(config.AutosaveSeconds() == 60);
    config.SetAutosaveSeconds(300);
    studio::AppConfigManager again;
    REQUIRE(again.Load());
    CHECK(again.AutosaveSeconds() == 300);
    again.SetAutosaveSeconds(7);
    studio::AppConfigManager odd;
    REQUIRE(odd.Load());
    CHECK(odd.AutosaveSeconds() == 60);
    config.SetAutosaveSeconds(60);
    REQUIRE(config.Save());
}
