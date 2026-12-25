#include "core/brain.h"

#include "brain_data.h"
#include "core/brain_connections.h"
#include "core/file_io.h"
#include "core/progress.h"
#include "core/project_files.h"
#include "core/text.h"
#include "core/training.h"
#include "core/training_changes.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <map>

namespace boron::core {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

// "update_000120.pt" with the prefix "update_" gives 120.
uint64_t NumberIn(const std::string& name, size_t prefix) {
    uint64_t n = 0;
    std::from_chars(name.data() + prefix, name.data() + name.size(), n);
    return n;
}

// By file name, from scores.json, which the learner writes.
struct Saved {
    uint64_t update = 0;
    double score = 0;
};
std::map<std::string, Saved> SavedScores(const fs::path& run) {
    std::map<std::string, Saved> out;
    std::string text, ignored;
    // Trainings from before scores.json: progress.csv has a line for every update, which starts with
    // time,update,episodes,score.
    if (!ReadFile(run / "scores.json", text, ignored)) {
        if (!ReadFile(run / "progress.csv", text, ignored)) return out;
        for (size_t at = 0, end; (end = text.find('\n', at)) != std::string::npos; at = end + 1) {
            unsigned long long time = 0, update = 0, episodes = 0;
            double score = 0;
            if (std::sscanf(text.substr(at, end - at).c_str(), "%llu,%llu,%llu,%lf", &time, &update, &episodes, &score) != 4 || !episodes) continue;
            char name[32];
            std::snprintf(name, sizeof(name), "update_%06llu.pt", update);
            out[name] = {update, score};
        }
        return out;
    }
    const auto all = json::parse(text, nullptr, false);
    if (!all.is_object()) return out;
    for (const auto& [name, v] : all.items()) {
        if (v.is_array() && v.size() == 2 && v[0].is_number_unsigned() && v[1].is_number()) out[name] = {v[0].get<uint64_t>(), v[1].get<double>()};
    }
    return out;
}

void AddRun(const fs::path& run, bool last_run, std::vector<BrainFile>& out) {
    std::vector<std::string> best, before, updates;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(run, ec)) {
        const std::string name = entry.path().filename().string();
        if (!name.ends_with(".pt")) continue;
        if (name == "best.pt") best.push_back(name);
        else if (name.starts_with("best_until_")) before.push_back(name);
        else if (name.starts_with("update_")) updates.push_back(name);
    }
    std::sort(updates.rbegin(), updates.rend());
    std::sort(before.rbegin(), before.rend());
    const auto scores = SavedScores(run);
    const auto add = [&](const std::string& name, BrainFile::Kind kind) {
        BrainFile b{.file = run / name, .kind = kind, .last_run = last_run};
        if (name.starts_with("update_")) b.update = NumberIn(name, 7);
        if (const auto it = scores.find(name); it != scores.end()) {
            b.update = it->second.update;
            b.score = it->second.score;
        }
        out.push_back(std::move(b));
    };
    for (const auto& name : best) add(name, BrainFile::Kind::Best);
    for (size_t i = 0; i < updates.size() && (i == 0 || last_run); ++i) add(updates[i], i ? BrainFile::Kind::Older : BrainFile::Kind::Newest);
    for (const auto& name : before) add(name, BrainFile::Kind::BestBefore);
}

}  // namespace

std::unique_ptr<ScratchFolder> ScratchFolder::Make(const fs::path& in, std::string& out_error) {
    static std::atomic<uint32_t> number{0};
    const auto now = std::chrono::system_clock::now().time_since_epoch().count();
    const fs::path path = in / ("work_" + std::to_string(now) + "_" + std::to_string(number++));
    std::error_code ec;
    fs::create_directories(path, ec);
    if (ec) {
        out_error = "Could not create " + path.string() + ": " + ec.message();
        return nullptr;
    }
    return std::unique_ptr<ScratchFolder>(new ScratchFolder(path));
}

ScratchFolder::~ScratchFolder() {
    std::error_code ec;
    fs::remove_all(path_, ec);
}

std::vector<BrainFile> FindBrains(const fs::path& project_dir) {
    std::vector<fs::path> runs;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(project_dir / "checkpoints", ec)) {
        std::error_code ignored;
        if (entry.is_directory(ignored)) runs.push_back(entry.path());
    }
    std::sort(runs.rbegin(), runs.rend());  // they are named by date
    std::vector<BrainFile> out;
    for (const auto& run : runs) {
        const bool last_run = out.empty();  // a training that never saved anything does not count
        AddRun(run, last_run, out);
    }
    return out;
}

std::string BrainName(const BrainFile& b) {
    std::string out = b.kind == BrainFile::Kind::Best         ? Word("brain.name.best")
                      : b.kind == BrainFile::Kind::Newest     ? Word("brain.name.newest")
                      : b.kind == BrainFile::Kind::BestBefore ? Word("brain.name.best_before")
                                                              : Say("brain.name.update", {{"number", b.update}});
    if (b.last_run) return out;
    std::string date = b.Run().filename().string();  // 2026-12-24_14-05-33
    if (date.size() >= 16 && date[10] == '_') date = date.substr(0, 10) + " " + date.substr(11, 2) + ":" + date.substr(14, 2);
    return out + ", " + date;
}

