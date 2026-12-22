#include "studio/app_config.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace autobot::studio {

namespace {

int64_t CurrentUnixSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

#if defined(AUTOBOT_PLATFORM_WINDOWS)
FILE* OpenPipeRead(const std::string& cmd) { return _popen(cmd.c_str(), "r"); }
int ClosePipe(FILE* pipe) { return _pclose(pipe); }
#else
FILE* OpenPipeRead(const std::string& cmd) { return popen(cmd.c_str(), "r"); }
int ClosePipe(FILE* pipe) { return pclose(pipe); }
#endif

bool ProbeSinglePythonExecutable(const std::string& candidate, PythonEnvStatus& out_status) {
    if (candidate.empty()) {
        return false;
    }

    // Fast metadata-only spec check (<25ms; avoids heavy torch C++ shared-lib import during UI startup)
    const std::string py_code =
        "import sys, importlib.util; "
        "t = int(importlib.util.find_spec('torch') is not None); "
        "n = int(importlib.util.find_spec('numpy') is not None); "
        "o = int(importlib.util.find_spec('onnx') is not None); "
        "print(f'{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}|{t}|{n}|{o}|' + sys.executable)";

#if defined(AUTOBOT_PLATFORM_WINDOWS)
    const std::string full_cmd = "\"" + candidate + "\" -c \"" + py_code + "\" 2>NUL";
#else
    const std::string full_cmd = "\"" + candidate + "\" -c \"" + py_code + "\" 2>/dev/null";
#endif

    FILE* pipe = OpenPipeRead(full_cmd);
    if (!pipe) {
        return false;
    }

    std::array<char, 512> buf{};
    std::string output;
    while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        output += buf.data();
    }
    const int exit_code = ClosePipe(pipe);
    if (exit_code != 0 || output.empty()) {
        return false;
    }

    while (!output.empty() && (output.back() == '\n' || output.back() == '\r')) {
        output.pop_back();
    }

    const size_t p1 = output.find('|');
    const size_t p2 = (p1 == std::string::npos) ? std::string::npos : output.find('|', p1 + 1);
    const size_t p3 = (p2 == std::string::npos) ? std::string::npos : output.find('|', p2 + 1);
    const size_t p4 = (p3 == std::string::npos) ? std::string::npos : output.find('|', p3 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos ||
        p3 == std::string::npos || p4 == std::string::npos) {
        return false;
    }

    out_status.probed = true;
    out_status.python_found = true;
    out_status.version_string = output.substr(0, p1);
    out_status.torch_found = (output.substr(p1 + 1, p2 - p1 - 1) == "1");
    out_status.numpy_found = (output.substr(p2 + 1, p3 - p2 - 1) == "1");
    out_status.onnx_found = (output.substr(p3 + 1, p4 - p3 - 1) == "1");
    out_status.executable_path = output.substr(p4 + 1);
    return true;
}

}  // namespace

std::string RecentProjectEntry::RelativeTimeLabel() const {
    if (last_opened_unix <= 0) {
        return "Unknown";
    }
    const int64_t diff = std::max<int64_t>(0, CurrentUnixSeconds() - last_opened_unix);
    if (diff < 60) {
        return "Just now";
    }
    if (diff < 3600) {
        const int64_t mins = diff / 60;
        return std::to_string(mins) + (mins == 1 ? " min ago" : " mins ago");
    }
    if (diff < 86400) {
        const int64_t hrs = diff / 3600;
        return std::to_string(hrs) + (hrs == 1 ? " hour ago" : " hours ago");
    }
    const int64_t days = diff / 86400;
    if (days == 1) {
        return "Yesterday";
    }
    return std::to_string(days) + " days ago";
}

std::string PythonEnvStatus::SummaryLabel() const {
    if (!probed) {
        return "Python Env: Not checked";
    }
    if (!python_found) {
        return "Python 3 not found (configure interpreter in Python & Env)";
    }
    std::string label = "Python " + version_string;
    if (torch_found) {
        label += " + PyTorch Ready";
    } else {
        label += " (PyTorch missing — pip install torch)";
    }
    if (onnx_found) {
        label += " + ONNX";
    }
    return label;
}

AppConfigManager::AppConfigManager()
    : config_dir_(ResolveConfigDir()),
      config_file_path_(config_dir_ / "recent_projects.json"),
      default_projects_dir_(ResolveDefaultProjectsDir().string()) {}

std::filesystem::path AppConfigManager::ResolveConfigDir() {
    if (const char* override_dir = std::getenv("AUTOBOT_CONFIG_DIR");
        override_dir && override_dir[0] != '\0') {
        return std::filesystem::path(override_dir);
    }

    if (char* sdl_pref = SDL_GetPrefPath("AutobotLab", "AutobotLab")) {
        std::filesystem::path p(sdl_pref);
        SDL_free(sdl_pref);
        return p;
    }

#if defined(AUTOBOT_PLATFORM_WINDOWS)
    if (const char* appdata = std::getenv("APPDATA")) {
        return std::filesystem::path(appdata) / "AutobotLab";
    }
#elif defined(AUTOBOT_PLATFORM_MACOS)
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / "Library" / "Application Support" / "AutobotLab";
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "autobot-lab";
    }
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / ".config" / "autobot-lab";
    }
