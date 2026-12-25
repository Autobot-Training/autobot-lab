#include "core/graph.h"
#include "core/scene_json.h"
#include "core/scene_ops.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace boron::core;
using boron::tests::AddPart;

namespace {

int Pin(const BlueprintGraph& g, int node, std::string_view name) {
    for (const auto& pin : g.pins) if (pin.node_id == node && pin.name == name) return pin.id;
    return 0;
}
int In(const BlueprintGraph& g, int node) { return Pin(g, node, "in"); }
int Out(const BlueprintGraph& g, int node) { return Pin(g, node, "out"); }

int NodeId(const BlueprintGraph& g, NodeType type) {
    for (const auto& n : g.nodes) if (n.type == type) return n.id;
    return 0;
}

std::string Issues(const ProjectData& p) {
    std::string out;
    for (const auto& i : CheckGraph(p).issues) out += i.text + "\n";
    return out;
}

// A robot with a body, a hinge on a wheel, a thruster and a 16-ray fan.
struct Bot {
    ProjectData p;
    std::string body, wheel, hinge, fan;
    BlueprintGraph& g = p.blueprint;
    Bot() {
        body = AddPart(p);
        wheel = AddPart(p, body);
        hinge = AddEngine(p, EngineKind::Hinge, wheel);
        AddEngine(p, EngineKind::Thruster, body);
        fan = AddSensor(p, SensorKind::RayFan, body);
        AddTrigger(p, TriggerKind::GoalZone, {5, 0, 0});
    }
};

}  // namespace

TEST_CASE("The robot brings its input and output nodes, with sensors already on") {
    ProjectData p;
    CHECK(p.blueprint.nodes.empty());
    CHECK(RobotSignals(p).empty());
    Bot b;
    CHECK(b.g.nodes.size() == 2);
    CHECK(FindSignalPin(b.p, b.fan, "reading"));
    CHECK(b.g.pins.size() == 3);  // all signals, the fan and the engine input: everything else is the user's choice

    // Any signal can be switched on and off, once each.
    const int goal = AddSignal(b.p, kRobotId, "goal_dir");
    REQUIRE(goal);
    CHECK(AddSignal(b.p, kRobotId, "goal_dir") == goal);
    CHECK(AddSignal(b.p, b.hinge, "position"));
    CHECK(!AddSignal(b.p, b.p.engines[1].id, "position"));  // a thruster has none
    CHECK(!AddSignal(b.p, "obs_99", "velocity"));
    CHECK(!AddSignal(b.p, b.body, "airflow"));
    b.p.parts[0].aero.enabled = true;
    CHECK(AddSignal(b.p, b.body, "airflow"));
    CHECK(RemoveSignal(b.p, b.fan, "reading"));
    CHECK(!RemoveSignal(b.p, b.fan, "reading"));

    // What the user removed stays removed when the project is opened again.
    ProjectData back;
    std::string err;
    REQUIRE_MESSAGE(ProjectFromJson(ProjectToJson(b.p), back, err), err);
    CHECK(!FindSignalPin(back, b.fan, "reading"));
    CHECK(ProjectToJson(back) == ProjectToJson(b.p));

    CHECK(!AddNode(b.g, NodeType::RobotInput, {0, 0}));
    CHECK(!RemoveNode(b.g, NodeId(b.g, NodeType::EngineOutput)));
}

TEST_CASE("Wires follow the rules") {
    Bot b;
    auto& g = b.g;
    const int fan = FindSignalPin(b.p, b.fan, "reading"), goal = AddSignal(b.p, kRobotId, "goal_dir");
    const int concat = AddNode(g, NodeType::Concat, {0, 0}), linear = AddNode(g, NodeType::Linear, {0, 0});
    std::string why;

    CHECK(Connect(g, fan, In(g, concat)));
    CHECK(Connect(g, In(g, concat), goal));  // dragged backwards
    CHECK(g.links[1].start_pin_id == goal);
    CHECK(!CanConnect(g, fan, In(g, concat), &why));
    CHECK(why == "Already connected");
    CHECK(!CanConnect(g, fan, goal, &why));
    CHECK(why == "Both are outputs");
    CHECK(!Connect(g, fan, 12345));

    // One input takes one wire: a new one replaces it.
    CHECK(Connect(g, fan, In(g, linear)));
    const int link = Connect(g, Out(g, concat), In(g, linear));
    REQUIRE(link);
    CHECK(g.links.size() == 3);

    CHECK(!CanConnect(g, Out(g, linear), In(g, concat), &why));
    CHECK(why == "This would make a loop");
    CHECK(!CanConnect(g, Out(g, linear), In(g, linear)));

    CHECK(RemoveLink(g, link));
    CHECK(CanConnect(g, Out(g, linear), In(g, concat)));
    CHECK(RemoveNode(g, concat));
    CHECK(g.links.empty());
}

