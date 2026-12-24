"""Writes a trained network so that it runs without Boron, and checks what it wrote.

    export_brain.py <work folder> <export folder>

The work folder holds policy.py and export.json, the export folder already has the files that need no PyTorch.
Added are weights.pt, policy.onnx and test_values.json. Every written file is loaded again and has to decide
like the original.
"""
import importlib.util
import json
import operator
import os
import struct
import sys

import torch
from torch import fx, nn

STEPS = 20          # decisions in a row that are compared
CLOSE = 1e-4        # how far apart they may be
OPSET, IR = 17, 8   # versions of the ONNX format, old enough for small devices


def load_module(name, file):
    spec = importlib.util.spec_from_file_location(name, file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# ---- An ONNX file is a protocol buffer: fields with a number, and a length or a value ----

def varint(n):
    n &= (1 << 64) - 1
    out = bytearray()
    while n > 127:
        out.append(n & 127 | 128)
        n >>= 7
    out.append(n)
    return bytes(out)


def number(field, n):
    return varint(field << 3) + varint(n)


def block(field, data):
    data = data.encode() if isinstance(data, str) else data
    return varint(field << 3 | 2) + varint(len(data)) + data


def real(field, x):
    return varint(field << 3 | 5) + struct.pack("<f", x)


FLOAT, INT64 = 1, 7


class Onnx:
    """Translates the network step by step. Knows exactly the steps that Boron's blueprints can have."""

    def __init__(self, policy):
        self.policy, self.nodes, self.constants, self.count = policy, [], [], 0

    def name(self):
        self.count += 1
        return "v%d" % self.count

    def constant(self, values, whole=False):
        t = torch.as_tensor(values, dtype=torch.int64 if whole else torch.float32).detach().contiguous()
        data = struct.pack("<%d%s" % (t.numel(), "q" if whole else "f"), *t.reshape(-1).tolist())
        name = self.name()
        self.constants.append(b"".join(number(1, d) for d in t.shape) + number(2, INT64 if whole else FLOAT) + block(8, name) + block(9, data))
        return name

    def add(self, kind, *inputs, outputs=1, **attributes):
        names = [self.name() for _ in range(outputs)]
        node = b"".join(block(1, i) for i in inputs) + b"".join(block(2, n) for n in names) + block(4, kind)
        for key, v in attributes.items():
            if isinstance(v, float):
                value = real(2, v) + number(20, 1)
            elif isinstance(v, int):
                value = number(3, v) + number(20, 2)
            else:
                value = b"".join(number(8, i) for i in v) + number(20, 7)
            node += block(5, block(1, key) + value)
        self.nodes.append(node)
        return names[0] if outputs == 1 else names

    def dense(self, x, weight, bias):
        """x times weight, plus bias."""
        inputs = [x, self.constant(weight)] + ([] if bias is None else [self.constant(bias)])
        return self.add("Gemm", *inputs, transB=1)

    def layer(self, m, args):
        x = args[0]
        if isinstance(m, nn.Linear):
            return self.dense(x, m.weight, m.bias)
        if isinstance(m, nn.LayerNorm):
            return self.add("LayerNormalization", x, self.constant(m.weight), self.constant(m.bias), axis=-1, epsilon=float(m.eps))
        if isinstance(m, nn.Dropout):
            return x  # it only does something while learning
        if hasattr(m, "watching"):  # RunningNorm
            y = self.add("Div", self.add("Sub", x, self.constant(m.mean)), self.constant((m.var + 1e-8).sqrt()))
            return self.add("Clip", y, self.constant(-10.0), self.constant(10.0))
        if isinstance(m, nn.GRUCell):
            h = args[1]
            size = [m.hidden_size] * 3
            a, b = self.dense(x, m.weight_ih, m.bias_ih), self.dense(h, m.weight_hh, m.bias_hh)
            parts = self.constant(size, whole=True)
            (r1, u1, n1), (r2, u2, n2) = (self.add("Split", v, parts, outputs=3, axis=1) for v in (a, b))
            reset, update = self.add("Sigmoid", self.add("Add", r1, r2)), self.add("Sigmoid", self.add("Add", u1, u2))
            new = self.add("Tanh", self.add("Add", n1, self.add("Mul", reset, n2)))
            return self.add("Add", new, self.add("Mul", update, self.add("Sub", h, new)))
        if isinstance(m, nn.LSTMCell):
            h, c = args[1]
            total = self.add("Add", self.dense(x, m.weight_ih, m.bias_ih), self.dense(h, m.weight_hh, m.bias_hh))
            i, f, g, o = self.add("Split", total, self.constant([m.hidden_size] * 4, whole=True), outputs=4, axis=1)
            c = self.add("Add", self.add("Mul", self.add("Sigmoid", f), c), self.add("Mul", self.add("Sigmoid", i), self.add("Tanh", g)))
            return self.add("Mul", self.add("Sigmoid", o), self.add("Tanh", c)), c
        raise NotImplementedError(type(m).__name__)

    def function(self, f, args):
        x = args[0]
        if f is operator.getitem:
            if isinstance(args[1], int):
                return x[args[1]]
            columns = args[1][1]
            begin, end = columns.start or 0, columns.stop if columns.stop is not None else 1 << 40
            return self.add("Slice", x, *(self.constant([v], whole=True) for v in (begin, end, 1)))
        simple = {torch.tanh: "Tanh", torch.relu: "Relu", torch.sigmoid: "Sigmoid"}
        if f in simple:
            return self.add(simple[f], x)
        if f is nn.functional.silu:
            return self.add("Mul", x, self.add("Sigmoid", x))
        if f is nn.functional.gelu:
            half = self.add("Add", self.add("Erf", self.add("Div", x, self.constant(2.0 ** 0.5))), self.constant(1.0))
            return self.add("Mul", self.add("Mul", x, half), self.constant(0.5))
        if f in (operator.add, operator.mul):
            return self.add("Add" if f is operator.add else "Mul", *args)
        if f is torch.cat:
            return self.add("Concat", *x, axis=1)
        raise NotImplementedError(str(f))

    def write(self, file):
        class Steps(fx.Tracer):
            def is_leaf_module(self, m, name):
                return True

        policy = self.policy
        value, results = {}, None
        memories = ["memory_%d" % i for i in range(len(policy.memory))]
        for node in Steps().trace(policy).nodes:
            args = fx.node.map_arg(node.args, lambda n: value[n])
            if node.op == "placeholder":
                value[node] = "observations" if node.target == "obs" else memories
            elif node.op == "call_module":
                value[node] = self.layer(policy.get_submodule(node.target), args)
            elif node.op == "call_function":
                value[node] = self.function(node.target, args)
            elif node.op == "output":
                results = [args[0][0], *args[0][1]]
            else:
                raise NotImplementedError(node.op)

        def port(name, size):
            shape = block(1, number(1, 1)) + block(1, number(1, size))
            return block(1, name) + block(2, block(1, number(1, FLOAT) + block(2, shape)))
        sizes = [policy.outputs, *policy.memory]
        names = ["actions", *("next_" + m for m in memories)]
        last = [block(1, r) + block(2, n) + block(4, "Identity") for r, n in zip(results, names)]
        graph = b"".join(block(1, n) for n in self.nodes + last) + block(2, "policy") + b"".join(block(5, c) for c in self.constants)
        graph += b"".join(block(11, port(n, s)) for n, s in zip(["observations", *memories], [policy.inputs, *policy.memory]))
        graph += b"".join(block(12, port(n, s)) for n, s in zip(names, sizes))
        with open(file, "wb") as f:
            f.write(number(1, IR) + block(2, "Boron") + block(7, graph) + block(8, number(2, OPSET)))


# ---- Checking ----

def onnx_runner(file):
    """Something on this computer that can run the file, or None. Boron installs nothing for it."""
    try:
        import numpy
    except ImportError:
        return None
    try:
        import onnxruntime
        session = onnxruntime.InferenceSession(file, providers=["CPUExecutionProvider"])
        run = session.run
    except ImportError:
        try:
            from onnx.reference import ReferenceEvaluator
        except ImportError:
            return None
        run = ReferenceEvaluator(file).run

    def decide(obs, memory):
        feeds = {"observations": obs.tolist(), **{"memory_%d" % i: m.tolist() for i, m in enumerate(memory)}}
        out = run(None, {k: numpy.array(v, dtype=numpy.float32).reshape(1, -1) for k, v in feeds.items()})
        out = [torch.tensor(o.tolist(), dtype=torch.float32) for o in out]
        return out[0], out[1:]
    return decide


def main(work, target):
    with open(os.path.join(work, "export.json"), encoding="utf-8") as f:
        settings = json.load(f)
    torch.manual_seed(0)
    torch.set_num_threads(1)
    policy = load_module("original", os.path.join(work, "policy.py")).Policy()
    try:
        weights = torch.load(settings["file"], weights_only=True)
        saved_code, weights = weights["code"], weights["policy"]
    except Exception:
        raise SystemExit("The file of this brain is damaged or missing.")
    if settings["compare"]:
        sys.path.insert(0, work)
        from brain import same_network
        if not same_network(open(os.path.join(work, "policy.py"), encoding="utf-8").read(), saved_code):
            raise SystemExit("This brain was trained with another robot or network.")
    try:
        policy.load_state_dict(weights)
    except RuntimeError:
        raise SystemExit("This brain was trained with another network.")
    policy.eval()

    torch.save(policy.state_dict(), os.path.join(target, "weights.pt"))
    # What the robot might perceive: around the values it saw while learning.
    around = next(((m.mean, m.var.sqrt()) for m in policy.modules() if hasattr(m, "watching") and m.mean.numel() == policy.inputs), (0, 1))
    seen = [torch.randn(1, policy.inputs) * around[1] + around[0] for _ in range(STEPS)]

    def decisions(run, memory):
        out = []
        for obs in seen:
            actions, memory = run(obs, memory)
            out.append(actions.reshape(1, -1))
        return torch.cat(out)

    def same(a, b):
        return bool((a - b).abs().max() < CLOSE * (1 + b.abs().max()))
    with torch.no_grad():
        right = decisions(policy, policy.start(1))
        if not bool(torch.isfinite(right).all()):
            raise SystemExit("The brain gives values that are not numbers.")
        with open(os.path.join(target, "test_values.json"), "w", encoding="utf-8") as f:
            json.dump({"observations": [o[0].tolist() for o in seen], "actions": right.tolist()}, f)
        answer = {}
        onnx_file = os.path.join(target, "policy.onnx")
        try:
            Onnx(policy).write(onnx_file)
            run = onnx_runner(onnx_file)
            answer["onnx"] = "unchecked" if run is None else "checked" if same(decisions(run, policy.start(1)), right) else "wrong"
        except NotImplementedError as error:
            answer.update(onnx="missing", why=str(error))
        if answer["onnx"] in ("wrong", "missing") and os.path.exists(onnx_file):
            os.remove(onnx_file)

    # The files as another program would use them.
    sys.dont_write_bytecode = True
    example = load_module("run_brain", os.path.join(target, "run_brain.py"))
    wrong = example.check(target, "torch")
    if wrong:
        raise SystemExit("The exported brain does not decide like the original: " + wrong)
    print("BORON:" + json.dumps(answer))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
