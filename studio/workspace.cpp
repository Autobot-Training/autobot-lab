#include "studio/workspace.h"

#include "studio/package.h"
#include "studio/panels/tokens_panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

namespace autobot::studio {

using namespace ui;

StudioWorkspace::StudioWorkspace(
    core::ProjectData project, AppConfigManager& config, const core::BuildInfo& info)
    : editor_(std::move(project)), config_(config), info_(info) {}

void StudioWorkspace::RequestExit(Exit target) {
    if (editor_.Dirty()) {
        pending_exit_ = target;
        confirm_open_ = true;
    } else {
        exit_ = target;
    }
}

void StudioWorkspace::Render(SDL_Window* window, std::string_view gpu_driver) {
    HandleDialogs();
    HandleShortcuts();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, tokens::BgVoid);
    ImGui::Begin("##StudioShell", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);

    RenderMenuBar(window, gpu_driver);

    const float body_h = std::max(120.0f, vp->Size.y - tokens::MenuBarHeight - tokens::StatusBarHeight);
    ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, vp->Pos.y + tokens::MenuBarHeight));
    const bool padded = editor_.view == WorkspaceView::Tokens;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padded ? ImVec2(26, 20) : ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
    ImGui::BeginChild("##Workspace", ImVec2(vp->Size.x, body_h),
                      padded ? ImGuiChildFlags_AlwaysUseWindowPadding : ImGuiChildFlags_None,
                      padded ? 0 : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (editor_.view == WorkspaceView::Tokens) {
        RenderTokensPanel(editor_.toast);
    }
    ImGui::EndChild();

    ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, vp->Pos.y + tokens::MenuBarHeight + body_h));
    RenderStatusBar();
    RenderConfirmExit();
    editor_.toast.Render(ImGui::GetIO().DeltaTime);
    ImGui::End();

    editor_.TickHistory(ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left));
}

void StudioWorkspace::RenderMenuBar(SDL_Window* window, std::string_view gpu_driver) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetMainViewport()->Size.x;
    constexpr float kH = tokens::MenuBarHeight;
    dl->AddLine(ImVec2(p.x, p.y + kH - 1), ImVec2(p.x + w, p.y + kH - 1), ToImU32(tokens::Border));

    const auto centered_y = [&](float h) { return std::floor(p.y + (kH - h) * 0.5f); };
    constexpr float kLogo = 18.0f;
    ImGui::SetCursorScreenPos(ImVec2(p.x + 12, centered_y(kLogo)));
    AppLogoIcon(kLogo);
    const ImVec2 title_sz = MeasureText(TextVariant::HeadingSm, "AUTOBOT LAB");
    ImGui::SetCursorScreenPos(ImVec2(p.x + 38, centered_y(title_sz.y)));
    Text(TextVariant::HeadingSm, "AUTOBOT LAB");

    ImGui::SetCursorScreenPos(ImVec2(p.x + 38 + title_sz.x + 10, centered_y(MeasureText(TextVariant::Label, "F").y + 6)));
    RenderMenus(window);
    const float menus_end = ImGui::GetItemRectMax().x;

    const float pills_h = MeasureText(TextVariant::Control, "EDIT").y + 10;
    float pills_w = 8;
    for (const char* label : {"EDIT", "PREVIEW", "TRAIN"}) pills_w += MeasureText(TextVariant::Control, label).x + 26;
    const float pills_x = std::max(menus_end + 10, p.x + (w - pills_w) * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2(std::floor(pills_x), centered_y(pills_h)));
    if (ModePills("##mode", &editor_.mode)) {
        editor_.view = WorkspaceView::Scene;
    }

    const std::string readout = "MuJoCo: Offline | " + std::string(gpu_driver) + " | " +
        std::to_string(static_cast<int>(ImGui::GetIO().Framerate + 0.5f)) + " FPS";
    const ImVec2 r = MeasureText(TextVariant::MonoValue, readout);
    const float x = p.x + w - r.x - 28;
    if (x > pills_x + pills_w + 10) {
        ImGui::SetCursorScreenPos(ImVec2(x, centered_y(r.y + 6)));
        HwReadoutPill(readout);
    }
}

