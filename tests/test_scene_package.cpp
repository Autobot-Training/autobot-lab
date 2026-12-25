#include "core/graph.h"
#include "core/scene_json.h"
#include "studio/package.h"
#include "studio/serializer.h"

#include "core/scene_ops.h"

#include <doctest/doctest.h>
#include <miniz.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace boron;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() /
        ("boron_pkg_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

}  // namespace

TEST_CASE("Every scene section survives save and load") {
    TempDir tmp;
    std::string err;
    core::ProjectData p;
    REQUIRE(studio::CreateNewProjectOnDisk(
        tmp.path / "plane", "Plane", core::ProjectTemplateKind::StarterRcPlane, 4, p, err));

    p.triggers.push_back({"kill_1", "Kill Zone", core::TriggerKind::KillZone, {1, 2, 3}, {4, 5, 6}, 0, 0});
    p.obstacles[0].mass = 2.5f;
    p.parts[1].aero.stall_deg = 17.0f;
    p.sensors[0].geomgroup_mask = 0b10010;
    p.terrain_heights[7] = 3.25f;
    auto& g = p.blueprint;
    const int custom = core::AddNode(g, core::NodeType::CustomCode, {12, 34});
    core::FindNode(g, custom)->code_body = "return x\n";
    core::FindNode(g, custom)->params["out_features"] = 32;
    const int in = g.pins.end()[-2].id;
    REQUIRE(core::Connect(g, core::AddSignal(p, "part_wing_l", "airflow"), in));
    g.groups = {{g.next_id++, "Core", {1, 2, 3, 4}, {0, 0, 1}, true}};
    p.rewards.custom_python = "def custom_reward(s, a, r): return r";
    p.trainer.algo = "SAC";
    REQUIRE_MESSAGE(studio::SaveProjectToDisk(p, err), err);

    core::ProjectData q;
    REQUIRE_MESSAGE(studio::LoadProjectFromDisk(p.project_dir, q, err), err);
    CHECK(core::ProjectToJson(p) == core::ProjectToJson(q));
    CHECK(q.terrain_heights == p.terrain_heights);
    CHECK(!fs::exists(tmp.path / "plane" / "project.json.tmp"));
}

TEST_CASE("Schema v1 projects migrate; newer or malformed ones are rejected") {
    const auto v1 = nlohmann::json::parse(R"({
        "schema_version": 1, "metadata": {"name": "Old"},
        "environment": {"triggers": [{"id": "goal_b", "kind": "GoalZone", "pos": [45, 0, 12], "radius": 6}]},
        "robot_rig": {"engines": [{"id": "e", "name": "E", "kind": "Hinge", "max_force": 4.5}]},
        "blueprint": {"nodes": [], "links": [], "groups": []},
        "rewards": {"tier1_crash_penalty": 25}})");
    core::ProjectData p;
    std::string err;
    REQUIRE_MESSAGE(core::ProjectFromJson(v1, p, err), err);
    CHECK(p.triggers.at(0).half_extents[0] == 6.0f);
    CHECK(p.engines.at(0).kind == core::EngineKind::Hinge);
    CHECK(p.engines.at(0).part_id == p.parts.at(0).id);
    CHECK(p.engines.at(0).friction == 0);  // it moves as it did before the setting existed
    CHECK(p.rewards.crash_penalty == 25.0f);
    CHECK(p.has_robot);

    // Before v4 the robot stood at the spawn point, had one root part, and meshes were centred.
    const auto v3 = nlohmann::json::parse(R"({
        "schema_version": 3,
        "environment": {"triggers": [{"id": "s", "kind": "SpawnPoint", "pos": [4, 5, 6]}],
                        "obstacles": [{"id": "o", "glb_relpath": "assets/a.glb"}, {"id": "t"}]},
        "robot_rig": {"name": "Bot", "containers": [{"id": "c", "parent_id": "root"}],
                      "parts": [{"id": "root", "parent_id": ""}, {"id": "arm", "parent_id": "c", "transform": {"pos": [1, 0, 0]}}]}})");
    core::ProjectData old;
    REQUIRE_MESSAGE(core::ProjectFromJson(v3, old, err), err);
    CHECK(old.has_robot);
    CHECK(old.robot_name == "Bot");
    CHECK(old.parts[0].parent_id == core::kRobotId);
    CHECK(core::EntityFrame(old, "arm")->pos == core::Vec3{5, 5, 6});
    CHECK(old.obstacles[0].mesh_centered);
    CHECK(!old.obstacles[1].mesh_centered);
    core::ProjectData blank;
    REQUIRE(core::ProjectFromJson({{"schema_version", 3}}, blank, err));
    CHECK(!blank.has_robot);

    // Before v6 two switches decided about touching for the whole robot.
    auto v5 = core::ProjectToJson(old);
    v5["schema_version"] = 5;
    v5["rewards"]["crash_on_terrain"] = false;
    v5["rewards"]["crash_on_objects"] = true;
    core::ProjectData touch;
    REQUIRE_MESSAGE(core::ProjectFromJson(v5, touch, err), err);
    CHECK(touch.parts.size() == 2);
    for (const auto& part : touch.parts) {
        CHECK(part.touch_ground == core::TouchRule::Allowed);
        CHECK(part.touch_objects == core::TouchRule::Automatic);
    }
    CHECK_FALSE(core::ProjectToJson(touch)["rewards"].contains("crash_on_terrain"));

    CHECK(!core::ProjectFromJson({{"schema_version", 99}}, p, err));
    CHECK(!core::ProjectFromJson({{"metadata", {{"name", 5}}}}, p, err));
}