#endif
    return std::filesystem::current_path() / ".autobot_config";
}

std::filesystem::path AppConfigManager::ResolveDefaultProjectsDir() {
#if defined(AUTOBOT_PLATFORM_WINDOWS)
    if (const char* userprofile = std::getenv("USERPROFILE")) {
        return std::filesystem::path(userprofile) / "AutobotLabProjects";
    }
#else
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / "AutobotLabProjects";
    }
#endif
    return std::filesystem::current_path() / "AutobotLabProjects";
}

std::string AppConfigManager::NormalizePathString(const std::filesystem::path& p) {
    std::error_code ec;
    if (std::filesystem::exists(p, ec) && !ec) {
        const auto canon = std::filesystem::weakly_canonical(p, ec);
        if (!ec) {
            return canon.string();
        }
    }
    return p.lexically_normal().string();
}

bool AppConfigManager::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(config_file_path_, ec) || ec) {
        return false;
    }

    std::ifstream in(config_file_path_);
    if (!in.is_open()) {
        return false;
    }

    nlohmann::json j;
    try {
        in >> j;
    } catch (...) {
        return false;
    }

    if (j.contains("default_projects_dir") && j["default_projects_dir"].is_string()) {
        const std::string dir = j["default_projects_dir"].get<std::string>();
        if (!dir.empty()) {
            default_projects_dir_ = dir;
        }
    }

    if (j.contains("custom_python_path") && j["custom_python_path"].is_string()) {
        custom_python_path_ = j["custom_python_path"].get<std::string>();
    }

    if (j.contains("content_browser_height") && j["content_browser_height"].is_number()) {
        content_browser_height_ = std::clamp(j["content_browser_height"].get<float>(), 50.0f, 4000.0f);
    }

    recent_projects_.clear();
    if (j.contains("recent_projects") && j["recent_projects"].is_array()) {
        for (const auto& item : j["recent_projects"]) {
            if (!item.is_object()) {
                continue;
            }
            RecentProjectEntry entry;
            entry.name = item.value("name", "Untitled Bot");
            entry.project_dir = item.value("project_dir", "");
            entry.bot_summary = item.value("bot_summary", "1 Scene • Motor-Agnostic Rig");
            entry.template_id = item.value("template_id", "empty_arena");
            entry.rl_algo = item.value("rl_algo", "PPO");
            entry.parallel_forks = item.value("parallel_forks", 8u);
            entry.is_imported = item.value("is_imported", false);
            entry.last_opened_unix = item.value("last_opened_unix", int64_t{0});
            if (!entry.project_dir.empty()) {
                recent_projects_.push_back(std::move(entry));
            }
        }
    }

    RefreshDiskStatus();
    return true;
}

bool AppConfigManager::Save() const {
    std::error_code ec;
    std::filesystem::create_directories(config_dir_, ec);

    nlohmann::json j;
    j["version"] = 1;
    j["default_projects_dir"] = default_projects_dir_;
    j["custom_python_path"] = custom_python_path_;
    j["content_browser_height"] = content_browser_height_;

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& item : recent_projects_) {
        arr.push_back({
            {"name", item.name},
            {"project_dir", item.project_dir},
            {"bot_summary", item.bot_summary},
            {"template_id", item.template_id},
            {"rl_algo", item.rl_algo},
            {"parallel_forks", item.parallel_forks},
            {"is_imported", item.is_imported},
            {"last_opened_unix", item.last_opened_unix},
        });
    }
    j["recent_projects"] = std::move(arr);

    std::ofstream out(config_file_path_, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << j.dump(2) << "\n";
    return out.good();
}

void AppConfigManager::RefreshDiskStatus() {
    std::error_code ec;
    for (auto& entry : recent_projects_) {
        const std::filesystem::path dir(entry.project_dir);
        entry.exists_on_disk =
            std::filesystem::is_directory(dir, ec) && !ec &&
            std::filesystem::exists(dir / "project.json", ec) && !ec;
    }
}

