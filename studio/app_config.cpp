#include "studio/app_config.h"

#include "core/text.h"

#include <cmath>
#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace boron::studio {

namespace {

int64_t CurrentUnixSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

}  // namespace

std::string RecentProjectEntry::RelativeTimeLabel() const {
    if (last_opened_unix <= 0) {
        return core::Word("time.unknown");
    }
    const int64_t diff = std::max<int64_t>(0, CurrentUnixSeconds() - last_opened_unix);
    if (diff < 60) {
        return core::Word("time.just_now");
    }
    if (diff < 3600) {
        const int64_t mins = diff / 60;
        return core::Say("time.minutes_ago", {{"count", mins}});
    }
    if (diff < 86400) {
        const int64_t hrs = diff / 3600;
        return core::Say("time.hours_ago", {{"count", hrs}});
    }
    const int64_t days = diff / 86400;
    if (days == 1) {
        return core::Word("time.yesterday");
    }
    return core::Say("time.days_ago", {{"count", days}});
}

namespace {

nlohmann::json ViewToJson(const ProjectView& v) {
    return {{"camera", {v.camera_target[0], v.camera_target[1], v.camera_target[2], v.camera_yaw, v.camera_pitch, v.camera_distance}},
            {"selected", v.selected}, {"collapsed", v.collapsed}, {"locked", v.locked}, {"blueprint", v.blueprint}, {"icons", v.icons}, {"settings", v.settings}};
}

// Nothing when it is damaged. The project then opens as if for the first time.
std::optional<ProjectView> ViewFromJson(const nlohmann::json& j) {
    try {
        const auto camera = j.at("camera").get<std::array<float, 6>>();
        for (const float f : camera) if (!std::isfinite(f)) return std::nullopt;
        if (camera[5] <= 0) return std::nullopt;
        ProjectView v;
        std::copy_n(camera.begin(), 3, v.camera_target.begin());
        v.camera_yaw = camera[3];
        v.camera_pitch = std::clamp(camera[4], -1.5f, 1.5f);
        v.camera_distance = std::clamp(camera[5], 0.2f, 800.0f);
        v.selected = j.at("selected").get<std::string>();
        v.collapsed = j.at("collapsed").get<std::vector<std::string>>();
        v.locked = j.value("locked", std::vector<std::string>());  // not in older files
        v.blueprint = j.at("blueprint").get<bool>();
        v.icons = j.value("icons", true);  // likewise
        v.settings = j.at("settings").get<bool>();
        return v;
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
}

}  // namespace

AppConfigManager::AppConfigManager()
    : config_dir_(ResolveConfigDir()),
      config_file_path_(config_dir_ / "recent_projects.json"),
      default_projects_dir_(ResolveDefaultProjectsDir().string()),
      python_(config_dir_ / "temp", OwnPythonDir()) {}

std::filesystem::path AppConfigManager::OwnPythonDir() const {
#if defined(BORON_PLATFORM_WINDOWS)
    // The settings may follow the user to other computers. A gigabyte of programs should not.
    const char* fixed = std::getenv("BORON_CONFIG_DIR");
    if (const char* local = std::getenv("LOCALAPPDATA"); local && !(fixed && fixed[0])) return std::filesystem::path(local) / "Boron" / "python";
#endif
    return config_dir_ / "python";
}

std::filesystem::path AppConfigManager::ResolveConfigDir() {
    if (const char* override_dir = std::getenv("BORON_CONFIG_DIR");
        override_dir && override_dir[0] != '\0') {
        return std::filesystem::path(override_dir);
    }

    if (char* sdl_pref = SDL_GetPrefPath("Boron", "Boron")) {
        std::filesystem::path p(sdl_pref);
        SDL_free(sdl_pref);
        return p;
    }

#if defined(BORON_PLATFORM_WINDOWS)
    if (const char* appdata = std::getenv("APPDATA")) {
        return std::filesystem::path(appdata) / "Boron";
    }
#elif defined(BORON_PLATFORM_MACOS)
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / "Library" / "Application Support" / "Boron";
    }
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "boron";
    }
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / ".config" / "boron";
    }
