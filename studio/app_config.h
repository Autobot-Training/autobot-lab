#pragma once

#include "studio/python_setup.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace boron::studio {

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
    void RemoveRecentProject(const std::string& project_dir);
    size_t PruneMissingRecentProjects();

    std::filesystem::path TrainingsDir() const { return config_dir_ / "trainings"; }
    const std::filesystem::path& ConfigFilePath() const noexcept { return config_file_path_; }
    const std::string& DefaultProjectsDir() const noexcept { return default_projects_dir_; }
    void SetDefaultProjectsDir(std::string dir);

    PythonSetup& Python() noexcept { return python_; }
    void ChoosePython(const std::string& path);
    // Remembers a place the search does not know, and uses it when asked to.
    void AddPython(const std::string& path, bool choose);

    float ContentBrowserHeight() const noexcept { return content_browser_height_; }
    void SetContentBrowserHeight(float height);

    const std::vector<RecentProjectEntry>& RecentProjects() const noexcept { return recent_projects_; }

private:
    static std::filesystem::path ResolveConfigDir();
    static std::filesystem::path ResolveDefaultProjectsDir();
    static std::string NormalizePathString(const std::filesystem::path& p);

    std::filesystem::path config_dir_;
    std::filesystem::path config_file_path_;
    std::string default_projects_dir_;
    float content_browser_height_ = 220.0f;
    std::vector<RecentProjectEntry> recent_projects_;
    PythonSetup python_;
};

}  // namespace boron::studio
