#include "core/graph.h"
#include "core/scene_json.h"
#include "core/scene_ops.h"
#include "core/simulation.h"
#include "core/training_changes.h"
#include "studio/serializer.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>

using namespace boron;
using namespace boron::core;

namespace {

std::filesystem::path TempPath() {
    return std::filesystem::temp_directory_path() /
        ("boron_phys_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
}

ProjectData Template(ProjectTemplateKind kind) {
    ProjectData p;
    std::string err;
    const auto dir = TempPath();
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Test", kind, 2, p, err), err);
    std::filesystem::remove_all(dir);
    return p;
}

// Flat ground, a spawn point 5 m up, nothing else.
ProjectData Arena() {
    ProjectData p;
    p.terrain_heights.assign(static_cast<size_t>(p.terrain_width) * p.terrain_height, 0.0f);
    p.sim.base_wind = {0, 0, 0};
    AddTrigger(p, TriggerKind::SpawnPoint, {0, 0, 5});
    return p;
}

std::unique_ptr<Simulation> Run(const ProjectData& p, Driver driver = Driver::Hand) {
    std::string err;
    auto sim = Simulation::Create(p, driver, err);
    REQUIRE_MESSAGE(sim, err);
    return sim;
}

void Go(Simulation& sim, double seconds) {
    for (const double end = sim.Time() + seconds; sim.Time() < end - 1e-9;) REQUIRE(sim.Step());
}

size_t Index(const ProjectData& p, const std::string& id) { return FindEntity(p, id)->index; }

}  // namespace

TEST_CASE("Objects with mass fall, land and stay; objects without stay where they are") {
    ProjectData p = Arena();
    const std::string box = AddObstacle(p, ProxyShape::Box, {0, 0, 0}), tree = AddObstacle(p, ProxyShape::Cylinder, {5, 0, 3});
    auto& o = p.obstacles[Index(p, box)];
    o.half_extents = {0.5f, 0.5f, 0.5f};
    o.transform.pos = {0, 0, 10};
    o.mass = 2000;  // so heavy that the air does not matter
    const auto sim = Run(p);
    const Rigid tree_at = sim->ObstaclePose(1);
    Go(*sim, 1);
    CHECK(sim->ObstaclePose(0).pos[2] == doctest::Approx(10 - 0.5 * 9.81).epsilon(0.01));
    Go(*sim, 3);
    CHECK(sim->ObstaclePose(0).pos[2] == doctest::Approx(0.5).epsilon(0.01));
    CHECK(sim->ObstaclePose(1).pos == tree_at.pos);
    sim->Reset();
    CHECK(sim->Time() == 0);
    CHECK(sim->ObstaclePose(0).pos[2] == doctest::Approx(10));
}

TEST_CASE("Something without mass moves with the object it is attached to") {
    ProjectData p = Arena();
    const std::string box = AddObstacle(p, ProxyShape::Box, {0, 0, 0}), hat = AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    p.obstacles[0].transform.pos = {0, 0, 10};
    p.obstacles[0].mass = 1000;
    REQUIRE(MoveEntity(p, hat, box));
    SetEntityFrame(p, hat, {{}, {0, 0, 12}});
    p.obstacles[1].mass = 0;
    const auto sim = Run(p);
    Go(*sim, 0.5);
    CHECK(sim->ObstaclePose(0).pos[2] < 9);
    CHECK(sim->ObstaclePose(1).pos[2] - sim->ObstaclePose(0).pos[2] == doctest::Approx(2));
}

TEST_CASE("Sloped terrain matches the height the editor shows") {
    ProjectData p = Arena();
    for (uint32_t y = 0; y < p.terrain_height; ++y)
        for (uint32_t x = 0; x < p.terrain_width; ++x) p.terrain_heights[y * p.terrain_width + x] = 0.02f * static_cast<float>(x) + 0.1f * static_cast<float>(y);
    const std::string part = tests::AddPart(p);
    const std::string alt = AddSensor(p, SensorKind::Altimeter, part);
    auto& s = p.sensors[0];
    s.pos = {0, 0, 0};
    s.rot_deg = {0, 90, 0};
    s.max_range = 100;
    for (const Vec3 at : {Vec3{-30, 20, 40}, Vec3{12, -41, 40}}) {
        p.triggers[0].pos = at;
        const auto sim = Run(p);
        CHECK(sim->Sensor(0).nearest == doctest::Approx(40 - TerrainHeightAt(p, at[0], at[1])).epsilon(0.001));
    }
}

TEST_CASE("The robot starts at the spawn point, the way it was built, and never inside the ground") {
    ProjectData p = Arena();
    const std::string part = tests::AddPart(p);
    p.robot_pose.rot_deg = {0, 0, 90};
    p.triggers[0].pos = {3, 4, 5};
    p.triggers[0].initial_speed = 2;
    auto sim = Run(p);
    CHECK(Length(sim->PartPose(0).pos - Vec3{3, 4, 5}) < 1e-4f);
    CHECK((sim->PartPose(0).rot * Vec3{1, 0, 0})[1] == doctest::Approx(1));
    CHECK(sim->Part(0).speed == doctest::Approx(2));
    p.triggers[0].pos = {0, 0, -3};
    sim = Run(p);
    CHECK(sim->PartPose(0).pos[2] > p.parts[0].half_extents[2]);
}

TEST_CASE("Problems are found before the simulation starts") {
    ProjectData p = Arena();
    CHECK(CheckPhysics(p).empty());
    AddRobot(p, {0, 0, 1});
    REQUIRE(CheckPhysics(p).size() == 1);
    CHECK(!CheckPhysics(p)[0].blocks);
    Run(p);  // the rest of the scene still runs

    const std::string part = tests::AddPart(p);
    const std::string hinge = AddEngine(p, EngineKind::Hinge, part);
    REQUIRE(CheckPhysics(p).size() == 1);
    CHECK(CheckPhysics(p)[0].entity_id == hinge);
    auto sim = Run(p);
    CHECK(!sim->Engine(0).works);
    sim->SetCommand(0, 50);
    Go(*sim, 0.1);

    // Two parts side by side, each on its own hinge, leave nothing to push against either.
    const std::string other = tests::AddPart(p);
    AddEngine(p, EngineKind::Hinge, other);
    CHECK(CheckPhysics(p).size() == 1);
    sim = Run(p);
    CHECK(!sim->Engine(0).works);
    CHECK(sim->Engine(1).works);

    p.parts[0].mass = 0;
    std::string err;
    CHECK(!Simulation::Create(p, Driver::Hand, err));
    CHECK(err.find(p.parts[0].name) != std::string::npos);
}

TEST_CASE("A thruster pushes where it sits, with its share of the force and its lag") {
    ProjectData p = Arena();
    p.sim.gravity = {0, 0, 0};
    const std::string part = tests::AddPart(p);
    p.parts[0].mass = 2;
    p.parts[0].air_drag = 0;
    AddEngine(p, EngineKind::Thruster, part);
    auto& e = p.engines[0];
    e.pos = {0, 0, 0};
    e.axis = {1, 0, 0};
    e.max_force = 10;
    e.lag_alpha = 0.1f;
    auto sim = Run(p);
    sim->SetCommand(0, 50);
    Go(*sim, 0.1);
    CHECK(sim->Engine(0).force == doctest::Approx(5 * (1 - std::exp(-1.0))).epsilon(0.03));
    Go(*sim, 0.9);
    CHECK(sim->Engine(0).force == doctest::Approx(5).epsilon(0.01));
    CHECK(sim->Part(0).speed == doctest::Approx(2.5 * 0.9).epsilon(0.02));
    sim->SetCommand(0, 1e9f);
    CHECK(sim->Engine(0).command == 100);

    e.pos = {0, 0.2f, 0};  // off centre: it turns
    sim = Run(p);
    sim->SetCommand(0, 50);
    Go(*sim, 0.3);
    CHECK((sim->PartPose(0).rot * Vec3{1, 0, 0})[1] < -0.01f);

    e.in_network = false;  // a fixed share of its force from the start
    e.hold = -100;
    e.power_min = -100;
    sim = Run(p, Driver::Network);
    CHECK(sim->Engine(0).force == doctest::Approx(-10));
}

TEST_CASE("Hinges and pistons go where they are told, without shaking") {
    for (const auto kind : {EngineKind::Hinge, EngineKind::Piston}) {
        CAPTURE(static_cast<int>(kind));
        for (const uint32_t hz : {100u, 500u, 2000u}) {
            CAPTURE(hz);
            ProjectData p = Arena();
            p.sim.physics_hz = hz;
            p.sim.gravity = {0, 0, 0};
            const std::string base = tests::AddPart(p), arm = tests::AddPart(p, base);
            p.parts[0].mass = 5;
            p.parts[1].mass = 0.05f;
            p.parts[1].transform.pos = {0.6f, 0, 0};
            AddEngine(p, kind, arm);
            auto& e = p.engines[0];
            const bool hinge = kind == EngineKind::Hinge;
            e.axis = {0, 0, 1};
            e.range_min = hinge ? -45.0f : -0.2f;
            e.range_max = hinge ? 60.0f : 0.3f;
            const float target = hinge ? 40.0f : 0.25f;
            const auto sim = Run(p);
            REQUIRE(sim->Engine(0).control == EngineControl::Position);
            CHECK(sim->Engine(0).highest == doctest::Approx(e.range_max));
            sim->SetCommand(0, target);
            Go(*sim, 1.5);
            CHECK(sim->Engine(0).position == doctest::Approx(target).epsilon(0.02));
            CHECK(std::abs(sim->Engine(0).speed) < (hinge ? 1.0f : 0.01f));
        }
    }
}

TEST_CASE("An engine outside the network holds its position; the network drives by force") {
    ProjectData p = Arena();
    const std::string base = tests::AddPart(p), arm = tests::AddPart(p, base);
    p.parts[1].transform.pos = {0.6f, 0, 0};
    AddEngine(p, EngineKind::Hinge, arm);
    auto& e = p.engines[0];
    e.axis = {0, 0, 1};
    e.range_min = -90;
    e.range_max = 90;
    CHECK(Run(p, Driver::Network)->Engine(0).control == EngineControl::Power);
    e.in_network = false;
    e.hold = 30;
    const auto sim = Run(p, Driver::Network);
    CHECK(sim->Engine(0).position == doctest::Approx(30));
    Go(*sim, 3);
    CHECK(sim->Engine(0).position == doctest::Approx(30).epsilon(0.05));
}

TEST_CASE("Motor friction holds against small forces and stops what turns freely") {
    ProjectData p = Arena();
    p.sim.gravity = {0, 0, 0};
    const std::string base = tests::AddPart(p), wheel = tests::AddPart(p, base);
    p.parts[0].mass = 100;
    p.parts[0].air_drag = p.parts[1].air_drag = 0;
    p.parts[1].transform.pos = {0.6f, 0, 0};
    AddEngine(p, EngineKind::Hinge, wheel);
    auto& e = p.engines[0];
    CHECK(e.friction == doctest::Approx(0.4));  // 2% of its strength
    e.axis = {0, 0, 1};
    e.range_min = e.range_max = 0;
    e.max_force = 10;
    e.damping = 0;
    e.friction = 1;
    auto sim = Run(p);
    sim->SetCommand(0, 8);  // 0.8 of the 1 N*m it takes
    Go(*sim, 1);
    CHECK(std::abs(sim->Engine(0).speed) < 1);
    sim->SetCommand(0, 30);
    Go(*sim, 1);
    CHECK(sim->Engine(0).speed > 90);
    sim->SetCommand(0, 0);
    Go(*sim, 3);
    CHECK(std::abs(sim->Engine(0).speed) < 1);

    e.friction = 0;  // the same wheel then keeps turning
    sim = Run(p);
    sim->SetCommand(0, 30);
    Go(*sim, 1);
    sim->SetCommand(0, 0);
    Go(*sim, 3);
    CHECK(sim->Engine(0).speed > 90);
}

TEST_CASE("Grip decides when things slide, on the ground and on each other") {
    ProjectData p = Arena();
    p.sim.gravity = {4, 0, -9};  // like a slope that needs a grip of 0.44
    for (const float grip : {1.0f, 0.3f, 0.05f}) {
        AddObstacle(p, ProxyShape::Box, {0, 0, 0});
        auto& o = p.obstacles.back();
        o.half_extents = {0.5f, 0.5f, 0.1f};
        o.transform.pos = {0, 3.0f * static_cast<float>(p.obstacles.size()), 0.1f};
        o.mass = 100;
        o.grip = grip;
    }
    // A rubber box on a fixed sheet of ice.
    AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    p.obstacles.back().half_extents = {20, 1, 0.1f};
    p.obstacles.back().transform.pos = {0, -5, 0.1f};
    p.obstacles.back().mass = 0;
    p.obstacles.back().grip = kIceGrip;
    AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    p.obstacles.back().half_extents = {0.5f, 0.5f, 0.1f};
    p.obstacles.back().transform.pos = {0, -5, 0.3f};
    p.obstacles.back().mass = 100;
    const auto sim = Run(p);
    Go(*sim, 2);
    CHECK(std::abs(sim->ObstaclePose(0).pos[0]) < 0.05f);
    CHECK(sim->ObstaclePose(1).pos[0] == doctest::Approx(0.5 * (4 - 0.3 * 9) * 4).epsilon(0.05));
    CHECK(sim->ObstaclePose(2).pos[0] == doctest::Approx(0.5 * (4 - 0.05 * 9) * 4).epsilon(0.05));
    CHECK(sim->ObstaclePose(4).pos[0] == doctest::Approx(0.5 * (4 - 0.05 * 9) * 4).epsilon(0.05));
}

TEST_CASE("The starter rover drives, turns and sees the walls") {
    ProjectData p = Template(ProjectTemplateKind::GroundRoverMaze);
    p.triggers[0].pos = {-13, 3.5f, 0.3f};  // ahead of the first gap
    const auto sim = Run(p);
    Go(*sim, 1);
    const Rigid rest = sim->PartPose(0);
    CHECK(rest.pos[2] < 0.3f);
    CHECK(sim->Part(0).speed < 0.02f);
    CHECK(sim->Part(1).touching);
    CHECK(sim->Sensor(0).nearest < 15);
    CHECK(sim->Sensor(0).rays.size() == p.sensors[0].num_rays);

    sim->SetCommand(0, 60);
    sim->SetCommand(1, 60);
    Go(*sim, 2);
    const Vec3 moved = sim->PartPose(0).pos - rest.pos;
    MESSAGE("forward: ", moved[0], " m, sideways ", moved[1], " m, speed ", sim->Part(0).speed);
    CHECK(moved[0] > 1.5f);
    CHECK(std::abs(moved[1]) < 0.3f);

    sim->Reset();
    CHECK(sim->Engine(0).command == 0);
    Go(*sim, 1);
    sim->SetCommand(0, 40);  // a little power is enough, since the caster slides
    sim->SetCommand(1, 40);
    Go(*sim, 2);
    CHECK(sim->Part(0).speed > 1);

    sim->Reset();
    Go(*sim, 1);
    sim->SetCommand(0, -30);
    sim->SetCommand(1, 30);
    Go(*sim, 1);
    const Vec3 ahead = sim->PartPose(0).rot * Vec3{1, 0, 0};
    MESSAGE("turned to ", ahead[0], ", ", ahead[1], " tilt ", ahead[2]);
    CHECK(std::abs(ahead[2]) < 0.2f);
    CHECK((sim->PartPose(0).pos[2]) < 0.4f);
}

TEST_CASE("The starter rover stays on its wheels, however it is driven") {
    ProjectData p = Template(ProjectTemplateKind::GroundRoverMaze);
    p.obstacles.clear();
    using Drive = std::array<float, 2>;  // left and right, one second each
    for (const auto& drive : std::vector<std::vector<Drive>>{{{50, 50}}, {{50, 0}, {50, 50}}, {{100, 100}}, {{-100, -100}}, {{100, 100}, {-100, -100}}, {{100, -100}}, {{100, 0}}}) {
        CAPTURE(drive[0][0]);
        CAPTURE(drive.back()[1]);
        const auto sim = Run(p);
        Go(*sim, 1);
        float upright = 1;
        for (int tenth = 0; tenth < 40; ++tenth) {
            for (size_t i : {0, 1}) sim->SetCommand(i, drive[(tenth / 10) % drive.size()][i]);
            Go(*sim, 0.1);
            upright = std::min(upright, (sim->PartPose(0).rot * Vec3{0, 0, 1})[2]);
        }
        CHECK(upright > 0.99f);
    }
}

TEST_CASE("The starter plane runs without breaking down") {
    const ProjectData p = Template(ProjectTemplateKind::StarterRcPlane);
    const auto sim = Run(p);
    CHECK(sim->Part(0).speed == doctest::Approx(14));
    for (size_t i = 0; i < p.engines.size(); ++i) sim->SetCommand(i, 20);
    Go(*sim, 5);
    CHECK(sim->Engine(1).position == doctest::Approx(20).epsilon(0.1));
}

TEST_CASE("Sensors: range, blind zone, groups, rate, noise and closing speed") {
    ProjectData p = Arena();
    p.sim.gravity = {0, 0, 0};
    p.triggers[0].pos = {0, 0, 5};
    p.triggers[0].initial_speed = 3;
    const std::string part = tests::AddPart(p);
    p.parts[0].air_drag = 0;
    const std::string wall = AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    p.obstacles[0].half_extents = {0.5f, 20, 20};
    p.obstacles[0].transform.pos = {10.5f, 0, 5};
    p.obstacles[0].mass = 0;
    AddSensor(p, SensorKind::DopplerRadar, part);
    auto& s = p.sensors[0];
    s = {.id = s.id, .name = s.name, .kind = SensorKind::DopplerRadar, .part_id = part, .num_rays = 3, .fov_deg = 90, .max_range = 12, .update_hz = 10};
    auto sim = Run(p);
    const auto& r = sim->Sensor(0);
    REQUIRE(r.rays.size() == 3);
    CHECK(r.rays[1].distance == doctest::Approx(10));
    CHECK(r.rays[1].closing == doctest::Approx(3));
    CHECK(!r.rays[0].hit);  // the wall is 14 m away at 45 degrees
    CHECK(r.rays[0].distance == 12);
    CHECK(r.rays[0].dir[1] < 0);  // right to left
    Go(*sim, 0.09);
    CHECK(sim->Sensor(0).rays[1].distance == doctest::Approx(10));  // not due yet
    Go(*sim, 0.02);
    CHECK(sim->Sensor(0).rays[1].distance == doctest::Approx(9.7).epsilon(0.002));

    s.min_range = 11;
    CHECK(!Run(p)->Sensor(0).rays[1].hit);
    s.min_range = 0;
    s.geomgroup_mask = 1u << kGeomGroupTerrain;
    CHECK(!Run(p)->Sensor(0).rays[1].hit);
    s.geomgroup_mask = 1u << kGeomGroupObstacle;
    s.dropout = 1;
    CHECK(!Run(p)->Sensor(0).rays[1].hit);
    s.dropout = 0;
    s.noise_std = 0.5f;
    const float noisy = Run(p)->Sensor(0).rays[1].distance;
    CHECK(noisy != doctest::Approx(10));
    CHECK(noisy == Run(p)->Sensor(0).rays[1].distance);  // the same after every start

    s.kind = SensorKind::RayFan;
    s.fov_deg = 360;
    s.num_rays = 4;
    const auto dirs = SensorRays(s);
    CHECK(Dot(dirs[0], dirs[3]) < 0.1f);
}

TEST_CASE("The .mjz export runs in MuJoCo and keeps an older file when it fails") {
    const auto dir = TempPath();
    std::filesystem::create_directories(dir);
    ProjectData p = Template(ProjectTemplateKind::StarterRcPlane);
    p.parts[1].name = p.parts[2].name = "Wing <\"&\"> ä";  // names may repeat and hold anything
    std::string err;
    const auto file = dir / "plane.mjz";
    REQUIRE_MESSAGE(ExportMjz(p, file, err), err);
    const auto size = std::filesystem::file_size(file);
    CHECK(size > 1000);
    CHECK(std::distance(std::filesystem::directory_iterator(dir), {}) == 1);
    p.parts[0].mass = 0;
    CHECK(!ExportMjz(p, file, err));
    CHECK(std::filesystem::file_size(file) == size);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Parts can roll without an engine, around one axis or in every direction") {
    // A cart pulled along x and y at once by gravity. Its box floats on what is below it.
    const auto cart = [](RollKind roll, ProxyShape shape, const Vec3& pull) {
        ProjectData p = Arena();
        p.sim.gravity = {pull[0], pull[1], -9.81f};
        p.triggers[0].pos = {0, 0, 0.3f};
        const std::string body = tests::AddPart(p);
        p.parts[0].half_extents = {0.3f, 0.3f, 0.05f};
        p.parts[0].mass = 1;
        for (int i = 0; i < 4; ++i) {
            tests::AddPart(p, body);
            auto& w = p.parts.back();
            w.shape = shape;
            w.half_extents = {0.1f, 0.1f, 0.03f};
            w.transform.pos = {i & 1 ? 0.25f : -0.25f, i & 2 ? 0.25f : -0.25f, -0.15f};
            if (shape == ProxyShape::Cylinder) w.transform.rot_deg = {90, 0, 0};  // axle along Y
            w.mass = 0.1f;
            w.roll = roll;
        }
        const auto sim = Run(p);
        CHECK(p.engines.empty());
        Go(*sim, 0.5);
        const Vec3 from = sim->PartPose(0).pos;
        Go(*sim, 2);
        CHECK(sim->Part(1).spin.has_value() == (roll != RollKind::None));
        return sim->PartPose(0).pos - from;
    };
    const Vec3 fixed = cart(RollKind::None, ProxyShape::Sphere, {1, 1, 0});
    CHECK(std::abs(fixed[0]) + std::abs(fixed[1]) < 0.05f);
    const Vec3 balls = cart(RollKind::Free, ProxyShape::Sphere, {1, 1, 0});
    CHECK(balls[0] > 1);
    CHECK(balls[1] > 1);
    const Vec3 wheels = cart(RollKind::Z, ProxyShape::Cylinder, {1, 1, 0});
    CHECK(wheels[0] > 1);
    CHECK(std::abs(wheels[1]) < 0.1f);

    // A ball on a piston, as in a spring leg, works too. A hinge takes over from free rolling.
    ProjectData p = Arena();
    const std::string body = tests::AddPart(p), ball = tests::AddPart(p, body);
    p.parts[1].shape = ProxyShape::Sphere;
    p.parts[1].roll = RollKind::Free;
    AddEngine(p, EngineKind::Piston, ball);
    auto sim = Run(p);
    CHECK(sim->Part(1).spin);
    CHECK(sim->Engine(0).works);
    Go(*sim, 2);
    p.engines[0].kind = EngineKind::Hinge;
    CHECK(!Run(p)->Part(1).spin);

    // One that has nothing to roll against is reported.
    p = Arena();
    tests::AddPart(p);
    p.parts[0].roll = RollKind::Free;
    REQUIRE(CheckPhysics(p).size() == 1);
    CHECK(CheckPhysics(p)[0].entity_id == p.parts[0].id);
    Run(p);
}

TEST_CASE("Grip survives saving and moving into and out of the robot") {
    ProjectData p = Template(ProjectTemplateKind::GroundRoverMaze);
    p.obstacles[0].grip = 0.3f;
    const std::string id = p.obstacles[0].id;
    ProjectData back;
    std::string err;
    REQUIRE_MESSAGE(ProjectFromJson(ProjectToJson(p), back, err), err);
    CHECK(back.obstacles[0].grip == 0.3f);
    CHECK(back.parts[3].roll == RollKind::Free);
    REQUIRE(MoveEntity(back, id, back.parts[0].id));
    CHECK(FindPart(back, id)->grip == 0.3f);
    REQUIRE(MoveEntity(back, id, ""));
    CHECK(back.obstacles[Index(back, id)].grip == 0.3f);
}

TEST_CASE("An engine never gives more or less than its power limits, whatever it is told") {
    ProjectData p = Arena();
    p.sim.gravity = {0, 0, 0};
    const std::string body = tests::AddPart(p), arm = tests::AddPart(p, body);
    FindPart(p, arm)->transform.pos = {0, 0, 3};
    AddEngine(p, EngineKind::Thruster, body);
    AddEngine(p, EngineKind::Hinge, arm);
    CHECK(PowerLimits(p.engines[0]) == std::array<float, 2>{0, 100});  // most cannot push backward
    CHECK(PowerLimits(p.engines[1]) == std::array<float, 2>{-100, 100});
    CHECK(PowerLimits(EngineMount{}) == std::array<float, 2>{-100, 100});  // projects from before there were limits

    const auto force = [&](size_t i, float command) {
        const auto sim = Run(p, Driver::Network);
        sim->SetCommand(i, command);
        Go(*sim, 0.5);
        const auto now = sim->Engine(i);
        CHECK(sim->PowerShare(i).command == doctest::Approx(now.command / 100));
        return now.force / p.engines[i].max_force;
    };
    CHECK(force(0, -100) == doctest::Approx(0));
    CHECK(force(0, 60) == doctest::Approx(0.6).epsilon(0.01));
    CHECK(force(1, -100) == doctest::Approx(-1).epsilon(0.01));
    p.engines[1].power_min = -20;
    p.engines[1].power_max = 40;
    CHECK(force(1, -100) == doctest::Approx(-0.2).epsilon(0.01));
    CHECK(force(1, 100) == doctest::Approx(0.4).epsilon(0.01));

    // One that may never be off gives its least power from the start, and when it is released.
    p.engines[0].power_min = 20;
    p.engines[0].power_max = 80;
    const auto sim = Run(p, Driver::Network);
    CHECK(sim->Engine(0).command == doctest::Approx(20));
    CHECK(sim->Engine(0).force == doctest::Approx(0.2 * static_cast<double>(p.engines[0].max_force)).epsilon(0.01));
    sim->SetCommand(0, 100);
    CHECK(sim->Engine(0).command == doctest::Approx(80));
    sim->ReleaseEngines();
    CHECK(sim->Engine(0).command == doctest::Approx(20));
    // Also with a fixed power, but a safe power may be 0.
    p.engines[0].in_network = false;
    CHECK(HoldValue(p.engines[0]) == 20);
    CHECK(SafePowerLimits(p.engines[0]) == std::array<float, 2>{0, 80});

    // Limits that make no sense still run.
    p.engines[0].in_network = true;
    p.engines[0].power_min = 300;
    p.engines[0].power_max = -300;
    CHECK(PowerLimits(p.engines[0]) == std::array<float, 2>{99, 100});
    Run(p, Driver::Network);

    // By hand, a hinge with limits is told an angle, so its power limits do not count.
    CHECK(Run(p)->Engine(1).control == EngineControl::Position);

    // They are saved, and files without them keep both directions.
    ProjectData read;
    std::string err;
    auto j = ProjectToJson(p);
    REQUIRE(ProjectFromJson(j, read, err));
    CHECK(read.engines[1].power_max == 40);
    for (auto& e : j["robot_rig"]["engines"]) {
        e.erase("power_min");
        e.erase("power_max");
    }
    REQUIRE(ProjectFromJson(j, read, err));
    CHECK(PowerLimits(read.engines[0]) == std::array<float, 2>{-100, 100});
}

TEST_CASE("Changed limits are named as the Inspector names them") {
    ProjectData before = Arena();
    const std::string body = tests::AddPart(before), arm = tests::AddPart(before, body);
    AddEngine(before, EngineKind::Hinge, arm);
    AddEngine(before, EngineKind::Piston, arm);
    ProjectData now = before;
    for (auto& e : now.engines) e.range_max = 0.5f;
    now.engines[0].power_min = 0;
    std::string all;
    for (const auto& change : ChangesSince(before, now)) all += change.text + "\n";
    CHECK_MESSAGE(all.find("Highest Angle from 30 to 0.5") != std::string::npos, all);
    CHECK_MESSAGE(all.find("Min Power from -100 to 0") != std::string::npos, all);
    CHECK_MESSAGE(all.find("Longest from 0.1 to 0.5") != std::string::npos, all);
}

TEST_CASE("A wheel turns no faster than its top speed") {
    ProjectData p = Template(ProjectTemplateKind::GroundRoverMaze);
    p.obstacles.clear();
    p.triggers.clear();
    p.sim.base_wind = {0, 0, 0};
    p.sim.wind_gust_amplitude = 0;
    const auto rpm = [](const Simulation& sim, size_t i) { return sim.Engine(i).speed / 6; };
    const auto drive = [&](float power, double seconds) {
        auto sim = Run(p);
        for (size_t i = 0; i < 2; ++i) sim->SetCommand(i, power);
        Go(*sim, seconds);
        return sim;
    };
    const float power = 80;
    const float freely = rpm(*drive(power, 2), 0);
    REQUIRE(freely > 120);

    for (auto& e : p.engines) e.max_speed = 60;
    CHECK(TopSpeed(p.engines[0]) == 60);
    const auto ahead = drive(power, 2), back = drive(-power, 2);
    for (size_t i = 0; i < 2; ++i) {
        CHECK(rpm(*ahead, i) == doctest::Approx(60).epsilon(0.03));
        CHECK(rpm(*back, i) == doctest::Approx(-60).epsilon(0.03));
    }
    // One turn a second takes the robot one wheel around.
    const float radius = p.parts[1].half_extents[0];
    CHECK(ahead->Part(0).speed == doctest::Approx(2 * 3.14159f * radius).epsilon(0.08));
    // At its top speed only what the friction and the sliding caster take is left of the force.
    CHECK(std::abs(ahead->Engine(0).force) < 0.35f * p.engines[0].max_force);
    // It never gets there faster than before, or shakes on the way.
    auto sim = Run(p);
    for (size_t i = 0; i < 2; ++i) sim->SetCommand(i, 100);
    float fastest = 0, slowest = 1e9f;
    while (sim->Time() < 2) {
        REQUIRE(sim->Step());
        fastest = std::max(fastest, rpm(*sim, 0));
        if (sim->Time() > 1.5) slowest = std::min(slowest, rpm(*sim, 0));
    }
    CHECK(fastest < 60 * 1.1f);
    CHECK(slowest > 57);

    // Pushed by something else, as down a hill, a motor that is off holds it back.
    p.sim.gravity = {3, 0, -9.81f};
    CHECK(rpm(*drive(0, 3), 0) == doctest::Approx(60).epsilon(0.05));
    for (auto& e : p.engines) e.max_speed = 0;
    CHECK(rpm(*drive(0, 3), 0) > 120);

    // With limits it is no wheel, and an old project has no top speed.
    p.engines[0].max_speed = 60;
    p.engines[0].range_max = 30;
    CHECK(TopSpeed(p.engines[0]) == 0);
    p.engines[1].max_speed = 45;
    ProjectData read;
    std::string err;
    auto j = ProjectToJson(p);
    REQUIRE(ProjectFromJson(j, read, err));
    CHECK(TopSpeed(read.engines[1]) == 45);
    for (auto& e : j["robot_rig"]["engines"]) e.erase("max_speed");
    REQUIRE(ProjectFromJson(j, read, err));
    CHECK(TopSpeed(read.engines[1]) == 0);
}

TEST_CASE("A light wheel with a strong motor keeps its top speed without shaking") {
    ProjectData p = Arena();
    p.sim.gravity = {0, 0, 0};
    const std::string body = tests::AddPart(p), wheel = tests::AddPart(p, body);
    FindPart(p, body)->mass = 1000;
    FindPart(p, wheel)->mass = 0.001f;
    FindPart(p, wheel)->transform.pos = {0, 0, 3};
    AddEngine(p, EngineKind::Hinge, wheel);
    auto& e = p.engines[0];
    e.range_min = e.range_max = 0;
    e.max_force = 500;
    e.max_speed = 3000;
    for (auto& part : p.parts) part.air_drag = 0;
    const auto sim = Run(p, Driver::Network);
    sim->SetCommand(0, 100);
    Go(*sim, 1);
    for (int i = 0; i < 100; ++i) {
        REQUIRE(sim->Step());
        CHECK(sim->Engine(0).speed / 6 == doctest::Approx(3000).epsilon(0.03));
    }
}
