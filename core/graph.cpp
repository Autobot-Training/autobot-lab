#include "core/graph.h"

#include "core/scene_ops.h"
#include "core/text.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace boron::core {

namespace {

constexpr int kMaxId = 1'000'000'000;

constexpr NodeParam kLinearParams[] = {{"out_features", "node.outputs_count", 64, 1, 4096}, {"bias", "node.bias", 1, 0, 1, true}};
constexpr NodeParam kHistoryParams[] = {{"k", "node.steps", 4, 1, 64}};
constexpr NodeParam kDropoutParams[] = {{"p", "node.probability", 0.1f, 0, 0.9f, false, true}};
constexpr NodeParam kRecurrentParams[] = {{"hidden", "node.memory_size", 64, 1, 4096}};
constexpr NodeParam kSplitParams[] = {{"first", "node.first_part", 1, 1, kMaxSignalValues}};
constexpr NodeParam kCustomParams[] = {{"out_features", "node.outputs_count", 64, 1, 4096}};
constexpr const char* kInits[] = {"xavier_uniform", "kaiming_normal"};
constexpr const char* kActivations[] = {"Tanh", "SiLU", "ReLU", "GELU", "Sigmoid"};
constexpr const char* kMathOps[] = {"Add", "Multiply"};

// In the order of NodeType.
constexpr NodeSpec kSpecs[] = {
    {"RobotInput", {}, {}, nullptr},
    {"RunningNorm", {}, {}, nullptr},
    {"HistoryStack", kHistoryParams, {}, nullptr},
    {"Linear", kLinearParams, kInits, "node.starting_weights"},
    {"LayerNorm", {}, {}, nullptr},
    {"Dropout", kDropoutParams, {}, nullptr},
    {"GRU", kRecurrentParams, {}, nullptr},
    {"LSTM", kRecurrentParams, {}, nullptr},
    {"Activation", {}, kActivations, "node.function"},
    {"Math", {}, kMathOps, "node.operation"},
    {"Concat", {}, {}, nullptr},
    {"Split", kSplitParams, {}, nullptr},
    {"Custom", kCustomParams, {}, nullptr},
    {"EngineOutput", {}, {}, nullptr},
};
static_assert(std::size(kSpecs) == static_cast<size_t>(NodeType::EngineOutput) + 1);

template <typename T>
auto* ById(T& items, int id) {
    const auto it = std::find_if(items.begin(), items.end(), [&](const auto& e) { return e.id == id; });
    return it == items.end() ? nullptr : &*it;
}

// The pins every node of a type has. The robot's input node also has one per chosen signal.
std::vector<std::pair<const char*, PinKind>> FixedPins(NodeType type) {
    switch (type) {
        case NodeType::RobotInput: return {{"all", PinKind::Output}};
        case NodeType::EngineOutput: return {{"in", PinKind::Input}};
        case NodeType::Split: return {{"in", PinKind::Input}, {"first", PinKind::Output}, {"rest", PinKind::Output}};
        default: return {{"in", PinKind::Input}, {"out", PinKind::Output}};
    }
}

bool TakesMany(NodeType type) { return type == NodeType::Concat || type == NodeType::MathOp; }

int AddPin(BlueprintGraph& g, int node_id, const char* name, PinKind kind) {
    GraphPin pin;
    pin.id = g.next_id++;
    pin.node_id = node_id;
    pin.name = name;
    pin.kind = kind;
    g.pins.push_back(pin);
    return pin.id;
}

int NewNode(BlueprintGraph& g, NodeType type, std::array<float, 2> pos) {
    GraphNode node;
    node.id = g.next_id++;
    node.type = type;
    node.editor_pos = pos;
    const NodeSpec& spec = SpecOf(type);
    for (const auto& param : spec.params) node.params[param.key] = param.initial;
    if (!spec.ops.empty()) node.op = spec.ops.front();
    g.nodes.push_back(node);
    for (const auto& [name, kind] : FixedPins(type)) AddPin(g, node.id, name, kind);
    return node.id;
}

void DropPins(BlueprintGraph& g, const auto& unwanted) {
    std::set<int> gone;
    for (const auto& pin : g.pins) if (unwanted(pin)) gone.insert(pin.id);
    std::erase_if(g.pins, [&](const auto& pin) { return gone.contains(pin.id); });
    std::erase_if(g.links, [&](const auto& l) { return gone.contains(l.start_pin_id) || gone.contains(l.end_pin_id); });
}

void DropNode(BlueprintGraph& g, int id) {
    DropPins(g, [&](const auto& pin) { return pin.node_id == id; });
    std::erase_if(g.nodes, [&](const auto& n) { return n.id == id; });
}

const GraphNode* NodeOfType(const BlueprintGraph& g, NodeType type) {
    const auto it = std::find_if(g.nodes.begin(), g.nodes.end(), [&](const auto& n) { return n.type == type; });
    return it == g.nodes.end() ? nullptr : &*it;
}

// Whether data leaving node `from` ends up in node `to`.
bool Reaches(const BlueprintGraph& g, int from, int to) {
    std::map<int, int> node_of;
    for (const auto& pin : g.pins) node_of[pin.id] = pin.node_id;
    std::map<int, std::vector<int>> next;
    for (const auto& l : g.links) next[node_of[l.start_pin_id]].push_back(node_of[l.end_pin_id]);
    std::set<int> seen = {from};
    std::vector<int> open = {from};
    while (!open.empty()) {
        const int at = open.back();
        open.pop_back();
        if (at == to) return true;
        for (const int n : next[at]) if (seen.insert(n).second) open.push_back(n);
    }
    return false;
}

int64_t Count(const std::vector<int>& shape) {
    int64_t n = 1;
    for (const int d : shape) n *= d;
    return n;
}

}  // namespace

