#include "core/scene_ops.h"

#include <doctest/doctest.h>

using namespace autobot::core;

TEST_CASE("Euler, matrix and quaternion conversions agree") {
    for (const Vec3 deg : {Vec3{10, 20, 30}, Vec3{-170, 45, 120}, Vec3{0, 90, 0}, Vec3{180, 0, 0}}) {
        const Mat3 m = MatFromEulerDeg(deg);
        const Mat3 back = MatFromEulerDeg(EulerDegFromMat(m));
        for (size_t i = 0; i < 3; ++i)
            for (size_t j = 0; j < 3; ++j) CHECK(back[i][j] == doctest::Approx(m[i][j]).epsilon(1e-3));
        const auto q = QuatFromMat(m);
        CHECK(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] == doctest::Approx(1.0));
    }
}

TEST_CASE("Mirroring reflects pose, keeps hinges symmetric and syncs specs") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto wing = AddPart(p, root);
    FindPart(p, wing)->transform.pos = {0.1f, 0.5f, 0.0f};
    FindPart(p, wing)->transform.rot_deg = {5, 0, 10};
    CHECK(MirrorEntity(p, root, 1).empty());
    const auto twin = MirrorEntity(p, wing, 1);
    REQUIRE(!twin.empty());
    CHECK(FindPart(p, twin)->transform.pos[1] == doctest::Approx(-0.5));
    CHECK(FindPart(p, twin)->transform.rot_deg[2] == doctest::Approx(-10));

    const auto thr = AddEngine(p, EngineKind::Thruster, root);
    p.engines[0].pos = {0, 0.3f, 0};
    p.engines[0].axis = {0, 1, 0};
    const auto hinge = AddEngine(p, EngineKind::Hinge, wing);
    MirrorEntity(p, thr, 1);
    MirrorEntity(p, hinge, 1);
    CHECK(p.engines[2].pos[1] == doctest::Approx(-0.3));
    CHECK(p.engines[2].axis[1] == doctest::Approx(-1));
    CHECK(p.engines[3].part_id == twin);
    CHECK(p.engines[3].axis[1] == doctest::Approx(1));

    p.engines[0].max_force = 77;
    SyncPartner(p, thr, 1);
    CHECK(p.engines[2].max_force == 77);
}

TEST_CASE("Removing a part removes its children, mounts and blueprint nodes") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto child = AddPart(p, root);
    const auto eng = AddEngine(p, EngineKind::Hinge, child);
    AddSensor(p, SensorKind::RayFan, root);
    p.blueprint.nodes.push_back({.id = 1, .type = NodeType::EngineOutput, .source_entity_id = eng});
    p.blueprint.pins.push_back({2, 1, "in", PinKind::Input, {1}, 0});
    p.blueprint.links.push_back({3, 9, 2});
    CHECK(RemoveEntity(p, child));
    CHECK(p.parts.size() == 1);
    CHECK(p.engines.empty());
    CHECK(p.sensors.size() == 1);
    CHECK(p.blueprint.nodes.empty());
    CHECK(p.blueprint.links.empty());
    CHECK(!RemoveEntity(p, "nope"));
}

namespace {
void CheckNear(const Vec3& a, const Vec3& b) {
    for (size_t i = 0; i < 3; ++i) CHECK(a[i] == doctest::Approx(b[i]).epsilon(1e-3));
}
using Ids = std::vector<std::string>;
}  // namespace

TEST_CASE("Moving in the hierarchy keeps world poses, and containers carry what is inside") {
    ProjectData p;
    const auto tree = AddObstacle(p, ProxyShape::Cylinder, {5, 0, 0});
    const auto goal = AddTrigger(p, TriggerKind::GoalZone, {0, 4, 1});
    const auto box = AddContainer(p, "");
    SetEntityFrame(p, box, {MatFromEulerDeg({0, 0, 90}), {1, 2, 0}});
    CHECK(ChildrenOf(p, "") == Ids{tree, goal, box});

    const Vec3 tree_at = EntityFrame(p, tree)->pos, goal_at = EntityFrame(p, goal)->pos;
    REQUIRE(MoveEntity(p, tree, box));
    REQUIRE(MoveEntity(p, goal, box, tree));
    CHECK(ChildrenOf(p, box) == Ids{goal, tree});
    CHECK(ChildrenOf(p, "") == Ids{box});
    CheckNear(EntityFrame(p, tree)->pos, tree_at);
    CheckNear(EntityFrame(p, goal)->pos, goal_at);

    Rigid moved = *EntityFrame(p, box);
    moved.pos[2] += 3;
    SetEntityFrame(p, box, moved);
    CHECK(EntityFrame(p, tree)->pos[2] == doctest::Approx(tree_at[2] + 3));
    CHECK(EntityFrame(p, goal)->pos[2] == doctest::Approx(goal_at[2] + 3));

    CHECK(MoveEntity(p, tree, box, goal));    // reorder only
    CHECK(ChildrenOf(p, box) == Ids{tree, goal});
    CHECK(!MoveEntity(p, tree, box, goal));   // already there
    CHECK(!MoveEntity(p, tree, box, tree));

    const auto inner = AddContainer(p, box);
    CHECK(!MoveEntity(p, box, inner));        // not into itself
    CHECK(!MoveEntity(p, box, box));
    CHECK(!MoveEntity(p, goal, tree));        // a tree holds nothing
    CHECK(RemoveEntity(p, box));
    CHECK(p.obstacles.empty());
    CHECK(p.triggers.empty());
    CHECK(p.containers.empty());
}

