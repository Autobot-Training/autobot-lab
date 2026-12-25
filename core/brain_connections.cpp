#include "core/brain_connections.h"

#include "core/file_io.h"
#include "core/graph.h"
#include "core/scene_ops.h"
#include "core/scoring.h"
#include "core/text.h"
#include "core/training_changes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

namespace boron::core {

using nlohmann::json;
using State = WireCheck::State;

namespace {

std::string Num(float v) {
    char text[32];
    std::snprintf(text, sizeof(text), std::abs(v) < 10 ? "%.2f" : "%.1f", static_cast<double>(v));
    std::string out = text;
    if (const auto comma = out.find(','); comma != std::string::npos) out[comma] = '.';  // some languages print one
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out == "-0" ? "0" : out;
}

size_t ValuesOf(const Signal& s) {
    size_t n = 1;
    for (const int d : s.shape) n *= static_cast<size_t>(std::max(0, d));
    return n;
}

std::string Values(size_t n) { return Say("connect_brain.detail.values", {{"count", n}}); }

// More than rounding: 1 % of the larger one.
bool Differs(float a, float b) { return std::abs(a - b) > std::max(1e-4f, 0.01f * std::max(std::abs(a), std::abs(b))); }

std::string KindName(EngineKind kind) { return Say(kind == EngineKind::Thruster ? "kind.thruster.name" : kind == EngineKind::Hinge ? "kind.hinge.name" : "kind.piston.name"); }
std::string AKind(EngineKind kind) { return Say(kind == EngineKind::Thruster ? "kind.thruster.a" : kind == EngineKind::Hinge ? "kind.hinge.a" : "kind.piston.a"); }
std::string KindName(SensorKind kind) {
    return Say(kind == SensorKind::RayFan ? "kind.ray_fan.name" : kind == SensorKind::ConeSonar ? "kind.sonar.name" : kind == SensorKind::DopplerRadar ? "kind.radar.name"
               : kind == SensorKind::DepthGrid ? "kind.depth_grid.name" : kind == SensorKind::ObjectTracker ? "kind.tracker.name" : "kind.altimeter.name");
}
std::string AKind(SensorKind kind) {
    return Say(kind == SensorKind::RayFan ? "kind.ray_fan.a" : kind == SensorKind::ConeSonar ? "kind.sonar.a" : kind == SensorKind::DopplerRadar ? "kind.radar.a"
               : kind == SensorKind::DepthGrid ? "kind.depth_grid.a" : kind == SensorKind::ObjectTracker ? "kind.tracker.a" : "kind.altimeter.a");
}
const char* ForceUnit(EngineKind kind) { return kind == EngineKind::Hinge ? "Nm" : "N"; }

template <typename T>
const T* ById(const std::vector<T>& all, std::string_view id) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const T& e) { return e.id == id; });
    return it == all.end() ? nullptr : &*it;
}

std::string SourceName(const ProjectData& p, std::string_view id) {
    const auto ref = FindEntity(p, id);
    return ref ? EntityName(p, *ref) : std::string();
}

std::string NameOf(const ProjectData& p, const Signal& s) {
    const auto ref = FindEntity(p, s.source_id);
    if (!ref || ref->kind == EntityKind::Robot) return s.label;
    return ref->kind == EntityKind::Sensor ? EntityName(p, *ref) : EntityName(p, *ref) + " " + s.label;
}

// Where something sits on the robot. The robot can be built anywhere, turned any way.
std::optional<Rigid> OnRobot(const ProjectData& p, std::string_view id) {
    const auto robot = EntityFrame(p, kRobotId), it = EntityFrame(p, id);
    if (!robot || !it) return std::nullopt;
    const Mat3 back = Transposed(robot->rot);
    return Rigid{back * it->rot, back * (it->pos - robot->pos)};
}

// What is not like in training. `small` hardly changes how the robot drives: it can be read, but is no warning.
struct Differences {
    std::vector<std::string> big, small;
};

// The longest side of the robot, in metres.
float RobotSize(const ProjectData& p) {
    const auto box = BoundsOf(p, kRobotId);
    if (!box) return 0;
    const Vec3 size = box->hi - box->lo;
    return std::max({size[0], size[1], size[2]});
}

