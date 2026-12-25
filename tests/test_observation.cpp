#include "core/graph.h"
#include "core/robot_pool.h"
#include "core/scene_ops.h"
#include "core/torch_code.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <algorithm>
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

TEST_CASE("A depth grid sees distances row by row, from the top and from the right") {
    Bot b;
    AddSensor(b.p, SensorKind::DepthGrid, b.body);
    auto& s = b.p.sensors[0];
    CHECK(FindSignal(b.p, s.id, "reading")->shape == std::vector<int>{8, 8});
    s.num_rays = 3;
    s.rows = 2;
    s.fov_deg = 90;
    s.fov_up_deg = 60;
    CHECK(FindSignal(b.p, s.id, "reading")->shape == std::vector<int>{2, 3});
    const auto dirs = SensorRays(s);
    REQUIRE(dirs.size() == 6);
    CHECK(dirs[0][2] == Approx(0.5));
    CHECK(dirs[3][2] == Approx(-0.5));
    CHECK(dirs[0][1] < 0);
    CHECK(dirs[2][1] > 0);
    for (const auto& d : dirs) CHECK(Length(d) == Approx(1));
    // Something above and to the left is only in the last cell of the top row.
    AddObstacle(b.p, ProxyShape::Box, {0, 0, 0});
    b.p.obstacles[0].half_extents = {0.5f, 0.5f, 0.5f};
    b.p.obstacles[0].transform.pos = Vec3{0, 0, 5} + dirs[2] * 5.0f;
    s.geomgroup_mask = 1u << kGeomGroupObstacle;
    const auto seen = Look(*b.Sim());
    REQUIRE(seen.size() == 6);
    for (size_t i = 0; i < 6; ++i) CHECK((seen[i] < 1) == (i == 2));
    // Never more cells than it can have.
    s.num_rays = s.rows = 500;
    CHECK(SensorRays(s).size() == kMaxGridSide * kMaxGridSide);
    CHECK(b.Sim()->ObservationSize() == kMaxGridSide * kMaxGridSide);
}

