#include "core/brain_export.h"

#include "brain_data.h"
#include "core/disk_check.h"
#include "core/file_io.h"
#include "core/graph.h"
#include "core/process.h"
#include "core/scene_ops.h"
#include "core/scoring.h"
#include "export_data.h"
#include "run_brain_data.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>

namespace boron::core {

namespace fs = std::filesystem;
using nlohmann::ordered_json;

namespace {

// Six digits, without the noise of a float: 0.05, not 0.05000000074505806.
double Plain(float value) {
    const double v = std::isfinite(value) ? static_cast<double>(value) : 0.0;
    if (v == 0) return 0;
    const int digits = 5 - static_cast<int>(std::floor(std::log10(std::abs(v))));
    const double scale = std::pow(10.0, std::abs(digits));
    return digits >= 0 ? std::round(v * scale) / scale : std::round(v / scale) * scale;
}

struct Meaning {
    const char* unit;
    const char* text;
};
// Units and directions as Simulation::Observe() gives them.
const std::map<std::string, Meaning, std::less<>> kMeanings = {
    {"goal_dir", {"-", "Direction to the nearest goal, length 1, from the robot's first part. x ahead, y left, z up"}},
    {"goal_dist", {"m", "Distance to the middle of the nearest goal"}},
    {"velocity", {"m/s", "Speed of the part, seen from the part. x ahead, y left, z up"}},
    {"gyro", {"rad/s", "Turn rate around the part's own x, y and z, like a gyroscope"}},
    {"accel", {"m/s^2", "Like an accelerometer: 9.81 upwards while standing still"}},
    {"gravity_dir", {"-", "Direction of gravity, length 1, seen from the part"}},
    {"altitude", {"m", "Height above the ground, then height above zero"}},
    {"contact", {"0 or 1", "1 while the part touches something"}},
    {"contact_force", {"weight", "Force of all contacts. 1 = the robot's weight on Earth"}},
    {"airflow", {"m/s", "Air against the wing, wind included, seen from the part. x ahead, y left, z up"}},
    {"attack_angle", {"rad", "Angle of the air against the wing, up is positive. 0 below 0.1 m/s"}},
    {"sideslip", {"rad", "Angle of the air from the side. 0 below 0.1 m/s"}},
    {"dynamic_pressure", {"kPa", "Half the air density times the square of the airflow's speed"}},
    {"force", {"share", "Force the engine gives now. -1 to 1 is its whole range"}}};

ordered_json InputOf(const ProjectData& p, const Signal& s) {
    ordered_json out;
    const auto ref = FindEntity(p, s.source_id);
    int count = 1;
    for (const int n : s.shape) count *= n;
    const bool named = ref && ref->kind != EntityKind::Robot;
    std::string name = named ? EntityName(p, *ref) : s.label;
    if (named && ref->kind != EntityKind::Sensor) name += " " + s.label;
    std::string unit = "-", text;
    ordered_json more = ordered_json::object();
    if (ref && ref->kind == EntityKind::Sensor) {
        const SensorMount& sensor = p.sensors[ref->index];
        const std::string range = "Distance divided by max_range. 1 = nothing in range";
        const bool rays = sensor.kind == SensorKind::RayFan || sensor.kind == SensorKind::DopplerRadar;
        unit = "share";
        text = !rays ? range : range + ". One value per ray, from the right to the left";
        if (sensor.kind == SensorKind::DopplerRadar) text = "Per ray, from the right to the left: distance divided by max_range (1 = nothing in range), then closing speed in m/s";
        more = {{"max_range", Plain(sensor.max_range)}, {"min_range", Plain(sensor.min_range)}, {"readings_per_second", sensor.update_hz}};
        if (sensor.kind == SensorKind::DepthGrid) {
            const auto [columns, rows] = GridOf(sensor);
            text = "A grid of distances, each divided by max_range (1 = nothing in range). Row by row from the top one down, each from the right to the left";
            more["columns"] = columns;
            more["rows"] = rows;
            more["field_of_view_up_deg"] = Plain(sensor.fov_up_deg);
        }
        if (sensor.kind == SensorKind::ObjectTracker) {
            const auto target = TargetOf(p, sensor);
            text = "Direction to " + (target ? EntityName(p, *target) : std::string("its target")) + ", length 1, seen from the sensor: x ahead, y left, z up. Then the distance divided by max_range. "
                   "0, 0, 0, 1 while it is not seen";
        }
        if (sensor.kind != SensorKind::Altimeter) more["field_of_view_deg"] = Plain(sensor.fov_deg);
    } else if (ref && ref->kind == EntityKind::Engine && s.key != "force") {
        const EngineMount& e = p.engines[ref->index];
        const bool turns = e.kind == EngineKind::Hinge;
        const bool position = s.key == "position";
        unit = std::string(turns ? "rad" : "m") + (position ? "" : "/s");
        text = position ? "Position of the engine, 0 = as built" : "Speed of the engine";
        if (position && turns && e.range_min >= e.range_max) text += ". Starts over at -pi after half a turn";
    } else if (const auto it = kMeanings.find(s.key); it != kMeanings.end()) {
        unit = it->second.unit;
        text = it->second.text;
    }
    out["name"] = name;
    out["count"] = count;
    out["unit"] = unit;
    out["meaning"] = text;
    out.update(more);
    return out;
}

ordered_json EngineOf(const EngineMount& e) {
    static constexpr const char* kKinds[] = {"thruster", "hinge", "piston"};
    ordered_json out = {{"name", e.name}, {"kind", kKinds[static_cast<size_t>(e.kind)]}, {"max_force", Plain(e.max_force)}, {"unit", e.kind == EngineKind::Hinge ? "N*m" : "N"}};
    if (TopSpeed(e) > 0) out["max_speed_rpm"] = Plain(TopSpeed(e));
    if (e.kind != EngineKind::Thruster && e.range_min < e.range_max) {
        out["range"] = {Plain(e.range_min), Plain(e.range_max)};
        out["range_unit"] = e.kind == EngineKind::Hinge ? "deg" : "m";
    }
    return out;
}

constexpr const char* kReadme = R"(# A trained brain

Made with Boron. It runs without Boron.

**Before you use it on a real robot:** test with low power, with the robot held or lifted, and with an emergency
stop that works without this program. The brain has only ever driven a simulation.

| File | What it is |
| :--- | :--- |
| `run_brain.py` | Runs the brain. Start here: `python run_brain.py` checks that it decides as it did in Boron |
| `io_manifest.json` | What the brain reads and controls, in order, with units and limits |
| `policy.py`, `weights.pt` | The network for PyTorch |
| `policy.onnx` | The same network for ONNX Runtime, also in C++ and on small computers |
| `test_values.json` | Some decisions to compare with |

How to use it in your own program is described at the top of `run_brain.py`.

* Give it every input in the order and unit of `io_manifest.json`, `decisions_per_second` times per second.
* Its answer has one power per engine. 1 is its `max_force`, and below 0 it pushes the other way. `run_brain.py`
  never leaves the engine's `power_range`, as in the simulation, and stays below `max_power` when you set one.
* An engine whose `sets` is `position` is a servo: its number is not a power but a place between its limits.
  `brain.position(engine, value)` gives it in degrees or metres. `max_power` does not change it.
* Engines in `other_engines` with `follows` get the `share` of what that engine is told.
* When a reading is missing or not a number, `run_brain.py` returns the `safe_power` of every engine, and a servo
  stays where it was told to be last.
* With `policy.onnx` alone you have to do both yourself: limit `actions` to each `power_range`, and check the readings. Feed
  every `next_memory_...` back as `memory_...`, starting with zeros.
)";

std::optional<BrainExport> Failed(std::string& out_error, std::string why) {
    out_error = std::move(why);
    return std::nullopt;
}

}  // namespace