// ---- Signals ----

std::vector<Signal> SignalsOf(const ProjectData& p, std::string_view source_view) {
    const std::string id(source_view);
    const auto ref = FindEntity(p, id);
    if (!ref) return {};
    switch (ref->kind) {
        case EntityKind::Robot:
            return {{id, "goal_dir", Word("signal.goal_direction"), {3}}, {id, "goal_dist", Word("signal.goal_distance"), {1}}};
        case EntityKind::Part: {
            std::vector<Signal> out = {
                {id, "velocity", Word("signal.velocity"), {3}},          {id, "gyro", Word("signal.turn_rate"), {3}},
                {id, "accel", Word("signal.acceleration"), {3}},         {id, "gravity_dir", Word("signal.gravity_direction"), {3}},
                {id, "altitude", Word("signal.altitude"), {2}},          {id, "contact", Word("signal.contact"), {1}},
                {id, "contact_force", Word("signal.contact_force"), {1}}};
            if (p.parts[ref->index].aero.enabled) {
                out.push_back({id, "airflow", Word("signal.airflow"), {3}});
                out.push_back({id, "attack_angle", Word("signal.attack_angle"), {1}});
                out.push_back({id, "sideslip", Word("signal.sideslip"), {1}});
                out.push_back({id, "dynamic_pressure", Word("signal.dynamic_pressure"), {1}});
            }
            return out;
        }
        case EntityKind::Engine: {
            std::vector<Signal> out = {{id, "force", Word("signal.force"), {1}}};
            if (p.engines[ref->index].kind != EngineKind::Thruster) {
                out.push_back({id, "position", Word("field.position"), {1}});
                out.push_back({id, "speed", Word("field.speed"), {1}});
            }
            return out;
        }
        case EntityKind::Sensor: {
            const auto& s = p.sensors[ref->index];
            const int rays = static_cast<int>(std::clamp<uint32_t>(s.num_rays, 1, kMaxSignalValues));
            std::vector<int> shape = {1};
            if (s.kind == SensorKind::RayFan) shape = {rays};
            if (s.kind == SensorKind::DopplerRadar) shape = {rays, 2};  // distance and closing speed
            if (s.kind == SensorKind::DepthGrid) shape = {static_cast<int>(GridOf(s)[1]), static_cast<int>(GridOf(s)[0])};
            if (s.kind == SensorKind::ObjectTracker) shape = {4};  // direction and distance
            return {{id, "reading", Word("signal.reading"), shape}};
        }
        default: return {};
    }
}

