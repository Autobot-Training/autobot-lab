"""Runs this exported brain without Boron.

    python run_brain.py            checks that the brain decides here as it did in Boron
    python run_brain.py onnx       the same with policy.onnx and onnxruntime instead of PyTorch

In your own program:

    from run_brain import Brain
    brain = Brain(max_power=0.2)              # start with a fifth of the power
    brain.reset()                             # before every run
    while running:                            # brain.rate times per second
        powers = brain.decide(readings)       # one number per input, see brain.inputs
        for engine, power in zip(brain.outputs, powers):
            if engine["sets"] == "position":      # a servo: degrees or metres
                move(engine["name"], brain.position(engine, power))
            else:                                 # never outside of engine["power_range"]
                send(engine["name"], power * engine["max_force"])

BEFORE USING IT ON A REAL ROBOT: test with low power, with the robot held or lifted, and with an emergency stop
that works without this program. The brain has only ever driven a simulation.
"""
import importlib.util
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


class Brain:
    def __init__(self, folder=HERE, use="torch", max_power=1.0):
        with open(os.path.join(folder, "io_manifest.json"), encoding="utf-8") as f:
            self.manifest = json.load(f)
        self.inputs = self.manifest["inputs"]      # what to pass to decide(), in this order
        self.outputs = self.manifest["outputs"]    # the engines, in the order of the answer
        self.rate = self.manifest["decisions_per_second"]
        self.count = sum(i["count"] for i in self.inputs)
        self.max_power = min(1.0, max(0.0, max_power))
        self.ranges = [e["power_range"] for e in self.outputs]
        self.safe = [e["safe_power"] for e in self.outputs]
        self.servo = [e["sets"] == "position" for e in self.outputs]
        self.problem = ""                          # why the last answer was the safe one, or empty
        self._run = self._torch(folder) if use == "torch" else self._onnx(folder)
        self.reset()

    def reset(self):
        """Forgets everything that happened. Call it before the robot starts."""
        self.memory = [[0.0] * n for n in self.manifest["memory"]]
        self.last = [0.0] * len(self.outputs)

    @staticmethod
    def position(engine, value):
        """Where a servo should go, in its range_unit, for its number from decide()."""
        low, rest, high = engine["positions"]
        return rest + value * ((rest - low) if value < 0 else (high - rest))

    def decide(self, readings):
        """The power of every engine, 1 = its max_force, -1 = the same backward. With a missing or impossible reading: the safe powers."""
        try:
            values = [float(v) for v in readings]
        except (TypeError, ValueError):
            values = []
        if len(values) != self.count or not all(math.isfinite(v) for v in values):
            return self._be_safe("a reading is missing or not a number")
        powers, memory = self._run(values, self.memory)
        if not all(math.isfinite(v) for v in powers) or not all(math.isfinite(v) for m in memory for v in m):
            self.reset()
            return self._be_safe("the brain gave a value that is not a number")
        self.memory, self.problem = memory, ""
        allowed = [min(high, max(low, v)) for v, (low, high) in zip(powers, self.ranges)]
        self.last = [v if servo else min(self.max_power, max(-self.max_power, v)) for v, servo in zip(allowed, self.servo)]
        return list(self.last)

    def _be_safe(self, why):
        self.problem = why
        # Not limited by max_power: they were chosen to be safe as they are. A servo stays where it is.
        self.last = [last if servo else safe for last, safe, servo in zip(self.last, self.safe, self.servo)]
        return list(self.last)

    def _torch(self, folder):
        import torch
        spec = importlib.util.spec_from_file_location("policy", os.path.join(folder, "policy.py"))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        policy = module.Policy()
        policy.load_state_dict(torch.load(os.path.join(folder, "weights.pt"), weights_only=True))
        policy.eval()

        def run(values, memory):
            with torch.no_grad():
                actions, after = policy(torch.tensor([values]), [torch.tensor([m]) for m in memory])
            return actions[0].tolist(), [m[0].tolist() for m in after]
        return run

    def _onnx(self, folder):
        import numpy
        import onnxruntime
        session = onnxruntime.InferenceSession(os.path.join(folder, "policy.onnx"), providers=["CPUExecutionProvider"])

        def run(values, memory):
            feeds = {"observations": numpy.array([values], dtype=numpy.float32)}
            for i, m in enumerate(memory):
                feeds["memory_%d" % i] = numpy.array([m], dtype=numpy.float32)
            out = session.run(None, feeds)
            return out[0][0].tolist(), [m[0].tolist() for m in out[1:]]
        return run


def check(folder=HERE, use="torch"):
    """Empty when the brain decides as it did in Boron, otherwise what is different."""
    brain = Brain(folder, use)
    with open(os.path.join(folder, "test_values.json"), encoding="utf-8") as f:
        test = json.load(f)
    for step, (readings, right) in enumerate(zip(test["observations"], test["actions"])):
        for engine, power, wanted in zip(brain.outputs, brain.decide(readings), right):
            low, high = engine["power_range"]
            wanted = min(high, max(low, wanted))
            if brain.problem or abs(power - wanted) > 1e-3:
                return "%s gets %.4f instead of %.4f in step %d. %s" % (engine["name"], power, wanted, step + 1, brain.problem)
    brain.decide([float("nan")] * brain.count)
    return "" if brain.problem else "it does not notice broken readings"


if __name__ == "__main__":
    use = "onnx" if "onnx" in sys.argv[1:] else "torch"
    wrong = check(use=use)
    if wrong:
        sys.exit("NOT OK: " + wrong)
    brain = Brain(use=use)
    print("OK: the brain decides as it did in Boron.\n\nIt decides %g times per second and reads:" % brain.rate)
    for i in brain.inputs:
        print("  %-36s %4d x %-8s %s" % (i["name"], i["count"], i["unit"], i["meaning"]))
    print("It controls:")
    for e in brain.outputs:
        if e["sets"] == "position":
            print("  %-36s goes to %g to %g %s" % (e["name"], e["positions"][0], e["positions"][2], e["range_unit"]))
            continue
        print("  %-36s power %g to %g of %g %s, safe power %g" % (e["name"], *e["power_range"], e["max_force"], e["unit"], e["safe_power"]))
