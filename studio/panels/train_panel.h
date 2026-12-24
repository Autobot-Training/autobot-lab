#pragma once

#include "core/progress.h"
#include "core/training.h"
#include "studio/panels/device_panel.h"
#include "studio/panels/python_panel.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace boron::studio {

class AppConfigManager;
class Editor;

// With what a training starts.
enum class TrainStart : uint8_t {
    Scratch,   // a new brain and the open project
    GoOn,      // the brain so far and the open project
    AsBefore,  // the brain so far and the project it trained with
};

// Train mode: starts, pauses, stops and goes on with the training of the open project. The training itself is
// a program of its own (core/training.h), so this only shows what its folder says.
class TrainPanel {
public:
    // `trainer` is the program that trains. Empty = the one beside the studio.
    explicit TrainPanel(std::filesystem::path trainings, std::filesystem::path trainer = {}) : trainings_(std::move(trainings)), trainer_(std::move(trainer)) {}

    // Reads the training's folder, twice a second. Call it every frame, before the rest.
    void Update(const Editor& ed);
    void Render(Editor& ed, AppConfigManager& config, DevicePanel& device);

    // The open project counts as it is now, saved or not.
    bool Start(const Editor& ed, AppConfigManager& config, TrainStart how);
    void Send(core::TrainingCommand command);
    // Reads the folder at once.
    void Refresh(const Editor& ed);
    const std::optional<core::Training>& Current() const noexcept { return training_; }
    // Whether there are, or soon will be, recordings of its robots to show.
    bool CanWatch() const noexcept { return can_watch_; }
    const core::ProgressReader& Progress() const noexcept { return progress_; }
    // About going on with the last training.
    const core::GoOnCheck& GoOn() const noexcept { return go_on_; }
    const std::string& Error() const noexcept { return error_; }

private:
    using Clock = std::chrono::steady_clock;
    void StartButtons(const Editor& ed, AppConfigManager& config, bool blocked, bool ready);
    void Running();
    void Last();
    void Numbers();
    void Curves();

    std::filesystem::path trainings_, trainer_;
    std::optional<core::Training> training_;
    std::optional<core::ProjectData> trained_;  // of the last training, read once
    core::GoOnCheck go_on_;
    std::string error_;
    std::optional<core::TrainingCommand> asked_;  // until the training has done it
    core::ProgressReader progress_;
    bool can_watch_ = false, was_active_ = false;
    Clock::time_point next_refresh_;
    PythonPanel python_;
};

}  // namespace boron::studio