std::array<uint32_t, 2> GridOf(const SensorMount& s) { return {std::clamp(s.num_rays, 1u, kMaxGridSide), std::clamp(s.rows, 1u, kMaxGridSide)}; }

std::optional<EntityRef> TargetOf(const ProjectData& p, const SensorMount& s) {
    if (s.kind != SensorKind::ObjectTracker || s.target_id.empty() || IsHidden(p, s.target_id)) return std::nullopt;
    const auto ref = FindEntity(p, s.target_id);
    return ref && (ref->kind == EntityKind::Obstacle || ref->kind == EntityKind::Trigger) ? ref : std::nullopt;
}

std::vector<Signal> RobotSignals(const ProjectData& p) {
    std::vector<Signal> out;
    const auto add = [&](const std::string& id) {
        for (auto& s : SignalsOf(p, id)) out.push_back(std::move(s));
    };
    add(kRobotId);
    for (const auto& s : p.sensors) add(s.id);
    for (const auto& part : p.parts) add(part.id);
    for (const auto& e : p.engines) add(e.id);
    return out;
}

std::optional<Signal> FindSignal(const ProjectData& p, std::string_view source_id, std::string_view key) {
    for (auto& s : SignalsOf(p, source_id)) if (s.key == key) return std::move(s);
    return std::nullopt;
}

std::vector<Signal> ChosenSignals(const ProjectData& p) {
    std::vector<Signal> out;
    for (const auto& pin : p.blueprint.pins) {
        if (pin.feature.empty() || IsHidden(p, pin.source_id)) continue;
        if (auto s = FindSignal(p, pin.source_id, pin.feature)) out.push_back(std::move(*s));
    }
    return out;
}

int FindSignalPin(const ProjectData& p, std::string_view source_id, std::string_view key) {
    for (const auto& pin : p.blueprint.pins) if (pin.source_id == source_id && pin.feature == key) return pin.id;
    return 0;
}

int AllSignalsPin(const BlueprintGraph& g) {
    for (const auto& node : g.nodes) {
        if (node.type != NodeType::RobotInput) continue;
        for (const auto& pin : g.pins) if (pin.node_id == node.id && pin.feature.empty()) return pin.id;
    }
    return 0;
}

int AddSignal(ProjectData& p, std::string_view source_id, std::string_view key) {
    if (const int pin = FindSignalPin(p, source_id, key)) return pin;
    if (!FindSignal(p, source_id, key)) return 0;
    SyncRobotNodes(p);
    auto& g = p.blueprint;
    const int id = AddPin(g, NodeOfType(g, NodeType::RobotInput)->id, "", PinKind::Output);
    g.pins.back().source_id = source_id;
    g.pins.back().feature = key;
    return id;
}

bool RemoveSignal(ProjectData& p, std::string_view source_id, std::string_view key) {
    const int id = FindSignalPin(p, source_id, key);
    DropPins(p.blueprint, [&](const auto& pin) { return pin.id == id; });
    return id != 0;
}

// ---- Nodes ----

std::vector<const EngineMount*> NetworkEngines(const ProjectData& p) {
    std::vector<const EngineMount*> out;
    for (const auto& e : p.engines) if (e.in_network && !IsHidden(p, e.id) && !LeaderOf(p, e)) out.push_back(&e);
    return out;
}

const EngineMount* LeaderOf(const ProjectData& p, const EngineMount& e) {
    if (e.follows_id.empty() || e.follows_id == e.id) return nullptr;
    const auto it = std::find_if(p.engines.begin(), p.engines.end(), [&](const auto& o) { return o.id == e.follows_id; });
    return it == p.engines.end() || !it->follows_id.empty() || IsHidden(p, it->id) ? nullptr : &*it;
}

bool InNetwork(const ProjectData& p, const EngineMount& e) {
    const auto* leader = LeaderOf(p, e);
    return leader ? leader->in_network : e.in_network;
}

bool GoesToPosition(const EngineMount& e) { return e.to_position && e.kind != EngineKind::Thruster && e.range_min < e.range_max; }

float PositionFor(const EngineMount& e, float command) {
    const auto [lo, hi] = HoldLimits(e);
    const float rest = std::clamp(0.0f, lo, hi), c = std::clamp(command, -1.0f, 1.0f);
    return rest + c * (c < 0 ? rest - lo : hi - rest);
}

