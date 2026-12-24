#pragma once

#include "core/progress.h"
#include "core/training.h"
#include "studio/panels/device_panel.h"
#include "studio/panels/python_panel.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

namespace boron::studio {

class AppConfigManager;
class Editor;

// Train mode: starts, pauses, stops and goes on with the training of the open project. The training itself is
// a program of its own (core/training.h), so this only shows what its folder says.
class TrainPanel {
public:
    explicit TrainPanel(std::filesystem::path trainings) : trainings_(std::move(trainings)) {}

    // Reads the training's folder, twice a second. Call it every frame, before the rest.
    void Update(const Editor& ed);
    void Render(Editor& ed, AppConfigManager& config, DevicePanel& device);

    // With the scene as it is now, saved or not. `go_on` continues from the last checkpoint.
    bool Start(const Editor& ed, AppConfigManager& config, bool go_on);
    void Send(core::TrainingCommand command);
    // Reads the folder at once.
    void Refresh(const Editor& ed);
    const std::optional<core::Training>& Current() const noexcept { return training_; }
    // Whether there are, or soon will be, recordings of its robots to show.
    bool CanWatch() const noexcept { return can_watch_; }
    const core::ProgressReader& Progress() const noexcept { return progress_; }
    const std::string& Error() const noexcept { return error_; }

private:
    using Clock = std::chrono::steady_clock;
    void Running();
    void Last();
    void Numbers();
    void Curves();

    std::filesystem::path trainings_;
    std::optional<core::Training> training_;
    std::string go_on_problem_, error_;
    std::optional<core::TrainingCommand> asked_;  // until the training has done it
    core::ProgressReader progress_;
    bool can_watch_ = false, was_active_ = false;
    Clock::time_point next_refresh_;
    PythonPanel python_;
};

}  // namespace boron::studio
