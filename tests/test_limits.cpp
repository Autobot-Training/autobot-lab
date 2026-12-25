#include "core/brain_export.h"
#include "core/disk_check.h"
#include "core/file_io.h"
#include "core/scene_compiler.h"
#include "core/scene_json.h"
#include "core/training_check.h"
#include "studio/app_config.h"
#include "studio/autosave.h"
#include "studio/model_import.h"
#include "studio/package.h"
#include "studio/panels/model_panel.h"
#include "studio/serializer.h"
#include "studio/workspace.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace boron;
using namespace boron::studio;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("boron_limits_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// The disk is as full as the test says, until its end.
struct Disk {
    explicit Disk(uint64_t free) { core::PretendFreeDisk(free); }
    ~Disk() { core::PretendFreeDisk(std::nullopt); }
};

constexpr uint64_t kMB = 1'000'000;

void Write(const fs::path& file, const std::string& bytes) { std::ofstream(file, std::ios::binary) << bytes; }

// `pieces` separate triangles.
fs::path Triangles(const fs::path& file, int pieces) {
    std::string s;
    for (int i = 0; i < pieces; ++i) {
        const std::string x = std::to_string(i);
        s += "o P" + x + "\nv " + x + " 0 0\nv " + x + " 1 0\nv " + x + " 0 1\nf -3 -2 -1\n";
    }
    Write(file, s);
    return file;
}

core::ProjectData NewProject(const fs::path& dir, core::ProjectTemplateKind kind = core::ProjectTemplateKind::GroundRoverMaze) {
    core::ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(CreateNewProjectOnDisk(dir, "Scene", kind, 2, p, err), err);
    return p;
}

std::vector<ModelNote> Notes(const ModelPlan& plan) {
    std::vector<ModelNote> out;
    for (const auto& w : CheckModel(plan)) {
        CHECK(!w.text.empty());
        out.push_back(w.about);
    }
    return out;
}

size_t Files(const fs::path& dir) { return static_cast<size_t>(std::distance(fs::recursive_directory_iterator(dir), fs::recursive_directory_iterator())); }

}  // namespace

TEST_CASE("A model is only warned about above the limits") {
    using N = ModelNote;
    const ModelPlan good{.file_bytes = 100 * kMB, .triangles = 1'000'000, .pieces = 200, .smaller_images = 0, .longest_side = 1000};
    CHECK(Notes(good).empty());
    const auto with = [&](auto change) {
        ModelPlan p = good;
        change(p);
        return Notes(p);
    };
    CHECK(with([](auto& p) { p.file_bytes = 101 * kMB; }) == std::vector{N::FileSize});
    CHECK(with([](auto& p) { p.triangles = 1'000'001; }) == std::vector{N::Triangles});
    CHECK(with([](auto& p) { p.pieces = 201; }) == std::vector{N::Pieces});
    CHECK(with([](auto& p) { p.longest_side = 0.01f; }).empty());
    CHECK(with([](auto& p) { p.longest_side = 0.009f; }) == std::vector{N::Small});
    CHECK(with([](auto& p) { p.longest_side = 1100; }) == std::vector{N::Large});
    CHECK(with([](auto& p) { p.smaller_images = 2; }) == std::vector{N::Images});
    ModelPlan p = good;
    p.triangles = 1'250'000;
    CHECK(CheckModel(p)[0].text.find("1,250,000") != std::string::npos);
    p = good;
    p.longest_side = 0.002f;
    CHECK(CheckModel(p)[0].text.find("2 mm") != std::string::npos);
}

