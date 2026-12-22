#pragma once

#include "studio/app_config.h"
#include "studio/editor.h"
#include "studio/file_dialogs.h"

#include <string_view>

namespace autobot::studio {

// The open-project screen: menu bar, mode pills, the active view and the status bar.
class StudioWorkspace {
public:
    enum class Exit : uint8_t { None, ToHub, Quit };

    StudioWorkspace(core::ProjectData project, AppConfigManager& config, const core::BuildInfo& info);

    // `window` may be null in headless tests; native dialogs are then unavailable.
    void Render(SDL_Window* window, std::string_view gpu_driver);

    // Leaves at once when there is nothing to save, otherwise asks first.
    void RequestExit(Exit target);
    Exit ExitRequested() const noexcept { return exit_; }
    bool AskingToSave() const noexcept { return confirm_open_; }

    Editor& State() noexcept { return editor_; }

private:
    enum DialogTag : int { kExportAlab };

    void RenderMenuBar(SDL_Window* window, std::string_view gpu_driver);
    void RenderMenus(SDL_Window* window);
    void RenderSceneView(SDL_Window* window);
    void RenderViewport();
    void RenderStatusBar();
    void RenderConfirmExit();
    void HandleShortcuts();
    void HandleDialogs();

    Editor editor_;
    AppConfigManager& config_;
    core::BuildInfo info_;
    FileDialogs dialogs_;
    Exit exit_ = Exit::None;
    Exit pending_exit_ = Exit::None;
    bool confirm_open_ = false;
    int right_tab_ = 0;  // 0 = Details, 1 = Settings
    std::vector<std::string> glb_assets_;
};

}  // namespace autobot::studio
