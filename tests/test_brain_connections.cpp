#include "core/brain_connections.h"
#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/torch_code.h"
#include "core/training_changes.h"
#include "studio/ui/components.h"
#include "tests/training_helpers.h"
#include "tests/ui_test_harness.h"

#include <doctest/doctest.h>

#include <fstream>

using namespace boron;
using namespace boron::core;
using State = WireCheck::State;
using tests::TempFolder;

namespace {

// Two pushers and a turning flap, two kinds of sensors, and everything read.
ProjectData Robot(const TempFolder& dir) {
    ProjectData p = tests::Puck(dir.path / "p");
    p.engines[0].name = "Nose_Thruster";
    AddSensor(p, SensorKind::RayFan, p.parts[0].id);
    AddSensor(p, SensorKind::Altimeter, p.parts[0].id);
    p.sensors[0].name = "Nose_RayFan";
    p.sensors[1].name = "Belly";
    AddSignal(p, p.sensors[0].id, "reading");
    AddSignal(p, p.sensors[1].id, "reading");
    AddSignal(p, p.engines[0].id, "force");
    return p;
}

size_t SlotAt(const std::vector<BrainSlot>& slots, const std::string& name) {
    for (size_t i = 0; i < slots.size(); ++i) if (slots[i].name == name) return i;
    FAIL("no slot " << name);
    return 0;
}

// Takes a thruster away and puts the same one back, as a user would.
std::string Replace(ProjectData& p, size_t engine, const std::string& name) {
    const EngineMount old = p.engines[engine];
    REQUIRE(RemoveEntity(p, old.id));
    AddEngine(p, old.kind, old.part_id);
    const std::string id = "new_engine";  // it could get the old id again
    p.engines.back().id = id;
    auto& e = p.engines.back();
    e.name = name;
    e.pos = old.pos;
    e.axis = old.axis;
    e.max_force = old.max_force;
    e.power_min = old.power_min;
    return id;
}

}  // namespace

TEST_CASE("A replaced thruster is matched, with the signals that came from it") {
    const TempFolder dir;
    const ProjectData trained = Robot(dir);
    const auto slots = SlotsOf(trained);
    REQUIRE(slots.size() == 2 + 6);
    CHECK(slots[0].engine);
    CHECK(slots[0].detail == "Thruster, 4 N");
    const size_t force = SlotAt(slots, "Nose_Thruster Current Force");

    // Nothing changed: the same things, nothing to check.
    for (const auto& c : CheckWires(trained, trained, SuggestWires(trained, trained))) CHECK_MESSAGE(c.state == State::Ok, c.text);
    CHECK(OtherDifferences(trained, trained, SuggestWires(trained, trained)).empty());

    ProjectData now = trained;
    const std::string id = Replace(now, 0, "New Thruster");
    CHECK_FALSE(NetworkMisfit(trained, now).empty());
    const auto wires = SuggestWires(trained, now);
    CHECK(wires[0].to == id);
    CHECK(wires[0].guessed);
    CHECK(wires[1].to == trained.engines[1].id);
    CHECK_FALSE(wires[1].guessed);
    CHECK(wires[force].to == id);
    const auto checks = CheckWires(trained, now, wires);
    CHECK(checks[0].state == State::Guessed);
    CHECK(checks[1].state == State::Ok);

    // The robot then reads the same things in the same order, though its own blueprint has forgotten one.
    const auto connected = ConnectRobot(trained, now, wires);
    REQUIRE(connected);
    const auto before = ChosenSignals(trained), after = ChosenSignals(connected->project);
    REQUIRE(before.size() == after.size());
    for (size_t i = 0; i < before.size(); ++i) {
        CHECK(before[i].key == after[i].key);
        CHECK(before[i].shape == after[i].shape);
    }
    CHECK(connected->engine_order == std::vector<size_t>{1, 0});  // the new one is last in the project
    std::string err;
    const auto a = WriteTorchCode(trained, err), b = WriteTorchCode(connected->project, err);
    REQUIRE(a);
    REQUIRE_MESSAGE(b, err);
    CHECK(a->inputs == b->inputs);
    CHECK(a->weights == b->weights);

    // Another robot from another project, where no id is the same.
    ProjectData foreign = now;
    for (const auto& e : std::vector<EngineMount>(foreign.engines)) ReplaceId(foreign, e.id, "x_" + e.id);
    for (const auto& s : std::vector<SensorMount>(foreign.sensors)) ReplaceId(foreign, s.id, "x_" + s.id);
    ReplaceId(foreign, foreign.parts[0].id, "x_body");
    const auto there = SuggestWires(trained, foreign);
    for (size_t i = 0; i < there.size(); ++i) CHECK_MESSAGE(!there[i].to.empty(), slots[i].name);
    CHECK(ConnectRobot(trained, foreign, there));
}

