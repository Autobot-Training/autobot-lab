#pragma once

#include "core/scene_ops.h"

#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace boron::core {

// ---- Robot data the network can read ----

// One value or list of values the robot produces, such as a sensor reading or the speed of a part.
struct Signal {
    std::string source_id;   // a part, engine or sensor, or kRobotId for the goal
    std::string key;         // stored in GraphPin::feature
    std::string label;       // "Velocity"; the source's name is not part of it
    std::vector<int> shape;
};
// Everything the user can choose from. Empty without a robot.
std::vector<Signal> RobotSignals(const ProjectData& p);
std::vector<Signal> SignalsOf(const ProjectData& p, std::string_view source_id);
// Columns and rows of a DepthGrid, within what it can have.
std::array<uint32_t, 2> GridOf(const SensorMount& s);
inline constexpr uint32_t kMaxGridSide = 32;
// What an ObjectTracker follows: an object or trigger that is there. Nothing while none is chosen.
std::optional<EntityRef> TargetOf(const ProjectData& p, const SensorMount& s);
// The ones the network reads, in the order of their pins. That is also their order in its input.
std::vector<Signal> ChosenSignals(const ProjectData& p);
std::optional<Signal> FindSignal(const ProjectData& p, std::string_view source_id, std::string_view key);

// Shows or hides a signal on the robot's input node. AddSignal returns its pin, or 0 when there is no
// such signal. Adding one that is already there changes nothing.
int AddSignal(ProjectData& p, std::string_view source_id, std::string_view key);
bool RemoveSignal(ProjectData& p, std::string_view source_id, std::string_view key);
int FindSignalPin(const ProjectData& p, std::string_view source_id, std::string_view key);
// The output that carries every chosen signal as one list, in the order of their pins. Signals chosen
// later join it by themselves. 0 without a robot.
int AllSignalsPin(const BlueprintGraph& g);

// ---- Engines ----

// The engines the network controls, in the order of its output values. Those that follow another one are not in it.
std::vector<const EngineMount*> NetworkEngines(const ProjectData& p);
// The engine whose command another one copies. It has to be there and must not follow one itself.
const EngineMount* LeaderOf(const ProjectData& p, const EngineMount& e);
// Whether the network controls it, by itself or through the engine it follows.
bool InNetwork(const ProjectData& p, const EngineMount& e);
// Whether the network tells it a place between its limits. Only hinges and pistons with limits can do that.
bool GoesToPosition(const EngineMount& e);
// The place, in degrees or metres, that a command of -1 to 1 stands for. 0 is as built, or the limit nearest to that.
float PositionFor(const EngineMount& e, float command);
float CommandFor(const EngineMount& e, float position);
// The least and most power an engine may be told to give, in % of its max force. Always at least 1 apart. They do not
// count while a hinge or piston is told a position instead.
std::array<float, 2> PowerLimits(const EngineMount& e);
// What a new engine of its kind starts with.
void SetUsualPowerLimits(EngineMount& e);
// A wheel is a hinge without limits.
bool IsWheel(const EngineMount& e);
// The speed above which a wheel's motor no longer drives it but holds it back, in rpm. 0 = none.
float TopSpeed(const EngineMount& e);
// The limits of its safe power, which may also be 0: off.
std::array<float, 2> SafePowerLimits(const EngineMount& e);
// What an engine does while the network does not control it, and the limits of that value. A thruster
// pushes with a fixed share of its force; a hinge or piston stays at a position.
std::array<float, 2> HoldLimits(const EngineMount& e);
float HoldValue(const EngineMount& e);
// The same, but one that follows another takes its share of what that one does.
float HoldValue(const ProjectData& p, const EngineMount& e);

// ---- Node types ----

struct NodeParam {
    const char* key;
    const char* label;       // the key of its text
    float initial, min, max;
    bool toggle = false;     // otherwise a whole number, except Dropout's probability
    bool fraction = false;
};
struct NodeSpec {
    const char* name;        // also in the PyTorch code, so it is never translated
    std::span<const NodeParam> params;
    std::span<const char* const> ops;  // choices for GraphNode::op, the first is the default
    const char* op_label;              // the key of its text
};
const NodeSpec& SpecOf(NodeType type);
float ParamOf(const GraphNode& node, std::string_view key);
// The robot's own two nodes. They exist exactly while there is a robot.
constexpr bool IsRobotNode(NodeType type) { return type == NodeType::RobotInput || type == NodeType::EngineOutput; }

// ---- Editing ----

GraphNode* FindNode(BlueprintGraph& g, int id);
const GraphNode* FindNode(const BlueprintGraph& g, int id);
const GraphPin* FindPin(const BlueprintGraph& g, int id);
const GraphLink* FindLink(const BlueprintGraph& g, int id);

std::string NodeTitle(const GraphNode& node);
// What the user reads next to a pin. Follows the names of the robot's parts.
std::string PinLabel(const ProjectData& p, const GraphPin& pin);

// Returns 0 for the robot's own nodes, which cannot be added or removed by hand.
int AddNode(BlueprintGraph& g, NodeType type, std::array<float, 2> pos);
bool RemoveNode(BlueprintGraph& g, int id);

// Whether a wire may join two pins, in either order. `why` gets a message for the user.
bool CanConnect(const BlueprintGraph& g, int pin_a, int pin_b, std::string* why = nullptr);
// Returns the new link, or 0. Concat and MathOp inputs take any number of wires, in the order they
// were added; every other input takes one, and a new wire replaces the old one. A wire with all signals
// replaces the wires of single signals into the same input.
int Connect(BlueprintGraph& g, int pin_a, int pin_b);
bool RemoveLink(BlueprintGraph& g, int id);

inline constexpr float kNodeSnap = 16;  // nodes stand on multiples of this

// Lines the nodes up from left to right, following the wires. `sizes` is each node's width and height.
// Nodes without any wire go in a row below. Returns whether anything moved.
bool ArrangeNodes(BlueprintGraph& g, const std::map<int, std::array<float, 2>>& sizes);

// ---- Keeping the graph in step with the robot ----

// Adds the robot's two nodes when there is a robot, and removes them when there is none.
void SyncRobotNodes(ProjectData& p);
// Signals that are on when a sensor is new. The user can remove them.
void AddDefaultSignals(ProjectData& p, std::string_view sensor_id);
// For a robot that did not come from the editing functions: templates, imports and older files.
void SetUpRobotNodes(ProjectData& p);
// Removes the pins of deleted entities and the wires on them.
void ForgetSources(ProjectData& p, const std::set<std::string, std::less<>>& gone);
// Makes a graph from a file safe to use: valid ids, the right pins on every node, no broken wires or loops.
void RepairGraph(ProjectData& p);

// ---- Checking ----

struct GraphIssue {
    int node_id = 0;
    int pin_id = 0;          // 0 = the whole node
    std::string text;
};
struct GraphReport {
    std::map<int, std::vector<int>> shapes;  // by pin; pins whose size is not known are missing
    std::vector<GraphIssue> issues;          // empty = the network can be built

    int SizeOf(int pin_id) const;            // number of values, 0 = not known
    bool HasIssue(int node_id) const;
};
inline constexpr int kMaxSignalValues = 65536;
// Works out the size of every pin. Layers read their input as one flat list, so [8, 2] counts as 16.
GraphReport CheckGraph(const ProjectData& p);

}  // namespace boron::core
