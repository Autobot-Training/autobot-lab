#include "core/graph.h"
#include "core/scene_json.h"
#include "studio/model_import.h"
#include "studio/package.h"
#include "studio/panels/content_browser.h"
#include "studio/panels/model_panel.h"
#include "studio/panels/scene_panels.h"
#include "studio/serializer.h"
#include "studio/view/viewport.h"
#include "studio/workspace.h"
#include "tests/robot_helpers.h"
#include "tests/ui_test_harness.h"

#include <ImGuizmo.h>
#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

using namespace boron;
using namespace boron::studio;
namespace fs = std::filesystem;
using nlohmann::json;
using core::operator*;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() /
        ("boron_glb_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { fs::remove_all(path); }
};

void WriteGlb(const fs::path& file, const json& doc, std::string bin) {
    std::string text = doc.dump();
    while (text.size() % 4) text += ' ';
    while (bin.size() % 4) bin += '\0';
    std::ofstream out(file, std::ios::binary);
    const auto u32 = [&](size_t v) {
        const auto n = static_cast<uint32_t>(v);
        out.write(reinterpret_cast<const char*>(&n), 4);
    };
    out << "glTF";
    u32(2);
    u32(12 + 8 + text.size() + 8 + bin.size());
    u32(text.size());
    out << "JSON" << text;
    u32(bin.size());
    out.write("BIN\0", 4);
    out << bin;
}

// Half extents (1, 0.5, 2) in glTF axes: 2 left-right, 1 up, 4 forward.
json BoxDocument(std::string& bin) {
    std::vector<float> pos;
    for (int i = 0; i < 8; ++i) {
        pos.insert(pos.end(), {i & 1 ? 1.f : -1.f, i & 2 ? .5f : -.5f, i & 4 ? 2.f : -2.f});
    }
    const uint16_t idx[36] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    bin.assign(reinterpret_cast<const char*>(pos.data()), 96);
    bin.append(reinterpret_cast<const char*>(idx), 72);
    return {
        {"asset", {{"version", "2.0"}}},
        {"scene", 0},
        {"scenes", {{{"nodes", {0}}}}},
        // An empty holder, then a body with an arm that is scaled and turned.
        {"nodes", {{{"name", "Holder"}, {"children", {1}}},
                   {{"name", "Body"}, {"mesh", 0}, {"children", {2}}, {"translation", {0, 1, 0}}},
                   {{"name", "Arm"}, {"mesh", 0}, {"translation", {3, 0, 0}}, {"scale", {0.5, 0.5, 0.5}},
                    {"rotation", {0, 0.70710678, 0, 0.70710678}}}}},
        {"meshes", {{{"primitives", {{{"attributes", {{"POSITION", 0}}}, {"indices", 1}}}}}}},
        {"accessors", {{{"bufferView", 0}, {"componentType", 5126}, {"count", 8}, {"type", "VEC3"}, {"min", {-1, -.5, -2}}, {"max", {1, .5, 2}}},
                       {{"bufferView", 1}, {"componentType", 5123}, {"count", 36}, {"type", "SCALAR"}}}},
        {"bufferViews", {{{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 96}}, {{"buffer", 0}, {"byteOffset", 96}, {"byteLength", 72}}}},
        {"buffers", {{{"byteLength", 168}}}},
    };
}

fs::path MakeBot(const fs::path& dir, const char* name = "bot.glb") {
    std::string bin;
    const json doc = BoxDocument(bin);
    WriteGlb(dir / name, doc, bin);
    return dir / name;
}

void CheckVec(const glm::vec3& a, const glm::vec3& b) {
    for (int i = 0; i < 3; ++i) CHECK(a[i] == doctest::Approx(b[i]).epsilon(0.001));
}

std::string FileBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

core::ProjectData NewProject(const fs::path& dir, core::ProjectTemplateKind kind = core::ProjectTemplateKind::EmptyArena) {
    core::ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(CreateNewProjectOnDisk(dir, "Scene", kind, 2, p, err), err);
    return p;
}

}  // namespace

TEST_CASE("A .glb is converted to the studio's axes with its hierarchy") {
    TempDir tmp;
    GlbModel m;
    std::string err;
    REQUIRE_MESSAGE(LoadGlb(MakeBot(tmp.path), m, err), err);
    REQUIRE(m.nodes.size() == 2);
    CHECK(m.triangles == 24);
    CHECK(m.nodes[0].name == "Body");
    CHECK(m.nodes[0].parent == -1);
    CHECK(m.nodes[1].parent == 0);
    CHECK(m.nodes[1].index == 2);
    CheckVec(m.nodes[0].lo, {-2, -1, -.5f});  // forward X, left Y, up Z
    CheckVec(m.nodes[0].hi, {2, 1, .5f});
    CheckVec(ToGlm(m.nodes[0].pose.pos), {0, 0, 1});
    CheckVec(ToGlm(m.nodes[1].pose.pos), {0, 3, 1});
    CheckVec(m.nodes[1].hi, {1, .5f, .25f});  // node scale is baked into the mesh
    CheckVec(m.lo, {-2, -1, .5f});
    CheckVec(m.hi, {2, 4, 1.5f});  // the arm is turned sideways
}

