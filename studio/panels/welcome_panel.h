#pragma once

#include "core/scene_data.h"
#include "studio/app_config.h"
#include "studio/panels/python_panel.h"
#include "studio/panels/running_trainings.h"
#include "studio/ui/components.h"

#include <SDL3/SDL.h>

#include <array>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace boron::studio {

// Frame 1: Project Hub (`#frame-hub` in docs/design/studio-ui-project.html, lines 445-531, 1073-1198)
// Built 100% from `studio/ui/` design-system tokens, typography, and reusable components.
class WelcomePanel {
public:
    WelcomePanel(AppConfigManager& config, const core::BuildInfo& build_info);

    // Renders Frame 1 (`#menu-bar` + `#frame-hub` + `#status-bar` + modals + toast).
    // `window` may be nullptr when mounted inside headless `doctest` UI component tests.
    std::optional<core::ProjectData> Render(
        SDL_Window* window = nullptr,
        std::string_view gpu_driver = "headless");

    // Whether the project that was just opened should show its training. Once.
    // Whether the project that was just opened came from a package.
    bool TakeImported() { return std::exchange(imported_, false); }
    bool TakeWatchRequest() { return std::exchange(watch_, false); }
    RunningTrainings& Trainings() noexcept { return trainings_; }

    void ClearBannerMessage() { banner_error_.clear(); }
    int ActiveFilterIndex() const noexcept { return hub_filter_idx_; }
    // Asks for a new name for a recent project.
    void OpenRenameModal(const RecentProjectEntry& entry);
    bool IsRenameModalOpen() const noexcept { return rename_open_; }
    const char* NewProjectName() const noexcept { return new_project_name_.data(); }
    bool IsNewProjectModalOpen() const noexcept { return new_modal_open_; }

    void ShowSettings() noexcept { active_section_ = SidebarSection::Settings; }
    void ShowTemplates() noexcept { active_section_ = SidebarSection::StarterTemplates; }

    bool ImportPackage(const std::string& archive_path, std::optional<core::ProjectData>& out_opened);

private:
    enum class SidebarSection : uint8_t {
        RecentProjects = 0,
        StarterTemplates = 1,
        Settings = 2,
    };

    enum class DialogKind : uint8_t {
        OpenExistingProjectDir = 0,
        ImportBrnPackage = 1,
        ChooseNewProjectParentDir = 2,
        ChooseDefaultProjectsDir = 3,
        ChoosePythonExecutable = 4,
    };

    struct PendingDialogResult {
        DialogKind kind;
        std::string chosen_path;
        std::string error_msg;
    };

    struct DialogCallbackContext {
        WelcomePanel* panel = nullptr;
        DialogKind kind = DialogKind::OpenExistingProjectDir;
    };

    void OpenNewProjectModal(size_t starter = 0);  // an index into the starter templates
    void TriggerNativeFolderDialog(SDL_Window* window, DialogKind kind, const std::string& start_dir);
    void TriggerNativeFileDialog(SDL_Window* window, DialogKind kind, bool brn_filter);
    void ProcessPendingDialogResults(std::optional<core::ProjectData>& out_opened);

    void RenderTopBar(std::string_view gpu_driver);
    void RenderSidebar(SDL_Window* window);
    void RenderRecentProjectsMain(SDL_Window* window, std::optional<core::ProjectData>& out_opened);
    void RenderTemplatesMain();
    void RenderSettingsMain(SDL_Window* window, std::string_view gpu_driver);
    void RenderNewProjectModal(SDL_Window* window, std::optional<core::ProjectData>& out_opened);
    void RenderRenameModal();
    void RenderBottomStatusBar(std::string_view gpu_driver);

    bool TryOpenProjectDirectory(
        const std::string& dir_path,
        bool mark_imported,
        std::optional<core::ProjectData>& out_opened);

    static void SDLCALL OnNativeDialogFinished(void* userdata, const char* const* filelist, int filter);

    AppConfigManager& config_;
    core::BuildInfo build_info_;

    SidebarSection active_section_ = SidebarSection::RecentProjects;
    RunningTrainings trainings_;
    bool watch_ = false;
    int hub_filter_idx_ = 0;  // 0 = All, 1 = Local, 2 = Imported

    std::array<char, 128> search_buf_{};
    std::string banner_error_;
    bool imported_ = false;
    ui::ToastManager toast_;

    // "+ New Project" modal state
    bool new_modal_open_ = false;
    std::array<char, 128> new_project_name_{};
    std::array<char, 512> new_project_parent_{};
    int new_template_idx_ = 0;  // into the starter templates
    std::string modal_error_;

    // "Rename" on a project card
    bool rename_open_ = false;
    bool rename_focus_ = false;
    std::string rename_dir_;
    std::string rename_text_;
    std::string rename_error_;

    // Hub Settings view state (packages, software & workspace paths)
    PythonPanel python_;
    std::array<char, 512> default_projects_buf_{};

    std::mutex dialog_mutex_;
    std::vector<PendingDialogResult> pending_dialogs_;
    std::array<DialogCallbackContext, 5> dialog_contexts_{};
};

}  // namespace boron::studio
