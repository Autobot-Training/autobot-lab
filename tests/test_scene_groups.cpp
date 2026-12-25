#include "core/graph.h"
#include "core/scene_ops.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <algorithm>

using namespace boron::core;
using boron::tests::AddPart;

namespace {

using Ids = std::vector<std::string>;

void CheckAt(const ProjectData& p, const std::string& id, const Vec3& pos) {
    const auto frame = EntityFrame(p, id);
    REQUIRE(frame);
    for (size_t i = 0; i < 3; ++i) CHECK(frame->pos[i] == doctest::Approx(pos[i]).epsilon(1e-4));
}

const std::string& NameOf(const ProjectData& p, const std::string& id) { return EntityName(p, *FindEntity(p, id)); }

// Three boxes at x = 1, 2 and 3.
Ids Boxes(ProjectData& p) {
    Ids ids;
    for (const float x : {1.0f, 2.0f, 3.0f}) ids.push_back(AddObstacle(p, ProxyShape::Box, {x, 0, 0}));
    return ids;
}

}  // namespace

TEST_CASE("Several are listed from top to bottom, and children go along with their parent") {
    ProjectData p;
    const auto box = Boxes(p);
    const auto body = AddPart(p), wing = AddPart(p, body);
    REQUIRE(MoveEntity(p, box[2], box[0]));
    CHECK(InDisplayOrder(p, Ids{wing, box[2], "gone", box[1], box[0], box[0]}) == Ids{box[0], box[2], box[1], wing});
    CHECK(TopLevelOf(p, Ids{wing, box[2], box[0]}) == Ids{box[0], wing});
    CHECK(TopLevelOf(p, Ids{wing, kRobotId}) == Ids{kRobotId});
    CHECK(TopLevelOf(p, Ids{}).empty());
}

TEST_CASE("Several move together, keep their order and place, or none moves") {
    ProjectData p;
    const auto box = Boxes(p);
    const auto group = AddContainer(p, "");
    SetEntityFrame(p, group, {MatFromEulerDeg({0, 0, 90}), {5, 5, 0}});
    const float z = EntityFrame(p, box[0])->pos[2];

    REQUIRE(MoveEntities(p, Ids{box[2], box[0]}, group));
    CHECK(ChildrenOf(p, group) == Ids{box[0], box[2]});
    CheckAt(p, box[0], {1, 0, z});
    CheckAt(p, box[2], {3, 0, z});

    // Dropped above one of themselves, they gather above the next one that stays.
    REQUIRE(MoveEntities(p, Ids{box[0], box[2]}, ""));
    CHECK(ChildrenOf(p, "") == Ids{box[1], group, box[0], box[2]});
    REQUIRE(MoveEntities(p, Ids{box[1], box[0]}, "", box[0]));
    CHECK(ChildrenOf(p, "") == Ids{group, box[1], box[0], box[2]});

    // A trigger cannot go into the robot, so the box stays outside as well.
    AddPart(p);
    const auto goal = AddTrigger(p, TriggerKind::GoalZone, {0, 0, 0});
    const auto before = ChildrenOf(p, "");
    CHECK(!CanMoveAll(p, Ids{box[0], goal}, kRobotId));
    CHECK(!MoveEntities(p, Ids{box[0], goal}, kRobotId));
    CHECK(ChildrenOf(p, "") == before);
    CHECK(!MoveEntities(p, Ids{box[0], box[1]}, box[1]));  // not into itself
    CHECK(!MoveEntities(p, Ids{kRobotId}, group));
}

TEST_CASE("Several objects dropped on an empty robot stay where they are") {
    ProjectData p;
    AddRobot(p, {0, 0, 9});
    const auto box = Boxes(p);
    const float z = EntityFrame(p, box[0])->pos[2];
    REQUIRE(MoveEntities(p, box, kRobotId));
    CHECK(p.parts.size() == 3);
    for (size_t i = 0; i < 3; ++i) CheckAt(p, box[i], {static_cast<float>(i + 1), 0, z});
}

TEST_CASE("A duplicate has everything inside, the next free name, and sits below the original") {
    ProjectData p;
    const auto box = Boxes(p);
    REQUIRE(MoveEntity(p, box[1], box[0]));
    RenameEntity(p, box[0], "Gate_7");
    const auto copy = DuplicateEntities(p, Ids{box[0], box[1]});  // the child comes along once
    REQUIRE(copy.size() == 1);
    CHECK(p.obstacles.size() == 5);
    CHECK(ChildrenOf(p, "") == Ids{box[0], copy[0], box[2]});
    CHECK(NameOf(p, copy[0]) == "Gate_8");
    REQUIRE(ChildrenOf(p, copy[0]).size() == 1);
    CHECK(ChildrenOf(p, copy[0])[0] != box[1]);
    CheckAt(p, copy[0], EntityFrame(p, box[0])->pos);
    CheckAt(p, ChildrenOf(p, copy[0])[0], EntityFrame(p, box[1])->pos);

    const auto both = DuplicateEntities(p, Ids{box[2], box[0]});
    CHECK(ChildrenOf(p, "") == Ids{box[0], both[0], copy[0], box[2], both[1]});

    // The scene has one robot.
    AddPart(p);
    const size_t parts = p.parts.size();
    CHECK(DuplicateEntities(p, Ids{kRobotId, box[0]}).empty());
    CHECK(p.parts.size() == parts);
}