TEST_CASE(".brn export and import round-trips a project") {
    TempDir tmp;
    std::string err;
    core::ProjectData p;
    REQUIRE(studio::CreateNewProjectOnDisk(
        tmp.path / "rover", "Rover", core::ProjectTemplateKind::GroundRoverMaze, 4, p, err));
    std::ofstream(tmp.path / "rover/assets/bot.glb", std::ios::binary) << "glTFdata";
    fs::create_directories(tmp.path / "rover/exports");
    std::ofstream(tmp.path / "rover/exports/skip.txt") << "x";

    const fs::path pkg = tmp.path / "rover.brn";
    REQUIRE_MESSAGE(studio::ExportBrnPackage(p.project_dir, pkg, err), err);

    core::ProjectData q;
    REQUIRE_MESSAGE(studio::ImportBrnPackage(pkg, tmp.path, q, err), err);
    CHECK(fs::path(q.project_dir).filename() == "rover_2");  // never overwrites the original
    CHECK(core::ProjectToJson(p) == core::ProjectToJson(q));
    CHECK(q.terrain_heights == p.terrain_heights);
    CHECK(fs::file_size(fs::path(q.project_dir) / "assets/bot.glb") == 8);
    CHECK(!fs::exists(fs::path(q.project_dir) / "exports"));
}

TEST_CASE(".brn import rejects path traversal and non-archives") {
    TempDir tmp;
    const fs::path evil = tmp.path / "evil.brn";
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_file(&zip, evil.string().c_str(), 0));
    mz_zip_writer_add_mem(&zip, "project.json", "{}", 2, MZ_DEFAULT_LEVEL);
    mz_zip_writer_add_mem(&zip, "../escaped.txt", "x", 1, MZ_DEFAULT_LEVEL);
    mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);

    core::ProjectData p;
    std::string err;
    const fs::path dest = tmp.path / "out";
    CHECK(!studio::ImportBrnPackage(evil, dest, p, err));
    CHECK(!fs::exists(tmp.path / "escaped.txt"));
    CHECK(fs::is_empty(dest));

    std::ofstream(tmp.path / "junk.brn") << "not a zip";
    CHECK(!studio::ImportBrnPackage(tmp.path / "junk.brn", dest, p, err));
}

TEST_CASE("Environment and robot rig import from another project") {
    TempDir tmp;
    std::string err;
    core::ProjectData plane, rover;
    REQUIRE(studio::CreateNewProjectOnDisk(tmp.path / "plane", "Plane", core::ProjectTemplateKind::StarterRcPlane, 4, plane, err));
    REQUIRE(studio::CreateNewProjectOnDisk(tmp.path / "rover", "Rover", core::ProjectTemplateKind::GroundRoverMaze, 4, rover, err));
    std::ofstream(tmp.path / "plane/assets/bot.glb") << "plane mesh";
    std::ofstream(tmp.path / "rover/assets/bot.glb") << "rover mesh";
    plane.parts[0].glb_relpath = "assets/bot.glb";
    REQUIRE(studio::SaveProjectToDisk(plane, err));

    const int layer = core::AddNode(rover.blueprint, core::NodeType::Linear, {0, 0});
    const size_t nodes = rover.blueprint.nodes.size(), walls = rover.obstacles.size();
    REQUIRE(core::FindSignalPin(rover, "sens_front_rayfan", "reading"));

    REQUIRE_MESSAGE(studio::ImportRobotRigFrom(plane.project_dir, rover, err), err);
    CHECK(rover.parts.size() == plane.parts.size());
    CHECK(rover.engines.size() == 5);
    CHECK(rover.parts[0].glb_relpath == "assets/bot_2.glb");  // the rover's own bot.glb is kept
    CHECK(fs::exists(tmp.path / "rover/assets/bot_2.glb"));
    CHECK(core::FindNode(rover.blueprint, layer));
    CHECK(rover.blueprint.nodes.size() == nodes);
    CHECK(!core::FindSignalPin(rover, "sens_front_rayfan", "reading"));
    CHECK(core::FindSignalPin(rover, "sens_nose_rayfan", "reading"));
    CHECK(rover.obstacles.size() == walls);  // environment untouched

    REQUIRE_MESSAGE(studio::ImportEnvironmentFrom(plane.project_dir, rover, err), err);
    CHECK(rover.obstacles.size() == plane.obstacles.size());
    CHECK(rover.terrain_heights == plane.terrain_heights);
    CHECK(rover.sim.base_wind == plane.sim.base_wind);

    CHECK(!studio::ImportRobotRigFrom(rover.project_dir, rover, err));
    core::ProjectData empty;
    REQUIRE(studio::CreateNewProjectOnDisk(tmp.path / "empty", "Empty", core::ProjectTemplateKind::EmptyArena, 4, empty, err));
    CHECK(!empty.has_robot);
    CHECK(!studio::ImportRobotRigFrom(empty.project_dir, rover, err));
    CHECK(rover.has_robot);
    CHECK(!studio::ImportEnvironmentFrom(tmp.path / "missing", rover, err));
    plane.parts[0].glb_relpath = "../secret.glb";
    REQUIRE(studio::SaveProjectToDisk(plane, err));
    const size_t before = rover.parts.size();
    CHECK(!studio::ImportRobotRigFrom(plane.project_dir, rover, err));
    CHECK(rover.parts.size() == before);
}

