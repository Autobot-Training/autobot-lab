#pragma once

#include "core/graph.h"
#include "core/scene_ops.h"
#include "tests/robot_helpers.h"

#include <doctest/doctest.h>

#include <string_view>

// Small networks for the tests that need one.
namespace boron::tests {

using namespace boron::core;

inline int PinOf(const ProjectData& p, int node, std::string_view name) {
    for (const auto& pin : p.blueprint.pins) if (pin.node_id == node && pin.name == name) return pin.id;
    return 0;
}

inline int Add(ProjectData& p, NodeType type, const char* op = nullptr) {
    const int id = AddNode(p.blueprint, type, {0, 0});
    if (op) FindNode(p.blueprint, id)->op = op;
    return id;
}

inline void Wire(ProjectData& p, int from_pin, int to_node) { REQUIRE(Connect(p.blueprint, from_pin, PinOf(p, to_node, "in")) != 0); }

inline int Outputs(const ProjectData& p) {
    for (const auto& n : p.blueprint.nodes) if (n.type == NodeType::EngineOutput) return n.id;
    return 0;
}

// One part with a thruster; the network reads its speed (3 values) and altitude (2).
inline ProjectData Robot() {
    ProjectData p;
    p.name = "Test";
    AddPart(p);
    AddEngine(p, EngineKind::Thruster, p.parts[0].id);
    REQUIRE(AddSignal(p, p.parts[0].id, "velocity") != 0);
    REQUIRE(AddSignal(p, p.parts[0].id, "altitude") != 0);
    return p;
}

// Every kind of node, one after the other.
inline ProjectData Everything() {
    ProjectData p = Robot();
    auto& g = p.blueprint;
    int at = AllSignalsPin(g);
    const auto next = [&](NodeType type, const char* op = nullptr) {
        const int id = Add(p, type, op);
        Wire(p, at, id);
        at = PinOf(p, id, "out");
        return id;
    };
    next(NodeType::RunningNorm);
    next(NodeType::HistoryStack);
    next(NodeType::Linear, "kaiming_normal");
    next(NodeType::LayerNorm);
    for (const char* f : {"Tanh", "SiLU", "ReLU", "GELU", "Sigmoid"}) next(NodeType::Activation, f);
    next(NodeType::Dropout);
    next(NodeType::GRU);
    next(NodeType::LSTM);
    const int split = Add(p, NodeType::Split);
    Wire(p, at, split);
    FindNode(g, split)->params["first"] = 32;
    const int sum = Add(p, NodeType::MathOp, "Add"), product = Add(p, NodeType::MathOp, "Multiply"), join = Add(p, NodeType::Concat);
    for (const int n : {sum, product}) for (const char* half : {"first", "rest"}) Wire(p, PinOf(p, split, half), n);
    for (const int n : {sum, product}) Wire(p, PinOf(p, n, "out"), join);
    const int last = Add(p, NodeType::Linear);
    FindNode(g, last)->params["out_features"] = 1;
    FindNode(g, last)->params["bias"] = 0;
    Wire(p, PinOf(p, join, "out"), last);
    Wire(p, PinOf(p, last, "out"), Outputs(p));
    return p;
}

}  // namespace boron::tests
