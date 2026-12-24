#pragma once

#include "core/training.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace boron::studio {

// The trainings of all projects that go on in the background, and those that ended by themselves in the last
// day. For the Project Hub, when no project is open.
class RunningTrainings {
public:
    explicit RunningTrainings(std::filesystem::path root) : root_(std::move(root)) {}

    // Draws nothing when there are none. Returns the folder of the project to watch, or "".
    std::string Render();
    void Refresh();  // Render() does so once a second
    const std::vector<core::Training>& Shown() const noexcept { return shown_; }

private:
    std::filesystem::path root_;
    std::vector<core::Training> shown_;
    std::map<std::filesystem::path, core::TrainingCommand> asked_;
    std::string error_;
    std::chrono::steady_clock::time_point next_refresh_{};
};

}  // namespace boron::studio
