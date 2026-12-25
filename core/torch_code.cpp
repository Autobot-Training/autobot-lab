#include "core/torch_code.h"

#include "core/file_io.h"
#include "core/graph.h"
#include "core/process.h"
#include "core/scene_ops.h"
#include "core/text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>

namespace boron::core {

namespace {

// Names come from the user or from someone else's project, so they must not be able to end the string.
std::string Quoted(const std::string& text) {
    return nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

std::string Num(int64_t n) { return std::to_string(n); }

constexpr const char* kRunningNorm = R"(

class RunningNorm(nn.Module):
    """Brings every value to about -1..1 with the average and spread seen so far.

    Those change only in update(), so that a decision can be repeated while learning from it."""

    def __init__(self, size):
        super().__init__()
        self.register_buffer("mean", torch.zeros(size))
        self.register_buffer("var", torch.ones(size))
        self.register_buffer("count", torch.zeros(()))
        self.watching = False  # remember what passes through, for update()
        self.seen = []

    def forward(self, x):
        if self.watching:
            y = x.detach()
            self.seen.append((y.shape[0], y.mean(0), y.var(0, unbiased=False)))
        return ((x - self.mean) / (self.var + 1e-8).sqrt()).clamp(-10, 10)

    def update(self):
        for n, mean, var in self.seen:
            total = self.count + n
            step = mean - self.mean
            self.var.copy_((self.var * self.count + var * n + step**2 * self.count * n / total) / total)
            self.mean.add_(step * n / total)
            self.count.copy_(total)
        self.seen.clear()
)";

constexpr const char* kTest = R"(

def boron_test(robots, steps, rate):
    import io, json, time
    torch.manual_seed(1)
    policy = Policy()
    obs = torch.randn(8, policy.inputs)

    def run(net, x, times=3):
        memory = net.start(x.shape[0])
        for _ in range(times):
            out, memory = net(x, memory)
        return out, memory

    out, memory = run(policy, obs)
    assert list(out.shape) == [8, policy.outputs], "The output has the shape %s" % list(out.shape)
    assert [list(m.shape) for m in memory] == [[8, n] for n in policy.memory], "The memory changed its size"
    assert all(m.shape[1] > 0 or m.numel() == 0 for m in memory)

    # A made-up task: a fixed value for every row.
    goal = torch.rand(8, policy.outputs) - 0.5
    best = torch.optim.Adam(policy.parameters(), lr=rate) if list(policy.parameters()) else None
    first = last = float(((out - goal) ** 2).mean())
    began = time.perf_counter()
    for _ in range(steps if best else 0):
        loss = ((run(policy, obs)[0] - goal) ** 2).mean()
        best.zero_grad()
        loss.backward()
        best.step()
        last = float(loss)
        if time.perf_counter() - began > 5:
            break