TEST_CASE("The hierarchy survives save, export and import, and joins another project without clashes") {
    TempDir tmp;
    std::string err;
    core::ProjectData p;
    REQUIRE(studio::CreateNewProjectOnDisk(tmp.path / "a", "A", core::ProjectTemplateKind::StarterRcPlane, 4, p, err));
    const auto forest = core::AddContainer(p, "");
    core::SetEntityFrame(p, forest, {core::MatFromEulerDeg({0, 0, 30}), {10, 5, 0}});
    const auto grove = core::AddContainer(p, forest);
    const std::string tree = p.obstacles.front().id;
    REQUIRE(core::MoveEntity(p, tree, grove));
    REQUIRE(core::MoveEntity(p, p.triggers.back().id, forest, grove));
    const auto rack = core::AddContainer(p, p.parts.front().id);
    REQUIRE(core::MoveEntity(p, p.sensors.back().id, rack));
    const auto tree_at = core::EntityFrame(p, tree)->pos;
    REQUIRE(studio::SaveProjectToDisk(p, err));

    core::ProjectData q, r;
    REQUIRE_MESSAGE(studio::LoadProjectFromDisk(p.project_dir, q, err), err);
    CHECK(core::ProjectToJson(p) == core::ProjectToJson(q));
    CHECK(core::ChildrenOf(q, forest) == core::ChildrenOf(p, forest));
    CHECK(core::ChildrenOf(q, forest).size() == 2);

    REQUIRE_MESSAGE(studio::ExportBrnPackage(p.project_dir, tmp.path / "a.brn", err), err);
    REQUIRE_MESSAGE(studio::ImportBrnPackage(tmp.path / "a.brn", tmp.path / "in", r, err), err);
    CHECK(core::ProjectToJson(p) == core::ProjectToJson(r));

    // Another project already uses the ids container_1 to container_3, for the other tree each time.
    core::ProjectData other;
    REQUIRE(studio::CreateNewProjectOnDisk(tmp.path / "b", "B", core::ProjectTemplateKind::GroundRoverMaze, 4, other, err));
    for (int i = 0; i < 3; ++i) core::AddContainer(other, other.parts.front().id);
    REQUIRE_MESSAGE(studio::ImportEnvironmentFrom(p.project_dir, other, err), err);
    CHECK(other.containers.size() == 6);  // the three, and those of the plane's trees
    const auto grove_b = core::ParentOf(other, tree);
    CHECK(!core::InRobot(other, grove_b));
    CHECK(!core::ParentOf(other, grove_b).empty());
    for (size_t i = 0; i < 3; ++i) CHECK(core::EntityFrame(other, tree)->pos[i] == doctest::Approx(tree_at[i]).epsilon(1e-3));
    REQUIRE_MESSAGE(studio::ImportRobotRigFrom(p.project_dir, other, err), err);
    CHECK(other.containers.size() == 4);
    const auto rack_b = core::ParentOf(other, other.sensors.back().id);
    CHECK(core::InRobot(other, rack_b));
    CHECK(core::OwningPart(other, rack_b)->id == other.parts.front().id);

    // An object keeps its id when it joins the robot, so it can clash with one in the other scene.
    const std::string obj = other.obstacles.front().id;
    REQUIRE(core::MoveEntity(other, obj, core::kRobotId));
    REQUIRE_MESSAGE(studio::ImportEnvironmentFrom(p.project_dir, other, err), err);
    CHECK(other.obstacles.size() == p.obstacles.size());
    CHECK(core::FindPart(other, obj));
    CHECK(std::none_of(other.obstacles.begin(), other.obstacles.end(), [&](const auto& o) { return o.id == obj; }));
}
