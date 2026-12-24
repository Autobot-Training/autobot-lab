"""Teaches the network of a Boron training with PPO. boron_trainer starts it and moves the robots.

    learner.py <training folder>

The folder holds policy.py (the network, made from the blueprint) and learner.json (the settings).
Both sides talk over pipes, all numbers little-endian. From boron_trainer:
    command int32: 0 = robots moved, 1 = save, 2 = save and end;  episodes int64;  recent score, recent goals double
    after command 0: per robot reward float32, then per robot how it ended float32 (0 = it goes on, 1 = really,
    2 = only the time was up), then what each perceives now, then what each perceived at the end of its episode
Back:
    length of a JSON text uint32, number of floats uint32, the text, the floats (one action per robot and engine)
"""
import json
import math
import os
import shutil
import struct
import sys
import time

import torch
from torch import nn

KEEP = 10             # checkpoints, besides the best one
SEQUENCE = 16         # decisions in a row that a network with GRU or LSTM learns from
LEAST_DISK = 200e6    # bytes
BEST_AFTER = 20       # episodes, before a score means anything
BROKEN = "The network broke while learning. Try a lower Learn Rate. Earlier checkpoints are still good."


class Pipe:
    def __init__(self):
        self.source = sys.stdin.buffer
        self.target = os.fdopen(os.dup(1), "wb")
        os.dup2(2, 1)  # whatever else prints must not end up between the numbers

    def read(self, count):
        data = bytearray(count)
        view, at = memoryview(data), 0
        while at < count:
            n = self.source.readinto(view[at:])
            if not n:
                raise SystemExit(0)  # boron_trainer is gone
            at += n
        return data

    def floats(self, *shape):
        count = math.prod(shape)
        return torch.frombuffer(self.read(4 * count), dtype=torch.float32).reshape(shape) if count else torch.zeros(shape)

    def send(self, info, actions=None):
        text = json.dumps(info).encode() if info else b""
        count = 0 if actions is None else actions.numel()
        self.target.write(struct.pack("<II", len(text), count) + text)
        if count:
            data = bytearray(4 * count)
            torch.frombuffer(data, dtype=torch.float32).copy_(actions.reshape(-1))
            self.target.write(data)
        self.target.flush()


class Spread(nn.Module):
    """Average and variance of everything seen so far."""

    def __init__(self, size):
        super().__init__()
        self.register_buffer("mean", torch.zeros(size))
        self.register_buffer("var", torch.ones(size))
        self.register_buffer("count", torch.zeros(()))

    def add(self, x):
        n, mean, var = x.shape[0], x.mean(0), x.var(0, unbiased=False)
        total, step = self.count + n, mean - self.mean
        self.var.copy_((self.var * self.count + var * n + step**2 * self.count * n / total) / total)
        self.mean.add_(step * n / total)
        self.count.copy_(total)


class Critic(nn.Module):
    """Guesses how many points are still to come. Only needed while learning."""

    def __init__(self, size):
        super().__init__()
        self.spread = Spread(size)
        self.net = nn.Sequential(nn.Linear(size, 128), nn.Tanh(), nn.Linear(128, 128), nn.Tanh(), nn.Linear(128, 1))

    def forward(self, x):
        x = (x - self.spread.mean) / (self.spread.var + 1e-8).sqrt()
        return self.net(x.clamp(-10, 10)).squeeze(-1)