TEST_CASE("Robot hierarchy: mixed sibling order, containers and what may go where") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto arm = AddPart(p, root);
    const auto hinge = AddEngine(p, EngineKind::Hinge, arm);
    const auto eye = AddSensor(p, SensorKind::RayFan, root);
    const auto tree = AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    CHECK(ChildrenOf(p, "", true) == Ids{root});
    CHECK(ChildrenOf(p, root) == Ids{arm, eye});
    CHECK(ChildrenOf(p, arm) == Ids{hinge});
    REQUIRE(MoveEntity(p, eye, root, arm));
    CHECK(ChildrenOf(p, root) == Ids{eye, arm});

    FindPart(p, arm)->transform = {{1, 0, 0}, {0, 0, 90}, {1, 1, 1}};
    const Rigid before = *EntityFrame(p, eye);
    REQUIRE(MoveEntity(p, eye, arm));
    CheckNear(EntityFrame(p, eye)->pos, before.pos);
    CheckNear(EntityFrame(p, eye)->rot * Vec3{1, 0, 0}, before.rot * Vec3{1, 0, 0});

    const auto rack = AddContainer(p, arm);
    CHECK(InRobot(p, rack));
    REQUIRE(MoveEntity(p, hinge, rack));
    CHECK(OwningPart(p, hinge)->id == arm);
    CHECK(!MoveEntity(p, tree, rack));   // scenery is not part of the robot
    CHECK(!MoveEntity(p, hinge, ""));
    CHECK(!MoveEntity(p, arm, ""));      // one root part
    CHECK(!MoveEntity(p, arm, rack));
    CHECK(!MoveEntity(p, rack, ""));     // it holds an engine
    REQUIRE(MoveEntity(p, hinge, root));
    CHECK(MoveEntity(p, rack, ""));      // empty now
    CHECK(!InRobot(p, rack));

    // New entities go inside the selected part or container, else beside the selected mount.
    CHECK(ParentForNew(p, EntityKind::Engine, arm) == arm);
    CHECK(ParentForNew(p, EntityKind::Sensor, eye) == arm);
    CHECK(ParentForNew(p, EntityKind::Sensor, tree) == root);
    CHECK(ParentForNew(p, EntityKind::Obstacle, rack) == rack);
    CHECK(ParentForNew(p, EntityKind::Obstacle, arm).empty());
    CHECK(ParentForNew(p, EntityKind::Container, arm) == arm);

    // Putting a part under its own mirror image must not tie the two in a loop.
    const auto twin = MirrorEntity(p, arm, 1);
    REQUIRE(MoveEntity(p, arm, twin));
    SyncPartner(p, arm, 1);
    CHECK(FindPart(p, twin)->parent_id == root);
}

TEST_CASE("A damaged hierarchy is repaired instead of looping or hiding things") {
    ProjectData p;
    const auto root = AddPart(p, "");
    const auto a = AddPart(p, root);
    const auto b = AddPart(p, a);
    const auto box = AddContainer(p, "");
    const auto tree = AddObstacle(p, ProxyShape::Box, {0, 0, 0});
    FindPart(p, a)->parent_id = b;
    p.containers[0].parent_id = box;
    p.obstacles[0].parent_id = "gone";
    RepairHierarchy(p);
    CHECK(FindPart(p, a)->parent_id.empty());
    CHECK(FindPart(p, b)->parent_id == a);
    CHECK(ChildrenOf(p, "") == Ids{box, tree});
    p.obstacles[0].parent_id = a;  // scenery inside the robot
    RepairHierarchy(p);
    CHECK(p.obstacles[0].parent_id.empty());
}