float CommandFor(const EngineMount& e, float position) {
    const auto [lo, hi] = HoldLimits(e);
    const float rest = std::clamp(0.0f, lo, hi), away = position - rest, room = away < 0 ? rest - lo : hi - rest;
    return room > 0 ? std::clamp(away / room, -1.0f, 1.0f) : 0.0f;
}

std::array<float, 2> PowerLimits(const EngineMount& e) {
    const float lo = std::clamp(e.power_min, -100.0f, 99.0f);
    return {lo, std::clamp(e.power_max, lo + 1, 100.0f)};
}

void SetUsualPowerLimits(EngineMount& e) {
    e.power_min = e.kind == EngineKind::Thruster ? 0.0f : -100.0f;
    e.power_max = 100;
}

bool IsWheel(const EngineMount& e) { return e.kind == EngineKind::Hinge && e.range_min >= e.range_max; }

float TopSpeed(const EngineMount& e) { return IsWheel(e) ? std::max(0.0f, e.max_speed) : 0.0f; }

std::array<float, 2> SafePowerLimits(const EngineMount& e) {
    const auto [lo, hi] = PowerLimits(e);
    return {std::min(lo, 0.0f), std::max(hi, 0.0f)};
}

std::array<float, 2> HoldLimits(const EngineMount& e) {
    if (e.kind == EngineKind::Thruster) return PowerLimits(e);
    if (e.range_min < e.range_max) return {e.range_min, e.range_max};
    return e.kind == EngineKind::Hinge ? std::array<float, 2>{-180, 180} : std::array<float, 2>{-10, 10};  // no limit set
}

float HoldValue(const EngineMount& e) {
    const auto [lo, hi] = HoldLimits(e);
    return std::clamp(e.hold, lo, hi);
}

float HoldValue(const ProjectData& p, const EngineMount& e) {
    const auto* leader = LeaderOf(p, e);
    if (!leader) return HoldValue(e);
    const float hold = HoldValue(*leader), share = e.follow_share / 100;
    const float command = share * (leader->kind == EngineKind::Thruster ? hold / 100 : CommandFor(*leader, hold));
    if (e.kind != EngineKind::Thruster) return PositionFor(e, command);
    const auto [lo, hi] = HoldLimits(e);
    return std::clamp(100 * command, lo, hi);
}

const NodeSpec& SpecOf(NodeType type) { return kSpecs[static_cast<size_t>(type)]; }

float ParamOf(const GraphNode& node, std::string_view key) {
    if (const auto it = node.params.find(std::string(key)); it != node.params.end()) return it->second;
    for (const auto& param : SpecOf(node.type).params) if (param.key == key) return param.initial;
    return 0;
}

GraphNode* FindNode(BlueprintGraph& g, int id) { return ById(g.nodes, id); }
const GraphNode* FindNode(const BlueprintGraph& g, int id) { return ById(g.nodes, id); }
const GraphPin* FindPin(const BlueprintGraph& g, int id) { return ById(g.pins, id); }
const GraphLink* FindLink(const BlueprintGraph& g, int id) { return ById(g.links, id); }

std::string NodeTitle(const GraphNode& node) {
    if (!node.title.empty()) return node.title;
    if (node.type == NodeType::Activation || node.type == NodeType::MathOp) return node.op;
    if (node.type == NodeType::RobotInput) return Word("node.inputs");
    if (node.type == NodeType::EngineOutput) return Word("node.outputs");
    return SpecOf(node.type).name;
}

std::string PinLabel(const ProjectData& p, const GraphPin& pin) {
    if (pin.source_id.empty()) return pin.name;
    const auto ref = FindEntity(p, pin.source_id);
    const auto signal = FindSignal(p, pin.source_id, pin.feature);
    const std::string label = signal ? signal->label : pin.feature;
    if (!ref || ref->kind == EntityKind::Robot) return label;
    const std::string& name = EntityName(p, *ref);
    return ref->kind == EntityKind::Sensor ? name : name + " " + label;
}

int AddNode(BlueprintGraph& g, NodeType type, std::array<float, 2> pos) {
    return IsRobotNode(type) ? 0 : NewNode(g, type, pos);
}