std::optional<std::string> WriteManifest(const ProjectData& all, std::string& out_error) {
    const ActiveScene scene(all);
    const ProjectData& p = *scene;
    const auto net = WriteTorchCode(p, out_error);
    if (!net) return std::nullopt;
    ordered_json out;
    out["format"] = "boron-brain";
    out["version"] = 1;
    out["robot"] = p.name;
    out["decisions_per_second"] = Plain(static_cast<float>(p.sim.physics_hz) / static_cast<float>(StepsPerDecision(p.sim)));
    out["inputs"] = ordered_json::array();
    for (const auto& s : ChosenSignals(p)) out["inputs"].push_back(InputOf(p, s));
    out["outputs"] = ordered_json::array();
    out["other_engines"] = ordered_json::array();
    for (const auto& e : p.engines) {
        ordered_json engine = EngineOf(e);
        if (const auto* leader = LeaderOf(p, e); leader && leader->in_network) {
            engine["follows"] = leader->name;
            engine["share"] = Plain(e.follow_share / 100);
            engine["sets"] = GoesToPosition(e) ? "position" : "power";
            out["other_engines"].push_back(std::move(engine));
        } else if (e.in_network && !leader && GoesToPosition(e)) {
            engine["response_lag_seconds"] = Plain(e.lag_alpha);
            engine["sets"] = "position";
            engine["positions"] = {Plain(PositionFor(e, -1)), Plain(PositionFor(e, 0)), Plain(PositionFor(e, 1))};
            engine["power_range"] = {-1, 1};
            engine["safe_power"] = 0;
            out["outputs"].push_back(std::move(engine));
        } else if (e.in_network && !leader) {
            engine["sets"] = "power";
            engine["response_lag_seconds"] = Plain(e.lag_alpha);
            const auto [lo, hi] = PowerLimits(e);
            engine["power_range"] = {Plain(lo / 100), Plain(hi / 100)};
            const auto [safe_lo, safe_hi] = SafePowerLimits(e);
            engine["safe_power"] = Plain(std::clamp(e.safe_power, safe_lo, safe_hi) / 100);
            out["outputs"].push_back(std::move(engine));
        } else {  // the brain learned with these at a fixed value
            engine["fixed_at"] = Plain(HoldValue(p, e));
            engine["fixed_unit"] = e.kind == EngineKind::Thruster ? "% of max_force" : e.kind == EngineKind::Hinge ? "deg" : "m";
            out["other_engines"].push_back(std::move(engine));
        }
    }
    out["memory"] = net->memory;
    return out.dump(2, ' ', false, ordered_json::error_handler_t::replace) + "\n";
}