TEST_CASE("Duplicating both sides makes a new pair, and one side a single part") {
    ProjectData p;
    const auto body = AddPart(p), left = AddPart(p, body);
    FindPart(p, left)->transform.pos = {0, 0.5f, 0};
    AddEngine(p, EngineKind::Hinge, left);
    const auto right = MirrorEntity(p, left, 1);
    REQUIRE(!MirrorEntity(p, p.engines[0].id, 1).empty());

    const auto pair = DuplicateEntities(p, Ids{left, right});
    REQUIRE(pair.size() == 2);
    CHECK(PartnerOf(p, pair[0]) == pair[1]);
    CHECK(PartnerOf(p, pair[1]) == pair[0]);
    CHECK(PartnerOf(p, left) == right);
    REQUIRE(p.engines.size() == 4);
    CHECK(PartnerOf(p, p.engines[2].id) == p.engines[3].id);
    CHECK(p.engines[2].part_id == pair[0]);

    const auto single = DuplicateEntities(p, Ids{left});
    REQUIRE(single.size() == 1);
    CHECK(PartnerOf(p, single[0]).empty());
    CHECK(PartnerOf(p, p.engines[4].id).empty());
    CHECK(PartnerOf(p, left) == right);
}

TEST_CASE("Copied engines and sensors start without wires in the brain") {
    ProjectData p;
    const auto body = AddPart(p);
    AddEngine(p, EngineKind::Thruster, body);
    const auto sensor = AddSensor(p, SensorKind::RayFan, body);
    const auto count = [&](const std::string& id) {
        return std::count_if(p.blueprint.pins.begin(), p.blueprint.pins.end(), [&](const auto& pin) { return pin.source_id == id; });
    };
    REQUIRE(count(sensor) > 0);
    AddNode(p.blueprint, NodeType::Linear, {0, 0});
    const int layer = p.blueprint.pins.end()[-2].id;
    REQUIRE(Connect(p.blueprint, FindSignalPin(p, sensor, "reading"), layer));

    const auto copy = DuplicateEntities(p, Ids{sensor, p.engines[0].id});
    REQUIRE(copy.size() == 2);
    CHECK(p.engines.size() == 2);
    const std::string twin = p.sensors[1].id;
    CHECK(count(twin) == count(sensor));
    CHECK(p.blueprint.links.size() == 1);
    CHECK(p.blueprint.links[0].start_pin_id == FindSignalPin(p, sensor, "reading"));
}

TEST_CASE("A copy can be pasted elsewhere, more than once and after the original is gone") {
    ProjectData p;
    const auto box = Boxes(p);
    const auto shelf = AddContainer(p, "");
    SetEntityFrame(p, shelf, {MatFromEulerDeg({0, 0, 30}), {4, 4, 4}});
    const Vec3 pos = EntityFrame(p, box[0])->pos;
    const SceneClip clip = CopyEntities(p, Ids{box[0]});
    RemoveEntity(p, box[0]);
    for (int i = 0; i < 2; ++i) {
        const auto pasted = PasteEntities(p, clip, shelf);
        REQUIRE(pasted.size() == 1);
        CHECK(ParentOf(p, pasted[0]) == shelf);
        CheckAt(p, pasted[0], pos);
    }
    CHECK(ChildrenOf(p, shelf).size() == 2);
    CHECK(PasteEntities(p, clip, "gone").empty());
    CHECK(!CanPaste(p, SceneClip{}, ""));

    // Into the robot it becomes a part.
    const auto body = AddPart(p);
    const auto part = PasteEntities(p, clip, body);
    REQUIRE(part.size() == 1);
    CHECK(FindPart(p, part[0])->mass == doctest::Approx(0.1));
    CheckAt(p, part[0], pos);
}