void StudioWorkspace::RenderMenus(SDL_Window* window) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
    bool first = true;
    const auto menu = [&](const char* label, const auto& items) {
        if (!first) ImGui::SameLine(0, 0);
        first = false;
        const std::string popup = std::string("##menu_") + label;
        const bool clicked = Button(label, {.variant = ButtonVariant::Ghost, .size = ButtonSize::Sm});
        const ImVec2 pos(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y);
        const bool any_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        if (clicked || (any_open && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) &&
                        !ImGui::IsPopupOpen(popup.c_str()) && !confirm_open_)) {
            ImGui::OpenPopup(popup.c_str());
        }
        ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y + 2));
        if (ImGui::BeginPopup(popup.c_str())) {
            items();
            ImGui::EndPopup();
        }
    };
    const auto show = [&](StudioMode mode, WorkspaceView view) {
        editor_.mode = mode;
        editor_.view = view;
    };

    menu("File", [&] {
        if (ImGui::MenuItem("Save Project", "Cmd/Ctrl+S")) editor_.Save();
        if (ImGui::MenuItem("Export .alab Package...", nullptr, false, window != nullptr) && editor_.Save()) {
            dialogs_.SaveFile(window, kExportAlab, {{"Autobot Lab Package", "alab"}},
                              editor_.project.project_dir + ".alab");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Close Project")) RequestExit(Exit::ToHub);
    });
    menu("Edit", [&] {
        if (ImGui::MenuItem("Undo", "Cmd/Ctrl+Z", false, editor_.CanUndo())) editor_.Undo();
        if (ImGui::MenuItem("Redo", "Cmd/Ctrl+Shift+Z", false, editor_.CanRedo())) editor_.Redo();
    });
    menu("View", [&] {
        if (ImGui::MenuItem("Scene", nullptr, editor_.view == WorkspaceView::Scene)) editor_.view = WorkspaceView::Scene;
        if (ImGui::MenuItem("Blueprint", nullptr, editor_.view == WorkspaceView::Blueprint)) editor_.view = WorkspaceView::Blueprint;
        if (ImGui::MenuItem("Design Tokens", nullptr, editor_.view == WorkspaceView::Tokens)) editor_.view = WorkspaceView::Tokens;
    });
    menu("Simulation", [&] {
        if (ImGui::MenuItem("Edit Mode")) show(StudioMode::Edit, WorkspaceView::Scene);
        if (ImGui::MenuItem("Preview Mode")) show(StudioMode::Preview, WorkspaceView::Scene);
        if (ImGui::MenuItem("Train Mode")) show(StudioMode::Train, WorkspaceView::Scene);
    });
    menu("Help", [&] {
        ImGui::TextDisabled("Autobot Lab v%.*s", static_cast<int>(info_.version.size()), info_.version.data());
        ImGui::TextDisabled("Docs: ai/ARCHITECTURE.md, ai/CONTEXT.md");
    });
    ImGui::PopStyleVar(2);
    ImGui::SameLine(0, 0);
    ImGui::Dummy(ImVec2(1, 1));
}

void StudioWorkspace::RenderStatusBar() {
    const auto& py = config_.PythonStatus();
    const std::string trainer = py.torch_found ? "PyTorch CPU" : (py.python_found ? "Python (no torch)" : "No Python");
    const std::array<std::pair<std::string_view, std::string_view>, 3> left = {{
        {"Project", editor_.project.name}, {"Physics", "C++ libmujoco"}, {"Trainer", trainer}}};
    const std::string rates = std::to_string(editor_.project.sim.physics_hz) + "/" +
                              std::to_string(editor_.project.sim.brain_hz) + " Hz";
    const std::string rig = std::to_string(editor_.project.engines.size()) + " eng, " +
                            std::to_string(editor_.project.sensors.size()) + " sens";
    const std::array<StatusBarRightItem, 3> right = {{
        {"Rig", rig, tokens::TextPrimary},
        {"Physics/Brain", rates, tokens::TextPrimary},
        {"File", editor_.Dirty() ? "Unsaved changes" : "Saved", editor_.Dirty() ? tokens::Warning : tokens::Success}}};
    StatusBar(left, right);
}

void StudioWorkspace::RenderConfirmExit() {
    if (!confirm_open_) return;
    const auto leave = [&] {
        exit_ = pending_exit_;
        confirm_open_ = false;
        ImGui::CloseCurrentPopup();
    };
    ModalCard("##confirm_exit", "Unsaved changes", &confirm_open_, 420,
        [&] { Text(TextVariant::Body, "Save your changes to " + editor_.project.name + "?"); },
        [&] {
            if (Button("Save", {.variant = ButtonVariant::Primary}) && editor_.Save()) leave();
            ImGui::SameLine();
            if (Button("Don't Save", {.variant = ButtonVariant::Danger})) leave();
            ImGui::SameLine();
            if (Button("Cancel")) {
                confirm_open_ = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

void StudioWorkspace::HandleShortcuts() {
    if (confirm_open_) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) editor_.Save();
    if (ImGui::GetIO().WantTextInput) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) editor_.Undo();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) editor_.Redo();
}

void StudioWorkspace::HandleDialogs() {
    for (const auto& r : dialogs_.Poll()) {
        if (!r.error.empty()) {
            editor_.toast.Show("Dialog error: " + r.error, 6.0f);
            continue;
        }
        std::string err;
        std::filesystem::path path = r.path;
        switch (r.tag) {
            case kExportAlab:
                if (path.extension() != ".alab") path += ".alab";
                editor_.toast.Show(ExportAlabPackage(editor_.project.project_dir, path, err)
                                       ? "Exported " + path.filename().string()
                                       : "Export failed: " + err, 4.0f);
                break;
        }
    }
}

}  // namespace autobot::studio