TEST_CASE("Models above the limits are refused with the numbers, and nothing is copied") {
    TempDir tmp;
    const auto p = NewProject(tmp.path / "scene");
    const fs::path model = Triangles(tmp.path / "many.obj", 11);
    std::string rel, err;
    const auto refused = [&](const fs::path& file, const ImportLimits& limits) {
        err.clear();
        return !ImportModelFile(file, p.project_dir, rel, err, limits) && ListModels(p.project_dir).empty();
    };
    CHECK(refused(model, {.triangles = 10}));
    CHECK(err.find("11 triangles") != std::string::npos);
    CHECK(err.find("the most is 10") != std::string::npos);
    CHECK(refused(model, {.file_bytes = 100}));
    CHECK(refused(model, {.memory = 1000}));
    CHECK(err.find("memory") != std::string::npos);

    // Judged by its size, before it is read. The file is empty inside, so it takes no space here.
    Write(tmp.path / "huge.glb", "glTF");
    fs::resize_file(tmp.path / "huge.glb", 501 * kMB);
    CHECK(refused(tmp.path / "huge.glb", {}));
    CHECK(err.find("501 MB") != std::string::npos);
    CHECK(err.find("500 MB") != std::string::npos);

    CHECK_MESSAGE(ImportModelFile(model, p.project_dir, rel, err), err);  // with the real limits
    CHECK(LimitsOfThisComputer().memory > 0);
    // What is in a project already is read without limits.
    GlbModel m;
    CHECK(LoadModel(fs::path(p.project_dir) / rel, m, err));
    CHECK(m.file_bytes == fs::file_size(fs::path(p.project_dir) / rel));
}