TEST_CASE("Sizes are worked out through the whole network") {
    Bot b;
    auto& g = b.g;
    const int fan = FindSignalPin(b.p, b.fan, "reading");
    const auto radar = AddSensor(b.p, SensorKind::DopplerRadar, b.body);
    const int concat = AddNode(g, NodeType::Concat, {0, 0}), norm = AddNode(g, NodeType::RunningNorm, {0, 0}),
              history = AddNode(g, NodeType::HistoryStack, {0, 0}), linear = AddNode(g, NodeType::Linear, {0, 0}),
              split = AddNode(g, NodeType::Split, {0, 0}), engines = NodeId(g, NodeType::EngineOutput);
    Connect(g, fan, In(g, concat));
    Connect(g, FindSignalPin(b.p, radar, "reading"), In(g, concat));
    Connect(g, Out(g, concat), In(g, norm));
    Connect(g, Out(g, norm), In(g, history));
    Connect(g, Out(g, history), In(g, linear));
    Connect(g, Out(g, linear), In(g, split));
    Connect(g, Pin(g, split, "first"), In(g, engines));
    FindNode(g, split)->params["first"] = 2;

    auto r = CheckGraph(b.p);
    CHECK(r.issues.empty());
    CHECK(r.shapes[FindSignalPin(b.p, radar, "reading")] == std::vector<int>{8, 2});
    CHECK(r.SizeOf(Out(g, concat)) == 32);
    CHECK(r.SizeOf(Out(g, history)) == 128);
    CHECK(r.SizeOf(Out(g, linear)) == 64);
    CHECK(r.SizeOf(Pin(g, split, "rest")) == 62);

    // The robot changes: sizes follow, and the outputs must match the engines.
    b.p.sensors[0].num_rays = 20;
    CHECK(CheckGraph(b.p).SizeOf(Out(g, concat)) == 36);
    AddEngine(b.p, EngineKind::Piston, b.wheel);
    CHECK(Issues(b.p) == "Needs one value per engine: 3, not 2\n");

    // One break is reported once, where it is, and hides the sizes after it.
    std::erase_if(g.links, [&](const auto& l) { return l.end_pin_id == In(g, norm); });
    r = CheckGraph(b.p);
    REQUIRE(r.issues.size() == 1);
    CHECK(r.issues[0].node_id == norm);
    CHECK(r.HasIssue(norm));
    CHECK(r.SizeOf(Out(g, history)) == 0);

    const int add = AddNode(g, NodeType::MathOp, {0, 0});
    Connect(g, fan, In(g, add));
    CHECK(CheckGraph(b.p).SizeOf(Out(g, add)) == 20);
    Connect(g, FindSignalPin(b.p, radar, "reading"), In(g, add));
    CHECK(Issues(b.p).find("same size (now 20, 16)") != std::string::npos);

    b.p.sensors[0].num_rays = 60000;
    CHECK(Issues(b.p).find("Nothing is connected") != std::string::npos);
    Connect(g, Out(g, concat), In(g, norm));
    CHECK(Issues(b.p).find("Too many values: 240064") != std::string::npos);
}