// `only_ahead`: turning it around its own axis changes nothing, like a thruster.
void ComparePlaces(const ProjectData& trained, const ProjectData& now, std::string_view from, std::string_view to, bool only_ahead, bool position, Differences& out) {
    const auto a = OnRobot(trained, from), b = OnRobot(now, to);
    if (!a || !b) return;
    float least = 1;  // cosine of the largest angle
    const Mat3 ta = Transposed(a->rot), tb = Transposed(b->rot);
    for (size_t i = 0; i < (only_ahead ? 1u : 3u); ++i) least = std::min(least, Dot(ta[i], tb[i]));
    if (least < 0.9986f) out.big.push_back(Say("connect_brain.different.direction"));  // 3 degrees
    if (const float away = Length(a->pos - b->pos); position && away > 0.02f) {
        (away > 0.1f * RobotSize(trained) ? out.big : out.small).push_back(Say("connect_brain.different.position", {{"distance", Num(away)}}));
    }
}

WireCheck Sentence(const Differences& found) {
    std::vector<std::string> parts = found.big;
    parts.insert(parts.end(), found.small.begin(), found.small.end());
    if (parts.empty()) return {};
    std::string text = ListText(parts, parts.size());
    text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    return {found.big.empty() ? State::Ok : State::Different, text};
}

// Works, because every engine takes -1 to 1 and every signal is only numbers. What comes of it is up to the user.
WireCheck OtherKind(auto now, auto trained) { return Sentence({{Say("connect_brain.different.kind", {{"now", AKind(now)}, {"trained", AKind(trained)}})}, {}}); }

// Whether `to` can take the place of the slot at all, and what is not the same about it.
WireCheck Compare(const ProjectData& trained, const ProjectData& now, const BrainSlot& slot, std::string_view to) {
    if (to.empty()) return {State::Blocked, Say("connect_brain.blocked.nothing_chosen")};
    Differences other;
    if (slot.engine) {
        const EngineMount *a = ById(trained.engines, slot.source_id), *b = ById(now.engines, to);
        if (!a || !b) return {State::Blocked, Say("connect_brain.blocked.gone")};
        if (a->kind != b->kind) return OtherKind(b->kind, a->kind);  // their forces and ranges cannot be compared
        const char* unit = ForceUnit(a->kind);
        if (Differs(a->max_force, b->max_force)) other.big.push_back(Say("connect_brain.different.max_force", {{"now", Num(b->max_force)}, {"trained", Num(a->max_force)}, {"unit", unit}}));
        if (a->kind != EngineKind::Thruster && (Differs(a->range_min, b->range_min) || Differs(a->range_max, b->range_max))) {
            const auto range = [&](const EngineMount& e) { return e.range_min < e.range_max ? Say("common.from_to", {{"from", Num(e.range_min)}, {"to", Num(e.range_max)}}) : Say("connect_brain.different.range_unlimited"); };
            other.big.push_back(Say("connect_brain.different.range", {{"now", range(*b)}, {"trained", range(*a)}}));
        }
        if (Differs(TopSpeed(*a), TopSpeed(*b))) {
            const auto speed = [](const EngineMount& e) { return TopSpeed(e) > 0 ? Num(TopSpeed(e)) + " rpm" : Say("connect_brain.different.range_unlimited"); };
            other.big.push_back(Say("connect_brain.different.top_speed", {{"now", speed(*b)}, {"trained", speed(*a)}}));
        }
        if (GoesToPosition(*a) != GoesToPosition(*b)) other.big.push_back(Say(GoesToPosition(*b) ? "connect_brain.different.now_position" : "connect_brain.different.now_power"));
        else if (const auto was = PowerLimits(*a), is = PowerLimits(*b); !GoesToPosition(*a) && (Differs(was[0], is[0]) || Differs(was[1], is[1]))) {
            other.big.push_back(Say("connect_brain.different.power", {{"now_from", Num(is[0])}, {"now_to", Num(is[1])}, {"from", Num(was[0])}, {"to", Num(was[1])}}));
        }
        ComparePlaces(trained, now, slot.source_id, to, true, true, other);
        return Sentence(other);
    }
    const auto a = FindSignal(trained, slot.source_id, slot.key), b = FindSignal(now, to, slot.key);
    if (!a || !b) return {State::Blocked, Say("connect_brain.blocked.gone")};
    if (ValuesOf(*a) != ValuesOf(*b)) return {State::Blocked, Say("connect_brain.blocked.wrong_size", {{"now", Values(ValuesOf(*b))}, {"trained", ValuesOf(*a)}})};
    if (const SensorMount *s = ById(trained.sensors, slot.source_id), *t = ById(now.sensors, to); s && t) {
        if (s->kind != t->kind) return OtherKind(t->kind, s->kind);
        if (Differs(s->max_range, t->max_range)) other.big.push_back(Say("connect_brain.different.sensor_range", {{"now", Num(t->max_range)}, {"trained", Num(s->max_range)}}));
        if (s->kind != SensorKind::Altimeter && Differs(s->fov_deg, t->fov_deg)) other.big.push_back(Say("connect_brain.different.sensor_angle", {{"now", Num(t->fov_deg)}, {"trained", Num(s->fov_deg)}}));
        if (s->kind == SensorKind::DepthGrid && Differs(s->fov_up_deg, t->fov_up_deg)) other.big.push_back(Say("connect_brain.different.sensor_angle_up", {{"now", Num(t->fov_up_deg)}, {"trained", Num(s->fov_up_deg)}}));
        if (s->kind == SensorKind::DepthGrid && GridOf(*s) != GridOf(*t)) other.big.push_back(Say("connect_brain.different.sensor_grid"));
        if (s->update_hz != t->update_hz) other.small.push_back(Say("connect_brain.different.sensor_rate", {{"now", t->update_hz}, {"trained", s->update_hz}}));
        ComparePlaces(trained, now, slot.source_id, to, false, true, other);
    }
    if (const EngineMount *e = ById(trained.engines, slot.source_id), *f = ById(now.engines, to); e && f && e->kind != f->kind) return OtherKind(f->kind, e->kind);
    // What a part feels is measured along its own axes.
    if (ById(trained.parts, slot.source_id) && ById(now.parts, to)) ComparePlaces(trained, now, slot.source_id, to, false, false, other);
    return Sentence(other);
}