class Learner:
    def __init__(self, folder):
        with open(os.path.join(folder, "learner.json"), encoding="utf-8") as f:
            self.set = json.load(f)
        with open(os.path.join(folder, "policy.py"), encoding="utf-8") as f:
            self.code = f.read()
        s = self.set
        torch.set_num_threads(1)
        if s["seed"]:
            torch.manual_seed(s["seed"])
        names = {"__name__": "policy"}
        exec(compile(self.code, "policy.py", "exec"), names)
        self.policy = names["Policy"]()
        self.critic = Critic(self.policy.inputs + sum(self.policy.memory))
        self.log_std = nn.Parameter(torch.full((self.policy.outputs,), -0.5))  # how much it tries out
        self.weights = [*self.policy.parameters(), self.log_std, *self.critic.parameters()]
        self.optimizer = (torch.optim.AdamW if s["optimizer"] == "AdamW" else torch.optim.Adam)(self.weights, lr=s["learning_rate"], eps=1e-5)
        self.returns = Spread(())
        self.norms = [m for m in self.policy.modules() if hasattr(m, "watching")]

        self.robots = s["robots"]
        recurrent = any(isinstance(m, (nn.GRUCell, nn.LSTMCell)) for m in self.policy.modules())
        self.sequence = SEQUENCE if recurrent else 1
        self.steps = max(1, -(-s["batch_size"] // self.robots))
        self.steps = -(-self.steps // self.sequence) * self.sequence

        self.updates, self.saved_at, self.best = 0, 0, -math.inf
        self.warm = bool(s["resume"])
        if s["resume"]:
            self.load(s["resume"])
        # A new network first only looks around, to learn how large each value usually is.
        if s["threads"] > 1:
            self.choose_threads(s["threads"])
        self.running = torch.zeros(self.robots)  # points of the current episode, for the size of rewards

    def choose_threads(self, most):
        """Small networks are often faster on one thread than on several, so it tries."""
        def cost():
            def seconds(rows, learn, times):
                obs, memory = torch.zeros(rows, self.policy.inputs), self.policy.start(rows)
                best = math.inf
                for _ in range(times):
                    began = time.perf_counter()
                    with torch.set_grad_enabled(learn):
                        out, _ = self.policy(obs, memory)
                        if learn:
                            (out.sum() + self.critic(self.perceived(obs, memory)).sum()).backward()
                    best = min(best, time.perf_counter() - began)
                return best
            learning = self.set["epochs"] * self.steps * self.robots / self.set["mini_batch"]
            return self.steps * seconds(self.robots, False, 30) + learning * seconds(self.set["mini_batch"], True, 10)
        self.policy.eval()
        alone = cost()
        torch.set_num_threads(most)
        if cost() > 0.9 * alone:
            torch.set_num_threads(1)
        self.optimizer.zero_grad()

    # ---- Checkpoints ----

    def state(self, score):
        return {
            "format": 1, "code": self.code, "updates": self.updates, "score": score, "best": self.best, "rules": self.set["rules"],
            "policy": self.policy.state_dict(), "critic": self.critic.state_dict(), "log_std": self.log_std.detach(),
            "optimizer": self.optimizer.state_dict(), "returns": self.returns.state_dict(),
        }

    def load(self, file):
        state = torch.load(file, weights_only=True)
        self.policy.load_state_dict(state["policy"])
        self.critic.load_state_dict(state["critic"])
        with torch.no_grad():
            self.log_std.copy_(state["log_std"])
        self.optimizer.load_state_dict(state["optimizer"])
        for group in self.optimizer.param_groups:
            group["lr"] = self.set["learning_rate"]  # the user may have changed it
        self.updates = self.saved_at = state["updates"]
        if state.get("rules", 0) == self.set["rules"]:
            self.returns.load_state_dict(state["returns"])
            self.best = state["best"]
            return
        # The robot, the rewards or the scene changed: old scores say nothing about new ones. It looks around
        # once to learn how large rewards are now, and the best brain so far keeps a file of its own.
        self.warm = False
        best = os.path.join(self.set["run"], "best.pt")
        if os.path.exists(best):
            name = "best_until_%06d.pt" % self.updates
            os.replace(best, os.path.join(self.set["run"], name))
            self.keep_scores({name: self.scores().get("best.pt")})

    def save(self, episodes, score):
        """Never ends the training: what went wrong is reported instead."""
        run = self.set["run"]
        try:
            os.makedirs(run, exist_ok=True)
            if shutil.disk_usage(run).free < LEAST_DISK:
                return {"save_error": "The disk is nearly full, so the training was paused. Free some space, then resume.", "disk_full": True}
            better = episodes >= BEST_AFTER and score > self.best
            if better:
                self.best = score
            name = "update_%06d.pt" % self.updates
            self.write(self.state(score), os.path.join(run, name))
            if better:
                self.write(self.state(score), os.path.join(run, "best.pt"))
            if episodes:
                self.keep_scores({f: [self.updates, score] for f in ([name, "best.pt"] if better else [name])})
            old = sorted(f for f in os.listdir(run) if f.startswith("update_") and f.endswith(".pt"))
            for f in old[:-KEEP]:
                os.remove(os.path.join(run, f))
        except (OSError, RuntimeError) as error:
            return {"save_error": "The last checkpoint could not be saved: %s" % error}
        self.saved_at = self.updates
        out = {"checkpoint": name, "save_error": ""}
        if better:
            out["best_score"] = score
        return out

    def scores(self):
        """What each checkpoint had learned: [updates, score] by file name. For people who choose one."""
        try:
            with open(os.path.join(self.set["run"], "scores.json"), encoding="utf-8") as f:
                found = json.load(f)
            return found if isinstance(found, dict) else {}
        except (OSError, ValueError):
            return {}

    def keep_scores(self, more):
        run = self.set["run"]
        try:
            known = {f: v for f, v in {**self.scores(), **more}.items() if v and os.path.exists(os.path.join(run, f))}
            with open(os.path.join(run, "scores.json.tmp"), "w", encoding="utf-8") as f:
                json.dump(known, f)
            os.replace(os.path.join(run, "scores.json.tmp"), os.path.join(run, "scores.json"))
        except OSError:
            pass  # the checkpoints themselves are safe

    @staticmethod
    def write(state, file):
        torch.save(state, file + ".tmp")
        os.replace(file + ".tmp", file)

    def log(self, episodes, score, goals, info):
        """One line per update, for curves."""
        file = os.path.join(self.set["run"], "progress.csv")
        try:
            os.makedirs(self.set["run"], exist_ok=True)
            fresh = not os.path.exists(file)
            with open(file, "a", encoding="utf-8") as f:
                if fresh:
                    f.write("time,update,episodes,score,goals,policy_loss,value_loss,exploration\n")
                f.write("%d,%d,%d,%.6g,%.6g,%.6g,%.6g,%.6g\n" % (time.time(), self.updates, episodes, score, goals, info["policy_loss"], info["value_loss"], info["exploration"]))
        except OSError:
            pass

    # ---- Learning ----

    def log_prob(self, mean, action):
        return (-0.5 * ((action - mean) / self.log_std.exp()) ** 2 - self.log_std - 0.5 * math.log(2 * math.pi)).sum(-1)

    def perceived(self, obs, memory):
        return torch.cat([obs, *memory], 1)  # the critic also sees what the network remembers

    def run(self, pipe):
        n, policy, critic = self.robots, self.policy, self.critic
        # Also while learning: Dropout would make the same decision look different every time, and PPO compares
        # decisions. With it, robots try out more and more and get worse.
        policy.eval()
        pipe.send({"ready": True, "torch": torch.__version__, "threads": torch.get_num_threads(), "updates": self.updates})
        _, obs, _, _, _ = self.receive(pipe)
        memory = policy.start(n)
        info = {}
        while True:
            for m in self.norms:
                m.watching = True
            rows = []
            for _ in range(self.steps):
                with torch.no_grad():
                    mean, after = policy(obs, memory)
                    action = mean + self.log_std.exp() * torch.randn_like(mean)
                    if not bool(torch.isfinite(action).all()):
                        raise SystemExit(BROKEN)
                    pipe.send(info, action)
                    (reward, how), now, last, episodes, results = self.receive(pipe)
                    info = {}
                    ended = (how > 0).float()
                    # Points are brought to a common size, whatever the Reward Tuner says.
                    self.running = self.running * self.set["gamma"] + reward
                    self.returns.add(self.running)
                    self.running = self.running * (1 - ended)
                    size = float(self.returns.var.sqrt()) + 1e-4
                    seen = self.perceived(obs, memory)
                    rows.append([obs, action, self.log_prob(mean, action), None, reward / size, ended, seen, memory])
                    if bool((how == 2).any()):  # only the time was up, more points would have followed
                        coming = critic(self.perceived(last, after))
                        rows[-1][4] += self.set["gamma"] * torch.where(how == 2, coming, torch.zeros(n))
                    obs, memory = now, [m * (1 - ended).unsqueeze(1) for m in after]
            for m in self.norms:
                m.watching = False
            with torch.no_grad():
                for row, value in zip(rows, critic(torch.stack([r[6] for r in rows]))):
                    row[3] = value
            if self.warm:
                info = self.learn(rows, critic(self.perceived(obs, memory)).detach())
                self.log(episodes, *results, info)
                if self.updates - self.saved_at >= max(1, self.set["checkpoint_every"]):
                    info.update(self.save(episodes, results[0]))
            self.warm = True
            # Only now, so that the decisions above could be repeated exactly.
            for m in self.norms:
                m.update()
            critic.spread.add(torch.cat([r[6] for r in rows]))

    def receive(self, pipe):
        n, size = self.robots, self.policy.inputs
        while True:
            command, episodes, score, goals = struct.unpack("<iqdd", pipe.read(28))
            if command == 0:
                break
            pipe.send(self.save(episodes, score) if self.updates > self.saved_at else {"saved": True})
            if command == 2:
                raise SystemExit(0)
        reward, how = pipe.floats(n), pipe.floats(n)
        return (reward, how), pipe.floats(n, size), pipe.floats(n, size), episodes, (score, goals)

    def learn(self, rows, following):
        s, n = self.set, self.robots
        obs, action, old_log_prob, value, reward, ended, seen = (torch.stack([r[i] for r in rows]) for i in range(7))
        advantage, ahead = torch.zeros_like(reward), torch.zeros(n)
        for t in reversed(range(self.steps)):
            coming = value[t + 1] if t + 1 < self.steps else following
            error = reward[t] + s["gamma"] * coming * (1 - ended[t]) - value[t]
            ahead = error + s["gamma"] * s["gae_lambda"] * (1 - ended[t]) * ahead
            advantage[t] = ahead
        target = advantage + value

        length = self.sequence
        starts = [torch.stack([rows[t][7][i] for t in range(0, self.steps, length)]) for i in range(len(self.policy.memory))]
        pieces = self.steps // length * n                 # each `length` decisions in a row of one robot
        batch = max(1, s["mini_batch"] // length)
        totals, count, learned = torch.zeros(2), 0, 0
        for _ in range(s["epochs"]):
            for pick in torch.randperm(pieces).split(batch):
                part, robot = pick // n, pick % n
                at = part * length + torch.arange(length).unsqueeze(1)  # [length, pieces picked]
                memory = [m[part, robot] for m in starts]
                means = []
                for k in range(length):
                    mean, memory = self.policy(obs[at[k], robot], memory)
                    memory = [m * (1 - ended[at[k], robot]).unsqueeze(1) for m in memory]
                    means.append(mean)
                log_prob = self.log_prob(torch.stack(means), action[at, robot])
                gain = advantage[at, robot]
                if gain.numel() > 1:
                    gain = (gain - gain.mean()) / (gain.std() + 1e-8)
                ratio = (log_prob - old_log_prob[at, robot]).clamp(-20, 20).exp()
                policy_loss = -torch.min(ratio * gain, ratio.clamp(1 - s["clip_eps"], 1 + s["clip_eps"]) * gain).mean()
                value_loss = 0.5 * ((self.critic(seen[at, robot].flatten(0, 1)) - target[at, robot].flatten()) ** 2).mean()
                entropy = (self.log_std + 0.5 * math.log(2 * math.pi * math.e)).sum()
                loss = policy_loss + s["value_coef"] * value_loss - s["entropy_coef"] * entropy
                self.optimizer.zero_grad()
                loss.backward()
                if bool(torch.isfinite(nn.utils.clip_grad_norm_(self.weights, 0.5))):
                    self.optimizer.step()
                    learned += 1
                    with torch.no_grad():
                        self.log_std.clamp_(-4, 1)
                totals += torch.stack([policy_loss.detach(), value_loss.detach()])
                count += 1
        if not learned:  # every step was endless: the network is ruined, and going on would not repair it
            raise SystemExit(BROKEN)
        self.updates += 1
        return {"updates": self.updates, "policy_loss": float(totals[0]) / count, "value_loss": float(totals[1]) / count,
                "exploration": float(self.log_std.detach().exp().mean())}


if __name__ == "__main__":
    channel = Pipe()
    Learner(sys.argv[1]).run(channel)