TEST_CASE("Robot changes update the blueprint") {
    Bot b;
    auto& g = b.g;
    const int fan = FindSignalPin(b.p, b.fan, "reading"), speed = AddSignal(b.p, b.hinge, "speed"),
              goal = AddSignal(b.p, kRobotId, "goal_dist"), concat = AddNode(g, NodeType::Concat, {0, 0});
    for (const int pin : {fan, speed, goal}) REQUIRE(Connect(g, pin, In(g, concat)));

    RenameEntity(b.p, b.fan, "Front Eye");
    RenameEntity(b.p, b.hinge, "Axle");
    CHECK(PinLabel(b.p, *FindPin(g, fan)) == "Front Eye");
    CHECK(PinLabel(b.p, *FindPin(g, speed)) == "Axle Speed");
    CHECK(PinLabel(b.p, *FindPin(g, goal)) == "Goal Distance");
    ReplaceId(b.p, b.fan, "sens_new");
    CHECK(FindSignalPin(b.p, "sens_new", "reading") == fan);

    // A mirrored sensor is a new sensor.
    const auto twin = MirrorEntity(b.p, "sens_new", 1);
    CHECK(FindSignalPin(b.p, twin, "reading"));

    // Deleting a sensor removes only its own pin and wire.
    RemoveEntity(b.p, "sens_new");
    CHECK(!FindPin(g, fan));
    CHECK(g.links.size() == 2);
    CHECK(FindPin(g, speed));

    // Moving a part out takes the pins of the engines on it along.
    MoveEntity(b.p, b.wheel, "");
    CHECK(!FindPin(g, speed));
    CHECK(g.links.size() == 1);

    // A part that stops giving something keeps its wire and says so.
    b.p.parts[0].aero.enabled = true;
    AddSignal(b.p, b.body, "attack_angle");
    b.p.parts[0].aero.enabled = false;
    CHECK(Issues(b.p).find("Angle") == std::string::npos);
    CHECK(Issues(b.p).find("is no longer available") != std::string::npos);

    std::erase_if(b.p.triggers, [](const auto&) { return true; });
    CHECK(Issues(b.p).find("Goal Distance needs a Goal Zone") != std::string::npos);

    // Without the robot its nodes go and the layers stay. A new robot gets new nodes.
    RemoveEntity(b.p, kRobotId);
    REQUIRE(g.nodes.size() == 1);
    CHECK(g.nodes[0].id == concat);
    CHECK(g.links.empty());
    AddRobot(b.p, {0, 0, 0});
    CHECK(g.nodes.size() == 3);
}

TEST_CASE("Older and damaged graphs are repaired when a project is opened") {
    Bot b;
    std::string err;
    auto doc = ProjectToJson(b.p);
    doc["schema_version"] = 4;
    doc["blueprint"] = {{"nodes", {{{"id", 1}, {"type", "PartInput"}, {"source_entity_id", b.fan}}}}};
    ProjectData old;
    REQUIRE_MESSAGE(ProjectFromJson(doc, old, err), err);
    CHECK(old.blueprint.nodes.size() == 2);
    CHECK(FindSignalPin(old, b.fan, "reading"));

    auto& g = b.g;
    const int a = AddNode(g, NodeType::Linear, {0, 0}), c = AddNode(g, NodeType::Linear, {0, 0});
    const int fan = FindSignalPin(b.p, b.fan, "reading");
    Connect(g, fan, In(g, a));
    Connect(g, Out(g, a), In(g, c));
    const auto good = ProjectToJson(b.p);
    RepairGraph(b.p);
    CHECK(ProjectToJson(b.p) == good);  // nothing to do, nothing changed

    g.links.push_back({g.next_id++, Out(g, c), In(g, a)});       // a loop, and a second wire
    g.links.push_back({g.next_id++, 777, In(g, a)});             // from nowhere
    g.links.push_back({g.links[0].id, fan, In(g, c)});           // an id used twice
    g.nodes.push_back(g.nodes[0]);                               // the input node twice
    g.nodes.push_back({.id = -4});
    g.pins.push_back({g.next_id++, a, "extra", PinKind::Output, "", "", 0});
    g.pins.push_back({g.next_id++, g.nodes[0].id, "", PinKind::Output, "gone_sensor", "reading", 0});
    g.next_id = 1;
    RepairGraph(b.p);
    CHECK(ProjectToJson(b.p)["blueprint"]["links"] == good["blueprint"]["links"]);
    CHECK(ProjectToJson(b.p)["blueprint"]["nodes"] == good["blueprint"]["nodes"]);
    CHECK(ProjectToJson(b.p)["blueprint"]["pins"] == good["blueprint"]["pins"]);
    const int fresh = AddNode(g, NodeType::Linear, {0, 0});
    CHECK(std::count_if(g.nodes.begin(), g.nodes.end(), [&](const auto& n) { return n.id == fresh; }) == 1);

    auto* n = FindNode(g, a);
    n->params["out_features"] = std::numeric_limits<float>::quiet_NaN();
    n->op = "magic";
    n->editor_pos = {INFINITY, 3};
    FindNode(g, c)->params["out_features"] = 1e9f;
    std::erase_if(g.pins, [&](const auto& pin) { return pin.node_id == c && pin.name == "out"; });
    RepairGraph(b.p);
    CHECK(ParamOf(*FindNode(g, a), "out_features") == 64);
    CHECK(FindNode(g, a)->op == "xavier_uniform");
    CHECK(FindNode(g, a)->editor_pos == std::array<float, 2>{0, 3});
    CHECK(ParamOf(*FindNode(g, c), "out_features") == 4096);
    CHECK(Out(g, c));

    // The robot nodes come and go with the robot in files too.
    b.p.has_robot = false;
    b.p.sensors.clear();
    b.p.engines.clear();
    b.p.parts.clear();
    RepairGraph(b.p);
    CHECK(!NodeId(g, NodeType::RobotInput));
}