TEST_CASE("Damaged and unsupported models are refused with a reason") {
    TempDir tmp;
    GlbModel m;
    std::string err, bin;
    const json good = BoxDocument(bin);
    const auto refused = [&](const json& doc, const std::string& data) {
        WriteGlb(tmp.path / "x.glb", doc, data);
        err.clear();
        return !LoadGlb(tmp.path / "x.glb", m, err) && !err.empty();
    };
    json bad = good;
    bad["accessors"][0]["count"] = 4000;
    CHECK(refused(bad, bin));
    bad = good;
    bad["accessors"][0]["count"] = 3;  // indices now point past the vertices
    CHECK(refused(bad, bin));
    bad = good;
    bad["bufferViews"][1]["byteOffset"] = 1000000;
    CHECK(refused(bad, bin));
    bad = good;
    bad["extensionsRequired"] = {"KHR_draco_mesh_compression"};
    CHECK(refused(bad, bin));
    CHECK(err.find("compression") != std::string::npos);
    bad = good;  // an embedded image that claims to run past the end of the file
    bad["bufferViews"].push_back({{"buffer", 0}, {"byteOffset", 160}, {"byteLength", 100000}});
    bad["images"] = {{{"bufferView", 2}, {"mimeType", "image/png"}}};
    bad["textures"] = {{{"source", 0}}};
    bad["materials"] = {{{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}}};
    bad["meshes"][0]["primitives"][0]["material"] = 0;
    WriteGlb(tmp.path / "image.glb", bad, bin);
    REQUIRE_MESSAGE(LoadGlb(tmp.path / "image.glb", m, err), err);
    CHECK(m.missing_textures);  // the shape still loads, and the user is told
    bad = good;
    bad["nodes"][2]["children"] = {1};  // a loop
    WriteGlb(tmp.path / "loop.glb", bad, bin);
    LoadGlb(tmp.path / "loop.glb", m, err);  // either answer is fine, hanging is not

    const std::string bytes = FileBytes(MakeBot(tmp.path));
    for (size_t cut = 0; cut < bytes.size(); cut += 37) {
        std::ofstream(tmp.path / "cut.glb", std::ios::binary) << bytes.substr(0, cut);
        CHECK(!LoadGlb(tmp.path / "cut.glb", m, err));
    }
    std::ofstream(tmp.path / "text.glb") << "hello, not a model";
    CHECK(!LoadGlb(tmp.path / "text.glb", m, err));
    std::string rel;
    CHECK(!ImportModelFile(tmp.path / "model.fbx", tmp.path.string(), rel, err));
}

TEST_CASE("Imported models keep every mesh where the file put it, in and out of the robot") {
    TempDir tmp;
    GlbModel m;
    std::string err;
    REQUIRE(LoadGlb(MakeBot(tmp.path), m, err));
    core::ProjectData p;
    AddModelOptions opt;
    opt.unit_scale = 0.1f;
    opt.split = true;
    opt.ground_pos = {5, 6, 2};
    const std::string top = AddModel(p, m, "assets/bot.glb", opt);
    REQUIRE(p.obstacles.size() == 2);
    CHECK(!p.has_robot);
    CHECK(p.parts.empty());
    CHECK(core::ParentOf(p, p.obstacles[1].id) == (p.containers.empty() ? top : p.obstacles[0].parent_id));

    const auto check = [&](const std::string& id, int node) {
        const auto* n = m.FindNode(node);
        REQUIRE(n);
        const auto pose = *core::EntityFrame(p, id);
        // The file's origin is below the model, so it is recentred; its lowest point is on the ground.
        const glm::vec3 lift(5, 6, 2 + (m.Center().z - m.lo.z) * 0.1f);
        CheckVec(ToGlm(pose.pos), (ToGlm(n->pose.pos) - m.Center()) * 0.1f + lift);
        for (size_t r = 0; r < 3; ++r) CheckVec(ToGlm(pose.rot[r]), ToGlm(n->pose.rot[r]));
    };
    for (const auto& o : p.obstacles) check(o.id, o.glb_node);
    core::AddRobot(p, {1, 2, 3});
    REQUIRE(core::MoveEntity(p, top, core::kRobotId));
    REQUIRE(p.parts.size() == 2);
    for (const auto& part : p.parts) check(part.id, part.glb_node);

    opt.split = false;
    AddModel(p, m, "assets/bot.glb", opt);
    const auto& o = p.obstacles.back();
    CHECK(o.transform.pos[2] + (o.proxy_center[2] - o.half_extents[2]) * 0.1f == doctest::Approx(2));  // stands on the ground

    // A second model with two top-level meshes arrives as a container.
    GlbModel two = m;
    for (auto& n : two.nodes) n.parent = -1;
    opt.split = true;
    const std::string group = AddModel(p, two, "assets/bot.glb", opt);
    CHECK(core::FindEntity(p, group)->kind == core::EntityKind::Container);
    CHECK(core::ChildrenOf(p, group).size() == 2);
    for (const auto& id : core::ChildrenOf(p, group)) check(id, p.obstacles[core::FindEntity(p, id)->index].glb_node);
}

TEST_CASE("Objects from older projects look the same after conversion") {
    TempDir tmp;
    GlbModel m;
    std::string err;
    core::ProjectData p = NewProject(tmp.path / "p");
    std::string rel;
    REQUIRE(ImportModelFile(MakeBot(tmp.path), p.project_dir, rel, err));
    REQUIRE(LoadGlb(tmp.path / "bot.glb", m, err));
    core::Obstacle o;
    o.id = "old";
    o.glb_relpath = rel;
    o.mesh_centered = true;
    o.transform = {{1, 2, 3}, {10, 20, 30}, {0.5f, 0.5f, 0.5f}};
    p.obstacles = {o};
    REQUIRE(SaveProjectToDisk(p, err));
    core::ProjectData q;
    REQUIRE_MESSAGE(LoadProjectFromDisk(p.project_dir, q, err), err);
    CHECK(!q.obstacles[0].mesh_centered);
    // The middle of the mesh and of the collision box stays where the object was.
    const auto frame = *core::EntityFrame(q, "old");
    CheckVec(ToGlm(frame.Apply(FromGlm(m.Center() * 0.5f))), {1, 2, 3});
    CheckVec(ToGlm(q.obstacles[0].proxy_center), m.Center());
}

