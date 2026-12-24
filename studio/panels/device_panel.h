#pragma once

#include "core/device.h"
#include "core/speed_test.h"
#include "core/training_check.h"

#include <chrono>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace boron::studio {

class Editor;

// Shows check results, or that everything is fine when there are none.
void ShowNotes(std::span<const core::CheckNote> notes, std::string_view all_good);

// What this computer has, how fast it runs the user's robot, and what speaks against training here.
class DevicePanel {
public:
    explicit DevicePanel(std::filesystem::path trainings) : trainings_(std::move(trainings)) {}

    void Render(Editor& ed);
    std::vector<core::CheckNote> Check(const Editor& ed);
    // The rows of the card, as label and value.
    std::vector<std::pair<std::string, std::string>> Rows(const Editor& ed);
    void CheckAgain() noexcept { next_refresh_ = {}; }  // now instead of in a few seconds
    core::SpeedTester& Tester() noexcept { return tester_; }

private:
    using Clock = std::chrono::steady_clock;
    void Refresh(const Editor& ed);

    std::filesystem::path trainings_;
    core::SpeedTester tester_;
    core::DeviceInfo device_;
    bool already_training_ = false;
    uint32_t other_trainings_ = 0;
    Clock::time_point next_refresh_;
    std::string early_crash_, network_problem_;
    bool has_dropout_ = false;
    uint64_t crash_revision_ = 0;  // the edit it belongs to
    uint64_t scene_ = 0, scene_revision_ = 0;  // fingerprint of the project, and the edit it belongs to
};

}  // namespace boron::studio