TEST_CASE("What cannot work is blocked, what is only different is a warning") {
    const TempFolder dir;
    const ProjectData trained = Robot(dir);
    const auto slots = SlotsOf(trained);
    ProjectData now = trained;
    const std::string body = now.parts[0].id;
    const std::string hinge = AddEngine(now, EngineKind::Hinge, body), strong = AddEngine(now, EngineKind::Thruster, body);
    now.engines.back() = [&] {
        EngineMount e = trained.engines[0];
        e.id = strong;
        e.max_force = 20;
        return e;
    }();
    const std::string few = AddSensor(now, SensorKind::RayFan, body);
    now.sensors.back().num_rays = 5;
    const size_t rays = SlotAt(slots, "Nose_RayFan"), belly = SlotAt(slots, "Belly"), force = SlotAt(slots, "Nose_Thruster Current Force");
    const auto good = SuggestWires(trained, now);
    const auto with = [&](size_t slot, const std::string& to) {
        auto wires = good;
        wires[slot] = {to, false};
        const auto check = CheckWires(trained, now, wires)[slot];
        CHECK((ConnectRobot(trained, now, wires) == std::nullopt) == (check.state == State::Blocked));
        return check;
    };
    CHECK(with(0, hinge).state == State::Different);
    CHECK(with(0, strong).text.find("ower goes from") == std::string::npos);
    now.engines.back().power_max = 50;
    CHECK(with(0, strong).text.find("power goes from -100 to 50 %, trained with -100 to 100 %") != std::string::npos);
    now.engines.back().power_max = 100;
    CHECK(with(0, hinge).text == "A Hinge instead of a Thruster");
    CHECK(with(force, hinge).text == "A Hinge instead of a Thruster");
    CHECK(with(0, "").state == State::Blocked);
    CHECK(with(0, "gone").state == State::Blocked);
    CHECK(with(0, trained.engines[1].id).text == "Already used for " + slots[1].name);
    CHECK(with(rays, few).text == "It gives 5 values, the brain expects 16");
    CHECK(with(rays, trained.sensors[1].id).state == State::Blocked);
    CHECK(with(belly, few).text == "It gives 5 values, the brain expects 1");
    const std::string sonar = AddSensor(now, SensorKind::ConeSonar, body);
    CHECK(with(belly, sonar).state == State::Different);
    CHECK(with(belly, sonar).text == "A Sonar instead of an Altimeter");
    {  // Boron does not choose another kind, not even when nothing else is left.
        ProjectData left = now;
        for (const auto& e : std::vector<EngineMount>(left.engines)) if (e.id != hinge) REQUIRE(RemoveEntity(left, e.id));
        REQUIRE(RemoveEntity(left, trained.sensors[1].id));
        const auto own = SuggestWires(trained, left);
        CHECK(own[0].to.empty());
        CHECK(own[1].to.empty());
        CHECK(own[belly].to.empty());
        CHECK(own[force].to.empty());
    }
    {  // The brain's signals follow the engine that the user chose. One that it does not have stays open.
        ProjectData turning = trained;
        const std::string flap = AddEngine(turning, EngineKind::Hinge, body);
        turning.engines.back().in_network = true;
        REQUIRE(AddSignal(turning, flap, "force"));
        REQUIRE(AddSignal(turning, flap, "position"));
        const auto all = SlotsOf(turning);
        std::vector<BrainWire> chosen(all.size());
        const auto at = [&](const std::string& key) {
            for (size_t i = 0; i < all.size(); ++i) if (all[i].source_id == flap && all[i].key == key) return i;
            return all.size();
        };
        REQUIRE(at("position") < all.size());
        SetWire(turning, now, chosen, at(""), strong);
        CHECK(chosen[at("")].to == strong);
        CHECK(chosen[at("force")].to == strong);
        CHECK(chosen[at("position")].to.empty());
        chosen[at("position")].to = strong;
        CHECK(CheckWires(turning, now, chosen)[at("position")].state == State::Blocked);
    }
    CHECK(with(0, strong).state == State::Different);
    CHECK(with(0, strong).text == "Max force is 20 N, trained with 4 N");

    // The signals of an engine come along when the user chooses another one, unless they chose those themselves.
    auto wires = good;
    SetWire(trained, now, wires, 0, strong);
    CHECK(wires[force].to == strong);
    wires[force].to = hinge;
    SetWire(trained, now, wires, 0, trained.engines[0].id);
    CHECK(wires[force].to == hinge);

    // Reading one sensor twice works, but is worth a warning.
    ProjectData two = trained;
    two.sensors.push_back(two.sensors[1]);
    two.sensors.back().id = "second";
    two.sensors.back().name = "Second";
    REQUIRE(AddSignal(two, "second", "reading"));
    auto twice = SuggestWires(two, trained);
    const size_t second = SlotAt(SlotsOf(two), "Second");
    CHECK(twice[second].to.empty());
    twice[second].to = trained.sensors[1].id;
    CHECK(CheckWires(two, trained, twice)[second].text == "Also used for Belly");
    const auto shared = ConnectRobot(two, trained, twice);
    REQUIRE(shared);
    CHECK(ChosenSignals(shared->project).size() == ChosenSignals(two).size());

    // Moved, turned, and what concerns the whole robot.
    now = trained;
    now.engines[0].pos = {0.5f, 0, 0};
    now.engines[0].axis = {-1, 0, 0};
    now.sensors[0].max_range *= 2;
    now.parts[0].mass = 3;
    now.sim.brain_hz = 50;
    AddEngine(now, EngineKind::Thruster, body);
    const auto same = SuggestWires(trained, now);
    const auto checks = CheckWires(trained, now, same);
    CHECK(checks[0].text == "Points another way, sits 0.5 m from where it was");
    CHECK(checks[rays].state == State::Different);
    const auto other = OtherDifferences(trained, now, same);
    REQUIRE(other.size() == 3);
    CHECK(other[0].find("weighs 3 kg") != std::string::npos);
    CHECK(other[2].find(now.engines.back().name) != std::string::npos);
    // The whole robot turned or moved is no difference.
    now = trained;
    now.robot_pose.pos = {4, 5, 6};
    now.robot_pose.rot_deg = {0, 0, 90};
    for (const auto& c : CheckWires(trained, now, SuggestWires(trained, now))) CHECK_MESSAGE(c.state == State::Ok, c.text);

    // A small move, or a slower sensor, can be read but is no warning. What Boron chose keeps its question.
    now = trained;
    const auto box = BoundsOf(trained, kRobotId);
    REQUIRE(box);
    const Vec3 size = box->hi - box->lo;
    const float longest = std::max({size[0], size[1], size[2]});
    now.engines[0].pos[0] += 0.09f * longest;
    now.sensors[0].update_hz /= 2;
    auto small = CheckWires(trained, now, SuggestWires(trained, now));
    CHECK(small[0].state == State::Ok);
    CHECK(small[0].text.starts_with("Sits "));
    CHECK(small[rays].state == State::Ok);
    CHECK(small[rays].text.starts_with("Measures "));
    auto guess = SuggestWires(trained, now);
    guess[0].guessed = true;
    CHECK(CheckWires(trained, now, guess)[0].state == State::Guessed);
    CHECK(CheckWires(trained, now, guess)[0].text.starts_with("Boron chose this. Is it right?\nSits "));
    now.engines[0].pos[0] = trained.engines[0].pos[0] + 0.12f * longest;
    CHECK(CheckWires(trained, now, SuggestWires(trained, now))[0].state == State::Different);
    now = trained;

    // Another kind of engine that got the id of the old one.
    now.engines[0].kind = EngineKind::Hinge;
    CHECK(NetworkMisfit(trained, now).find("it still controls") != std::string::npos);
    CHECK(SuggestWires(trained, now)[0].to.empty());
    now.engines[0].kind = EngineKind::Thruster;
    // Hidden things do not exist.
    now.engines[0].hidden = true;
    CHECK(SuggestWires(trained, now)[0].to.empty());
}