bool Fits(const ProjectData& trained, const ProjectData& now, const BrainSlot& slot, std::string_view to) {
    return Compare(trained, now, slot, to).state != State::Blocked;
}

// What Boron may choose by itself: another kind is only for the user to choose.
bool Suggested(const ProjectData& trained, const ProjectData& now, const BrainSlot& slot, std::string_view to) {
    const auto same_kind = [&](const auto& before, const auto& after) {
        const auto *a = ById(before, slot.source_id), *b = ById(after, to);
        return !a || !b || a->kind == b->kind;
    };
    return Fits(trained, now, slot, to) && same_kind(trained.engines, now.engines) && same_kind(trained.sensors, now.sensors);
}

float DecisionsPerSecond(const ProjectData& p) { return static_cast<float>(p.sim.physics_hz) / static_cast<float>(std::max(1u, StepsPerDecision(p.sim))); }

std::vector<BrainSlot> Slots(const ProjectData& trained) {
    std::vector<BrainSlot> out;
    for (const auto* e : NetworkEngines(trained)) {
        out.push_back({true, e->id, "", e->name, Say("connect_brain.detail.engine", {{"kind", KindName(e->kind)}, {"force", Num(e->max_force)}, {"unit", ForceUnit(e->kind)}})});
    }
    for (const auto& s : ChosenSignals(trained)) {
        const auto* sensor = ById(trained.sensors, s.source_id);
        const std::string values = Values(ValuesOf(s));
        out.push_back({false, s.source_id, s.key, NameOf(trained, s), sensor ? Say("connect_brain.detail.sensor", {{"kind", KindName(sensor->kind)}, {"values", values}}) : values});
    }
    return out;
}

}  // namespace

std::vector<BrainSlot> SlotsOf(const ProjectData& trained) { return Slots(*ActiveScene(trained)); }

std::vector<BrainTarget> TargetsFor(const ProjectData& all, const BrainSlot& slot) {
    const ActiveScene scene(all);
    const ProjectData& p = *scene;
    std::vector<BrainTarget> out;
    if (slot.engine) {
        for (const auto& e : p.engines) out.push_back({e.id, e.name});
    } else {
        for (const auto& s : RobotSignals(p)) if (s.key == slot.key) out.push_back({s.source_id, NameOf(p, s)});
    }
    return out;
}

