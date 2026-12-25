#pragma once

#include "core/success_test.h"
#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/panels/connect_brain_panel.h"
#include "studio/preview.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace boron::studio {

// The trained brains of the open project, one of them chosen. Shared by Preview and the export.
class BrainChoice {
public:
    // Looks at the project's folder again, every two seconds or `now`.
    void Refresh(const core::ProjectData& p, bool now = false);
    const std::vector<core::BrainFile>& All() const noexcept { return brains_; }
    const core::BrainFile* Chosen() const;
    void Choose(size_t index);
    // A list to choose from. True when it changed.
    bool Select(const char* id);
    // Whether the chosen one can drive the robot as it is now. Null with a `problem`, which is empty without a brain.
    const core::BrainNet* Net(const Editor& ed, const std::filesystem::path& trainings);
    const std::string& Problem() const noexcept { return problem_; }
    // Whether it is known what the chosen one learned with, so that it can be connected by hand. After Net().
    bool CanConnect() const noexcept { return can_connect_; }
    // Opens the window to connect the chosen one.
    void Connect(const Editor& ed, const std::filesystem::path& trainings, ConnectBrainPanel& panel) const;
    void Recheck() { checked_.clear(); }  // after it was connected

private:
    std::vector<core::BrainFile> brains_;
    std::filesystem::path chosen_;        // empty = the first one
    core::BrainFile::Kind kind_ = core::BrainFile::Kind::Best;  // "Newest" stays the newest one
    std::filesystem::path project_, checked_;
    uint64_t revision_ = 0;
    std::optional<core::BrainNet> net_;
    std::string problem_;
    bool can_connect_ = false;
    std::filesystem::file_time_type wires_time_{};  // of the connections, which the other list may have changed
    std::chrono::steady_clock::time_point next_{};
};

// Who drives in Preview, the user or a trained brain, and the success test of that brain.
class BrainPanel {
public:
    // Every frame of Preview, before the session moves on.
    void Update(const Editor& ed, PreviewSession& session, AppConfigManager& config);
    void Render(Editor& ed, PreviewSession& session, AppConfigManager& config);
    void Leave() { test_.Cancel(); }      // Preview was left

    void LetBrainDrive(bool on) { want_brain_ = on; error_.clear(); }
    bool WantsBrain() const noexcept { return want_brain_; }
    BrainChoice& Choice() noexcept { return choice_; }
    void StartTest(const Editor& ed, AppConfigManager& config);
    const core::SuccessTester& Test() const noexcept { return test_; }
    const std::string& Error() const noexcept { return error_; }
    ConnectBrainPanel& Connections() noexcept { return connect_; }

private:
    void Results(const core::SuccessResult& r);

    BrainChoice choice_;
    ConnectBrainPanel connect_;
    bool want_brain_ = false;
    std::string error_;                   // why the brain stopped; it is not started again until the user says so
    core::SuccessTester test_;
    std::filesystem::path tested_;
    uint64_t tested_revision_ = 0;
};

}  // namespace boron::studio
