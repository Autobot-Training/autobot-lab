#include "core/learner.h"

#include "core/file_io.h"
#include "learner_data.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>

namespace boron::core {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string Utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

}  // namespace

std::unique_ptr<Learner> Learner::Start(const fs::path& python, const fs::path& folder, const Setup& setup, size_t actions, std::string& out_error) {
    const TrainerSettings& t = setup.trainer;
    const json settings = {
        {"optimizer", t.optimizer}, {"batch_size", std::max(1u, t.batch_size)}, {"mini_batch", std::max(1u, t.mini_batch)}, {"epochs", std::max(1u, t.epochs)},
        {"learning_rate", t.learning_rate}, {"gamma", t.gamma}, {"gae_lambda", t.gae_lambda}, {"clip_eps", t.clip_eps}, {"value_coef", t.value_coef},
        {"entropy_coef", t.entropy_coef}, {"checkpoint_every", t.checkpoint_every}, {"robots", setup.robots}, {"threads", setup.threads},
        {"rules", setup.rules}, {"seed", setup.seed}, {"run", Utf8(setup.run)}, {"resume", Utf8(setup.resume)}};
    if (!ReplaceFile(folder / "learner.json", settings.dump(2, ' ', false, json::error_handler_t::replace), out_error) ||
        !ReplaceFile(folder / "learner.py", kLearnerCode, out_error)) return nullptr;
    std::unique_ptr<Learner> out(new Learner);
    out->log_ = folder / "learner.log";
    out->expected_ = setup.robots * actions;
    out->worker_ = Worker::Start(python, {"-B", folder / "learner.py", folder}, out->log_, out_error);
    return out->worker_ ? std::move(out) : nullptr;
}

Learner::~Learner() = default;

bool Learner::Send(Command command, const RobotPool& pool) {
    const auto sum = pool.Sum();
    const auto what = static_cast<int32_t>(command);
    const auto episodes = static_cast<int64_t>(sum.episodes);
    char head[28];
    std::memcpy(head, &what, 4);
    std::memcpy(head + 4, &episodes, 8);
    std::memcpy(head + 12, &sum.recent_score, 8);
    std::memcpy(head + 20, &sum.recent_goals, 8);
    if (!worker_->Write(head, sizeof(head))) return false;
    if (command != Command::Moved) return true;
    message_.clear();
    for (const auto& r : pool.Results()) message_.push_back(r.reward);
    for (const auto& r : pool.Results()) message_.push_back(!r.ended ? 0.0f : r.end == EpisodeEnd::TimeUp ? 2.0f : 1.0f);
    message_.insert(message_.end(), pool.Observations().begin(), pool.Observations().end());
    message_.insert(message_.end(), pool.LastObservations().begin(), pool.LastObservations().end());
    return worker_->Write(message_.data(), message_.size() * sizeof(float));
}

Worker::Got Learner::Receive(double seconds, json& info) {
    if (!in_message_) {
        if (const auto got = worker_->Read(header_, sizeof(header_), seconds); got != Worker::Got::All) return got;
        if (header_[0] > (1 << 20) || (header_[1] != 0 && header_[1] != expected_)) return Worker::Got::Ended;  // not a message of ours
        in_message_ = true;
    }
    std::string bytes(header_[0] + header_[1] * sizeof(float), '\0');
    if (const auto got = worker_->Read(bytes.data(), bytes.size(), seconds); got != Worker::Got::All) return got;
    in_message_ = false;
    info = header_[0] ? json::parse(bytes.begin(), bytes.begin() + header_[0], nullptr, false) : json::object();
    if (!info.is_object()) info = json::object();
    actions_.resize(header_[1]);
    std::memcpy(actions_.data(), bytes.data() + header_[0], header_[1] * sizeof(float));
    return Worker::Got::All;
}

std::string Learner::Error() const {
    std::string text, ignored;
    ReadFile(log_, text, ignored);
    const std::string last = LastLine(text);
    return last.empty() ? "The learning ended without a message." : last;
}

fs::path NewestCheckpoint(const fs::path& run) {
    fs::path newest;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(run, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("update_") && name.ends_with(".pt") && (newest.empty() || name > newest.filename().string())) newest = entry.path();
    }
    return newest;
}

}  // namespace boron::core