TEST_CASE("Mirroring a part with a mesh mirrors the mesh too") {
    core::ProjectData p;
    const auto root = tests::AddPart(p);
    const auto wing = tests::AddPart(p, root);
    auto* part = core::FindPart(p, wing);
    part->glb_relpath = "assets/a.glb";
    part->transform.pos = {0.1f, 0.5f, 0};
    part->transform.rot_deg = {10, 20, 30};
    part->proxy_center = {0.1f, 0.2f, 0.3f};
    const auto twin = core::MirrorEntity(p, wing, 1);
    REQUIRE(!twin.empty());
    const auto drawn = [&](const std::string& id, glm::vec3 v) {
        const auto* q = core::FindPart(p, id);
        return glm::vec3(ToGlm(core::PartInRoot(p, *q)) * glm::vec4(v * ToGlm(q->transform.scale), 1));
    };
    const glm::vec3 a = drawn(wing, {0.3f, 0.4f, 0.5f}), b = drawn(twin, {0.3f, 0.4f, 0.5f});
    CheckVec(b, {a.x, -a.y, a.z});
    core::SyncPartner(p, twin, 1);  // back again: must be stable
    CHECK(core::FindPart(p, wing)->transform.scale[1] == doctest::Approx(1));
}

TEST_CASE("Entity frames read back what was written") {
    TempDir tmp;
    core::ProjectData p = NewProject(tmp.path / "p", core::ProjectTemplateKind::StarterRcPlane);
    const core::Rigid target{core::MatFromEulerDeg({20, -35, 70}), {3, 4, 5}};
    for (const std::string id : {"part_aileron_l", "obs_1", "sens_nose_rayfan", "eng_elevator", "goal_b"}) {
        core::SetEntityFrame(p, id, target);
        const auto back = core::EntityFrame(p, id);
        REQUIRE(back);
        CheckVec(ToGlm(back->pos), {3, 4, 5});
        if (id != "goal_b") {
            const auto x = back->rot * core::Vec3{1, 0, 0}, want = target.rot * core::Vec3{1, 0, 0};
            CheckVec(ToGlm(x), ToGlm(want));
        }
    }
}

TEST_CASE("Dragging a handle moves the selection as one undo step") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    core::ProjectData p;
    p.terrain_width = p.terrain_height = 65;
    p.terrain_heights.assign(65 * 65, 0.0f);
    const auto box = core::AddObstacle(p, core::ProxyShape::Box, {0, 0, 0});
    Editor ed(p);
    ed.selected = box;
    Viewport view(nullptr);
    const auto draw = [&] {
        ImGuizmo::BeginFrame();
        view.EditFrame(ed);
        ed.TickHistory(ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left));
    };
    ui.RunFrame(draw);
    view.camera.target = {0, 0, 1};
    view.camera.distance = 15;
    ImGuiIO& io = ImGui::GetIO();

    for (const EditTool tool : {EditTool::Move, EditTool::Rotate, EditTool::Scale}) {
        ed.tool = tool;
        // Sweep outward from the centre until a single-axis handle is under the mouse.
        const core::Transform before = ed.project.obstacles[0].transform;
        ImVec2 at(450, 300);
        bool found = false;
        for (int d = 24; d < 200 && !found; d += 3) {
            at = ImVec2(450.0f, 300.0f - static_cast<float>(d));  // up the screen: the Z handle, or a ring
            io.AddMousePosEvent(at.x, at.y);
            ui.RunFrame(draw);
            found = ImGuizmo::IsOver();
        }
        REQUIRE(found);
        io.AddMouseButtonEvent(0, true);
        ui.RunFrame(draw);
        for (int i = 1; i <= 5; ++i) {
            io.AddMousePosEvent(at.x + 6.0f * static_cast<float>(i), at.y - 8.0f * static_cast<float>(i));
            ui.RunFrame(draw);
        }
        io.AddMouseButtonEvent(0, false);
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        const core::Transform& t = ed.project.obstacles[0].transform;
        CHECK(ed.selected == box);
        if (tool == EditTool::Move) CHECK(t.pos != before.pos);
        if (tool == EditTool::Rotate) CHECK(t.rot_deg != before.rot_deg);
        if (tool == EditTool::Scale) CHECK(t.scale != before.scale);
        if (tool != EditTool::Move) CHECK(t.pos == before.pos);
        ed.Undo();
        CHECK(ed.project.obstacles[0].transform.pos == before.pos);
        CHECK(ed.project.obstacles[0].transform.rot_deg == before.rot_deg);
        CHECK(ed.project.obstacles[0].transform.scale == before.scale);
        CHECK(!ed.CanUndo());
    }
}