void AppConfigManager::ProbePythonEnvironment() {
    python_status_ = PythonEnvStatus{};
    python_status_.probed = true;

    std::vector<std::string> candidates;
    if (!custom_python_path_.empty()) {
        candidates.push_back(custom_python_path_);
    }

    std::error_code ec;
#if defined(AUTOBOT_PLATFORM_WINDOWS)
    const auto local_venv = std::filesystem::current_path(ec) / ".venv" / "Scripts" / "python.exe";
#else
    const auto local_venv = std::filesystem::current_path(ec) / ".venv" / "bin" / "python3";
#endif
    if (!ec && std::filesystem::exists(local_venv, ec)) {
        candidates.push_back(local_venv.string());
    }

    if (const char* venv = std::getenv("VIRTUAL_ENV"); venv && venv[0] != '\0') {
#if defined(AUTOBOT_PLATFORM_WINDOWS)
        candidates.push_back((std::filesystem::path(venv) / "Scripts" / "python.exe").string());
#else
        candidates.push_back((std::filesystem::path(venv) / "bin" / "python3").string());
#endif
    }

    if (const char* conda = std::getenv("CONDA_PREFIX"); conda && conda[0] != '\0') {
#if defined(AUTOBOT_PLATFORM_WINDOWS)
        candidates.push_back((std::filesystem::path(conda) / "python.exe").string());
#else
        candidates.push_back((std::filesystem::path(conda) / "bin" / "python3").string());
#endif
    }

#if defined(AUTOBOT_PLATFORM_MACOS)
    candidates.emplace_back("/opt/homebrew/bin/python3");
    candidates.emplace_back("/usr/local/bin/python3");
    candidates.emplace_back("python3");
#elif defined(AUTOBOT_PLATFORM_WINDOWS)
    candidates.emplace_back("python");
    candidates.emplace_back("python3");
#else
    candidates.emplace_back("/usr/bin/python3");
    candidates.emplace_back("python3");
#endif

    // Prefer an interpreter that already has PyTorch installed; otherwise keep first working Python 3
    PythonEnvStatus first_valid_python{};
    for (const auto& candidate : candidates) {
        PythonEnvStatus probe{};
        if (ProbeSinglePythonExecutable(candidate, probe)) {
            if (probe.torch_found) {
                python_status_ = std::move(probe);
                return;
            }
            if (!first_valid_python.python_found) {
                first_valid_python = std::move(probe);
            }
        }
    }

    if (first_valid_python.python_found) {
        python_status_ = std::move(first_valid_python);
    }
}

void AppConfigManager::TouchRecentProject(
    const std::string& name,
    const std::string& project_dir,
    const std::string& bot_summary,
    const std::string& template_id,
    uint32_t parallel_forks,
    bool is_imported,
    const std::string& rl_algo) {
    const std::string norm_dir = NormalizePathString(std::filesystem::path(project_dir));

    bool preserved_imported = is_imported;
    for (const auto& existing : recent_projects_) {
        if (NormalizePathString(std::filesystem::path(existing.project_dir)) == norm_dir) {
            preserved_imported = preserved_imported || existing.is_imported;
        }
    }

    recent_projects_.erase(
        std::remove_if(
            recent_projects_.begin(),
            recent_projects_.end(),
            [&](const RecentProjectEntry& e) {
                return NormalizePathString(std::filesystem::path(e.project_dir)) == norm_dir;
            }),
        recent_projects_.end());

    RecentProjectEntry entry;
    entry.name = name;
    entry.project_dir = norm_dir;
    entry.bot_summary = bot_summary;
    entry.template_id = template_id;
    entry.rl_algo = rl_algo;
    entry.parallel_forks = std::max(1u, parallel_forks);
    entry.is_imported = preserved_imported;
    entry.last_opened_unix = CurrentUnixSeconds();
    entry.exists_on_disk = true;

    recent_projects_.insert(recent_projects_.begin(), std::move(entry));
    if (recent_projects_.size() > 30) {
        recent_projects_.resize(30);
    }

    RefreshDiskStatus();
    Save();
}

void AppConfigManager::RenameRecentProject(const std::string& project_dir, const std::string& name) {
    const std::string norm_dir = NormalizePathString(std::filesystem::path(project_dir));
    for (auto& e : recent_projects_) {
        if (NormalizePathString(std::filesystem::path(e.project_dir)) == norm_dir) e.name = name;
    }
    Save();
}

void AppConfigManager::RemoveRecentProject(const std::string& project_dir) {
    const std::string norm_dir = NormalizePathString(std::filesystem::path(project_dir));
    recent_projects_.erase(
        std::remove_if(
            recent_projects_.begin(),
            recent_projects_.end(),
            [&](const RecentProjectEntry& e) {
                return e.project_dir == project_dir ||
                       NormalizePathString(std::filesystem::path(e.project_dir)) == norm_dir;
            }),
        recent_projects_.end());
    Save();
}

size_t AppConfigManager::PruneMissingRecentProjects() {
    RefreshDiskStatus();
    const size_t before = recent_projects_.size();
    recent_projects_.erase(
        std::remove_if(
            recent_projects_.begin(),
            recent_projects_.end(),
            [](const RecentProjectEntry& e) { return !e.exists_on_disk; }),
        recent_projects_.end());
    const size_t removed = before - recent_projects_.size();
    if (removed > 0) {
        Save();
    }
    return removed;
}

void AppConfigManager::SetDefaultProjectsDir(std::string dir) {
    default_projects_dir_ = std::move(dir);
    Save();
}

void AppConfigManager::SetContentBrowserHeight(float height) {
    if (height == content_browser_height_) return;
    content_browser_height_ = height;
    Save();
}

void AppConfigManager::SetCustomPythonPath(std::string python_path) {
    custom_python_path_ = std::move(python_path);
    ProbePythonEnvironment();
    Save();
}

}  // namespace autobot::studio