    policy.eval()
    with torch.no_grad():
        out = run(policy, obs)[0]
        assert bool(torch.isfinite(out).all()), "The network gives values that are not numbers"
        alone = torch.cat([run(policy, obs[i:i + 1])[0] for i in range(8)])
        assert torch.allclose(out, alone, rtol=1e-3, atol=1e-3), "The robots influence each other"
        file = io.BytesIO()
        torch.save(policy.state_dict(), file)
        file.seek(0)
        copy = Policy()
        copy.load_state_dict(torch.load(file, weights_only=True))
        copy.eval()
        assert torch.equal(run(copy, obs)[0], out), "The saved network differs"
        many, memory = torch.randn(robots, policy.inputs), policy.start(robots)
        policy(many, memory)
        count, began = 0, time.perf_counter()
        while count < 200 and time.perf_counter() - began < 0.5:
            _, memory = policy(many, memory)
            count += 1
        took = (time.perf_counter() - began) / count
    weights = sum(w.numel() for w in policy.parameters())
    print("BORON:" + json.dumps({"torch": torch.__version__, "weights": weights, "ms": took * 1000, "learned": last < first / 2}))

)";

NetworkTest Test(const std::filesystem::path& python, const TorchCode& net, uint32_t robots, int steps, const char* rate,
                 const std::filesystem::path& folder, const std::atomic<bool>* cancel) {
    static std::atomic<uint32_t> number{0};
    NetworkTest out;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const auto now = std::chrono::system_clock::now().time_since_epoch().count();
    const auto file = folder / ("network_test_" + std::to_string(now) + "_" + std::to_string(number++) + ".py");
    const std::string code = net.code + kTest + "boron_test(" + std::to_string(std::max(1u, robots)) + ", " + std::to_string(steps) + ", " + rate + ")\n";
    if (!ReplaceFile(file, code, out.error)) return out;
    const RunResult run = Run(python, {"-B", file}, 120, cancel);  // the first start of PyTorch can take long
    std::filesystem::remove(file, ec);
    const auto j = nlohmann::json::parse(AnswerOf(run), nullptr, false);
    if (run.exit_code != 0 || !j.is_object()) {
        out.error = run.cancelled ? Say("blueprint.test.cancelled") : run.timed_out ? Say("blueprint.test.too_long") : LastLine(run.output);
        if (out.error.empty()) out.error = Say("blueprint.test.no_message", {{"code", run.exit_code}});
        return out;
    }
    out.torch = j.value("torch", "");
    out.weights = j.value("weights", int64_t{0});
    out.decision_ms = j.value("ms", 0.0);
    out.learned = j.value("learned", false);
    return out;
}

}  // namespace