TEST_CASE("One set of handles moves, turns and scales everything selected") {
    tests::HeadlessUiHarness ui(ImVec2(900, 600));
    core::ProjectData p;
    p.terrain_width = p.terrain_height = 65;
    p.terrain_heights.assign(65 * 65, 0.0f);
    const auto a = core::AddObstacle(p, core::ProxyShape::Box, {-3, 0, 0}), b = core::AddObstacle(p, core::ProxyShape::Box, {3, 0, 0});
    const auto child = core::AddObstacle(p, core::ProxyShape::Box, {-3, 2, 0}), other = core::AddObstacle(p, core::ProxyShape::Box, {0, 9, 0});
    REQUIRE(core::MoveEntity(p, child, a));
    Editor ed(p);
    ed.SelectSeveral({a, child, b}, b);
    Viewport view(nullptr);
    const auto draw = [&] {
        ImGuizmo::BeginFrame();
        view.EditFrame(ed);
        ed.TickHistory(ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left));
    };
    ui.RunFrame(draw);
    view.camera.target = {0, 0, 1};
    view.camera.distance = 15;
    ImGuiIO& io = ImGui::GetIO();
    const auto at = [&](const std::string& id) { return ToGlm(core::EntityFrame(ed.project, id)->pos); };
    const auto scale = [&](size_t i) { return ToGlm(ed.project.obstacles[i].transform.scale); };

    for (const EditTool tool : {EditTool::Move, EditTool::Rotate, EditTool::Scale}) {
        ed.tool = tool;
        const glm::vec3 a0 = at(a), b0 = at(b), child0 = at(child), other0 = at(other), middle = (a0 + b0) * 0.5f;
        ImVec2 mouse(450, 300);
        bool found = false;
        for (int d = 24; d < 200 && !found; d += 3) {
            mouse = ImVec2(450.0f, 300.0f - static_cast<float>(d));
            io.AddMousePosEvent(mouse.x, mouse.y);
            ui.RunFrame(draw);
            found = ImGuizmo::IsOver();
        }
        REQUIRE(found);
        io.AddMouseButtonEvent(0, true);
        ui.RunFrame(draw);
        for (int i = 1; i <= 5; ++i) {
            io.AddMousePosEvent(mouse.x + 6.0f * static_cast<float>(i), mouse.y - 8.0f * static_cast<float>(i));
            ui.RunFrame(draw);
        }
        io.AddMouseButtonEvent(0, false);
        ui.RunFrame(draw);
        ui.RunFrame(draw);
        CHECK(ed.Selection().size() == 3);
        CHECK(at(other) == other0);
        if (tool == EditTool::Move) {
            CHECK(glm::length(at(a) - a0) > 0.1f);
            CheckVec(at(b) - b0, at(a) - a0);
            CheckVec(at(child) - child0, at(a) - a0);  // once, not twice
        } else if (tool == EditTool::Rotate) {
            CHECK(ed.project.obstacles[0].transform.rot_deg != core::Vec3{0, 0, 0});
            CheckVec((at(a) + at(b)) * 0.5f, middle);
            CHECK(glm::length(at(a) - at(b)) == doctest::Approx(glm::length(a0 - b0)));
            CHECK(glm::length(at(a) - at(child)) == doctest::Approx(glm::length(a0 - child0)));
        } else {
            const float f = scale(0).x;
            CHECK(std::abs(f - 1) > 0.05f);
            for (const size_t i : {0u, 1u, 2u}) CheckVec(scale(i), {f, f, f});
            CheckVec(at(a), middle + (a0 - middle) * f);
            CheckVec(at(child), middle + (child0 - middle) * f);
            CheckVec(scale(3), {1, 1, 1});
        }
        ed.Undo();
        CHECK(at(a) == a0);
        CHECK(at(child) == child0);
        CHECK(!ed.CanUndo());
    }
}