bool KeepTrainedProject(const ProjectData& p, const fs::path& run, std::string& out_error) {
    std::error_code ec;
    fs::create_directories(run / "trained", ec);
    if (ec) {
        out_error = "Could not create " + (run / "trained").string() + ": " + ec.message();
        return false;
    }
    return WriteProjectFiles(p, run / "trained", out_error);
}

std::optional<ProjectData> TrainedProjectOf(const BrainFile& brain, const std::string& project_dir, const fs::path& trainings) {
    ProjectData out;
    std::string ignored;
    if (ReadProjectFiles(brain.Run() / "trained" / "project.json", out, ignored)) return out;
    const auto t = ReadTraining(TrainingFolder(trainings, project_dir));
    return t && fs::path(t->options.run) == brain.Run() ? TrainedProject(*t, ignored) : std::nullopt;
}

std::optional<BrainNet> NetOfBrain(const BrainFile& brain, const ProjectData& now, const fs::path& trainings, std::string& out_error) {
    BrainNet out;
    if (auto trained = TrainedProjectOf(brain, now.project_dir, trainings)) {
        out.trained = std::move(*trained);
        out.known = true;
    }
    std::optional<ConnectedRobot> connected;
    if (out.known) {
        if (const auto wires = LoadWires(brain.Run(), out.trained); !wires.empty()) connected = ConnectRobot(out.trained, now, wires);
        if (!connected && !(out_error = NetworkMisfit(out.trained, now)).empty()) return std::nullopt;
    } else {
        out.trained = now;
    }
    if (connected) {
        out.robot = std::move(connected->project);
        out.engine_order = std::move(connected->engine_order);
    } else {
        out.robot = now;
    }
    auto net = WriteTorchCode(out.trained, out_error);
    if (!net) {
        out_error += out_error.ends_with('.') ? "" : ".";
        return std::nullopt;
    }
    out.net = std::move(*net);
    return out;
}

std::unique_ptr<Brain> Brain::Start(const fs::path& python, const fs::path& file, const BrainNet& net, uint32_t robots, const fs::path& folder, std::string& out_error) {
    std::unique_ptr<Brain> out(new Brain);
    out->robots_ = std::max(1u, robots);
    out->inputs_ = static_cast<size_t>(net.net.inputs);
    out->actions_.assign(out->robots_ * static_cast<size_t>(net.net.outputs), 0.0f);
    if (net.engine_order.size() == static_cast<size_t>(net.net.outputs)) out->engine_order_ = net.engine_order;
    out->folder_ = ScratchFolder::Make(folder, out_error);
    if (!out->folder_) return nullptr;
    const fs::path& at = out->folder_->Path();
    const json settings = {{"file", Utf8(fs::absolute(file))}, {"robots", out->robots_}, {"compare", !net.known}};
    if (!ReplaceFile(at / "brain.json", settings.dump(2, ' ', false, json::error_handler_t::replace), out_error) ||
        !ReplaceFile(at / "policy.py", net.net.code, out_error) || !ReplaceFile(at / "brain.py", kBrainCode, out_error)) return nullptr;
    out->worker_ = Worker::Start(python, {"-B", at / "brain.py", at}, at / "brain.log", out_error);
    return out->worker_ ? std::move(out) : nullptr;
}

Worker::Got Brain::Ready(double seconds) {
    if (ready_) return Worker::Got::All;
    uint32_t hello = 0;
    const auto got = worker_->Read(&hello, sizeof(hello), seconds);
    if (got == Worker::Got::All && hello != 1) return Worker::Got::Ended;
    ready_ = got == Worker::Got::All;
    return got;
}

bool Brain::Ask(std::span<const float> observations, std::span<const float> fresh) {
    if (fresh.size() != robots_ || observations.size() != robots_ * inputs_) return false;
    message_.assign(fresh.begin(), fresh.end());
    message_.insert(message_.end(), observations.begin(), observations.end());
    return worker_->Write(message_.data(), message_.size() * sizeof(float));
}

Worker::Got Brain::Answer(double seconds) {
    if (engine_order_.empty()) return worker_->Read(actions_.data(), actions_.size() * sizeof(float), seconds);
    answer_.resize(actions_.size());
    const auto got = worker_->Read(answer_.data(), answer_.size() * sizeof(float), seconds);
    if (got != Worker::Got::All) return got;
    const size_t engines = engine_order_.size();
    for (size_t i = 0; i < answer_.size(); ++i) actions_[i / engines * engines + engine_order_[i % engines]] = answer_[i];
    return got;
}

std::string Brain::Error() const {
    std::string text, ignored;
    ReadFile(folder_->Path() / "brain.log", text, ignored);
    const std::string last = LastLine(text);
    return last.empty() ? "The brain stopped without a message." : last;
}

}  // namespace boron::core