std::vector<BrainWire> SuggestWires(const ProjectData& all_trained, const ProjectData& all_now) {
    const ActiveScene scene_trained(all_trained), scene_now(all_now);
    const ProjectData &trained = *scene_trained, &now = *scene_now;
    const auto slots = Slots(trained);
    std::vector<BrainWire> wires(slots.size());
    std::map<std::string, std::string> instead;  // by source in training, what stands for it now
    const auto taken = [&](const BrainSlot& slot, const std::string& id) {
        for (size_t i = 0; i < slots.size(); ++i) if (slots[i].engine == slot.engine && slots[i].key == slot.key && wires[i].to == id) return true;
        return false;
    };
    const auto each = [&](const auto& find) {
        for (size_t i = 0; i < slots.size(); ++i) {
            if (!wires[i].to.empty()) continue;
            const std::string to = find(slots[i]);
            if (to.empty() || taken(slots[i], to) || !Suggested(trained, now, slots[i], to)) continue;
            wires[i] = {to, to != slots[i].source_id};
            instead.emplace(slots[i].source_id, to);
        }
    };
    const auto follow = [&] {
        each([&](const BrainSlot& s) {
            const auto it = instead.find(s.source_id);
            return it == instead.end() ? std::string() : it->second;
        });
    };
    each([](const BrainSlot& s) { return s.source_id; });
    follow();
    each([&](const BrainSlot& s) {
        const std::string name = SourceName(trained, s.source_id);
        for (const auto& t : TargetsFor(now, s)) if (SourceName(now, t.id) == name) return t.id;
        return std::string();
    });
    follow();
    // The first part is the body of the robot, on any robot.
    if (!trained.parts.empty() && !now.parts.empty()) {
        each([&](const BrainSlot& s) { return s.source_id == trained.parts.front().id ? now.parts.front().id : std::string(); });
    }
    each([&](const BrainSlot& s) {
        std::string only;
        for (const auto& t : TargetsFor(now, s)) {
            if (taken(s, t.id) || !Suggested(trained, now, s, t.id)) continue;
            if (!only.empty()) return std::string();
            only = t.id;
        }
        // Two slots that want the same one: neither is clear.
        size_t wanting = 0;
        for (size_t i = 0; i < slots.size(); ++i) {
            wanting += slots[i].engine == s.engine && slots[i].key == s.key && wires[i].to.empty() && !only.empty() && Suggested(trained, now, slots[i], only);
        }
        return wanting == 1 ? only : std::string();
    });
    follow();
    return wires;
}

void SetWire(const ProjectData& all_trained, const ProjectData& all_now, std::vector<BrainWire>& wires, size_t slot, std::string_view to) {
    const ActiveScene scene_trained(all_trained), scene_now(all_now);
    const auto slots = Slots(*scene_trained);
    if (slot >= slots.size() || wires.size() != slots.size()) return;
    const std::string before = wires[slot].to;
    wires[slot] = {std::string(to), false};
    if (!slots[slot].engine || to.empty()) return;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (slots[i].engine || slots[i].source_id != slots[slot].source_id) continue;
        if (wires[i].to.empty() || wires[i].to == before) {
            if (Fits(*scene_trained, *scene_now, slots[i], to)) wires[i] = {std::string(to), false};
        }
    }
}

std::vector<WireCheck> CheckWires(const ProjectData& all_trained, const ProjectData& all_now, std::span<const BrainWire> wires) {
    const ActiveScene scene_trained(all_trained), scene_now(all_now);
    const ProjectData &trained = *scene_trained, &now = *scene_now;
    const auto slots = Slots(trained);
    std::vector<WireCheck> out(slots.size());
    for (size_t i = 0; i < slots.size(); ++i) {
        const BrainWire wire = i < wires.size() ? wires[i] : BrainWire{};
        out[i] = Compare(trained, now, slots[i], wire.to);
        if (out[i].state == State::Blocked) continue;
        for (size_t j = 0; j < slots.size() && j < wires.size(); ++j) {
            if (j == i || slots[j].engine != slots[i].engine || slots[j].key != slots[i].key || wires[j].to != wire.to) continue;
            if (slots[i].engine) out[i] = {State::Blocked, Say("connect_brain.blocked.used_twice", {{"other", slots[j].name}})};
            else out[i] = {State::Different, Say("connect_brain.different.shared", {{"other", slots[j].name}})};
            break;
        }
        if (out[i].state == State::Ok && wire.guessed) out[i] = {State::Guessed, Say("connect_brain.guessed") + (out[i].text.empty() ? "" : "\n" + out[i].text)};
    }
    return out;
}