TEST_CASE("Large pictures on a model are shown smaller, the file stays as it is") {
    TempDir tmp;
    // 5000 x 2 pixels, the left half red and the right half blue.
    std::string tga(18, '\0');
    tga[2] = 2;
    tga[12] = static_cast<char>(5000 & 255);
    tga[13] = static_cast<char>(5000 >> 8);
    tga[14] = 2;
    tga[16] = 24;
    for (int i = 0; i < 10000; ++i) tga += i % 5000 < 2500 ? std::string("\x00\x00\xff", 3) : std::string("\xff\x00\x00", 3);
    Write(tmp.path / "skin.tga", tga);
    Write(tmp.path / "a.mtl", "newmtl skin\nmap_Kd skin.tga\n");
    Write(tmp.path / "a.obj", "mtllib a.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl skin\nf 1/1 2/2 3/3\n");
    const auto p = NewProject(tmp.path / "scene");
    std::string rel, err;
    REQUIRE_MESSAGE(ImportModelFile(tmp.path / "a.obj", p.project_dir, rel, err), err);
    CHECK(fs::file_size(fs::path(p.project_dir) / rel) > tga.size());  // whole
    GlbModel m;
    REQUIRE_MESSAGE(LoadModel(fs::path(p.project_dir) / rel, m, err), err);
    CHECK(m.smaller_images == 1);
    REQUIRE(m.images.size() == 1);
    CHECK(m.images[0].width == kMaxShownImage);
    CHECK(m.images[0].height == 1);
    REQUIRE(m.images[0].rgba.size() == 4096 * 4);
    const uint8_t* px = m.images[0].rgba.data();
    CHECK((px[0] == 255 && px[2] == 0 && px[3] == 255));
    CHECK((px[4095 * 4] == 0 && px[4095 * 4 + 2] == 255));
    // The memory counts too.
    CHECK(!LoadModel(fs::path(p.project_dir) / rel, m, err, MemoryToRead(fs::file_size(fs::path(p.project_dir) / rel)) + 30'000));
    CHECK(err.find("memory") != std::string::npos);
}

TEST_CASE("Add 3D Model warns about the choices made, and joins pieces when asked") {
    tests::HeadlessUiHarness ui(ImVec2(1000, 900));
    TempDir tmp;
    Editor ed(NewProject(tmp.path / "scene"));
    std::string rel, err;
    REQUIRE_MESSAGE(ImportModelFile(Triangles(tmp.path / "many.obj", 250), ed.project.project_dir, rel, err), err);
    ModelCache models;
    AddModelDialog dialog;
    dialog.Open(rel, models.Get(ed.project.project_dir, rel), {});
    const auto draw = [&] { dialog.Render(ed); };
    CHECK(!dialog.split);
    CHECK(Notes(dialog.Plan()).empty());
    ui.RunRootFrame(draw);
    dialog.split = true;
    CHECK(Notes(dialog.Plan()) == std::vector{ModelNote::Pieces});
    for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
    // The whole warning can be clicked. It is the lowest thing above the buttons.
    const ImGuiWindow* card = ImGui::GetCurrentContext()->NavWindow;
    REQUIRE(card);
    for (float y = card->Pos.y + card->Size.y - 60; dialog.split && y > card->Pos.y + 40; y -= 12) ui.ClickAtRoot({card->Pos.x + 100, y}, draw);
    CHECK(!dialog.split);
    REQUIRE(dialog.IsOpen());
    dialog.unit = 2;  // 250 m become 25 cm
    CHECK(Notes(dialog.Plan()).empty());
    dialog.Confirm(ed);
    CHECK(ed.project.obstacles.back().glb_relpath == rel);
}

TEST_CASE("On a full disk nothing is written, and the saved project stays as it was") {
    tests::HeadlessUiHarness ui;
    TempDir tmp;
    Editor ed(NewProject(tmp.path / "scene"));
    std::string err;
    core::ProjectData saved;
    ed.project.name = "Changed";
    ed.Changed();
    {
        const Disk full(1000);
        CHECK(!ed.Save());
        CHECK(ed.Dirty());
        CHECK(ed.toast.CurrentMessage().find("only 0 MB is free") != std::string::npos);
        REQUIRE(LoadProjectFromDisk(tmp.path / "scene", saved, err));
        CHECK(saved.name == "Scene");
        CHECK(!fs::exists(tmp.path / "scene/project.json.tmp"));
    }
    {
        const Disk low(300 * kMB);
        CHECK(ed.Save());  // only a warning
        CHECK(!ed.Dirty());
        CHECK(ed.toast.CurrentMessage() == "Saved Changed. Only 300 MB of disk space is free.");
    }
    ed.Changed();
    CHECK(ed.Save());
    CHECK(ed.toast.CurrentMessage() == "Saved Changed.");
}

TEST_CASE("Imports and exports ask for disk space first") {
    TempDir tmp;
    auto p = NewProject(tmp.path / "scene");
    const fs::path model = Triangles(tmp.path / "one.obj", 1), package = tmp.path / "a.brn", mjz = tmp.path / "a.mjz";
    std::string rel, err;
    core::ProjectData q;
    const auto told = [&] {
        const bool yes = err.find("disk space") != std::string::npos;
        err.clear();
        return yes;
    };
    {
        const Disk full(10 * kMB);
        CHECK(!ImportModelFile(model, p.project_dir, rel, err));
        CHECK(told());
        CHECK(ListModels(p.project_dir).empty());
        CHECK(!ExportBrnPackage(p.project_dir, package, err));
        CHECK(told());
        CHECK(!core::ExportMjz(p, mjz, err));
        CHECK(told());
    }
    CHECK(!fs::exists(package));
    CHECK(!fs::exists(mjz));
    REQUIRE_MESSAGE(ImportModelFile(model, p.project_dir, rel, err), err);
    GlbModel m;
    REQUIRE(LoadModel(fs::path(p.project_dir) / rel, m, err));
    AddModel(p, m, rel, {});
    REQUIRE(SaveProjectToDisk(p, err));
    REQUIRE_MESSAGE(ExportBrnPackage(p.project_dir, package, err), err);
    CHECK_MESSAGE(core::ExportMjz(p, mjz, err), err);

    auto other = NewProject(tmp.path / "other");
    const auto before = core::ProjectToJson(other);
    const size_t files = Files(other.project_dir);
    fs::create_directories(tmp.path / "in");
    {
        const Disk full(10 * kMB);
        CHECK(!ImportBrnPackage(package, tmp.path / "in", q, err));
        CHECK(told());
        CHECK(fs::is_empty(tmp.path / "in"));
        CHECK(!ImportEnvironmentFrom(p.project_dir, other, err));
        CHECK(told());
    }
    CHECK(core::ProjectToJson(other) == before);
    CHECK(Files(other.project_dir) == files);
    CHECK_MESSAGE(ImportEnvironmentFrom(p.project_dir, other, err), err);
    {
        const Disk full(10 * kMB);  // the model is there already, so nothing has to be copied
        CHECK_MESSAGE(ImportEnvironmentFrom(p.project_dir, other, err), err);
    }
    CHECK_MESSAGE(ImportBrnPackage(package, tmp.path / "in", q, err), err);
}

TEST_CASE("Autosave says once that the disk is full, and goes on when it is not") {
    TempDir tmp;
    const auto p = NewProject(tmp.path / "scene");
    Autosave a(tmp.path / "copies", p);
    {
        const Disk full(1000);
        for (int minute = 0; minute < 3; ++minute) {
            a.Update(p, 2, true, false, minute * 100, 30);
            a.Update(p, 2, true, false, minute * 100 + 30, 30);
            a.Wait();
            const std::string error = a.TakeError();
            CHECK((error.find("disk space") != std::string::npos) == (minute == 0));
        }
        CHECK(a.CopyTime().empty());
    }
    a.Update(p, 2, true, false, 400, 30);
    a.Update(p, 2, true, false, 430, 30);
    a.Wait();
    CHECK(!a.CopyTime().empty());
}

TEST_CASE("Free disk space is read, also for a folder that is not there yet") {
    TempDir tmp;
    CHECK(core::FreeDisk(tmp.path) > 0);
    CHECK(core::FreeDisk(tmp.path / "not" / "yet") > 0);
    std::string err;
    CHECK(core::HasRoom(tmp.path, 1, err));
    CHECK(!core::HasRoom(tmp.path, ~uint64_t{0}, err));
    {
        // The system may say that a little is free and still refuse to write.
        const Disk almost(6 * kMB);
        CHECK(!core::WriteNew(tmp.path / "no folder" / "a.txt", "x", err));
        CHECK(err.find("The disk is full, with only 6 MB left") != std::string::npos);
    }
    const Disk pretended(core::kGoodDisk);
    CHECK(core::WithDiskNote("Done.", tmp.path) == "Done.");
    CHECK(core::ReadDevice(tmp.path).disk_free == core::kGoodDisk);
}

TEST_CASE("An unpacked project says so when its models are heavy") {
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    TempDir tmp;
    AppConfigManager config;
    auto p = NewProject(tmp.path / "scene");
    std::string rel, err;
    REQUIRE(ImportModelFile(Triangles(tmp.path / "one.obj", 1), p.project_dir, rel, err));
    GlbModel m;
    REQUIRE(LoadModel(fs::path(p.project_dir) / rel, m, err));
    CHECK(!IsHeavy(m));
    m.triangles = 2'000'000;
    CHECK(IsHeavy(m));
    AddModel(p, m, rel, {});
    {
        StudioWorkspace ws(p, config, core::GetBuildInfo());
        const Disk enough(5 * core::kGoodDisk);
        ws.GreetImported();
        CHECK(ws.State().toast.CurrentMessage() == "Imported Scene.");
    }
    // Two fine grids of points would be slow to make here, so the file is padded instead: a .glb may be longer than its parts.
    const fs::path file = fs::path(p.project_dir) / rel;
    fs::resize_file(file, 101 * kMB);
    if (GlbModel padded; LoadModel(file, padded, err)) {
        StudioWorkspace ws(p, config, core::GetBuildInfo());
        ws.GreetImported();
        CHECK(ws.State().toast.CurrentMessage().find("one.glb") != std::string::npos);
    } else {
        FAIL(err);
    }
}
