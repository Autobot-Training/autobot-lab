#include "core/graph.h"
#include "core/scoring.h"
#include "core/torch_code.h"
#include "tests/training_helpers.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace boron;
using namespace boron::core;
using doctest::Approx;
using tests::TempFolder;

namespace {

ProjectData Starter(const TempFolder& dir, ProjectTemplateKind kind) {
    ProjectData p;
    std::string err;
    const auto folder = dir.path / (kind == ProjectTemplateKind::StarterRcPlane ? "plane" : "rover");
    REQUIRE_MESSAGE(studio::CreateNewProjectOnDisk(folder, "Starter", kind, 8, p, err), err);
    return p;
}

std::unique_ptr<Simulation> Run(const ProjectData& p, Driver driver) {
    std::string err;
    auto sim = Simulation::Create(p, driver, err);
    REQUIRE_MESSAGE(sim, err);
    return sim;
}

size_t EngineAt(const ProjectData& p, std::string_view id) {
    for (size_t i = 0; i < p.engines.size(); ++i) if (p.engines[i].id == id) return i;
    FAIL("no such engine");
    return 0;
}

}  // namespace

TEST_CASE("A starter can be trained as it comes") {
    const TempFolder dir;
    for (const auto kind : {ProjectTemplateKind::StarterRcPlane, ProjectTemplateKind::GroundRoverMaze}) {
        const ProjectData p = Starter(dir, kind);
        CAPTURE(p.robot_name);
        for (const auto& issue : CheckGraph(p).issues) FAIL_CHECK(issue.text);
        for (const auto& problem : CheckPhysics(p)) FAIL_CHECK(problem.text);
        CHECK(NetworkEngines(p).size() == (kind == ProjectTemplateKind::StarterRcPlane ? 4 : 2));
        for (const char* key : {"goal_dir", "goal_dist"}) CHECK(FindSignalPin(p, kRobotId, key) != 0);
        for (const auto& s : p.sensors) CHECK(FindSignalPin(p, s.id, "reading") != 0);
        std::string err;
        CHECK_MESSAGE(WriteTorchCode(p, err), err);
        CHECK(CrashWithoutDriving(p) == "");
        // Saved and opened again, it is the same.
        ProjectData again;
        REQUIRE_MESSAGE(studio::LoadProjectFromDisk(p.project_dir, again, err), err);
        CHECK(ChangesSince(p, again).empty());
        CHECK(CheckGraph(again).issues.empty());
        // No start is inside of something, or at the goal already.
        const auto sim = Run(p, Driver::Network);
        for (uint32_t seed = 1; seed <= 300; ++seed) {
            sim->Reset(seed);
            const auto event = sim->Event();
            if (event) FAIL_CHECK("start ", seed, ": ", EventText(*event));
        }
    }
}

TEST_CASE("The plane is steered by its three rudders") {
    const TempFolder dir;
    ProjectData p = Starter(dir, ProjectTemplateKind::StarterRcPlane);
    p.sim.base_wind = {0, 0, 0};
    p.sim.wind_gust_amplitude = 0;
    const size_t left = EngineAt(p, "eng_aileron_l"), right = EngineAt(p, "eng_aileron_r"), elevator = EngineAt(p, "eng_elevator"), rudder = EngineAt(p, "eng_rudder");
    // How far it has turned around its own axes a moment after a small push at one of them.
    const auto turned = [&](size_t engine, float command) {
        const auto sim = Run(p, Driver::Network);
        const Rigid before = sim->PartPose(0);
        sim->SetAction(engine, command);
        while (sim->Time() < 0.3) REQUIRE(sim->Step());
        const Mat3 now = Transposed(before.rot) * sim->PartPose(0).rot;
        return Vec3{now[2][1], -now[2][0], now[1][0]};  // roll, pitch, yaw while small
    };
    const Vec3 still = turned(elevator, 0);
    for (const auto& [engine, axis] : {std::pair{left, size_t{0}}, {elevator, size_t{1}}, {rudder, size_t{2}}}) {
        CAPTURE(axis);
        const float one = turned(engine, 0.3f)[axis] - still[axis], other = turned(engine, -0.3f)[axis] - still[axis];
        CHECK(std::abs(one) > 0.02f);
        CHECK(one * other < 0);
    }
    // One aileron goes up while the other one goes down.
    const auto sim = Run(p, Driver::Hand);
    sim->SetCommand(left, 20);
    while (sim->Time() < 0.2) REQUIRE(sim->Step());
    CHECK(sim->Engine(left).position == Approx(20).epsilon(0.1));
    CHECK(sim->Engine(right).position == Approx(-20).epsilon(0.1));
}

TEST_CASE("The plane stays in the air by itself with a little power") {
    const TempFolder dir;
    ProjectData p = Starter(dir, ProjectTemplateKind::StarterRcPlane);
    p.sim.base_wind = {0, 0, 0};
    p.sim.wind_gust_amplitude = 0;
    p.triggers[0].yaw_jitter_deg = 0;
    const auto sim = Run(p, Driver::Hand);
    sim->SetCommand(EngineAt(p, "eng_nose_thruster"), 20);
    const float start = sim->PartPose(0).pos[2];
    float lowest = start, upright = 1;
    while (sim->Time() < 5) {
        REQUIRE(sim->Step());
        lowest = std::min(lowest, sim->PartPose(0).pos[2]);
        upright = std::min(upright, sim->PartPose(0).rot[2][2]);
    }
    MESSAGE("start ", start, " m, lowest ", lowest, " m, end ", sim->PartPose(0).pos[2], " m, ", sim->PartPose(0).pos[0] + 40, " m ahead, upright ", upright);
    CHECK(lowest > start - 5);
    CHECK(upright > 0.5f);
}
