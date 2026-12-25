#include "studio/watch.h"

#include "core/project_files.h"
#include "core/text.h"

#include <algorithm>

namespace boron::studio {

using core::Say;
using core::Word;

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr double kHoldSeconds = 0.8;                          // at the end of an episode, to see how it ended
constexpr auto kLookEvery = std::chrono::milliseconds(250);   // for a first recording
constexpr auto kAskEvery = std::chrono::seconds(core::kWatchSeconds / 3);

}  // namespace

std::string WatchName(uint32_t id) {
    return id == core::kBestEpisode ? Word("watching.best") : id == core::kWorstEpisode ? Word("watching.worst") : Say("watching.robot", {{"id", id}});
}

bool WatchSession::Open(const core::Training& training) {
    const bool same = training.folder == training_.folder && training.status.started == training_.status.started &&
                      training.options.run == training_.options.run;
    const bool resumed = training.Active() && !training_.Active();
    training_ = training;
    if (resumed) next_ask_ = {};
    if (same) return false;
    error_.clear();
    project_ = {};
    if (core::ReadProjectFiles(training.folder / "project.json", project_, error_)) project_.project_dir = training.options.project_dir;
    project_ = core::WithoutHidden(project_);  // as in the recordings
    start_ = EditPoses(project_);
    next_ask_ = {};
    const size_t count = views_.size();
    std::erase_if(views_, [&](const View& v) { return v.id > training_.options.robots && v.id < core::kWorstEpisode; });
    for (View& v : views_) {
        const uint32_t id = v.id;
        v = {};
        v.id = id;
    }
    SetViews(count);
    return true;
}

void WatchSession::SetViews(size_t count) {
    if (count == views_.size()) return;
    while (views_.size() > count) views_.pop_back();
    const auto shown = [&](uint32_t id) { return std::any_of(views_.begin(), views_.end(), [&](const View& v) { return v.id == id; }); };
    while (views_.size() < count) {
        uint32_t id = 1;
        while (id <= training_.options.robots && shown(id)) ++id;
        if (id > training_.options.robots) id = !shown(core::kBestEpisode) ? core::kBestEpisode : !shown(core::kWorstEpisode) ? core::kWorstEpisode : 1;
        View v;
        v.id = id;
        views_.push_back(std::move(v));
    }
    next_ask_ = {};
}

void WatchSession::Show(size_t view, uint32_t id) {
    if (views_[view].id == id) return;
    views_[view] = {};
    views_[view].id = id;
    next_ask_ = {};
}

void WatchSession::Seek(size_t view, double seconds) {
    View& v = views_[view];
    if (!v.episode) return;
    v.at = std::clamp(seconds, 0.0, v.episode->Seconds());
    v.held = 0;
}

void WatchSession::AskForRecordings() {
    const auto now = Clock::now();
    if (training_.folder.empty() || !training_.Active() || now < next_ask_) return;  // without a folder, nothing was opened yet
    next_ask_ = now + kAskEvery;
    std::vector<uint32_t> ids;
    for (const View& v : views_) ids.push_back(v.id);
    std::string ignored;  // the next one may work
    core::WatchRobots(training_.folder, ids, ignored);
}

void WatchSession::Load(View& view) const {
    const fs::path file = core::RecordingFile(training_.folder, view.id);
    std::error_code ec;
    const auto written = fs::last_write_time(file, ec);
    if (ec || (view.episode && written == view.written)) return;
    core::Episode e;
    std::string ignored;
    if (!core::LoadEpisode(file, e, ignored) || e.parts != project_.parts.size() ||
        std::any_of(e.objects.begin(), e.objects.end(), [&](uint32_t i) { return i >= project_.obstacles.size(); })) return;
    view.episode = std::move(e);
    view.written = written;
}

void WatchSession::Advance(double real_seconds) {
    if (!error_.empty()) return;
    AskForRecordings();
    real_seconds = std::clamp(real_seconds, 0.0, 0.1);
    for (View& v : views_) {
        if (!v.episode) {
            if (Clock::now() < v.next_look) continue;
            v.next_look = Clock::now() + kLookEvery;
            Load(v);
            continue;
        }
        if (!playing) continue;
        const double end = v.episode->Seconds();
        if (v.at < end) {
            v.at = std::min(end, v.at + real_seconds * static_cast<double>(speed));
        } else if ((v.held += real_seconds) >= kHoldSeconds) {
            Load(v);  // or the same one again
            v.at = v.held = 0;
        }
    }
}

ScenePoses WatchSession::Poses(size_t view) const {
    ScenePoses out = start_;
    const View& v = views_[view];
    if (!v.episode) return out;
    for (size_t i = 0; i < out.parts.size(); ++i) out.parts[i] = v.episode->PoseAt(v.at, i);
    for (size_t i = 0; i < v.episode->objects.size(); ++i) out.obstacles[v.episode->objects[i]] = v.episode->PoseAt(v.at, v.episode->parts + i);
    return out;
}

}  // namespace boron::studio