bool RemoveNode(BlueprintGraph& g, int id) {
    const auto* node = FindNode(g, id);
    if (!node || IsRobotNode(node->type)) return false;
    DropNode(g, id);
    return true;
}

// ---- Wires ----

bool CanConnect(const BlueprintGraph& g, int pin_a, int pin_b, std::string* why) {
    const auto no = [&](std::string text) {
        if (why) *why = std::move(text);
        return false;
    };
    const GraphPin* from = FindPin(g, pin_a);
    const GraphPin* to = FindPin(g, pin_b);
    if (!from || !to) return no(Say("blueprint.wire.pin_gone"));
    if (from->kind == to->kind) return no(Say(from->kind == PinKind::Input ? "blueprint.wire.both_inputs" : "blueprint.wire.both_outputs"));
    if (from->kind == PinKind::Input) std::swap(from, to);
    for (const auto& l : g.links) {
        if (l.end_pin_id != to->id) continue;
        if (l.start_pin_id == from->id) return no(Say("blueprint.wire.already_connected"));
        if (!from->feature.empty() && l.start_pin_id == AllSignalsPin(g)) return no(Say("blueprint.wire.all_connected"));
    }
    if (Reaches(g, to->node_id, from->node_id)) return no(Say("blueprint.wire.loop"));
    return true;
}

int Connect(BlueprintGraph& g, int pin_a, int pin_b) {
    if (!CanConnect(g, pin_a, pin_b)) return 0;
    if (FindPin(g, pin_a)->kind == PinKind::Input) std::swap(pin_a, pin_b);
    if (!TakesMany(FindNode(g, FindPin(g, pin_b)->node_id)->type)) {
        std::erase_if(g.links, [&](const auto& l) { return l.end_pin_id == pin_b; });
    } else if (pin_a == AllSignalsPin(g)) {
        std::erase_if(g.links, [&](const auto& l) { return l.end_pin_id == pin_b && !FindPin(g, l.start_pin_id)->feature.empty(); });
    }
    g.links.push_back({g.next_id++, pin_a, pin_b});
    return g.links.back().id;
}

bool RemoveLink(BlueprintGraph& g, int id) {
    return std::erase_if(g.links, [&](const auto& l) { return l.id == id; }) > 0;
}

// ---- Robot ----

void SyncRobotNodes(ProjectData& p) {
    auto& g = p.blueprint;
    for (const NodeType type : {NodeType::RobotInput, NodeType::EngineOutput}) {
        const auto* node = NodeOfType(g, type);
        if (node && !p.has_robot) {
            DropNode(g, node->id);
        } else if (!node && p.has_robot) {
            // The inputs go left of everything else, the outputs right of it.
            float left = 300, right = 220;
            for (const auto& n : g.nodes) {
                left = std::min(left, n.editor_pos[0]);
                right = std::max(right, n.editor_pos[0]);
            }
            NewNode(g, type, {type == NodeType::RobotInput ? left - 276 : right + 260, 96});
        }
    }
}

void AddDefaultSignals(ProjectData& p, std::string_view sensor_id) {
    const auto ref = FindEntity(p, sensor_id);
    if (!ref || ref->kind != EntityKind::Sensor) return;
    for (const auto& s : SignalsOf(p, sensor_id)) AddSignal(p, s.source_id, s.key);
}

void SetUpRobotNodes(ProjectData& p) {
    SyncRobotNodes(p);
    const auto sensors = p.sensors;
    for (const auto& s : sensors) AddDefaultSignals(p, s.id);
}

void ForgetSources(ProjectData& p, const std::set<std::string, std::less<>>& gone) {
    DropPins(p.blueprint, [&](const auto& pin) { return gone.contains(pin.source_id); });
    SyncRobotNodes(p);
}