TEST_CASE("Auto-layout follows the wires from left to right") {
    Bot b;
    const int inputs = NodeId(b.g, NodeType::RobotInput), outputs = NodeId(b.g, NodeType::EngineOutput);
    const int fan = FindSignalPin(b.p, b.fan, "reading"), speed = AddSignal(b.p, b.body, "velocity");
    const int low = AddNode(b.g, NodeType::Linear, {0, 0}), high = AddNode(b.g, NodeType::Linear, {0, 0});
    const int join = AddNode(b.g, NodeType::Concat, {0, 0}), loose = AddNode(b.g, NodeType::Dropout, {0, 0});
    REQUIRE(Connect(b.g, speed, In(b.g, low)));
    REQUIRE(Connect(b.g, fan, In(b.g, high)));
    REQUIRE(Connect(b.g, Out(b.g, low), In(b.g, join)));
    REQUIRE(Connect(b.g, Out(b.g, high), In(b.g, join)));
    REQUIRE(Connect(b.g, fan, In(b.g, join)));  // a shortcut does not pull the node forward
    REQUIRE(Connect(b.g, Out(b.g, join), In(b.g, outputs)));

    std::map<int, std::array<float, 2>> sizes;
    for (const auto& n : b.g.nodes) sizes[n.id] = {150, n.id == inputs ? 300.0f : 60.0f};
    CHECK(ArrangeNodes(b.g, sizes));
    const auto at = [&](int id) { return FindNode(b.g, id)->editor_pos; };
    CHECK(at(low)[0] == at(high)[0]);
    CHECK(at(low)[0] >= at(inputs)[0] + 150);
    CHECK(at(join)[0] >= at(low)[0] + 150);
    CHECK(at(outputs)[0] >= at(join)[0] + 150);
    CHECK(at(high)[1] + 60 <= at(low)[1]);  // the fan's pin is above the speed's
    CHECK(at(loose)[1] >= at(inputs)[1] + 300);
    for (const auto& n : b.g.nodes) {
        CHECK(std::fmod(n.editor_pos[0], kNodeSnap) == 0);
        CHECK(std::fmod(n.editor_pos[1], kNodeSnap) == 0);
        CHECK(n.editor_pos[1] >= 0);
    }
    CHECK(!ArrangeNodes(b.g, sizes));

    BlueprintGraph empty;
    CHECK(!ArrangeNodes(empty, {}));
}

