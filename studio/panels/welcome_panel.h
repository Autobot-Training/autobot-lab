#pragma once

#include "core/scene_data.h"
#include "studio/app_config.h"
#include "studio/theme.h"

#include <SDL3/SDL.h>

#include <array>
#include <mutex>
#include <optional>
#include <string>

namespace autobot::studio {

class WelcomePanel {
public:
    WelcomePanel(AppConfigManager& config, const core::BuildInfo& build_info);

    // Renders the full Android Studio-style Welcome Hub.
    // Returns a loaded/created ProjectData when the user opens or creates a bot project.
    std::optional<core::ProjectData> Render(
        SDL_Window* window,
        const StudioFonts& fonts,
        std::string_view gpu_driver);

    void ClearBannerMessage() { banner_error_.clear(); }

private:
    enum class SidebarTab : uint8_t {
        Projects = 0,
        Templates = 1,
        PythonEnv = 2,
    };

    enum class DialogKind : uint8_t {
        OpenExistingProjectDir = 0,
        ChooseNewProjectParentDir = 1,
        ChooseDefaultProjectsDir = 2,
        ChoosePythonExecutable = 3,
    };

    struct PendingDialogResult {
        DialogKind kind;
        std::string chosen_path;
        std::string error_msg;
    };

    void OpenNewProjectModal(core::ProjectTemplateKind preset_template);
    void TriggerNativeFolderDialog(SDL_Window* window, DialogKind kind, const std::string& start_dir);
    void TriggerNativePythonFileDialog(SDL_Window* window);
    void ProcessPendingDialogResults( std::optional<core::ProjectData>& out_opened );

    void RenderSidebar(const StudioFonts& fonts);
    void RenderProjectsTab(SDL_Window* window, const StudioFonts& fonts, std::optional<core::ProjectData>& out_opened);
    void RenderTemplatesTab(const StudioFonts& fonts);
    void RenderPythonEnvTab(SDL_Window* window, const StudioFonts& fonts);
    void RenderNewProjectModal(SDL_Window* window, const StudioFonts& fonts, std::optional<core::ProjectData>& out_opened);
    void RenderFooter(const StudioFonts& fonts, std::string_view gpu_driver);

    bool TryOpenProjectDirectory(const std::string& dir_path, std::optional<core::ProjectData>& out_opened);

    static void SDLCALL OnNativeDialogFinished(void* userdata, const char* const* filelist, int filter);

    struct DialogCallbackContext {
        WelcomePanel* panel = nullptr;
        DialogKind kind = DialogKind::OpenExistingProjectDir;
    };

    AppConfigManager& config_;
    core::BuildInfo build_info_;
    SidebarTab active_tab_ = SidebarTab::Projects;

    std::array<char, 128> search_buf_{};
    std::string banner_error_;

    // "+ New Bot Project" modal state
    bool request_open_new_modal_ = false;
    std::array<char, 128> new_project_name_{};
    std::array<char, 512> new_project_parent_{};
    core::ProjectTemplateKind new_project_template_ = core::ProjectTemplateKind::StarterRcPlane;
    std::string modal_error_;

    // "Python & Env" tab inputs
    std::array<char, 512> custom_python_buf_{};
    std::array<char, 512> default_projects_buf_{};

    std::mutex dialog_mutex_;
    std::vector<PendingDialogResult> pending_dialogs_;
    std::array<DialogCallbackContext, 4> dialog_contexts_{};
};

}  // namespace autobot::studio