std::optional<TorchCode> WriteTorchCode(const ProjectData& all_things, std::string& out_error) {
    const ActiveScene scene(all_things);
    const ProjectData& p = *scene;
    const auto& g = p.blueprint;
    const GraphReport report = CheckGraph(p);
    if (!p.has_robot) {
        out_error = Say("blueprint.no_robot");
        return std::nullopt;
    }
    if (!report.issues.empty()) {
        const auto& issue = report.issues.front();
        const auto* node = FindNode(g, issue.node_id);
        out_error = node ? Say("blueprint.at_node", {{"node", NodeTitle(*node)}, {"problem", issue.text}}) : issue.text;
        return std::nullopt;
    }

    // What the engines depend on, and in which order it has to be worked out.
    std::map<int, int> node_of;
    for (const auto& pin : g.pins) node_of[pin.id] = pin.node_id;
    std::map<int, std::vector<int>> sources;       // by input pin, in wire order
    std::map<int, std::vector<int>> before, after;  // nodes, by node
    for (const auto& l : g.links) {
        sources[l.end_pin_id].push_back(l.start_pin_id);
        before[node_of[l.end_pin_id]].push_back(node_of[l.start_pin_id]);
        after[node_of[l.start_pin_id]].push_back(node_of[l.end_pin_id]);
    }
    std::set<int> needed;
    std::vector<int> open, order;
    for (const auto& n : g.nodes) if (n.type == NodeType::EngineOutput && needed.insert(n.id).second) open.push_back(n.id);
    while (!open.empty()) {
        const int id = open.back();
        open.pop_back();
        for (const int b : before[id]) if (needed.insert(b).second) open.push_back(b);
    }
    std::map<int, size_t> waiting;
    for (const int id : needed) if ((waiting[id] = before[id].size()) == 0) order.push_back(id);
    for (size_t i = 0; i < order.size(); ++i) {
        for (const int id : after[order[i]]) if (needed.contains(id) && --waiting[id] == 0) order.push_back(id);
    }

    TorchCode out;
    std::map<int, std::string> value;  // the Python expression of every output pin
    std::string inputs, outputs, layers, steps, memory_sizes, memory_out;
    int memories = 0;
    bool norm = false;

    const int all = AllSignalsPin(g);
    for (const auto& pin : g.pins) {
        if (pin.feature.empty()) continue;
        const int n = report.SizeOf(pin.id);
        value[pin.id] = "obs[:, " + Num(out.inputs) + ":" + Num(out.inputs + n) + "]";
        inputs += "    (" + Quoted(PinLabel(p, pin)) + ", " + Num(n) + "),\n";
        out.inputs += n;
    }
    value[all] = "obs";
    for (const auto* e : NetworkEngines(p)) {
        outputs += "    " + Quoted(e->name) + ",\n";
        ++out.outputs;
    }

    std::string result;
    for (const int id : order) {
        const GraphNode& node = *FindNode(g, id);
        if (node.type == NodeType::RobotInput) continue;
        std::map<std::string, int> pins;
        for (const auto& pin : g.pins) if (pin.node_id == id) pins[pin.name] = pin.id;
        std::vector<std::string> in;
        for (const int from : sources[pins["in"]]) in.push_back(value[from]);
        const std::string& x = in.front();
        if (node.type == NodeType::EngineOutput) {
            result = x;
            continue;
        }
        const int64_t n = report.SizeOf(pins["in"]), size = report.SizeOf(pins["out"]);
        std::string kind = SpecOf(node.type).name;
        for (char& c : kind) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string y = "x" + Num(id), layer = "self." + kind + "_" + Num(id);
        const std::string note = node.title.empty() ? "" : "  # " + Quoted(node.title);
        const auto add_layer = [&](const std::string& make) { layers += "        " + layer + " = " + make + note + "\n"; };
        const auto step = [&](const std::string& to, const std::string& what) { steps += "        " + to + " = " + what + "\n"; };
        const auto remember = [&](int64_t values, const std::string& next) {
            memory_sizes += Num(values) + ", ";
            out.memory.push_back(values);
            memory_out += (memory_out.empty() ? "" : ", ") + next;
            return "memory[" + std::to_string(memories++) + "]";
        };
        const auto joined = [&](const char* between) {
            std::string list;
            for (const auto& i : in) list += (list.empty() ? "" : between) + i;
            return list;
        };
        value[pins["out"]] = y;
        switch (node.type) {
            case NodeType::Linear: {
                const bool bias = ParamOf(node, "bias") > 0.5f;
                add_layer("nn.Linear(" + Num(n) + ", " + Num(size) + (bias ? ")" : ", bias=False)"));
                layers += "        nn.init." + std::string(node.op == "kaiming_normal" ? "kaiming_normal_" : "xavier_uniform_") + "(" + layer + ".weight)\n";
                if (bias) layers += "        nn.init.zeros_(" + layer + ".bias)\n";
                out.weights += n * size + (bias ? size : 0);
                step(y, layer + "(" + x + ")");
                break;
            }
            case NodeType::LayerNorm:
                add_layer("nn.LayerNorm(" + Num(n) + ")");
                out.weights += 2 * n;
                step(y, layer + "(" + x + ")");
                break;
            case NodeType::RunningNorm:
                norm = true;
                add_layer("RunningNorm(" + Num(n) + ")");
                step(y, layer + "(" + x + ")");
                break;
            case NodeType::Dropout: {
                char p_text[32];
                std::snprintf(p_text, sizeof(p_text), "%d", static_cast<int>(ParamOf(node, "p") * 10000 + 0.5f));
                add_layer("nn.Dropout(" + std::string(p_text) + " / 10000)");  // no decimal point: some languages print a comma
                step(y, layer + "(" + x + ")");
                break;
            }
            case NodeType::Activation: {
                const std::string f = node.op == "SiLU"      ? "nn.functional.silu"
                                      : node.op == "ReLU"    ? "torch.relu"
                                      : node.op == "GELU"    ? "nn.functional.gelu"
                                      : node.op == "Sigmoid" ? "torch.sigmoid"
                                                             : "torch.tanh";
                step(y, f + "(" + x + ")");
                break;
            }
            case NodeType::MathOp: step(y, joined(node.op == "Multiply" ? " * " : " + ")); break;
            case NodeType::Concat: step(y, "torch.cat([" + joined(", ") + "], 1)"); break;
            case NodeType::Split: {
                const std::string first = Num(report.SizeOf(pins["first"]));
                step(y + "a, " + y + "b", x + "[:, :" + first + "], " + x + "[:, " + first + ":]");
                value[pins["first"]] = y + "a";
                value[pins["rest"]] = y + "b";
                break;
            }
            case NodeType::HistoryStack: {
                // The oldest step first, the current one last.
                const std::string old = remember(size - n, y + "[:, " + Num(n) + ":]");
                step(y, "torch.cat([" + old + ", " + x + "], 1)");
                break;
            }
            case NodeType::GRU: {
                add_layer("nn.GRUCell(" + Num(n) + ", " + Num(size) + ")");
                out.weights += 3 * (n * size + size * size + 2 * size);
                step(y, layer + "(" + x + ", " + remember(size, y) + ")");
                break;
            }
            case NodeType::LSTM: {
                add_layer("nn.LSTMCell(" + Num(n) + ", " + Num(size) + ")");
                out.weights += 4 * (n * size + size * size + 2 * size);
                const std::string h = remember(size, y), c = remember(size, y + "c");
                step(y + ", " + y + "c", layer + "(" + x + ", (" + h + ", " + c + "))");
                break;
            }
            default:
                out_error = Say("blueprint.at_node", {{"node", NodeTitle(node)}, {"problem", Say("blueprint.problem.custom_code")}});
                return std::nullopt;
        }
    }

    out.code = "# Made by Boron from the blueprint of " + Quoted(p.name) + ".\nimport torch\nfrom torch import nn\n\n"
               "# What the network reads, in this order: name and number of values.\nINPUTS = [\n" + inputs + "]\n"
               "# The engines it controls. -1 to 1 is the whole range of an engine.\nOUTPUTS = [\n" + outputs + "]\n" +
               (norm ? kRunningNorm : "") + "\n\nclass Policy(nn.Module):\n    inputs, outputs = " + Num(out.inputs) + ", " + Num(out.outputs) +
               "\n    memory = [" + (memory_sizes.empty() ? "" : memory_sizes.substr(0, memory_sizes.size() - 2)) +
               "]  # values that every robot remembers between two decisions\n\n    def __init__(self):\n        super().__init__()\n" + layers +
               "\n    def start(self, robots):\n        return [torch.zeros(robots, n) for n in self.memory]\n"
               "\n    def forward(self, obs, memory):\n" + steps + "        return " + result + ", [" + memory_out + "]\n";
    return out;
}

NetworkTest TestNetwork(const std::filesystem::path& python, const TorchCode& net, uint32_t robots, const std::filesystem::path& folder,
                        const std::atomic<bool>* cancel) {
    NetworkTest out = Test(python, net, robots, 20, "1e-3", folder, cancel);
    if (out.error.empty() && out.weights != net.weights) out.error = Say("blueprint.test.wrong_size");
    return out;
}

NetworkTest TestPython(const std::filesystem::path& python, const std::filesystem::path& folder, const std::atomic<bool>* cancel) {
    TorchCode net;
    net.inputs = 4;
    net.outputs = 2;
    net.code = R"(import torch
from torch import nn


class Policy(nn.Module):
    inputs, outputs = 4, 2
    memory = []

    def __init__(self):
        super().__init__()
        self.net = nn.Sequential(nn.Linear(4, 32), nn.Tanh(), nn.Linear(32, 2))

    def start(self, robots):
        return []

    def forward(self, obs, memory):
        return self.net(obs), []
)";
    NetworkTest out = Test(python, net, 8, 200, "1e-2", folder, cancel);
    if (out.error.empty() && !out.learned) out.error = Say("blueprint.test.did_not_learn");
    return out;
}

}  // namespace boron::core