void RepairGraph(ProjectData& p) {
    auto& g = p.blueprint;
    const auto keep_unique = [](auto& items) {
        std::set<int> seen;
        std::erase_if(items, [&](const auto& e) { return e.id <= 0 || e.id >= kMaxId || !seen.insert(e.id).second; });
    };
    keep_unique(g.nodes);
    keep_unique(g.pins);
    keep_unique(g.links);
    keep_unique(g.groups);
    g.next_id = 1;
    const auto count_ids = [&](const auto& items) { for (const auto& e : items) g.next_id = std::max(g.next_id, e.id + 1); };
    count_ids(g.nodes);
    count_ids(g.pins);
    count_ids(g.links);
    count_ids(g.groups);
    std::erase_if(g.groups, [](const auto& group) {
        return !std::all_of(group.bounds.begin(), group.bounds.end(), [](float v) { return std::isfinite(v); });
    });

    std::set<NodeType> robot_nodes;
    std::erase_if(g.nodes, [&](const auto& n) { return IsRobotNode(n.type) && !robot_nodes.insert(n.type).second; });
    for (auto& node : g.nodes) {
        for (float& v : node.editor_pos) v = std::isfinite(v) ? std::clamp(v, -100000.0f, 100000.0f) : 0.0f;
        const NodeSpec& spec = SpecOf(node.type);
        for (const auto& param : spec.params) {
            float v = ParamOf(node, param.key);
            if (!std::isfinite(v)) v = param.initial;
            if (!param.fraction) v = std::round(v);
            node.params[param.key] = std::clamp(v, param.min, param.max);
        }
        if (!spec.ops.empty() && std::find(spec.ops.begin(), spec.ops.end(), node.op) == spec.ops.end()) node.op = spec.ops.front();
    }

    // Keep the pins each node should have, then add what is missing.
    std::set<std::pair<int, std::string>> have;
    std::erase_if(g.pins, [&](const GraphPin& pin) {
        const auto* node = FindNode(g, pin.node_id);
        if (!node) return true;
        if (node->type == NodeType::RobotInput && !pin.feature.empty()) {
            return pin.kind != PinKind::Output || !InRobot(p, pin.source_id) ||
                   !have.insert({pin.node_id, pin.source_id + "\n" + pin.feature}).second;
        }
        const auto fixed = FixedPins(node->type);
        const bool known = std::any_of(fixed.begin(), fixed.end(), [&](const auto& f) { return pin.name == f.first && pin.kind == f.second; });
        return !known || !pin.source_id.empty() || !have.insert({pin.node_id, pin.name}).second;
    });
    for (const auto& node : g.nodes) {
        for (const auto& [name, kind] : FixedPins(node.type)) {
            if (!have.contains({node.id, name})) AddPin(g, node.id, name, kind);
        }
    }
    SyncRobotNodes(p);

    std::set<int> single;  // inputs that already have their one wire
    for (const auto& l : std::exchange(g.links, {})) {
        const auto* from = FindPin(g, l.start_pin_id);
        const auto* to = FindPin(g, l.end_pin_id);
        if (!from || !to || from->kind != PinKind::Output || !CanConnect(g, from->id, to->id)) continue;
        if (!TakesMany(FindNode(g, to->node_id)->type) && !single.insert(to->id).second) continue;
        g.links.push_back(l);
    }
}

// ---- Checking ----

int GraphReport::SizeOf(int pin_id) const {
    const auto it = shapes.find(pin_id);
    return it == shapes.end() ? 0 : static_cast<int>(Count(it->second));
}

bool GraphReport::HasIssue(int node_id) const {
    return std::any_of(issues.begin(), issues.end(), [&](const auto& i) { return i.node_id == node_id; });
}

