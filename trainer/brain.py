"""Lets a trained network decide, without learning. Boron starts it for Preview and for the success test.

    brain.py <folder>

The folder holds policy.py (the network, always written by Boron itself) and brain.json (the checkpoint and the
number of robots). Both sides talk over pipes, all numbers little-endian. From Boron, for every decision:
    per robot whether it has just started float32 (1 = it forgets everything), then what each perceives float32
Back:
    first one uint32 (1 = ready), then for every decision one float32 per robot and engine
"""
import json
import os
import re
import struct
import sys

import torch


def same_network(a, b):
    """Whether two generated networks differ only in names, which are all in quotes."""
    def plain(code):
        return re.sub(r'"(?:[^"\\]|\\.)*"', '""', code)
    return plain(a) == plain(b)


def main(folder):
    source = sys.stdin.buffer
    global target  # so that it stays open until Python has written why it ends: Boron reads that as soon as it closes
    target = os.fdopen(os.dup(1), "wb")
    os.dup2(2, 1)  # whatever else prints must not end up between the numbers
    with open(os.path.join(folder, "brain.json"), encoding="utf-8") as f:
        settings = json.load(f)
    with open(os.path.join(folder, "policy.py"), encoding="utf-8") as f:
        code = f.read()
    torch.set_num_threads(1)
    try:
        # Only numbers and text are read from the checkpoint. The code in it is never run: the project may
        # come from someone else.
        state = torch.load(settings["file"], weights_only=True)
        weights, saved_code = state["policy"], state["code"]
    except Exception:
        raise SystemExit("The file of this brain is damaged or missing.")
    if settings["compare"] and not same_network(code, saved_code):
        raise SystemExit("This brain was trained with another robot or network.")
    names = {"__name__": "policy"}
    exec(compile(code, "policy.py", "exec"), names)
    policy = names["Policy"]()
    try:
        policy.load_state_dict(weights)
    except RuntimeError:
        raise SystemExit("This brain was trained with another network.")
    policy.eval()

    robots = settings["robots"]
    size = 4 * robots * (1 + policy.inputs)
    data = bytearray(size)
    view = memoryview(data)
    numbers = torch.frombuffer(data, dtype=torch.float32)
    out = bytearray(4 * robots * policy.outputs)
    answer = torch.frombuffer(out, dtype=torch.float32).reshape(robots, policy.outputs)
    memory = policy.start(robots)
    with torch.inference_mode():
        policy(torch.zeros(robots, policy.inputs), memory)  # the first time is slow
        target.write(struct.pack("<I", 1))
        target.flush()
        while True:
            at = 0
            while at < size:
                n = source.readinto(view[at:])
                if not n:
                    return  # Boron no longer needs it
                at += n
            keep = 1 - numbers[:robots].unsqueeze(1)
            memory = [m * keep for m in memory]
            actions, memory = policy(numbers[robots:].reshape(robots, policy.inputs), memory)
            if not bool(torch.isfinite(actions).all()):
                raise SystemExit("The brain gave values that are not numbers.")
            answer.copy_(actions)
            target.write(out)
            target.flush()


if __name__ == "__main__":
    main(sys.argv[1])