std::vector<std::string> OtherDifferences(const ProjectData& all_trained, const ProjectData& all_now, std::span<const BrainWire> wires) {
    const ActiveScene scene_trained(all_trained), scene_now(all_now);
    const ProjectData &trained = *scene_trained, &now = *scene_now;
    std::vector<std::string> out;
    const float before = TotalsOf(trained).mass, mass = TotalsOf(now).mass;
    if (Differs(before, mass)) out.push_back(Say("connect_brain.robot_differs.mass", {{"now", Num(mass)}, {"trained", Num(before)}}));
    if (const float a = DecisionsPerSecond(trained), b = DecisionsPerSecond(now); Differs(a, b)) {
        out.push_back(Say("connect_brain.robot_differs.rate", {{"now", Num(b)}, {"trained", Num(a)}}));
    }
    std::vector<std::string> unknown;
    for (const auto& e : now.engines) {
        const auto wired = [&](const EngineMount& any) { return std::any_of(wires.begin(), wires.end(), [&](const BrainWire& w) { return w.to == any.id; }); };
        const auto* leader = LeaderOf(now, e);
        if (!wired(e) && !(leader && wired(*leader))) unknown.push_back(e.name);
    }
    if (!unknown.empty()) {
        out.push_back(Say("connect_brain.robot_differs.unknown_engines", {{"count", unknown.size()}, {"engines", ListText(unknown, 3)}}));
    }
    return out;
}

std::optional<ConnectedRobot> ConnectRobot(const ProjectData& all_trained, const ProjectData& now, std::span<const BrainWire> wires) {
    const ActiveScene scene(all_trained);
    const auto slots = Slots(*scene);
    if (wires.size() != slots.size()) return std::nullopt;
    for (const auto& check : CheckWires(all_trained, now, wires)) if (check.state == State::Blocked) return std::nullopt;
    ConnectedRobot out{now, {}};
    ProjectData& p = out.project;
    p.blueprint = (*scene).blueprint;
    for (auto& e : p.engines) e.in_network = false;
    std::vector<std::string> engines;
    for (size_t i = 0; i < slots.size(); ++i) {
        if (!slots[i].engine) continue;
        engines.push_back(wires[i].to);
        for (auto& e : p.engines) {
            if (e.id != wires[i].to) continue;
            e.in_network = true;
            e.follows_id.clear();  // the brain itself controls it now
        }
    }
    // Signals that were chosen but did not exist in training must not appear now.
    auto& g = p.blueprint;
    std::erase_if(g.pins, [&](const GraphPin& pin) {
        const bool unused = !pin.feature.empty() && std::none_of(slots.begin(), slots.end(), [&](const BrainSlot& s) { return !s.engine && s.source_id == pin.source_id && s.key == pin.feature; });
        if (unused) std::erase_if(g.links, [&](const GraphLink& l) { return l.start_pin_id == pin.id || l.end_pin_id == pin.id; });
        return unused;
    });
    for (auto& pin : g.pins) {
        if (pin.feature.empty()) continue;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].engine || slots[i].source_id != pin.source_id || slots[i].key != pin.feature) continue;
            pin.source_id = wires[i].to;
            break;
        }
    }
    const auto all = NetworkEngines(p);
    for (const auto& id : engines) {
        const auto it = std::find_if(all.begin(), all.end(), [&](const auto* e) { return e->id == id; });
        out.engine_order.push_back(static_cast<size_t>(it - all.begin()));
    }
    return out;
}

// ---- The file ----

std::filesystem::path WiresFile(const std::filesystem::path& run) { return run / "connections.json"; }

bool SaveWires(const std::filesystem::path& run, const ProjectData& trained, std::span<const BrainWire> wires, std::string& out_error) {
    const auto slots = SlotsOf(trained);
    json out = {{"version", 1}, {"connections", json::array()}};
    for (size_t i = 0; i < slots.size() && i < wires.size(); ++i) {
        out["connections"].push_back({{"from", slots[i].source_id}, {"signal", slots[i].key}, {"to", wires[i].to}});
    }
    return ReplaceFile(WiresFile(run), out.dump(2, ' ', false, json::error_handler_t::replace) + "\n", out_error);
}

std::vector<BrainWire> LoadWires(const std::filesystem::path& run, const ProjectData& trained) {
    std::string text, ignored;
    if (!ReadFile(WiresFile(run), text, ignored)) return {};
    const json all = json::parse(text, nullptr, false);
    if (!all.is_object() || !all.contains("connections") || !all["connections"].is_array()) return {};
    const auto word = [](const json& row, const char* key) {
        const auto it = row.find(key);
        return it != row.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const auto slots = SlotsOf(trained);
    std::vector<BrainWire> out(slots.size());
    for (const auto& row : all["connections"]) {
        if (!row.is_object()) continue;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slots[i].source_id == word(row, "from") && slots[i].key == word(row, "signal")) out[i].to = word(row, "to");
        }
    }
    return out;
}

}  // namespace boron::core