bool ArrangeNodes(BlueprintGraph& g, const std::map<int, std::array<float, 2>>& sizes) {
    constexpr float kLeft = 32, kTop = 96, kGapX = 64, kGapY = 32, kPinStep = 0.01f;
    const auto size_of = [&](int id) {
        const auto it = sizes.find(id);
        return it == sizes.end() ? std::array<float, 2>{160, 80} : it->second;
    };
    std::map<int, std::vector<int>> next;
    std::map<int, std::vector<std::pair<int, float>>> from;  // the node a wire comes from, and how far down its pin is
    std::map<int, int> waiting, column;
    std::set<int> wired;
    for (const auto& l : g.links) {
        const int a = FindPin(g, l.start_pin_id)->node_id, b = FindPin(g, l.end_pin_id)->node_id;
        next[a].push_back(b);
        from[b].emplace_back(a, static_cast<float>(l.start_pin_id - a) * kPinStep);
        ++waiting[b];
        wired.insert({a, b});
    }

    // A node stands one column after the furthest node it reads from.
    std::vector<int> ready, loose;
    int outputs = 0;
    for (const auto& n : g.nodes) {
        if (n.type == NodeType::EngineOutput) outputs = n.id;
        if (!IsRobotNode(n.type) && !wired.contains(n.id)) loose.push_back(n.id);
        else if (waiting[n.id] == 0) {
            column[n.id] = n.type == NodeType::RobotInput ? 0 : 1;
            ready.push_back(n.id);
        }
    }
    for (size_t i = 0; i < ready.size(); ++i) {
        for (const int id : next[ready[i]]) {
            column[id] = std::max(column[id], column[ready[i]] + 1);
            if (--waiting[id] == 0) ready.push_back(id);
        }
    }
    if (outputs) {  // always last
        for (const auto& [id, c] : column) if (id != outputs) column[outputs] = std::max(column[outputs], c + 1);
    }

    std::map<int, std::vector<int>> columns;
    for (const int id : ready) columns[column[id]].push_back(id);
    std::map<int, std::array<float, 2>> place;
    float x = kLeft, top = 0, bottom = 0;
    for (auto& [index, ids] : columns) {
        // Nodes keep the order of what they read, so wires cross less.
        std::map<int, float> order;
        float width = 0, height = -kGapY;
        for (const int id : ids) {
            for (const auto& [source, pin] : from[id]) order[id] += place[source][1] + size_of(source)[1] * 0.5f + pin;
            if (!from[id].empty()) order[id] /= static_cast<float>(from[id].size());
            width = std::max(width, size_of(id)[0]);
            height += size_of(id)[1] + kGapY;
        }
        std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return order[a] < order[b]; });
        float y = -height * 0.5f;
        top = std::min(top, y);
        for (const int id : ids) {
            place[id] = {x, y};
            y += size_of(id)[1] + kGapY;
        }
        bottom = std::max(bottom, y);
        x += width + kGapX;
    }
    x = kLeft;
    for (const int id : loose) {
        place[id] = {x, bottom + kGapY};
        x += size_of(id)[0] + kGapX;
    }

    bool moved = false;
    for (auto& n : g.nodes) {
        const auto& at = place[n.id];
        const auto snap = [](float v) { return std::floor(v / kNodeSnap) * kNodeSnap; };
        const std::array<float, 2> to = {snap(at[0]), snap(at[1] - top + kTop)};
        moved = moved || n.editor_pos != to;
        n.editor_pos = to;
    }
    return moved;
}

