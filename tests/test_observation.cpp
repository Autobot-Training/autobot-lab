#include "core/graph.h"
#include "core/robot_pool.h"
#include "core/scene_ops.h"
#include "core/torch_code.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace boron;
using namespace boron::core;
using doctest::Approx;

namespace {

// A flying box without gravity that looks along its own +X.
struct Bot {
    ProjectData p;
    std::string body;
    Bot() {
        p.terrain_heights.assign(static_cast<size_t>(p.terrain_width) * p.terrain_height, 0.0f);
        AddTrigger(p, TriggerKind::SpawnPoint, {0, 0, 5});
        p.triggers[0].half_extents = {0, 0, 0};
        body = tests::AddPart(p);
        p.parts[0].half_extents = {0.2f, 0.2f, 0.2f};
        p.parts[0].mass = 2;
        p.sim.gravity = {0, 0, 0};
        for (auto& part : p.parts) part.touch_ground = part.touch_objects = TouchRule::Allowed;
    }
    std::unique_ptr<Simulation> Sim() const {
        std::string err;
        auto sim = Simulation::Create(p, Driver::Network, err);
        REQUIRE_MESSAGE(sim, err);
        return sim;
    }
};

std::vector<float> Look(const Simulation& sim) {
    std::vector<float> out(sim.ObservationSize());
    sim.Observe(out);
    return out;
}

void Near(const std::vector<float>& a, std::initializer_list<float> b, float slack = 0.01f) {
    REQUIRE(a.size() == b.size());
    size_t i = 0;
    for (const float v : b) {
        CAPTURE(i);
        CHECK(std::abs(a[i++] - v) < slack);
    }
}

}  // namespace

TEST_CASE("The network sees movement and the goal from the part's own point of view") {
    Bot b;
    b.p.triggers[0].initial_speed = 3;
    b.p.robot_pose.rot_deg = {0, 0, 90};  // looks along +Y of the world and moves along +X
    AddTrigger(b.p, TriggerKind::GoalZone, {0, 4, 5});
    AddTrigger(b.p, TriggerKind::GoalZone, {-9, 0, 5});
    AddSignal(b.p, kRobotId, "goal_dir");
    AddSignal(b.p, b.body, "velocity");
    AddSignal(b.p, kRobotId, "goal_dist");
    AddSignal(b.p, b.body, "altitude");
    const auto sim = b.Sim();
    const Rigid pose = sim->PartPose(0);
    const Vec3 goal = Transposed(pose.rot) * Vec3{0, 1, 0};
    const auto seen = Look(*sim);
    Near(seen, {goal[0], goal[1], goal[2], seen[3], seen[4], seen[5], 4, 5, 5});
    CHECK(Length(Vec3{seen[3], seen[4], seen[5]}) == Approx(3));
    // Whatever way it is turned: back in the world it is the same movement.
    const Vec3 world = pose.rot * Vec3{seen[3], seen[4], seen[5]};
    CHECK(world[2] == Approx(0));
    // The code of the network expects exactly these values.
    AddEngine(b.p, EngineKind::Thruster, b.body);
    REQUIRE(Connect(b.p.blueprint, FindSignalPin(b.p, kRobotId, "goal_dist"), [&] {
        for (const auto& pin : b.p.blueprint.pins) if (pin.kind == PinKind::Input) return pin.id;
        return 0;
    }()) != 0);
    std::string err;
    const auto net = WriteTorchCode(b.p, err);
    REQUIRE_MESSAGE(net, err);
    CHECK(static_cast<size_t>(net->inputs) == seen.size());
}