TEST_CASE("One wire can carry everything the robot offers") {
    Bot b;
    const int all = AllSignalsPin(b.g), fan = FindSignalPin(b.p, b.fan, "reading");
    REQUIRE(all);
    CHECK(CheckGraph(b.p).SizeOf(all) == 16);
    const int join = AddNode(b.g, NodeType::Concat, {0, 0}), linear = AddNode(b.g, NodeType::Linear, {0, 0});
    REQUIRE(Connect(b.g, fan, In(b.g, join)));

    // It takes the place of the single wires, and those are refused after it.
    REQUIRE(Connect(b.g, In(b.g, join), all));
    REQUIRE(b.g.links.size() == 1);
    std::string why;
    CHECK(!CanConnect(b.g, fan, In(b.g, join), &why));
    CHECK(why.find("already connected") != std::string::npos);
    REQUIRE(Connect(b.g, all, In(b.g, linear)));
    CHECK(Connect(b.g, Out(b.g, linear), In(b.g, join)));  // other nodes can still join in

    // What is chosen later joins by itself, and what is removed leaves.
    AddSignal(b.p, b.body, "velocity");
    CHECK(CheckGraph(b.p).SizeOf(In(b.g, linear)) == 19);
    RemoveSignal(b.p, b.fan, "reading");
    CHECK(CheckGraph(b.p).SizeOf(In(b.g, linear)) == 3);
    RemoveSignal(b.p, b.body, "velocity");
    CHECK(CheckGraph(b.p).SizeOf(all) == 0);
    CHECK(Issues(b.p).find("Choose at least one") != std::string::npos);
    const int again = AddSignal(b.p, b.fan, "reading");

    // Saved wires survive, and a project from before this pin gets one.
    const auto links = b.g.links.size();
    RepairGraph(b.p);
    CHECK(AllSignalsPin(b.g) == all);
    CHECK(b.g.links.size() == links);
    std::erase_if(b.g.pins, [&](const auto& pin) { return pin.id == all; });
    RepairGraph(b.p);
    CHECK(AllSignalsPin(b.g));
    CHECK(FindSignalPin(b.p, b.fan, "reading") == again);

    RemoveEntity(b.p, kRobotId);
    CHECK(!AllSignalsPin(b.g));
}

TEST_CASE("Engines can be taken out of the network and stay on the robot") {
    Bot b;
    const int linear = AddNode(b.g, NodeType::Linear, {0, 0}), outputs = NodeId(b.g, NodeType::EngineOutput);
    FindNode(b.g, linear)->params["out_features"] = 2;
    REQUIRE(Connect(b.g, AllSignalsPin(b.g), In(b.g, linear)));
    REQUIRE(Connect(b.g, Out(b.g, linear), In(b.g, outputs)));
    CHECK(Issues(b.p).empty());

    EngineMount& hinge = b.p.engines[0];
    hinge.in_network = false;
    CHECK(b.p.engines.size() == 2);
    REQUIRE(NetworkEngines(b.p).size() == 1);
    CHECK(NetworkEngines(b.p)[0] == &b.p.engines[1]);
    CHECK(Issues(b.p).find("one value per engine: 1, not 2") != std::string::npos);
    FindNode(b.g, linear)->params["out_features"] = 1;
    CHECK(Issues(b.p).empty());
    CHECK(AddSignal(b.p, b.hinge, "position"));  // it can still be read
    b.p.engines[1].in_network = false;
    CHECK(Issues(b.p).find("Choose at least one engine") != std::string::npos);

    // The fixed value stays inside what the engine can do.
    CHECK(HoldValue(hinge) == 0);
    hinge.range_min = -10;
    hinge.range_max = 20;
    hinge.hold = 45;
    CHECK(HoldValue(hinge) == 20);
    hinge.range_min = hinge.range_max = 0;  // no limit
    CHECK(HoldValue(hinge) == 45);
    b.p.engines[1].hold = -300;
    CHECK(HoldValue(b.p.engines[1]) == 0);  // a new thruster cannot push backward
    b.p.engines[1].power_min = -100;
    CHECK(HoldValue(b.p.engines[1]) == -100);
}

TEST_CASE("Each side of a mirrored pair is chosen on its own, and the choice is saved") {
    Bot b;
    const std::string thruster = b.p.engines[1].id, twin = MirrorEntity(b.p, thruster, 1);
    REQUIRE(!twin.empty());
    b.p.engines[1].in_network = false;
    b.p.engines[1].hold = 50;
    b.p.engines[1].max_force = 33;
    SyncPartner(b.p, thruster, 1);
    CHECK(b.p.engines[2].max_force == 33);
    CHECK(b.p.engines[2].in_network);
    CHECK(b.p.engines[2].hold == 0);

    auto saved = ProjectToJson(b.p);
    ProjectData back;
    std::string error;
    REQUIRE(ProjectFromJson(saved, back, error));
    CHECK(!back.engines[1].in_network);
    CHECK(back.engines[1].hold == 50);
    for (auto& e : saved["robot_rig"]["engines"]) e.erase("in_network");  // from before this choice
    ProjectData older;
    REQUIRE(ProjectFromJson(saved, older, error));
    CHECK(NetworkEngines(older).size() == 3);
}
