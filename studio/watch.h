#pragma once

#include "core/episode.h"
#include "core/training.h"
#include "studio/view/viewport.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace boron::studio {

// What to call something that can be watched: "Robot 3", "Best Lately".
std::string WatchName(uint32_t id);

// Plays recordings of a training, several robots side by side. A training runs far faster than real time, so
// each view shows a finished episode at a speed one can follow, then the newest one of the same robot.
class WatchSession {
public:
    // Keeps to this training. Another one, or the same started again, starts over and returns true.
    bool Open(const core::Training& training);
    void SetViews(size_t count);           // new ones show the next robots that nobody watches
    size_t Views() const noexcept { return views_.size(); }
    void Show(size_t view, uint32_t id);   // a robot's ID, kBestEpisode or kWorstEpisode

    // Moves on by `real_seconds` and asks the training for what it needs.
    void Advance(double real_seconds);

    struct View {
        uint32_t id = 1;
        std::optional<core::Episode> episode;  // none until the first one is recorded
        double at = 0;                         // simulated seconds since its start
    private:
        friend class WatchSession;
        double held = 0;                       // real seconds at its end
        std::filesystem::file_time_type written{};
        std::chrono::steady_clock::time_point next_look{};
    };
    const View& At(size_t view) const { return views_[view]; }
    void Seek(size_t view, double seconds);

    // The scene as it was when the training started. The open project may have changed since.
    const core::ProjectData& Project() const noexcept { return project_; }
    const std::string& Error() const noexcept { return error_; }  // why it cannot be shown
    ScenePoses Poses(size_t view) const;
    const ScenePoses& StartPoses() const noexcept { return start_; }

    bool playing = true;
    float speed = 1.0f;

private:
    void Load(View& view) const;
    void AskForRecordings();

    core::Training training_;
    core::ProjectData project_;
    ScenePoses start_;
    std::string error_;
    std::vector<View> views_;
    std::chrono::steady_clock::time_point next_ask_{};
};

}  // namespace boron::studio