#endif
    return std::filesystem::current_path() / ".boron_config";
}

std::filesystem::path AppConfigManager::ResolveDefaultProjectsDir() {
#if defined(BORON_PLATFORM_WINDOWS)
    if (const char* userprofile = std::getenv("USERPROFILE")) {
        return std::filesystem::path(userprofile) / "BoronProjects";
    }
#else
    if (const char* home = std::getenv("HOME")) {
        return std::filesystem::path(home) / "BoronProjects";
    }
#endif
    return std::filesystem::current_path() / "BoronProjects";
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
        python_.chosen = j["custom_python_path"].get<std::string>();
    }
    python_.added.clear();
    if (const auto it = j.find("python_paths"); it != j.end() && it->is_array()) {
        for (const auto& path : *it) if (path.is_string()) python_.added.push_back(path.get<std::string>());
    }

    if (j.contains("content_browser_height") && j["content_browser_height"].is_number()) {
        content_browser_height_ = std::clamp(j["content_browser_height"].get<float>(), 50.0f, 4000.0f);
    }

    if (const auto it = j.find("autosave_seconds"); it != j.end() && it->is_number_integer()) {
        const int seconds = it->get<int>();
        if (std::find(kAutosaveChoices.begin(), kAutosaveChoices.end(), seconds) != kAutosaveChoices.end()) autosave_seconds_ = seconds;
    }

    if (j.contains("train_views") && j["train_views"].is_number_integer()) {
        const int count = j["train_views"].get<int>();
        if (count == 1 || count == 2 || count == 4 || count == 8) train_views_ = count;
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
            if (const auto view = item.find("view"); view != item.end()) entry.view = ViewFromJson(*view);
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
    j["custom_python_path"] = python_.chosen;
    j["python_paths"] = python_.added;
    j["content_browser_height"] = content_browser_height_;
    j["train_views"] = train_views_;
    j["autosave_seconds"] = autosave_seconds_;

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
        if (item.view) arr.back()["view"] = ViewToJson(*item.view);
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
    std::optional<ProjectView> view = ViewOf(project_dir);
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
    entry.view = std::move(view);
    entry.last_opened_unix = CurrentUnixSeconds();
    entry.exists_on_disk = true;

    recent_projects_.insert(recent_projects_.begin(), std::move(entry));
    if (recent_projects_.size() > 30) {
        recent_projects_.resize(30);
    }

    RefreshDiskStatus();
    Save();
}

void AppConfigManager::SetProjectView(const std::string& project_dir, ProjectView view) {
    const std::string dir = NormalizePathString(project_dir);
    for (auto& e : recent_projects_) {
        if (NormalizePathString(e.project_dir) != dir) continue;
        if (e.view == view) return;
        e.view = std::move(view);
        Save();
        return;
    }
}

std::optional<ProjectView> AppConfigManager::ViewOf(const std::string& project_dir) const {
    const std::string dir = NormalizePathString(project_dir);
    for (const auto& e : recent_projects_) if (NormalizePathString(e.project_dir) == dir) return e.view;
    return std::nullopt;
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

void AppConfigManager::SetTrainViews(int count) {
    if (count == train_views_) return;
    train_views_ = count;
    Save();
}

void AppConfigManager::SetAutosaveSeconds(int seconds) {
    if (seconds == autosave_seconds_) return;
    autosave_seconds_ = seconds;
    Save();
}

void AppConfigManager::ChoosePython(const std::string& path) {
    python_.chosen = path;
    Save();
}

void AppConfigManager::UpdatePython() {
    if (python_.Update()) Save();
}

bool AppConfigManager::RemoveOwnPython() {
    const bool removed = python_.RemoveOwn(TrainingsDir());
    if (removed) Save();
    return removed;
}

void AppConfigManager::AddPython(const std::string& path, bool choose) {
    auto& added = python_.added;
    if (std::find(added.begin(), added.end(), path) == added.end()) added.push_back(path);
    if (choose) python_.chosen = path;
    Save();
    python_.Find();
}

}  // namespace boron::studio