TEST_CASE("Connections are kept, and a damaged file is no harm") {
    const TempFolder dir;
    const ProjectData trained = Robot(dir);
    ProjectData now = trained;
    const std::string id = Replace(now, 0, "New");
    const auto wires = SuggestWires(trained, now);
    std::string err;
    CHECK(LoadWires(dir.path, trained).empty());
    REQUIRE_MESSAGE(SaveWires(dir.path, trained, wires, err), err);
    const auto read = LoadWires(dir.path, trained);
    REQUIRE(read.size() == wires.size());
    for (size_t i = 0; i < read.size(); ++i) {
        CHECK(read[i].to == wires[i].to);
        CHECK_FALSE(read[i].guessed);
    }
    for (const char* bad : {"", "nonsense", "[]", "{\"connections\": 3}", "{\"connections\": [3, {\"from\": 1, \"to\": {}}]}"}) {
        std::ofstream(WiresFile(dir.path), std::ios::trunc) << bad;
        CHECK_FALSE(ConnectRobot(trained, now, LoadWires(dir.path, trained)));
    }
}

TEST_CASE("A notice with a way out can be clicked anywhere, and a match row chooses") {
    using namespace studio::ui;
    tests::HeadlessUiHarness ui(ImVec2(640, 400));
    int clicks = 0, at = 1;
    ImVec2 a, b, row_a, row_b;
    const std::vector<std::string> options = {"Choose...", "Thruster", "Thruster"};  // the same name twice
    const auto frame = [&] {
        ui.RunFrame([&] {
            clicks += NoticeButton("##n", NoticeTone::Error, "The old brain does not fit.", "Connect Brain...");
            a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            MatchHeader("The brain controls", "Engine on your robot");
            MatchRow("row", {.name = "Nose", .detail = "Thruster, 10 N", .status = "Different", .tip = "Max force is 20 N, trained with 10 N"}, &at, options);
            row_a = ImGui::GetItemRectMin(), row_b = ImGui::GetItemRectMax();
        });
    };
    const auto click = [&](ImVec2 pos) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(pos.x, pos.y);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        frame();
    };
    frame();
    click(ImVec2(a.x + 12, a.y + 8));
    click(ImVec2(b.x - 4, b.y - 4));
    CHECK(clicks == 2);
    click(ImVec2(b.x - 4, b.y + 4));
    CHECK(clicks == 2);
    CHECK(row_b.x > row_a.x + 100);
    // The numbers appear when the mouse is on the status, not on the list beside it.
    const auto tip_at = [&](float x) {
        ImGui::GetIO().AddMousePosEvent(x, (row_a.y + row_b.y) * 0.5f);
        frame();
        frame();
        const ImGuiWindow* tip = ImGui::FindWindowByName("##Tooltip_00");
        return tip && tip->Active;
    };
    CHECK_FALSE(tip_at(row_b.x - 40));
    CHECK(tip_at(row_b.x + tokens::SpaceLg + 10));
}