TEST_CASE("Create, import a model, save, export, re-import: nothing is lost") {
    TempDir tmp;
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    AppConfigManager config;
    std::string err;
    const auto snapshot = [](core::ProjectData p) {
        p.project_dir.clear();
        return core::ProjectToJson(p);
    };

    const fs::path dir = tmp.path / "scene";
    json built;
    std::vector<float> terrain;
    {
        StudioWorkspace ws(NewProject(dir), config, core::GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        Editor& ed = ws.State();
        ui.RunRootFrame(draw);

        ws.ImportModel(MakeBot(tmp.path));
        ui.RunRootFrame(draw);
        ui.RunRootFrame(draw);
        CHECK(!ws.ModelDialog().IsOpen());  // only in the Content Browser
        CHECK(ed.project.obstacles.empty());
        CHECK(ws.Browser().Selected() == "Content/Imported/bot.glb");
        AssetDrop bot, rock;
        bot.kind = rock.kind = -1;
        std::strcpy(bot.glb, "assets/bot.glb");
        std::strcpy(rock.glb, "assets/rock.glb");
        AddAsset(ed, bot);
        ui.RunRootFrame(draw);
        REQUIRE(ws.ModelDialog().IsOpen());
        CHECK(ws.ModelDialog().split);
        ws.ModelDialog().unit = 1;
        ws.ModelDialog().Confirm(ed);
        REQUIRE(ed.project.obstacles.size() == 2);
        const std::string model = ed.selected;
        core::AddRobot(ed.project, {0, 0, 1});
        REQUIRE(core::MoveEntity(ed.project, model, core::kRobotId));
        REQUIRE(ed.project.parts.size() == 2);

        ws.ImportModel(MakeBot(tmp.path, "rock.glb"));
        ed.Select(kSelectEnvironment);
        AddAsset(ed, rock);
        ui.RunRootFrame(draw);
        ws.ModelDialog().split = false;
        ws.ModelDialog().Confirm(ed);
        REQUIRE(ed.project.obstacles.size() == 1);

        // Everything a user can build so far, with values that are not defaults.
        auto& p = ed.project;
        p.terrain_heights[1234] = 7.5f;
        p.sim.base_wind = {1, 2, 3};
        core::AddEngine(p, core::EngineKind::Hinge, p.parts[1].id);
        core::AddSensor(p, core::SensorKind::DopplerRadar, p.parts[0].id);
        core::MirrorEntity(p, p.parts[1].id, 1);
        core::AddTrigger(p, core::TriggerKind::KillZone, {1, 2, 3});
        p.rewards.crash_penalty = 12;
        p.trainer.algo = "SAC";
        core::AddNode(p.blueprint, core::NodeType::CustomCode, {5, 6});
        p.blueprint.nodes.back().code_body = "return x * 2  # \u00e9";
        ed.Changed();
        ui.RunRootFrame(draw);
        CHECK(ed.Dirty());
        REQUIRE(ed.Save());
        CHECK(!ed.Dirty());
        built = snapshot(p);
        terrain = p.terrain_heights;
    }

    const auto check = [&](const core::ProjectData& p) {
        CHECK(snapshot(p) == built);
        CHECK(p.terrain_heights == terrain);
        CHECK(MissingModels(p).empty());
        ModelCache models;
        for (const auto& part : p.parts) {
            const auto m = models.Get(p.project_dir, part.glb_relpath);
            REQUIRE(m);
            CHECK(m->FindNode(part.glb_node));
        }
        CHECK(FileBytes(fs::path(p.project_dir) / "assets/bot.glb") == FileBytes(tmp.path / "bot.glb"));
    };

    core::ProjectData reopened;
    REQUIRE_MESSAGE(LoadProjectFromDisk(dir, reopened, err), err);
    check(reopened);

    const fs::path archive = tmp.path / "out/scene.brn";
    REQUIRE_MESSAGE(ExportBrnPackage(dir, archive, err), err);
    fs::rename(dir, tmp.path / "elsewhere");  // the package must not depend on the original folder
    core::ProjectData imported;
    REQUIRE_MESSAGE(ImportBrnPackage(archive, tmp.path / "imports", imported, err), err);
    check(imported);

    // A second generation: export the import, and import that.
    REQUIRE(SaveProjectToDisk(imported, err));
    REQUIRE_MESSAGE(ExportBrnPackage(imported.project_dir, tmp.path / "again.brn", err), err);
    core::ProjectData third;
    REQUIRE_MESSAGE(ImportBrnPackage(tmp.path / "again.brn", tmp.path / "imports", third, err), err);
    check(third);
}

TEST_CASE("Damaged projects and packages fail loudly instead of losing data") {
    TempDir tmp;
    std::string err;
    core::ProjectData p = NewProject(tmp.path / "scene"), q;
    std::string rel;
    REQUIRE_MESSAGE(ImportModelFile(MakeBot(tmp.path), p.project_dir, rel, err), err);
    CHECK(rel == "assets/bot.glb");
    REQUIRE(ImportModelFile(tmp.path / "bot.glb", p.project_dir, rel, err));
    CHECK(rel == "assets/bot.glb");  // the same file is reused
    CHECK(ListModels(p.project_dir).size() == 1);

    GlbModel m;
    REQUIRE(LoadGlb(tmp.path / "bot.glb", m, err));
    AddModel(p, m, rel, {});
    REQUIRE(SaveProjectToDisk(p, err));
    const fs::path archive = tmp.path / "scene.brn";
    REQUIRE_MESSAGE(ExportBrnPackage(p.project_dir, archive, err), err);

    // A failed export must leave the previous package alone.
    const std::string good = FileBytes(archive);
    const fs::path mesh = fs::path(p.project_dir) / rel;
    fs::rename(mesh, tmp.path / "hidden.glb");
    CHECK(!ExportBrnPackage(p.project_dir, archive, err));
    CHECK(err.find("bot.glb") != std::string::npos);
    CHECK(FileBytes(archive) == good);
    fs::rename(tmp.path / "hidden.glb", mesh);

    const fs::path terrain = fs::path(p.project_dir) / "terrain.bin";
    fs::resize_file(terrain, 100);
    CHECK(!LoadProjectFromDisk(p.project_dir, q, err));
    CHECK(err.find("terrain.bin") != std::string::npos);

    // Cut or flipped archives never leave a half-imported project behind.
    for (const size_t n : {good.size() / 4, good.size() / 2, good.size() - 10}) {
        std::ofstream(tmp.path / "bad.brn", std::ios::binary) << good.substr(0, n);
        CHECK(!ImportBrnPackage(tmp.path / "bad.brn", tmp.path / "in", q, err));
    }
    std::string flipped = good;
    flipped[200] = static_cast<char>(flipped[200] ^ 0x55);
    std::ofstream(tmp.path / "bad.brn", std::ios::binary) << flipped;
    CHECK(!ImportBrnPackage(tmp.path / "bad.brn", tmp.path / "in", q, err));
    CHECK(fs::is_empty(tmp.path / "in"));
}

namespace {
using Corners = std::vector<glm::vec3>;

// A closed box from lo to hi, 12 triangles facing outward.
Corners BoxCorners(glm::vec3 lo, glm::vec3 hi) {
    const int idx[36] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    Corners out;
    for (int i : idx) out.push_back({i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
    return out;
}

std::string BinaryStl(const Corners& c, std::string header) {
    header.resize(80, ' ');
    const auto put = [&](const void* p, size_t n) { header.append(static_cast<const char*>(p), n); };
    const auto count = static_cast<uint32_t>(c.size() / 3);
    put(&count, 4);
    const float normal[3] = {};  // many exporters leave it empty
    for (size_t i = 0; i < c.size(); i += 3) {
        put(normal, 12);
        for (size_t k = 0; k < 3; ++k) put(&c[i + k].x, 12);
        put("\0\0", 2);
    }
    return header;
}

std::string TextStl(const Corners& c, const std::string& name) {
    std::string s = "solid " + name + "\r\n";
    for (size_t i = 0; i < c.size(); i += 3) {
        s += "  facet normal nan 0 0\r\n    outer loop\r\n";
        for (size_t k = 0; k < 3; ++k) {
            s += "      vertex " + std::to_string(c[i + k].x) + " " + std::to_string(c[i + k].y) + " " + std::to_string(c[i + k].z) + "\r\n";
        }
        s += "    endloop\r\n  endfacet\r\n";
    }
    return s + "endsolid " + name + "\r\n";
}
}  // namespace

TEST_CASE("Binary and text .stl files are read, damaged ones are refused") {
    GlbModel m;
    std::string err;
    const Corners box = BoxCorners({-10, -20, 0}, {30, 20, 50});
    // "solid" in a binary header must not make it a text file.
    for (const std::string& bytes : {BinaryStl(box, "solid made by some CAD tool"), BinaryStl(box, "x") + "extra", TextStl(box, "")}) {
        REQUIRE_MESSAGE(ParseStl(bytes, "bracket", m, err), err);
        REQUIRE(m.nodes.size() == 1);
        CHECK(m.nodes[0].name == "bracket");
        CHECK(m.triangles == 12);
        CheckVec(m.lo, {-10, -20, 0});  // Z stays up
        CheckVec(m.hi, {30, 20, 50});
        for (const Vertex& v : m.nodes[0].primitives[0].mesh.vertices) {
            CHECK(glm::dot(v.normal, v.pos - m.Center()) > 0);
        }
    }

    const std::string two = TextStl(box, "Left arm facet \xfc") + TextStl(BoxCorners({40, 0, 0}, {50, 10, 10}), "Wheel");
    REQUIRE_MESSAGE(ParseStl(two, "robot", m, err), err);
    REQUIRE(m.nodes.size() == 2);
    CHECK(m.nodes[0].name == "Left arm facet _");
    CHECK(m.nodes[1].name == "Wheel");
    CHECK(m.FindNode(1) == &m.nodes[1]);
    CheckVec(m.hi, {50, 20, 50});

    const std::string bin = BinaryStl(box, "x"), text = TextStl(box, "a");
    Corners bad = box;
    bad[4].y = std::numeric_limits<float>::quiet_NaN();
    std::string polygon = text;
    polygon.insert(polygon.find("    endloop"), "      vertex 1 2 3\r\n");
    for (const std::string& bytes : {std::string("x"), std::string(200, '\xff'), bin.substr(0, bin.size() - 1), bin.substr(0, 84), bin.substr(0, 90),
                                     text.substr(0, text.size() / 2), text.substr(0, text.rfind("endsolid")), std::string("solid a\nendsolid a\n"),
                                     std::string("solid but not a model"), BinaryStl(bad, "x"), BinaryStl({}, "x"), polygon}) {
        err.clear();
        CHECK(!ParseStl(bytes, "bad", m, err));
        CHECK(!err.empty());
    }
}

TEST_CASE("An .stl can be imported in millimetres, put in the robot, saved and exported") {
    TempDir tmp;
    tests::HeadlessUiHarness ui(ImVec2(1440, 880));
    AppConfigManager config;
    std::string err;
    const fs::path dir = tmp.path / "scene", file = tmp.path / "Arm.STL";
    std::ofstream(file, std::ios::binary) << TextStl(BoxCorners({1000, 0, 0}, {1100, 200, 300}), "Base") + TextStl(BoxCorners({1100, 0, 0}, {1150, 50, 50}), "Tip");
    {
        StudioWorkspace ws(NewProject(dir), config, core::GetBuildInfo());
        const auto draw = [&] { ws.Render(nullptr, "headless"); };
        ui.RunRootFrame(draw);
        ws.ImportModel(file);
        AssetDrop arm;
        arm.kind = -1;
        std::strcpy(arm.glb, "assets/Arm.STL");
        AddAsset(ws.State(), arm);
        for (int i = 0; i < 3; ++i) ui.RunRootFrame(draw);
        REQUIRE(ws.ModelDialog().IsOpen());
        CHECK(ws.ModelDialog().unit == 2);
        CHECK(ws.ModelDialog().split);
        Editor& ed = ws.State();
        ws.ModelDialog().Confirm(ed);
        REQUIRE(ed.project.obstacles.size() == 2);
        const auto& base = ed.project.obstacles[0];
        CHECK(base.name == "Base");
        CheckVec(ToGlm(base.half_extents) * base.transform.scale[0], {0.05f, 0.1f, 0.15f});
        const std::string group = ed.selected;
        core::AddRobot(ed.project, {0, 0, 1});
        REQUIRE(core::MoveEntity(ed.project, group, core::kRobotId));
        CHECK(ed.project.parts.size() == 2);
        ed.Changed();
        REQUIRE(ed.Save());
    }
    CHECK(ListModels(dir.string()).size() == 1);
    REQUIRE_MESSAGE(ExportBrnPackage(dir, tmp.path / "a.brn", err), err);
    core::ProjectData p;
    REQUIRE_MESSAGE(ImportBrnPackage(tmp.path / "a.brn", tmp.path / "in", p, err), err);
    ModelCache models;
    REQUIRE(p.parts.size() == 2);
    for (const auto& part : p.parts) {
        const auto m = models.Get(p.project_dir, part.glb_relpath);
        REQUIRE(m);
        CHECK(m->FindNode(part.glb_node));
    }
}

namespace {
void Write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

// Two pixels: red above blue, as an uncompressed 24-bit .tga, which is simple to write by hand.
std::string TwoPixels() {
    std::string s(18, '\0');
    s[2] = 2;
    s[12] = 1;
    s[14] = 2;
    s[16] = 24;
    s[17] = 0x20;  // top row first
    return s + std::string("\x00\x00\xff\xff\x00\x00", 6);  // blue, green, red
}

float Area(const GlbNode& n) {
    float sum = 0;
    for (const auto& prim : n.primitives) {
        const auto& mesh = prim.mesh;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const glm::vec3 a = mesh.vertices[mesh.indices[i]].pos;
            sum += glm::length(glm::cross(mesh.vertices[mesh.indices[i + 1]].pos - a, mesh.vertices[mesh.indices[i + 2]].pos - a)) / 2;
        }
    }
    return sum;
}
}  // namespace

TEST_CASE("An .obj keeps its pieces, colors and textures in one project file") {
    TempDir tmp;
    const fs::path project = tmp.path / "p", src = tmp.path / "src";
    Write(src / "my colors.mtl", "newmtl Red paint\nKd 0.8 0.1 0.2\nnewmtl Wood\nKd 0 0 0\nmap_Kd -s 1 1 1 -clamp on C:\\Users\\me\\two px.tga\n");
    Write(src / "two px.tga", TwoPixels());
    // An L shape, so a simple fan would cover the missing corner. Then a textured triangle.
    Write(src / "Shape.OBJ",
          "# comment\r\nmtllib my colors.mtl\r\no Plate\r\nv 0 0 0\r\nv 2 0 0\r\nv 2 1 0\r\nv 1 1 0\r\nv 1 2 0\r\nv 0 2 0\r\n"
          "usemtl Red paint\r\nf 6 1 2 \\\r\n 3 4 5\r\n"
          "o Leaf\r\nv 0 0 1\r\nv 1 0 1\r\nv 0 1 1\r\nvt 0 0\r\nvt 1 0\r\nvt 0 1\r\nvn 0 0 1\r\nusemtl Wood\r\nf -3/1/1 -2/2/1 -1/3/1\r\n");
    std::string rel, err;
    REQUIRE_MESSAGE(ImportModelFile(src / "Shape.OBJ", project, rel, err), err);
    CHECK(rel == "assets/Shape.glb");
    REQUIRE(ImportModelFile(src / "Shape.OBJ", project, rel, err));
    CHECK(rel == "assets/Shape.glb");  // the same model is reused
    fs::remove_all(src);               // nothing outside the project is needed any more

    GlbModel m;
    REQUIRE_MESSAGE(LoadModel(project / rel, m, err), err);
    CHECK(!m.missing_textures);
    REQUIRE(m.nodes.size() == 2);
    CHECK(m.nodes[0].name == "Plate");
    CHECK(Area(m.nodes[0]) == doctest::Approx(3));
    const auto& plate = m.nodes[0].primitives.at(0);
    CheckVec(plate.color, {0.8f, 0.1f, 0.2f});
    CHECK(plate.image == -1);
    CheckVec(plate.mesh.vertices[0].normal, {1, 0, 0});  // +Z in the file is our forward
    const auto& leaf = m.nodes[1].primitives.at(0);
    CheckVec(leaf.color, {1, 1, 1});  // black Kd must not hide the texture
    CHECK(leaf.mesh.vertices[0].uv == glm::vec2(0, 1));
    REQUIRE(leaf.image == 0);
    REQUIRE(m.images[0].rgba.size() == 8);
    CHECK(m.images[0].rgba[0] == 255);
    CHECK(m.images[0].rgba[6] == 255);

    // Per-point colors, groups instead of objects, and a material file that was left behind.
    Write(src / "g.obj", "mtllib gone.mtl\nv 0 0 0 1 0 0\nv 1 0 0 1 0 0\nv 0 1 0 1 0 0\ng A\nusemtl X\nf 1 2 3\ng B\nf 1 3 2\ng A\nf 1 2 3\n");
    REQUIRE_MESSAGE(ImportModelFile(src / "g.obj", project, rel, err), err);
    REQUIRE(LoadModel(project / rel, m, err));
    CHECK(m.missing_textures);
    CHECK(m.nodes.size() == 2);
    CHECK((m.nodes[0].primitives.at(0).mesh.vertices[0].rgba & 0xFFFFFF) == 0xFF);

    for (const char* bad : {"", "hello", "v 0 0\n", "v 0 0 nan\n", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 4\n", "v 0 0 0\nf 1 1 0\n", "v 0 0 0\nv 1 0 0\nf 1 2\n",
                            "v 0 0 0\nf 1 -2 1\n", "v 0 0 0\nf a b c\n", "v 1 1 1\nf 1/9 1/9 1/9\n"}) {
        Write(src / "bad.obj", bad);
        err.clear();
        CHECK(!ImportModelFile(src / "bad.obj", project, rel, err));
        CHECK(!err.empty());
    }
}

TEST_CASE("A .gltf is packed into one file with its data and textures") {
    TempDir tmp;
    const fs::path project = tmp.path / "p", src = tmp.path / "src";
    std::string bin, err, rel;
    json doc = BoxDocument(bin);
    doc["buffers"] = {{{"byteLength", 96}, {"uri", "data%20files/points.bin"}},
                      {{"byteLength", 72}, {"uri", "faces.bin"}}};
    doc["bufferViews"][1] = {{"buffer", 1}, {"byteLength", 72}};
    doc["images"] = {{{"uri", "wood.tga"}}, {{"uri", "../secret.tga"}}};
    doc["textures"] = {{{"source", 0}}, {{"source", 1}}};
    doc["materials"] = {{{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}}};
    Write(src / "data files/points.bin", bin.substr(0, 96));
    Write(src / "faces.bin", bin.substr(96));
    Write(src / "wood.tga", TwoPixels());
    Write(tmp.path / "secret.tga", TwoPixels());
    Write(src / "bot.gltf", doc.dump());
    REQUIRE_MESSAGE(ImportModelFile(src / "bot.gltf", project, rel, err), err);
    CHECK(rel == "assets/bot.glb");

    GlbModel packed, plain;
    REQUIRE_MESSAGE(LoadModel(project / rel, packed, err), err);
    REQUIRE(LoadGlb(MakeBot(tmp.path), plain, err));
    CHECK(packed.nodes.size() == plain.nodes.size());
    CheckVec(packed.lo, plain.lo);
    CheckVec(packed.hi, plain.hi);
    REQUIRE(packed.images.size() == 2);
    CHECK(packed.images[0].rgba.size() == 8);
    CHECK(packed.images[1].rgba.empty());  // files outside the model's folder are never read

    // A missing texture is only a warning, missing geometry is not.
    doc["meshes"][0]["primitives"][0]["material"] = 0;
    Write(src / "bot.gltf", doc.dump());
    fs::remove(src / "wood.tga");
    REQUIRE_MESSAGE(ImportModelFile(src / "bot.gltf", project, rel, err), err);
    REQUIRE(LoadModel(project / rel, packed, err));
    CHECK(packed.missing_textures);
    fs::remove(src / "faces.bin");
    CHECK(!ImportModelFile(src / "bot.gltf", project, rel, err));
    CHECK(err.find("faces.bin") != std::string::npos);
    Write(src / "faces.bin", "short");
    CHECK(!ImportModelFile(src / "bot.gltf", project, rel, err));

    // Everything inside the .gltf itself.
    json one = {{"asset", {{"version", "2.0"}}}, {"scenes", {{{"nodes", {0}}}}}, {"nodes", {{{"mesh", 0}}}},
                {"meshes", {{{"primitives", {{{"attributes", {{"POSITION", 0}}}}}}}}},
                {"accessors", {{{"bufferView", 0}, {"componentType", 5121}, {"count", 3}, {"type", "VEC3"}}}},
                {"bufferViews", {{{"buffer", 0}, {"byteLength", 9}}}},
                {"buffers", {{{"byteLength", 9}, {"uri", "data:application/octet-stream;base64,AAAAAQAAAAEA"}}}}};
    Write(src / "one.gltf", one.dump());
    REQUIRE_MESSAGE(ImportModelFile(src / "one.gltf", project, rel, err), err);
    for (const char* bad : {"{", "[]", "{}", R"({"asset":1,"buffers":3})", R"({"asset":{"version":"2.0"},"bufferViews":[{"buffer":7}]})"}) {
        Write(src / "bad.gltf", bad);
        err.clear();
        CHECK(!ImportModelFile(src / "bad.gltf", project, rel, err));
        CHECK(!err.empty());
    }
    CHECK(ListModels(project.string()).size() == 3);  // failed imports leave nothing behind
}

TEST_CASE("The robot and its first object are always in the same place") {
    TempDir tmp;
    const auto model = std::make_shared<GlbModel>();
    std::string err;
    REQUIRE(LoadGlb(MakeBot(tmp.path), *model, err));
    Editor ed(NewProject(tmp.path / "p"));
    auto& p = ed.project;
    core::AddRobot(p, {5, 6, 0});

    // Dropped from the Content Browser: it comes to the robot and stands on the ground there.
    AddModelDialog dialog;
    dialog.Open("assets/bot.glb", model, {core::kRobotId, {}, {}});
    dialog.Confirm(ed);
    REQUIRE(p.parts.size() == 2);
    CHECK(core::ParentOf(p, ed.selected) == core::kRobotId);
    CheckVec(ToGlm(core::EntityFrame(p, ed.selected)->pos), ToGlm(p.robot_pose.pos));
    CHECK(p.robot_pose.pos[0] == doctest::Approx(5));
    CHECK(p.robot_pose.pos[1] == doctest::Approx(6));
    CHECK(core::BoundsOf(p, core::kRobotId)->lo[2] == doctest::Approx(0).epsilon(0.001));

    // The next one starts on the robot too, without moving it.
    const auto pose = p.robot_pose;
    PlaceAsset(ed, {1, {}}, {core::kRobotId, {}, {}});
    CHECK(p.robot_pose.pos == pose.pos);
    CheckVec(ToGlm(core::EntityFrame(p, ed.selected)->pos), ToGlm(pose.pos));

    // Built in the scene first: the robot comes to the first object, and the layout stays as it was.
    core::RemoveEntity(p, core::kRobotId);
    const auto body = core::AddObstacle(p, core::ProxyShape::Box, {10, 0, 0});
    const auto wheel = core::AddObstacle(p, core::ProxyShape::Sphere, {10, 2, 0});
    const auto rack = core::AddContainer(p, "");
    core::AddRobot(p, {0, 0, 0});
    REQUIRE(core::MoveEntity(p, rack, core::kRobotId));  // empty, so nothing to come to
    CHECK(p.robot_pose.pos == core::Vec3{0, 0, 0});
    REQUIRE(core::MoveEntity(p, body, core::kRobotId));
    CHECK(p.robot_pose.pos == core::EntityFrame(p, body)->pos);
    REQUIRE(core::MoveEntity(p, wheel, core::kRobotId));
    CheckVec(ToGlm(core::EntityFrame(p, body)->pos), {10, 0, 1});
    CheckVec(ToGlm(core::EntityFrame(p, wheel)->pos), {10, 2, 1});
}
