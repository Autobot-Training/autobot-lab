#include "studio/workspace.h"

#include "studio/model_import.h"
#include "studio/package.h"
#include "core/scene_ops.h"
#include "studio/panels/export_panel.h"
#include "studio/panels/scene_panels.h"

#include <ImGuizmo.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>

namespace autobot::studio {

using namespace ui;

namespace {

constexpr float kMinViewportHeight = 160.0f;

void NotBuiltYet(std::string_view title, std::string_view text) {
    const ImVec2 area = ImGui::GetWindowSize();
    const ImVec2 a = MeasureText(TextVariant::HeadingLg, title), b = MeasureText(TextVariant::Body, text);
    ImGui::SetCursorPos(ImVec2((area.x - a.x) * 0.5f, area.y * 0.5f - a.y));
    Text(TextVariant::HeadingLg, title);
    ImGui::SetCursorPos(ImVec2((area.x - b.x) * 0.5f, area.y * 0.5f + 8));
    Text(TextVariant::Body, TextTone::Secondary, text);
}

}  // namespace

StudioWorkspace::StudioWorkspace(
    core::ProjectData project, AppConfigManager& config, const core::BuildInfo& info, SDL_GPUDevice* device)
    : editor_(std::move(project)), config_(config), info_(info), viewport_(device),
      browser_height_(config.ContentBrowserHeight()) {
    browser_.Refresh(editor_.project);
    if (const auto missing = MissingModels(editor_.project); !missing.empty()) {
        editor_.toast.Show("Model file missing: " + missing.front() + ". Shown as a red shape.", 10.0f);
    }
}

void StudioWorkspace::RequestExit(Exit target) {
    if (editor_.Dirty()) {
        pending_exit_ = target;
        confirm_open_ = true;
    } else {
        exit_ = target;
    }
}

void StudioWorkspace::Render(SDL_Window* window, std::string_view gpu_driver) {
    ImGuizmo::BeginFrame();
    HandleDialogs();
    HandleShortcuts();
    if (window && editor_.project.pending_glb_import && !asked_for_model_) {
        asked_for_model_ = true;  // the "Import .glb" template opens the picker once
        BrowseForModel(window);
    }
    OpenPendingModel();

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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
    ImGui::BeginChild("##Workspace", ImVec2(vp->Size.x, body_h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (editor_.mode == StudioMode::Preview) {
        NotBuiltYet("Preview Mode", "Live physics arrives in Step 14.");
    } else if (editor_.mode == StudioMode::Train) {
        NotBuiltYet("Train Mode", "Training arrives in Step 18.");
    } else {
        RenderEditMode(window);
    }
    ImGui::EndChild();

    ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, vp->Pos.y + tokens::MenuBarHeight + body_h));
    RenderStatusBar();
    // The unsaved-changes prompt takes over from the export window rather than stacking on it.
    if (confirm_open_) {
        export_open_ = false;
        model_dialog_.Close();
        editor_.pending_move.reset();
    }
    const std::string start = config_.DefaultProjectsDir();
    const auto browse = [&](DialogTag tag) {
        return [this, window, tag, &start] {
            if (window) dialogs_.OpenFolder(window, tag, start);
        };
    };
    RenderExportModal(editor_, &export_open_,
                      {[&] { ExportAlab(window); }, browse(kImportEnvironment), browse(kImportRobot)});
    model_dialog_.Render(editor_);
    RenderMovePrompt(editor_);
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
    ModePills("##mode", &editor_.mode);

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
        if (ImGui::MenuItem("Export .alab Package...", nullptr, false, window != nullptr)) ExportAlab(window);
        if (ImGui::MenuItem("Project Package, Export & Reuse...")) export_open_ = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Import 3D Model...", nullptr, false, window != nullptr)) BrowseForModel(window);
        ImGui::Separator();
        if (ImGui::MenuItem("Close Project")) RequestExit(Exit::ToHub);
    });
    menu("Edit", [&] {
        if (ImGui::MenuItem("Undo", "Cmd/Ctrl+Z", false, editor_.CanUndo())) editor_.Undo();
        if (ImGui::MenuItem("Redo", "Cmd/Ctrl+Shift+Z", false, editor_.CanRedo())) editor_.Redo();
    });
    menu("View", [&] {
        const bool edit = editor_.mode == StudioMode::Edit;
        if (ImGui::MenuItem("3D Viewport", nullptr, edit && editor_.view == WorkspaceView::Scene)) show(StudioMode::Edit, WorkspaceView::Scene);
        if (ImGui::MenuItem("NN Blueprint", nullptr, edit && editor_.view == WorkspaceView::Blueprint)) show(StudioMode::Edit, WorkspaceView::Blueprint);
        ImGui::Separator();
        ImGui::MenuItem("Content Browser", nullptr, &show_browser_);
    });
    menu("Simulation", [&] {
        if (ImGui::MenuItem("Edit Mode")) editor_.mode = StudioMode::Edit;
        if (ImGui::MenuItem("Preview Mode")) editor_.mode = StudioMode::Preview;
        if (ImGui::MenuItem("Train Mode")) editor_.mode = StudioMode::Train;
    });
    menu("Help", [&] {
        ImGui::TextDisabled("Autobot Lab v%.*s", static_cast<int>(info_.version.size()), info_.version.data());
        ImGui::TextDisabled("Docs: ai/ARCHITECTURE.md, ai/CONTEXT.md");
    });
    ImGui::PopStyleVar(2);
    ImGui::SameLine(0, 0);
    ImGui::Dummy(ImVec2(1, 1));
}

