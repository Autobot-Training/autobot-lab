#pragma once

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

struct PythonEnvStatus {
    bool probed = false;
    bool python_found = false;
    bool torch_found = false;
    bool numpy_found = false;
    bool onnx_found = false;
    std::string executable_path;
    std::string version_string;

    std::string SummaryLabel() const;
};

class AppConfigManager {
public:
    AppConfigManager();

    bool Load();
    bool Save() const;

    void RefreshDiskStatus();
    void ProbePythonEnvironment();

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

    const std::string& CustomPythonPath() const noexcept { return custom_python_path_; }
    void SetCustomPythonPath(std::string python_path);

    float ContentBrowserHeight() const noexcept { return content_browser_height_; }
    void SetContentBrowserHeight(float height);

    const std::vector<RecentProjectEntry>& RecentProjects() const noexcept { return recent_projects_; }
    const PythonEnvStatus& PythonStatus() const noexcept { return python_status_; }

private:
    static std::filesystem::path ResolveConfigDir();
    static std::filesystem::path ResolveDefaultProjectsDir();
    static std::string NormalizePathString(const std::filesystem::path& p);

    std::filesystem::path config_dir_;
    std::filesystem::path config_file_path_;
    std::string default_projects_dir_;
    std::string custom_python_path_;
    float content_browser_height_ = 220.0f;
    std::vector<RecentProjectEntry> recent_projects_;
    PythonEnvStatus python_status_;
};

}  // namespace boron::studio
