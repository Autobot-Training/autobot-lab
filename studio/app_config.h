#pragma once

#include "studio/python_setup.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace boron::studio {

// How a project looked when it was last open. Kept on this computer rather than in the project, so that
// looking around never counts as a change and is not shared in packages.
struct ProjectView {
    std::array<float, 3> camera_target = {0, 0, 0};
    float camera_yaw = 0, camera_pitch = 0, camera_distance = 0;
    std::string selected;
    std::vector<std::string> collapsed;  // Hierarchy rows
    std::vector<std::string> locked;     // likewise
    bool blueprint = false;              // the open tab: NN Blueprint or 3D Viewport
    bool icons = true;                   // of engines and sensors, in the 3D view
    bool settings = false;               // the Inspector's tab: Settings or Details

    bool operator==(const ProjectView&) const = default;
};

struct RecentProjectEntry {
    std::string name;
    std::string project_dir;
    std::string bot_summary;
    std::string template_id = "empty_arena";
    std::string rl_algo = "PPO";
    uint32_t parallel_forks = 8;
    bool is_imported = false;
    int64_t last_opened_unix = 0;
    bool exists_on_disk = true;
    std::optional<ProjectView> view;

    std::string RelativeTimeLabel() const;
};

class AppConfigManager {
public:
    AppConfigManager();

    bool Load();
    bool Save() const;

    void RefreshDiskStatus();

    void TouchRecentProject(
        const std::string& name,
        const std::string& project_dir,
        const std::string& bot_summary,
        const std::string& template_id = "empty_arena",
        uint32_t parallel_forks = 8,
        bool is_imported = false,
        const std::string& rl_algo = "PPO");

    void RenameRecentProject(const std::string& project_dir, const std::string& name);
    // Only for projects in the recent list.
    void SetProjectView(const std::string& project_dir, ProjectView view);
    std::optional<ProjectView> ViewOf(const std::string& project_dir) const;
    void RemoveRecentProject(const std::string& project_dir);
    size_t PruneMissingRecentProjects();

    std::filesystem::path TrainingsDir() const { return config_dir_ / "trainings"; }
    const std::filesystem::path& ConfigFilePath() const noexcept { return config_file_path_; }
    const std::string& DefaultProjectsDir() const noexcept { return default_projects_dir_; }
    void SetDefaultProjectsDir(std::string dir);

    PythonSetup& Python() noexcept { return python_; }
    // Keeps the choice when Boron's own copy has just been set up. Call it every frame.
    void UpdatePython();
    bool RemoveOwnPython();
    void ChoosePython(const std::string& path);
    // Remembers a place the search does not know, and uses it when asked to.
    void AddPython(const std::string& path, bool choose);

    float ContentBrowserHeight() const noexcept { return content_browser_height_; }
    void SetContentBrowserHeight(float height);

    // Seconds between two safety copies of unsaved changes, 0 = off.
    static constexpr std::array<int, 4> kAutosaveChoices = {0, 30, 60, 300};
    int AutosaveSeconds() const noexcept { return autosave_seconds_; }
    void SetAutosaveSeconds(int seconds);
    std::filesystem::path RecoveryDir() const { return config_dir_ / "recovery"; }

    int TrainViews() const noexcept { return train_views_; }  // robots on screen in Train Mode: 1, 2, 4 or 8
    void SetTrainViews(int count);

    const std::vector<RecentProjectEntry>& RecentProjects() const noexcept { return recent_projects_; }

private:
    static std::filesystem::path ResolveConfigDir();
    std::filesystem::path OwnPythonDir() const;
    static std::filesystem::path ResolveDefaultProjectsDir();
    static std::string NormalizePathString(const std::filesystem::path& p);

    std::filesystem::path config_dir_;
    std::filesystem::path config_file_path_;
    std::string default_projects_dir_;
    float content_browser_height_ = 220.0f;
    int train_views_ = 4;
    int autosave_seconds_ = 60;
    std::vector<RecentProjectEntry> recent_projects_;
    PythonSetup python_;
};

}  // namespace boron::studio