TEST_CASE("An object tracker knows where its target is, also while both move") {
    Bot b;
    const std::string ball = AddObstacle(b.p, ProxyShape::Sphere, {0, 0, 0});
    b.p.obstacles[0].half_extents = {0.2f, 0.2f, 0.2f};
    b.p.obstacles[0].transform.pos = {0, 4, 5};
    b.p.obstacles[0].mass = 1;
    AddSensor(b.p, SensorKind::ObjectTracker, b.body);
    auto& s = b.p.sensors[0];
    CHECK(s.target_id == ball);  // the only thing that moves
    s.max_range = 8;
    s.pos = {0, 0, 0};
    Near(Look(*b.Sim()), {0, 1, 0, 0.5f});
    s.rot_deg = {0, 0, 90};  // seen from the sensor, which now looks at it
    Near(Look(*b.Sim()), {1, 0, 0, 0.5f});
    s.fov_deg = 90;
    Near(Look(*b.Sim()), {1, 0, 0, 0.5f});
    s.rot_deg = {0, 0, 0};
    Near(Look(*b.Sim()), {0, 0, 0, 1});  // outside of what it sees
    s.fov_deg = 360;
    s.max_range = 3;
    Near(Look(*b.Sim()), {0, 0, 0, 1});  // too far
    s.max_range = 8;
    s.dropout = 1;
    Near(Look(*b.Sim()), {0, 0, 0, 1});
    s.dropout = 0;

    // The robot moves ahead by 3 m, so it comes to be behind and to the left.
    b.p.triggers[0].initial_speed = 3;
    const auto moving = b.Sim();
    while (moving->Time() < 1) REQUIRE(moving->Step());
    const auto seen = Look(*moving);
    CHECK(seen[0] == Approx(-0.6).epsilon(0.03));
    CHECK(seen[1] == Approx(0.8).epsilon(0.03));
    CHECK(seen[3] == Approx(5.0 / 8).epsilon(0.03));

    // A trigger can be followed too. Nothing to follow is a problem in the blueprint.
    b.p.triggers[0].initial_speed = 0;
    const std::string goal = AddTrigger(b.p, TriggerKind::GoalZone, {0, 0, 7});
    b.p.triggers.back().pos = {0, 0, 7};
    s.target_id = goal;
    Near(Look(*b.Sim()), {0, 0, 1, 0.25f});
    const auto problems = [&] {
        const auto report = CheckGraph(b.p);
        return std::count_if(report.issues.begin(), report.issues.end(), [](const auto& i) { return i.text.find("something to follow") != std::string::npos; });
    };
    CHECK(problems() == 0);
    SetHidden(b.p, std::vector<std::string>{goal}, true);
    CHECK(problems() == 1);
    Near(Look(*b.Sim()), {0, 0, 0, 1});
    SetHidden(b.p, std::vector<std::string>{goal}, false);
    REQUIRE(RemoveEntity(b.p, goal));
    CHECK(s.target_id.empty());
    CHECK(problems() == 1);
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

TEST_CASE("The network can tell a motor where to go, like a servo") {
    Bot b;
    const std::string flap = tests::AddPart(b.p, b.body);
    b.p.parts[1].half_extents = {0.1f, 0.1f, 0.02f};
    b.p.parts[1].mass = 0.05f;
    AddEngine(b.p, EngineKind::Hinge, flap);
    auto& e = b.p.engines[0];
    e.range_min = -10;
    e.range_max = 40;
    CHECK_FALSE(GoesToPosition(e));
    e.to_position = true;
    REQUIRE(GoesToPosition(e));
    CHECK(PositionFor(e, 0) == 0);  // as built, also when the limits are not the same on both sides
    CHECK(PositionFor(e, 0.5f) == Approx(20));
    CHECK(PositionFor(e, -0.5f) == Approx(-5));
    CHECK(PositionFor(e, 7) == Approx(40));
    for (const float c : {-1.0f, -0.3f, 0.0f, 0.4f, 1.0f}) CHECK(CommandFor(e, PositionFor(e, c)) == Approx(c));

    const auto sim = b.Sim();
    CHECK(sim->Engine(0).control == EngineControl::Position);
    for (const float c : {0.5f, -1.0f, 0.0f}) {
        sim->SetAction(0, c);
        CHECK(sim->PowerShare(0).command == Approx(c));
        for (int i = 0; i < 500; ++i) REQUIRE(sim->Step());
        CHECK(std::abs(sim->Engine(0).position - PositionFor(e, c)) < 1);
    }
    // Without limits there is no place to choose.
    e.range_min = e.range_max = 0;
    CHECK_FALSE(GoesToPosition(e));
    CHECK(b.Sim()->Engine(0).control == EngineControl::Power);
}

TEST_CASE("An engine can follow another one, with its own share of the command") {
    Bot b;
    std::vector<std::string> ids;
    for (int i = 0; i < 3; ++i) {
        const std::string finger = tests::AddPart(b.p, b.body);
        b.p.parts.back().half_extents = {0.05f, 0.05f, 0.05f};
        b.p.parts.back().mass = 0.1f;
        ids.push_back(AddEngine(b.p, EngineKind::Piston, finger));
        b.p.engines.back().to_position = true;
    }
    auto& e = b.p.engines;
    e[1].follows_id = ids[0];
    e[1].follow_share = -50;
    CHECK(LeaderOf(b.p, e[1]) == &e[0]);
    REQUIRE(NetworkEngines(b.p).size() == 2);
    CHECK(NetworkEngines(b.p)[1] == &e[2]);

    const auto sim = b.Sim();
    sim->SetAction(0, 1);
    for (int i = 0; i < 500; ++i) REQUIRE(sim->Step());
    CHECK(sim->Engine(0).position == Approx(0.1).epsilon(0.05));
    CHECK(sim->Engine(1).position == Approx(-0.05).epsilon(0.05));
    CHECK(std::abs(sim->Engine(2).position) < 0.005f);
    sim->SetCommand(0, -0.1f);  // by hand, in metres
    CHECK(sim->PowerShare(1).command == Approx(0.5));

    // Held in place by the user, both stay.
    e[0].in_network = false;
    e[0].hold = 0.1f;
    CHECK_FALSE(InNetwork(b.p, e[1]));
    CHECK(HoldValue(b.p, e[1]) == Approx(-0.05));
    CHECK(b.Sim()->Engine(1).position == Approx(-0.05));
    e[0].in_network = true;

    // No chains, no circles, and none that follows something hidden or deleted.
    e[2].follows_id = ids[1];
    CHECK(LeaderOf(b.p, e[2]) == nullptr);
    e[2].follows_id = ids[2];
    CHECK(LeaderOf(b.p, e[2]) == nullptr);
    e[2].follows_id.clear();
    SetHidden(b.p, std::vector<std::string>{ids[0]}, true);
    CHECK(NetworkEngines(b.p).size() == 2);
    SetHidden(b.p, std::vector<std::string>{ids[0]}, false);
    REQUIRE(RemoveEntity(b.p, ids[0]));
    CHECK(b.p.engines[0].follows_id.empty());
}