TEST_CASE("Pasting respects what may go where") {
    ProjectData p;
    const auto body = AddPart(p), wing = AddPart(p, body);
    FindPart(p, wing)->transform.pos = {0, 2, 0};
    const auto engine = AddEngine(p, EngineKind::Thruster, body);
    p.engines[0].pos = {0, 0, 0.3f};
    AddSensor(p, SensorKind::Altimeter, body);
    const auto tree = AddObstacle(p, ProxyShape::Cylinder, {3, 3, 0});
    const auto goal = AddTrigger(p, TriggerKind::GoalZone, {0, 0, 0});

    // An engine needs an object in the robot, and keeps its place on it.
    const SceneClip motor = CopyEntities(p, Ids{engine});
    CHECK(!CanPaste(p, motor, ""));
    CHECK(!CanPaste(p, motor, tree));
    CHECK(!CanPaste(p, motor, kRobotId));
    const auto on_wing = PasteEntities(p, motor, wing);
    REQUIRE(on_wing.size() == 1);
    CHECK(p.engines.back().part_id == wing);
    CHECK(p.engines.back().pos == Vec3{0, 0, 0.3f});

    CHECK(!CanPaste(p, CopyEntities(p, Ids{goal}), body));
    CHECK(!CanPaste(p, CopyEntities(p, Ids{goal}), tree));
    CHECK(CanPaste(p, CopyEntities(p, Ids{goal}), ""));

    // Outside the robot, a part is a plain object. The robot keeps what it had.
    const size_t parts = p.parts.size(), engines = p.engines.size(), pins = p.blueprint.pins.size();
    const auto out = PasteEntities(p, CopyEntities(p, Ids{body}), "");
    REQUIRE(out.size() == 1);
    CHECK(FindEntity(p, out[0])->kind == EntityKind::Obstacle);
    CHECK(ChildrenOf(p, out[0]).size() == 1);
    CHECK(p.parts.size() == parts);
    CHECK(p.engines.size() == engines);
    CHECK(p.sensors.size() == 1);
    CHECK(p.blueprint.pins.size() == pins);
}

TEST_CASE("Grouping puts things in a container without moving them, and ungrouping undoes it") {
    ProjectData p;
    const auto box = Boxes(p);
    const float z = EntityFrame(p, box[0])->pos[2];
    const auto group = GroupEntities(p, Ids{box[2], box[1]});
    REQUIRE(!group.empty());
    CHECK(ChildrenOf(p, "") == Ids{box[0], group});
    CHECK(ChildrenOf(p, group) == Ids{box[1], box[2]});
    CheckAt(p, group, {2.5f, 0, z});
    CheckAt(p, box[2], {3, 0, z});

    const auto freed = UngroupEntities(p, Ids{group, box[0]});
    REQUIRE(freed);
    CHECK(*freed == Ids{box[1], box[2]});
    CHECK(ChildrenOf(p, "") == box);
    CHECK(p.containers.empty());
    CheckAt(p, box[2], {3, 0, z});
    CHECK(!UngroupEntities(p, Ids{box[0]}));

    // From different rows, the container goes where both can be reached.
    REQUIRE(MoveEntity(p, box[1], box[0]));
    const auto wide = GroupEntities(p, Ids{box[1], box[2]});
    CHECK(ParentOf(p, wide).empty());
    CHECK(ChildrenOf(p, wide) == Ids{box[1], box[2]});

    // A trigger can be in a container on an object, but not on the object itself.
    const auto goal = AddTrigger(p, TriggerKind::GoalZone, {0, 0, 0});
    const auto held = AddContainer(p, box[0]);
    REQUIRE(MoveEntity(p, goal, held));
    CHECK(!UngroupEntities(p, Ids{held}));
    CHECK(ParentOf(p, goal) == held);
}

TEST_CASE("Grouping never changes what a robot part or engine is fixed to") {
    ProjectData p;
    const auto body = AddPart(p), wing = AddPart(p, body), fin = AddPart(p, body);
    const auto tree = AddObstacle(p, ProxyShape::Cylinder, {3, 3, 0});
    const auto on_body = AddEngine(p, EngineKind::Thruster, body), on_wing = AddEngine(p, EngineKind::Hinge, wing);
    const size_t before = p.containers.size();
    CHECK(GroupEntities(p, Ids{on_body, on_wing}).empty());
    CHECK(GroupEntities(p, Ids{body, tree}).empty());
    CHECK(GroupEntities(p, Ids{kRobotId}).empty());
    CHECK(p.containers.size() == before);

    const auto group = GroupEntities(p, Ids{wing, fin, on_body});
    REQUIRE(!group.empty());
    CHECK(OwningPart(p, group)->id == body);
    CHECK(OwningPart(p, on_body)->id == body);
    CHECK(OwningPart(p, on_wing)->id == wing);
}

TEST_CASE("Several are removed at once") {
    ProjectData p;
    const auto box = Boxes(p);
    REQUIRE(MoveEntity(p, box[1], box[0]));
    CHECK(RemoveEntities(p, Ids{box[0], box[1], box[2]}));
    CHECK(p.obstacles.empty());
    CHECK(!RemoveEntities(p, box));
}