GraphReport CheckGraph(const ProjectData& all) {
    const ActiveScene scene(all);
    const ProjectData& p = *scene;
    const auto& g = p.blueprint;
    GraphReport report;
    std::map<int, std::vector<const GraphPin*>> pins_of;
    std::map<int, int> node_of;
    for (const auto& pin : g.pins) {
        pins_of[pin.node_id].push_back(&pin);
        node_of[pin.id] = pin.node_id;
    }
    std::map<int, std::vector<int>> sources;  // by input pin, in wire order
    std::map<int, std::vector<int>> next;     // by node
    std::map<int, int> waiting;               // wires into each node that are not worked out yet
    for (const auto& l : g.links) {
        sources[l.end_pin_id].push_back(l.start_pin_id);
        next[node_of[l.start_pin_id]].push_back(node_of[l.end_pin_id]);
        ++waiting[node_of[l.end_pin_id]];
    }

    const auto check = [&](const GraphNode& node) {
        const auto issue = [&](std::string text, int pin = 0) { report.issues.push_back({node.id, pin, std::move(text)}); };
        const auto& pins = pins_of[node.id];
        if (node.type == NodeType::RobotInput) {
            if (pins.size() <= 1) issue(Say("blueprint.problem.reads_nothing"));
            const bool goal = std::any_of(p.triggers.begin(), p.triggers.end(), [](const auto& t) { return t.kind == TriggerKind::GoalZone; });
            int64_t total = 0;
            bool known = true;
            for (const auto* pin : pins) {
                if (pin->feature.empty()) continue;
                if (const auto s = FindSignal(p, pin->source_id, pin->feature)) report.shapes[pin->id] = s->shape;
                else issue(Say("blueprint.problem.signal_gone", {{"signal", PinLabel(p, *pin)}}), pin->id);
                if (pin->source_id == kRobotId && !goal) issue(Say("blueprint.problem.needs_goal", {{"signal", PinLabel(p, *pin)}}), pin->id);
                if (const auto ref = FindEntity(p, pin->source_id); ref && ref->kind == EntityKind::Sensor) {
                    const auto& s = p.sensors[ref->index];
                    if (s.kind == SensorKind::ObjectTracker && !TargetOf(p, s)) issue(Say("blueprint.problem.needs_target", {{"signal", PinLabel(p, *pin)}}), pin->id);
                }
                total += report.SizeOf(pin->id);
                known = known && report.SizeOf(pin->id) > 0;
            }
            if (total > kMaxSignalValues) {
                issue(Say("blueprint.problem.too_many_values", {{"values", total}, {"most", kMaxSignalValues}}));
            } else if (known && total > 0) {
                report.shapes[AllSignalsPin(g)] = {static_cast<int>(total)};
            }
            return;
        }

        const auto pin_named = [&](std::string_view name) {
            for (const auto* pin : pins) if (pin->name == name) return pin->id;
            return 0;
        };
        const int in = pin_named("in");
        std::vector<int> sizes;
        bool known = true;
        for (const int from : sources[in]) {
            sizes.push_back(report.SizeOf(from));
            known = known && sizes.back() > 0;
        }
        if (sizes.empty()) issue(Say("blueprint.problem.not_connected"), in);
        if (sizes.empty() || !known) return;  // the node that caused it says why

        int64_t n = sizes.front();
        if (node.type == NodeType::Concat) {
            n = 0;
            for (const int size : sizes) n += size;
        } else if (node.type == NodeType::MathOp && std::any_of(sizes.begin(), sizes.end(), [&](int s) { return s != n; })) {
            std::string list;
            for (const int size : sizes) list += (list.empty() ? std::string() : Say("list.between")) + std::to_string(size);
            issue(Say("blueprint.problem.different_sizes", {{"sizes", list}}), in);
            return;
        }
        const auto set = [&](std::string_view name, int64_t size) {
            if (size > kMaxSignalValues) issue(Say("blueprint.problem.too_many_values", {{"values", size}, {"most", kMaxSignalValues}}));
            else report.shapes[pin_named(name)] = {static_cast<int>(size)};
        };
        if (n > kMaxSignalValues) {
            set("in", n);
            return;
        }
        set("in", n);
        switch (node.type) {
            case NodeType::EngineOutput: {
                const auto engines = static_cast<int64_t>(NetworkEngines(p).size());
                if (p.engines.empty()) issue(Say("blueprint.problem.no_engines"));
                else if (engines == 0) issue(Say("blueprint.problem.controls_nothing"));
                else if (n != engines) issue(Say("blueprint.problem.one_value_per_engine", {{"engines", engines}, {"values", n}}), in);
                break;
            }
            case NodeType::Linear:
            case NodeType::CustomCode: set("out", static_cast<int64_t>(ParamOf(node, "out_features"))); break;
            case NodeType::GRU:
            case NodeType::LSTM: set("out", static_cast<int64_t>(ParamOf(node, "hidden"))); break;
            case NodeType::HistoryStack: set("out", n * static_cast<int64_t>(ParamOf(node, "k"))); break;
            case NodeType::Split: {
                const auto first = static_cast<int64_t>(ParamOf(node, "first"));
                if (first >= n) {
                    issue(Say("blueprint.problem.split", {{"first", first}, {"values", n}}));
                    break;
                }
                set("first", first);
                set("rest", n - first);
                break;
            }
            default: set("out", n); break;
        }
    };

    std::vector<int> ready;
    for (const auto& node : g.nodes) if (waiting[node.id] == 0) ready.push_back(node.id);
    for (size_t i = 0; i < ready.size(); ++i) {
        if (const auto* node = FindNode(g, ready[i])) check(*node);
        for (const int id : next[ready[i]]) if (--waiting[id] == 0) ready.push_back(id);
    }
    return report;
}

}  // namespace boron::core