std::optional<BrainExport> ExportBrain(const ProjectData& robot, const fs::path& python, const fs::path& file, const BrainNet& net, const std::atomic<bool>& cancel,
                                       std::string& out_error) {
    // The files list the engines in the order of the brain's outputs.
    ProjectData p = robot;
    if (const auto engines = NetworkEngines(robot); !net.engine_order.empty() && net.engine_order.size() == engines.size()) {
        p.engines.clear();
        for (const size_t i : net.engine_order) p.engines.push_back(*engines[i]);
        for (const auto& e : robot.engines) if (std::find(engines.begin(), engines.end(), &e) == engines.end()) p.engines.push_back(e);
    }
    // The same network as in `net`, but with the names of today.
    const auto code = WriteTorchCode(p, out_error);
    if (!code) return std::nullopt;
    const auto manifest = WriteManifest(p, out_error);
    if (!manifest) return std::nullopt;
    const fs::path project = p.project_dir, all = project / "exports";
    std::error_code size_error;
    const auto weights = fs::file_size(file, size_error);  // they are copied, written once for PyTorch and once for ONNX
    if (!HasRoom(all, (size_error ? 0 : 3 * weights) + kSpareDisk, out_error)) return std::nullopt;
    const auto work = ScratchFolder::Make(all, out_error);  // on the same disk, so that it can be moved at once
    if (!work) return std::nullopt;
    const fs::path &at = work->Path(), made = at / "brain";
    std::error_code ec;
    fs::create_directories(made, ec);
    const auto path = fs::absolute(file).u8string();
    const ordered_json settings = {{"file", std::string(path.begin(), path.end())}, {"compare", !net.known}};
    if (!ReplaceFile(at / "export.json", settings.dump(2, ' ', false, ordered_json::error_handler_t::replace), out_error) ||
        !ReplaceFile(at / "policy.py", code->code, out_error) || !ReplaceFile(at / "brain.py", kBrainCode, out_error) ||
        !ReplaceFile(at / "export_brain.py", kExportCode, out_error) || !ReplaceFile(made / "policy.py", code->code, out_error) ||
        !ReplaceFile(made / "run_brain.py", kRunBrainCode, out_error) || !ReplaceFile(made / "io_manifest.json", *manifest, out_error) ||
        !ReplaceFile(made / "README.md", kReadme, out_error)) return std::nullopt;
    const RunResult run = Run(python, {"-B", at / "export_brain.py", at, made}, 180, &cancel);  // the first start of PyTorch can take long
    if (run.cancelled) return Failed(out_error, "Cancelled.");
    if (run.timed_out) return Failed(out_error, "The export took longer than three minutes.");
    const auto answer = ordered_json::parse(AnswerOf(run), nullptr, false);
    if (run.exit_code != 0 || !answer.is_object()) {
        const std::string last = LastLine(run.output);
        return Failed(out_error, last.empty() ? "Python stopped without a message." : last);
    }
    BrainExport out;
    const std::string onnx = answer.value("onnx", "");
    out.onnx = onnx == "checked" ? BrainExport::Onnx::Checked : onnx == "unchecked" ? BrainExport::Onnx::Unchecked : BrainExport::Onnx::Missing;
    const std::string date = DateAndTime();
    for (int i = 1; i < 100; ++i) {
        fs::path name = project.filename();
        name += "_" + date + (i > 1 ? "_" + std::to_string(i) : "");
        out.folder = all / name;
        if (fs::exists(out.folder, ec)) continue;
        fs::rename(made, out.folder, ec);
        if (ec) break;
        out.disk_free = FreeDisk(all);
        return out;
    }
    return Failed(out_error, "Could not create " + out.folder.string() + ": " + ec.message());
}

void BrainExporter::Start(const ProjectData& p, const fs::path& python, const fs::path& file, const BrainNet& net) {
    Cancel();
    job_ = std::make_unique<Job>();
    job_->thread = std::thread([job = job_.get(), p, python, file, net] {
        try {
            job->result = ExportBrain(p, python, file, net, job->cancel, job->error);
        } catch (const std::exception& ex) {
            job->error = ex.what();
        }
        job->done = true;
    });
}

void BrainExporter::Cancel() {
    if (!job_) return;
    job_->cancel = true;
    job_->thread.join();
    job_.reset();
}

}  // namespace boron::core