namespace {

// A side or bottom dock: BgPanel fill, no padding, no scrolling of its own.
void Dock(const char* id, ImVec2 size, const std::function<void()>& body) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgPanel);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::BeginChild(id, size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    body();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void PaddedScroll(const char* id, const std::function<void()>& body) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    body();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

}  // namespace

void StudioWorkspace::RenderEditMode(SDL_Window* window) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1, 1));
    const ImVec2 area = ImGui::GetContentRegionAvail();
    Dock("##left", ImVec2(tokens::HierarchyWidth, area.y), [&] { RenderHierarchyPanel(editor_); });
    ImGui::SameLine();

    const float center_w = std::max(160.0f, area.x - tokens::HierarchyWidth - tokens::InspectorWidth - 2);
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::BeginChild("##center", ImVec2(center_w, area.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    static constexpr std::array<std::string_view, 2> kViews = {"3D Viewport", "NN Blueprint"};
    int tab = static_cast<int>(editor_.view);
    if (DockTabs("##views", kViews, &tab)) editor_.view = static_cast<WorkspaceView>(tab);
    const bool blueprint = editor_.view == WorkspaceView::Blueprint;
    if (!blueprint) editor_.graph_focus = false;  // never delete a node that cannot be seen
    if (blueprint) blueprint_.Render(editor_);
    else RenderSceneTab(window);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    ImGui::SameLine();

    Dock("##right", ImVec2(tokens::InspectorWidth, area.y), [&] { RenderInspector(); });
    ImGui::PopStyleVar();

    if (!ImGui::GetIO().WantTextInput && !confirm_open_ && !export_open_ && !model_dialog_.IsOpen() && !editor_.pending_move &&
        !(!blueprint && show_browser_ && browser_.HasKeyFocus()) &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
        if (editor_.graph_focus) DeleteGraphSelection(editor_);
        else DeleteSelected(editor_);
    }
}

// The 3D view with the Content Browser below it.
void StudioWorkspace::RenderSceneTab(SDL_Window* window) {
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const float center_w = area.x;
    // The chosen height is kept as is; only what is shown shrinks when the window is short.
    const float max_h = std::max(tokens::ContentBrowserMinHeight, area.y - kMinViewportHeight);
    const float browser_h = std::floor(std::clamp(browser_height_, tokens::ContentBrowserMinHeight, max_h));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgViewport);
    ImGui::BeginChild("##viewport", ImVec2(center_w, area.y - (show_browser_ ? browser_h + tokens::SplitterHeight : 0)), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    RenderViewport();
    ImGui::EndChild();
    if (show_browser_) {
        float dragged = browser_h;
        const SplitterEvent event = HorizontalSplitter("##browser_split", center_w, &dragged, tokens::ContentBrowserMinHeight, max_h, tokens::ContentBrowserHeight);
        if (event != SplitterEvent::None) browser_height_ = dragged;
        if (event == SplitterEvent::Done) config_.SetContentBrowserHeight(browser_height_);
        Dock("##content_browser", ImVec2(center_w, browser_h), [&] { browser_.Render(editor_, [&] { BrowseForModel(window); }); });
    }
}

void StudioWorkspace::RenderInspector() {
    const auto ref = core::FindEntity(editor_.project, editor_.selected);
    PanelHeader("Inspector", editor_.graph_focus ? GraphSelectionName(editor_) : ref ? core::EntityName(editor_.project, *ref) : "");
    PaddedScroll(right_tab_ == 0 ? (editor_.graph_focus ? "##node_details" : "##details") : "##settings", [&] {
        static constexpr std::array<std::string_view, 2> kTabs = {"Details", "Settings"};
        FilterPills("##tabs", kTabs, &right_tab_);
        if (right_tab_ != 0) RenderSettingsPanel(editor_);
        else if (editor_.graph_focus) RenderNodeDetails(editor_);
        else RenderDetailsPanel(editor_);
    });
}

void StudioWorkspace::RenderViewport() {
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();

    viewport_.EditFrame(editor_);

    static constexpr const char* kToolNames[] = {"Move", "Rotate", "Scale", "Raise", "Lower", "Smooth", "Place Tree", "Trigger Volume"};
    static constexpr const char* kGlyphs[] = {"M", "R", "S", "+", "-", "~", "T", "V"};

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 3));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8, origin.y + 8));
    HudPill("##hud_mode", [&] {
        TextColored(TextVariant::Control, tokens::AccentHover, "Edit Mode");
        ImGui::SameLine();
        Text(TextVariant::Label, TextTone::Secondary, "Right-drag orbit, middle-drag pan, scroll zoom, F focus, W/E/R move/rotate/scale");
    });
    const std::string tool = std::string("Tool: ") + kToolNames[static_cast<size_t>(editor_.tool)];
    ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - MeasureText(TextVariant::Control, tool).x - 26, origin.y + 8));
    HudPill("##hud_tool", [&] { Text(TextVariant::Control, tool); });

    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8, origin.y + 48));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::FloatOverlayBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 4));
    ImGui::BeginChild("##tools", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY);
    for (int i = 0; i < 8; ++i) {
        const auto t = static_cast<EditTool>(i);
        const bool sculpt = t == EditTool::Raise || t == EditTool::Lower || t == EditTool::Smooth;
        ImGui::BeginDisabled(sculpt);  // sculpting arrives in Step 12
        if (ToolButton(kToolNames[i], kGlyphs[i], editor_.tool == t, kToolNames[i])) editor_.tool = t;
        ImGui::EndDisabled();
    }
    ImGui::Dummy(ImVec2(0, 4));
    static constexpr const char* kMirror[] = {"|", "X", "Y", "Z"};
    if (ToolButton("mirror", kMirror[editor_.mirror_axis + 1], editor_.mirror_axis >= 0,
                   "Mirror plane used by right-click > Mirror (default Y)")) {
        editor_.mirror_axis = editor_.mirror_axis == 2 ? -1 : editor_.mirror_axis + 1;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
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

void StudioWorkspace::ExportAlab(SDL_Window* window) {
    if (window && editor_.Save()) {
        dialogs_.SaveFile(window, kExportAlab, {{"Autobot Lab Package", "alab"}},
                          editor_.project.project_dir + ".alab");
    }
}

void StudioWorkspace::BrowseForModel(SDL_Window* window) {
    if (window) dialogs_.OpenFile(window, kImportModel, {{"3D model (.glb, .gltf, .obj, .stl)", "glb;gltf;obj;stl"}}, "");
}

void StudioWorkspace::ImportModel(const std::filesystem::path& file) {
    std::string rel, err;
    if (!ImportModelFile(file, editor_.project.project_dir, rel, err)) {
        editor_.toast.Show("Import failed: " + err, 8.0f);
        return;
    }
    viewport_.Models().Forget(rel);  // it may have been missing until now
    UncenterMeshes(editor_.project);
    browser_.Refresh(editor_.project);
    browser_.Reveal(rel);
    export_open_ = false;
    editor_.mode = StudioMode::Edit;
    editor_.view = WorkspaceView::Scene;
    show_browser_ = true;
    if (editor_.project.pending_glb_import) {  // the template's request to import something is done
        editor_.project.pending_glb_import = false;
        editor_.Changed();
    }
    editor_.toast.Show("Imported " + std::filesystem::path(rel).filename().string() + ". Drag it into the 3D view, or onto Robot in the Hierarchy.", 6.0f);
}

void StudioWorkspace::OpenPendingModel() {
    if (editor_.pending_model.empty()) return;
    const std::string rel = std::exchange(editor_.pending_model, {});
    if (const auto model = viewport_.Models().Get(editor_.project.project_dir, rel)) {
        export_open_ = false;
        editor_.mode = StudioMode::Edit;
        editor_.view = WorkspaceView::Scene;
        model_dialog_.Open(rel, model, std::exchange(editor_.pending_place, {}));
    } else {
        editor_.toast.Show("Could not read " + rel, 6.0f);
    }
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
    if (confirm_open_ || model_dialog_.IsOpen() || editor_.pending_move) return;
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
            case kImportModel: ImportModel(path); break;
            case kExportAlab:
                if (path.extension() != ".alab") path += ".alab";
                editor_.toast.Show(ExportAlabPackage(editor_.project.project_dir, path, err)
                                       ? "Exported " + path.filename().string()
                                       : "Export failed: " + err, 4.0f);
                break;
            case kImportEnvironment:
            case kImportRobot: {
                const bool env = r.tag == kImportEnvironment;
                if (env ? ImportEnvironmentFrom(path, editor_.project, err)
                        : ImportRobotRigFrom(path, editor_.project, err)) {
                    editor_.Changed();
                    browser_.Refresh(editor_.project);
                    editor_.selected = env ? kSelectEnvironment : kSelectRobot;
                    editor_.toast.Show((env ? "Imported environment from " : "Imported robot from ") +
                                       path.filename().string());
                } else {
                    editor_.toast.Show("Import failed: " + err, 6.0f);
                }
                break;
            }
        }
    }
}

}  // namespace autobot::studio
