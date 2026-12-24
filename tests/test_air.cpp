#include "core/air.h"
#include "core/graph.h"
#include "core/scene_json.h"
#include "core/scene_ops.h"
#include "core/simulation.h"
#include "studio/serializer.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace boron;
using namespace boron::core;

namespace {

constexpr float kDeg = 3.14159265f / 180;

// The air against a wing that flies ahead at `speed` with its nose `deg` up.
Vec3 FlowAt(float speed, float deg) { return {-speed * std::cos(deg * kDeg), 0, speed * std::sin(deg * kDeg)}; }

AirForce Wing(float deg, AeroSurface wing = {}) { return WingForce(wing, FlowAt(20, deg), 1.2f); }
// Lift and drag as CL and CD.
float Cl(const AirForce& f, float area = 0.1f) { return (f.lift[2] >= 0 ? 1 : -1) * Length(f.lift) / (f.pressure * area); }
float Cd(const AirForce& f, float area = 0.1f) { return Length(f.drag) / (f.pressure * area); }

// Flat ground and a box of 1 kg in the air, without gravity.
ProjectData Floating() {
    ProjectData p;
    p.terrain_heights.assign(static_cast<size_t>(p.terrain_width) * p.terrain_height, 0.0f);
    p.sim.base_wind = {0, 0, 0};
    p.sim.gravity = {0, 0, 0};
    AddTrigger(p, TriggerKind::SpawnPoint, {0, 0, 5});
    tests::AddPart(p);
    p.parts[0].mass = 1;
    p.parts[0].half_extents = {0.1f, 0.1f, 0.1f};
    return p;
}

std::unique_ptr<Simulation> Run(const ProjectData& p) {
    std::string err;
    auto sim = Simulation::Create(p, Driver::Hand, err);
    REQUIRE_MESSAGE(sim, err);
    return sim;
}

void Go(Simulation& sim, double seconds) {
    for (const double end = sim.Time() + seconds; sim.Time() < end - 1e-9;) REQUIRE(sim.Step());
}

ProjectData Plane() {
    ProjectData p;
    std::string err;
    const auto dir = std::filesystem::temp_directory_path() / ("boron_air_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(dir, "Test", ProjectTemplateKind::StarterRcPlane, 2, p, err), err);
    std::filesystem::remove_all(dir);
    p.sim.base_wind = {0, 0, 0};
    p.sim.wind_gust_amplitude = 0;
    return p;
}

}  // namespace

TEST_CASE("Cold air is denser, and so is air further down") {
    CHECK(AirDensity(20) == doctest::Approx(1.204).epsilon(0.001));
    CHECK(AirDensity(15) == doctest::Approx(1.225).epsilon(0.001));
    CHECK(AirDensity(-30) > 1.4f);
    CHECK(AirDensity(15, 1000) == doctest::Approx(1.225 * 0.888).epsilon(0.01));
    CHECK(std::isfinite(AirDensity(-300)));
}

TEST_CASE("Lift grows with the angle until the wing stalls") {
    CHECK(Cl(Wing(0)) == doctest::Approx(0).epsilon(0.001));
    CHECK(Cl(Wing(5)) == doctest::Approx(5 * 5 * kDeg).epsilon(0.01));
    CHECK(Cl(Wing(-5)) == doctest::Approx(-5 * 5 * kDeg).epsilon(0.01));
    CHECK(Wing(5).attack == doctest::Approx(5 * kDeg));
    CHECK(Cd(Wing(0)) == doctest::Approx(0.02).epsilon(0.01));
    CHECK(Cd(Wing(8)) > 2 * Cd(Wing(0)));
    // Past the stall angle: less lift, far more drag.
    CHECK_FALSE(Wing(12).stalled);
    CHECK(Wing(20).stalled);
    CHECK(Cl(Wing(22)) < 0.8f * Cl(Wing(13)));
    CHECK(Cd(Wing(30)) > 5 * Cd(Wing(10)));
    CHECK(Cd(Wing(90)) == doctest::Approx(2).epsilon(0.02));
    // Without a jump anywhere, also when it flies backwards.
    for (float deg = -180; deg < 180; deg += 0.25f) {
        const AirForce a = Wing(deg), b = Wing(deg + 0.25f);
        CHECK(Length(a.lift + a.drag - b.lift - b.drag) < 0.06f * a.pressure * 0.1f);
        CHECK(Dot(a.drag, a.flow) >= 0);                                     // drag never pushes ahead
        CHECK(std::abs(Dot(a.lift, a.flow)) < 1e-3f * a.pressure);           // lift is across the air
    }
}

TEST_CASE("Wings with odd settings stay harmless") {
    CHECK(Length(WingForce({}, {0, 0, 0}, 1.2f).lift) == 0);
    CHECK(WingForce({}, {0.01f, 0, 0.05f}, 1.2f).attack == 0);  // hardly any air
    AeroSurface bad;
    bad.chord_dir = bad.normal_dir;
    CHECK_FALSE(HasWingDirections(bad));
    CHECK(Length(Wing(5, bad).lift) == 0);
    bad.chord_dir = {0, 0, 0};
    CHECK_FALSE(HasWingDirections(bad));
    // Air along the wing makes no lift, but is seen as sideslip.
    const AirForce side = WingForce({}, {0, 10, 0}, 1.2f);
    CHECK(Length(side.lift) < 1e-4f);
    CHECK(side.sideslip == doctest::Approx(-90 * kDeg).epsilon(0.001));
    AeroSurface steep;
    steep.cl_alpha = 20;
    steep.stall_deg = 90;
    for (float deg = -180; deg <= 180; deg += 5) CHECK(std::isfinite(Length(Wing(deg, steep).lift)));
}

TEST_CASE("A new wing takes its size and directions from the shape") {
    RobotPart part;
    part.half_extents = {0.1f, 0.5f, 0.01f};
    part.transform.scale = {2, 1, 1};
    AeroSurface wing = WingOfShape(part);
    CHECK(wing.area == doctest::Approx(0.4));
    CHECK(wing.normal_dir == Vec3{0, 0, 1});
    CHECK(wing.chord_dir == Vec3{1, 0, 0});
    part.half_extents = {0.1f, 0.01f, 0.2f};  // a fin
    CHECK(WingOfShape(part).normal_dir == Vec3{0, 1, 0});
    CHECK(HasWingDirections(WingOfShape(part)));
    part.half_extents = {0.01f, 0.2f, 0.2f};
    CHECK(HasWingDirections(WingOfShape(part)));
}

TEST_CASE("Gusts repeat with their seed, differ between seeds and stay within the setting") {
    const Gusts a(7, 3), same(7, 3), other(8, 3);
    float most = 0, apart = 0;
    Vec3 sum = {0, 0, 0};
    for (int i = 0; i < 20000; ++i) {
        const double t = i * 0.01;
        CHECK(a.At(t) == same.At(t));
        most = std::max(most, Length(a.At(t)));
        apart = std::max(apart, Length(a.At(t) - other.At(t)));
        CHECK(Length(a.At(t + 0.002) - a.At(t)) < 0.05f);
        sum = sum + a.At(t) * (1.0f / 20000);
    }
    CHECK(most <= 3);
    CHECK(most > 1.5f);
    CHECK(apart > 1);
    CHECK(Length(sum) < 0.2f);
    CHECK(Length(Gusts(7, 0).At(5)) == 0);
}

TEST_CASE("Wind takes light things along, and still air slows them") {
    ProjectData p = Floating();
    p.sim.base_wind = {10, 0, 0};
    auto sim = Run(p);
    CHECK(sim->Wind() == Vec3{10, 0, 0});
    // 0.5 * 1.204 * 1.05 * 0.04 m2 * 100, at 5 m up.
    CHECK(sim->Air(0).drag[0] == doctest::Approx(2.53).epsilon(0.01));
    Go(*sim, 0.1);
    CHECK(sim->Part(0).speed == doctest::Approx(0.25).epsilon(0.04));
    Go(*sim, 60);
    CHECK(sim->Part(0).speed > 8);
    CHECK(sim->Part(0).speed <= 10);

    p.parts[0].air_drag = 0;
    sim = Run(p);
    Go(*sim, 1);
    CHECK(sim->Part(0).speed == doctest::Approx(0));

    // An object outside the robot too, but not what is fixed.
    p = Floating();
    p.sim.base_wind = {0, 10, 0};
    for (const float mass : {1.0f, 0.0f}) {
        AddObstacle(p, ProxyShape::Sphere, {0, 0, 0});
        p.obstacles.back().transform.pos = {5.0f * static_cast<float>(p.obstacles.size()), 0, 5};
        p.obstacles.back().mass = mass;
    }
    sim = Run(p);
    Go(*sim, 1);
    CHECK(sim->ObstaclePose(0).pos[1] > 0.5f);
    CHECK(sim->ObstaclePose(1).pos[1] == 0);
}

TEST_CASE("Feathers in a storm do not break the physics") {
    ProjectData p = Floating();
    p.sim.base_wind = {300, 100, 50};
    p.sim.wind_gust_amplitude = 60;
    p.sim.physics_hz = 50;
    p.parts[0].mass = 0.001f;
    p.parts[0].half_extents = {1, 1, 0.005f};
    for (const bool wing : {false, true}) {
        p.parts[0].aero = WingOfShape(p.parts[0]);
        p.parts[0].aero.enabled = wing;
        const auto sim = Run(p);
        for (int i = 0; i < 500; ++i) REQUIRE(sim->Step());
        CHECK(sim->Part(0).speed < 1000);
    }
}

TEST_CASE("Each episode has its own gusts, and one that is continued keeps them") {
    ProjectData p = Floating();
    p.sim.wind_gust_amplitude = 5;
    const auto a = Run(p), b = Run(p);
    a->Reset(1);
    b->Reset(2);
    CHECK(a->Wind() != b->Wind());
    b->Reset(1);
    CHECK(a->Wind() == b->Wind());
    Go(*a, 1);
    b->Reset(3);
    b->ContinueFrom(*a);
    CHECK(a->Wind() == b->Wind());
    Go(*a, 1);
    Go(*b, 1);
    CHECK(a->PartPose(0).pos == b->PartPose(0).pos);
}

TEST_CASE("The brain feels the wind") {
    ProjectData p = Floating();
    auto& part = p.parts[0];
    part.aero = WingOfShape(part);
    part.aero.enabled = true;
    p.triggers[0].initial_speed = 10;
    const auto still = Run(p);
    CHECK(still->Air(0).flow[0] == doctest::Approx(-10));
    CHECK(still->Air(0).attack == doctest::Approx(0));
    p.sim.base_wind = {-5, 0, 3};
    for (const char* signal : {"airflow", "attack_angle", "sideslip", "dynamic_pressure"}) REQUIRE(AddSignal(p, part.id, signal) != 0);
    const auto windy = Run(p);
    std::vector<float> seen(windy->ObservationSize());
    REQUIRE(seen.size() == 6);
    windy->Observe(seen);
    CHECK(seen[0] == doctest::Approx(-15));
    CHECK(seen[2] == doctest::Approx(3));
    CHECK(seen[3] == doctest::Approx(std::atan2(3.0, 15.0)));
    CHECK(seen[4] == doctest::Approx(0));
    CHECK(seen[5] == doctest::Approx(0.5 * AirDensity(20, 5) * 234 / 1000).epsilon(0.001));
    CHECK(windy->Air(0).flow[0] == doctest::Approx(-15));
    CHECK(windy->Air(0).attack == doctest::Approx(std::atan2(3.0, 15.0)));  // air from below
    CHECK(windy->Air(0).pressure == doctest::Approx(0.5 * AirDensity(20, 5) * 234).epsilon(0.001));
    p.sim.ambient_temp_celsius = -30;
    CHECK(Run(p)->Air(0).pressure > 1.15f * windy->Air(0).pressure);
}

TEST_CASE("The starter plane flies on its wings and falls without them") {
    ProjectData p = Plane();
    const auto fly = [&](float elevator, float thrust = 40) {
        auto sim = Run(p);
        sim->SetCommand(0, thrust);
        sim->SetCommand(3, elevator);
        Go(*sim, 1.5);
        return sim;
    };
    const auto level = fly(-3);
    CHECK(level->PartPose(0).pos[2] > 11.5f);
    CHECK(level->PartPose(0).pos[0] > -20);
    CHECK(std::abs(level->PartPose(0).pos[1]) < 0.5f);       // straight ahead
    // The elevator decides whether it climbs or dives.
    CHECK(fly(0)->PartPose(0).pos[2] > level->PartPose(0).pos[2] + 3);
    CHECK(fly(-8)->PartPose(0).pos[2] < level->PartPose(0).pos[2] - 1);
    // Ailerons roll it.
    auto roll = Run(p);
    roll->SetCommand(1, 15);
    roll->SetCommand(2, -15);
    Go(*roll, 0.5);
    CHECK(std::abs((roll->PartPose(0).rot * Vec3{0, 1, 0})[2]) > 0.2f);

    // With the engine off, wings let it glide.
    CHECK(fly(-3, 0)->PartPose(0).pos[2] > 10);
    for (auto& part : p.parts) part.aero.enabled = false;
    CHECK(fly(-3, 0)->PartPose(0).pos[2] < 7);
}

TEST_CASE("Air settings are saved, and older projects get the default") {
    ProjectData p = Floating(), back;
    p.parts[0].air_drag = 0.25f;
    std::string err;
    REQUIRE_MESSAGE(ProjectFromJson(ProjectToJson(p), back, err), err);
    CHECK(back.parts[0].air_drag == 0.25f);
    auto old = ProjectToJson(p);
    REQUIRE(old.dump().find("air_drag") != std::string::npos);
    std::string text = old.dump();
    text.replace(text.find("air_drag"), 8, "air_gone");
    REQUIRE_MESSAGE(ProjectFromJson(nlohmann::json::parse(text), back, err), err);
    CHECK(back.parts[0].air_drag == 1);
}