TEST_CASE("Acceleration, gravity, contact and engines are measured in handy units") {
    Bot b;
    b.p.sim.gravity = {0, 0, -9.81f};
    b.p.robot_pose.rot_deg = {90, 0, 0};
    b.p.triggers[0].pos = {0, 0, 0.2f};
    for (const char* key : {"accel", "gravity_dir", "contact", "contact_force"}) AddSignal(b.p, b.body, key);
    const auto sim = b.Sim();
    for (int i = 0; i < 2000; ++i) REQUIRE(sim->Step());
    // Lying on its side, up is its +Y... seen from the part, whichever way that is.
    const Vec3 up = Transposed(sim->PartPose(0).rot) * Vec3{0, 0, 1};
    Near(Look(*sim), {9.81f * up[0], 9.81f * up[1], 9.81f * up[2], -up[0], -up[1], -up[2], 1, 1}, 0.05f);

    Bot flying;
    AddEngine(flying.p, EngineKind::Thruster, flying.body);
    flying.p.engines[0].axis = {1, 0, 0};
    flying.p.engines[0].pos = {0, 0, 0};
    flying.p.engines[0].max_force = 10;
    flying.p.engines[0].lag_alpha = 0;
    AddSignal(flying.p, flying.p.engines[0].id, "force");
    AddSignal(flying.p, flying.body, "accel");
    const auto pushed = flying.Sim();
    pushed->SetCommand(0, 50);
    for (int i = 0; i < 5; ++i) REQUIRE(pushed->Step());
    const auto seen = Look(*pushed);
    CHECK(seen[0] == Approx(0.5));
    CHECK(Length(Vec3{seen[1], seen[2], seen[3]}) == Approx(2.5).epsilon(0.01));  // 5 N on 2 kg
}

TEST_CASE("Sensors report shares of their range, and wheels never count up for ever") {
    Bot b;
    AddSensor(b.p, SensorKind::RayFan, b.body);
    b.p.sensors[0].num_rays = 3;
    b.p.sensors[0].fov_deg = 180;
    b.p.sensors[0].max_range = 10;
    b.p.sensors[0].noise_std = b.p.sensors[0].dropout = 0;
    b.p.sensors[0].pos = {0, 0, 0};
    b.p.sensors[0].rot_deg = {0, 0, 0};
    AddObstacle(b.p, ProxyShape::Box, {0, 0, 0});
    b.p.obstacles[0].half_extents = {0.5f, 5, 5};
    b.p.obstacles[0].transform.pos = {4.5f, 0, 5};
    Near(Look(*b.Sim()), {1, 0.4f, 1});

    const std::string wheel = tests::AddPart(b.p, b.body);
    AddEngine(b.p, EngineKind::Hinge, wheel);
    auto& e = b.p.engines[0];
    e.range_min = e.range_max = 0;
    AddSignal(b.p, e.id, "position");
    AddSignal(b.p, e.id, "speed");
    const auto sim = b.Sim();
    sim->SetCommand(0, 20);
    float most = 0, turned = 0;
    for (int i = 0; i < 1500; ++i) {
        REQUIRE(sim->Step());
        const auto seen = Look(*sim);
        most = std::max(most, std::abs(seen[3]));
        turned = std::abs(sim->Engine(0).position) * kDegToRad;
        CHECK(seen[4] == Approx(sim->Engine(0).speed * kDegToRad));
    }
    CHECK(turned > 7);
    CHECK(most < 3.15f);
}

TEST_CASE("Every robot of a pool has its own row, also of how its episode ended") {
    Bot b;
    b.p.sim.max_episode_sec = 0.2f;
    b.p.triggers[0].half_extents = {3, 3, 0};
    b.p.triggers[0].initial_speed = 5;
    AddTrigger(b.p, TriggerKind::GoalZone, {100, 0, 5});
    AddEngine(b.p, EngineKind::Thruster, b.body);
    AddSignal(b.p, kRobotId, "goal_dist");
    std::string err;
    const auto pool = RobotPool::Create(b.p, 5, 3, err);
    REQUIRE_MESSAGE(pool, err);
    REQUIRE(pool->Inputs() == 1);
    const std::vector<float> still(5, 0.0f);
    for (int i = 0; i < 30; ++i) {
        const std::vector<float> before(pool->Observations().begin(), pool->Observations().end());
        pool->Step(still);
        for (uint32_t id = 1; id <= 5; ++id) {
            CHECK(pool->Observations()[id - 1] == *pool->Robot(id).GoalDistance());
            if (pool->Results()[id - 1].ended) {  // still where it was, one decision later
                CHECK(std::abs(pool->LastObservations()[id - 1] - before[id - 1]) < 0.2f);
                CHECK(pool->LastObservations()[id - 1] != pool->Observations()[id - 1]);
            }
        }
    }
    CHECK(pool->Sum().episodes >= 10);
}
