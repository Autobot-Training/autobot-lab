#include "studio/workspace.h"

#include "core/disk_check.h"
#include "core/scene_compiler.h"
#include "core/scene_ops.h"
#include "core/text.h"
#include "core/training_changes.h"
#include "studio/model_import.h"
#include "studio/package.h"
#include "studio/panels/about_panel.h"
#include "studio/panels/export_panel.h"
#include "studio/panels/preview_panel.h"
#include "studio/panels/hierarchy_panel.h"
#include "studio/panels/scene_panels.h"

#include <ImGuizmo.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>

namespace boron::studio {

using namespace ui;
using core::Say;
using core::Word;

namespace {

constexpr float kMinViewportHeight = 160.0f;

}  // namespace

StudioWorkspace::StudioWorkspace(
    core::ProjectData project, AppConfigManager& config, const core::BuildInfo& info, SDL_GPUDevice* device)
    : editor_(std::move(project)), config_(config), autosave_(config.RecoveryDir(), editor_.project), info_(info), viewport_(device),
      train_(config.TrainingsDir()), device_(config.TrainingsDir()), browser_height_(config.ContentBrowserHeight()) {
    browser_.Refresh(editor_.project);
    RestoreView();
    if (const auto missing = MissingModels(editor_.project); !missing.empty()) {
        editor_.toast.Show(Say("workspace.model_missing", {{"file", missing.front()}}), 10.0f);
    }
    if (autosave_.OpenElsewhere()) editor_.toast.Show(Word("recovery.open_elsewhere"), 10.0f);
}

void StudioWorkspace::RememberView() {
    const auto& p = editor_.project;
    const OrbitCamera& cam = preview_.Started() || watching_ ? edit_camera_ : viewport_.camera;
    config_.SetProjectView(p.project_dir, {
        .camera_target = {cam.target.x, cam.target.y, cam.target.z},
        .camera_yaw = cam.yaw, .camera_pitch = cam.pitch, .camera_distance = cam.distance,
        .selected = editor_.selected,
        .collapsed = {editor_.collapsed.begin(), editor_.collapsed.end()},
        .locked = {editor_.locked.begin(), editor_.locked.end()},
        .blueprint = editor_.view == WorkspaceView::Blueprint,
        .icons = viewport_.show_icons,
        .settings = right_tab_ == 1});
}

void StudioWorkspace::RestoreView() {
    const auto view = config_.ViewOf(editor_.project.project_dir);
    if (!view) return;
    // Things may be gone, for example when the last changes were not saved.
    const auto exists = [&](const std::string& id) {
        return id == kSelectEnvironment || id == kSelectTerrain || core::FindEntity(editor_.project, id);
    };
    OrbitCamera cam;
    cam.target = {view->camera_target[0], view->camera_target[1], view->camera_target[2]};
    cam.yaw = view->camera_yaw;
    cam.pitch = view->camera_pitch;
    cam.distance = view->camera_distance;
    viewport_.StartAt(cam);
    if (exists(view->selected)) editor_.Select(view->selected);
    editor_.revealed = editor_.selected;  // leaves the rows above it as they were
    for (const auto& id : view->collapsed) if (exists(id)) editor_.collapsed.insert(id);
    for (const auto& id : view->locked) if (exists(id)) editor_.locked.insert(id);
    editor_.view = view->blueprint ? WorkspaceView::Blueprint : WorkspaceView::Scene;
    viewport_.show_icons = view->icons;
    right_tab_ = view->settings ? 1 : 0;
}

void StudioWorkspace::RequestExit(Exit target) {
    if (editor_.Dirty()) {
        pending_exit_ = target;
        confirm_open_ = true;
    } else {
        autosave_.Clear();
        exit_ = target;
    }
}

void StudioWorkspace::Render(SDL_Window* window, std::string_view gpu_driver) {
    ImGuizmo::BeginFrame();
    HandleDialogs();
    HandleShortcuts();
    if (window && editor_.project.pending_glb_import && !asked_for_model_ && !autosave_.Found()) {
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

    if (editor_.mode != StudioMode::Train) train_.Update(editor_, false);
    RenderMenuBar(window, gpu_driver);
    UpdatePreview();  // after the last place that changes the mode, so that no frame shows a mode that is not ready

    const float body_h = std::max(120.0f, vp->Size.y - tokens::MenuBarHeight - tokens::StatusBarHeight);
    ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, vp->Pos.y + tokens::MenuBarHeight));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgVoid);
    ImGui::BeginChild("##Workspace", ImVec2(vp->Size.x, body_h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (editor_.mode == StudioMode::Preview) {
        RenderPreviewMode();
    } else if (editor_.mode == StudioMode::Train) {
        RenderTrainMode();
    } else {
        RenderEditMode(window);
    }
    ImGui::EndChild();

    ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, vp->Pos.y + tokens::MenuBarHeight + body_h));
    RenderStatusBar();
    // The unsaved-changes prompt takes over from the export window rather than stacking on it.
    if (confirm_open_) {
        export_open_ = false;
        about_open_ = false;
        model_dialog_.Close();
        editor_.pending_move.reset();
    }
    const std::string start = config_.DefaultProjectsDir();
    const auto browse = [&](DialogTag tag) {
        return [this, window, tag, &start] {
            if (window) dialogs_.OpenFolder(window, tag, start);
        };
    };
    compile_.Render(config_);
    RenderExportModal(editor_, &export_open_, trained_,
                      {[&] { ExportBrn(window); }, [&] { BrowseForMjz(window); }, [&] { export_brain_.Open(editor_); }, browse(kImportEnvironment), browse(kImportRobot)});
    export_brain_.Render(editor_, config_);
    RenderAbout(&about_open_, info_);
    model_dialog_.Render(editor_);
    RenderMovePrompt(editor_);
    RenderConfirmExit();
    RenderRecovery();
    editor_.toast.Render(ImGui::GetIO().DeltaTime);
    ImGui::End();
    if (help_.IsOpen()) help_.Render(editor_.project, device_.Rows(editor_));

    if (was_dirty_ && !editor_.Dirty()) RememberView();
    was_dirty_ = editor_.Dirty();
    const bool busy = ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left);
    editor_.TickHistory(busy);
    KeepCopy(busy);
}

void StudioWorkspace::KeepCopy(bool busy) {
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    autosave_.Update(editor_.project, editor_.Revision(), editor_.Dirty(), busy, now, config_.AutosaveSeconds());
    if (const std::string error = autosave_.TakeError(); !error.empty()) {
        editor_.toast.Show(Say("recovery.not_written", {{"error", error}}), 10.0f);
    }
}

void StudioWorkspace::RenderMenuBar(SDL_Window* window, std::string_view gpu_driver) {
    const BarArea bar = DrawBar(tokens::MenuBarHeight, tokens::BgVoid);
    const ImVec2 p = bar.min;
    const float w = bar.width;
    const float brand_end = AppBrand(bar);

    ImGui::SetCursorScreenPos(ImVec2(brand_end + 10, bar.CenterY(MeasureText(TextVariant::Label, "F").y + 6)));
    RenderMenus(window);
    const float menus_end = ImGui::GetItemRectMax().x;

    const float pills_h = MeasureText(TextVariant::Control, Word("mode.edit")).y + 10;
    float pills_w = 8;
    for (const char* label : {Word("mode.edit"), Word("mode.preview"), Word("mode.train")}) pills_w += MeasureText(TextVariant::Control, label).x + 26;
    const float pills_x = std::max(menus_end + 10, p.x + (w - pills_w) * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2(std::floor(pills_x), bar.CenterY(pills_h)));
    ModePills("##mode", &editor_.mode);

    const std::string readout = "MuJoCo " + std::string(core::PhysicsVersion()) + " | " + std::string(gpu_driver) + " | " +
        std::to_string(static_cast<int>(ImGui::GetIO().Framerate + 0.5f)) + " FPS";
    const ImVec2 r = MeasureText(TextVariant::MonoValue, readout);
    float x = p.x + w - r.x - 28;
    const float indicator_w = train_.HasIndicator() ? train_.IndicatorWidth() + 8 : 0;
    if (x - indicator_w > pills_x + pills_w + 10) {
        ImGui::SetCursorScreenPos(ImVec2(x, bar.CenterY(r.y + 6)));
        HwReadoutPill(readout);
    } else {
        x = p.x + w - 2;  // without room for both, the training matters more
    }
    if (train_.Indicator(bar, x - 8)) editor_.mode = StudioMode::Train;
}

void StudioWorkspace::RenderMenus(SDL_Window* window) {
    const auto menu = [&](const char* label, const std::function<void()>& items) {
        MenuBarMenu(label, items, !confirm_open_);
        ImGui::SameLine(0, 0);
    };
    const auto show = [&](StudioMode mode, WorkspaceView view) {
        editor_.mode = mode;
        editor_.view = view;
    };

    menu(Word("menu.file"), [&] {
        if (MenuItem(Word("common.save_project"), {.shortcut = "Cmd/Ctrl+S"})) editor_.Save();
        if (MenuItem(Word("menu.export_brn"), {.disabled = !window})) ExportBrn(window);
        if (MenuItem(Word("menu.package"))) OpenExportModal();
        if (MenuItem(Word("menu.export_brain"))) export_brain_.Open(editor_);
        ImGui::Separator();
        if (MenuItem(Word("menu.import_model"), {.disabled = !window})) BrowseForModel(window);
        ImGui::Separator();
        if (MenuItem(Word("menu.close_project"))) RequestExit(Exit::ToHub);
    });
    const bool edit = editor_.mode == StudioMode::Edit;  // the scene only changes in Edit Mode
    menu(Word("menu.edit"), [&] {
        if (MenuItem(Word("menu.undo"), {.shortcut = "Cmd/Ctrl+Z", .disabled = !edit || !editor_.CanUndo()})) editor_.Undo();
        if (MenuItem(Word("menu.redo"), {.shortcut = "Cmd/Ctrl+Shift+Z", .disabled = !edit || !editor_.CanRedo()})) editor_.Redo();
        if (edit && !editor_.graph_focus) {
            ImGui::Separator();
            EditMenuItems(editor_);
        }
    });
    menu(Word("menu.view"), [&] {
        if (MenuItem(Word("view.scene"), {.selected = edit && editor_.view == WorkspaceView::Scene})) show(StudioMode::Edit, WorkspaceView::Scene);
        if (MenuItem(Word("view.blueprint"), {.selected = edit && editor_.view == WorkspaceView::Blueprint})) show(StudioMode::Edit, WorkspaceView::Blueprint);
        ImGui::Separator();
        if (MenuItem(Word("view.content"), {.selected = show_browser_})) show_browser_ = !show_browser_;
    });
    menu(Word("menu.simulation"), [&] {
        if (MenuItem(Word("menu.edit_mode"))) editor_.mode = StudioMode::Edit;
        if (MenuItem(Word("menu.preview_mode"))) editor_.mode = StudioMode::Preview;
        if (MenuItem(Word("menu.train_mode"))) editor_.mode = StudioMode::Train;
    });
    menu(Word("menu.help"), [&] {
        if (MenuItem(Word("view.settings_help"))) help_.Open();
        if (MenuItem(Word("about.title"))) about_open_ = true;
    });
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceMd, tokens::SpaceMd));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceSm, tokens::SpaceSm));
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
    const std::array<std::string_view, 2> kViews = {Word("view.scene"), Word("view.blueprint")};
    int tab = static_cast<int>(editor_.view);
    if (DockTabs("##views", kViews, &tab)) editor_.view = static_cast<WorkspaceView>(tab);
    const bool blueprint = editor_.view == WorkspaceView::Blueprint;
    if (!blueprint) editor_.graph_focus = false;  // never delete a node that cannot be seen
    if (blueprint) {
        blueprint_.Render(editor_);
        if (blueprint_.TakeCompileRequest()) compile_.Open(editor_.project);
    }
    else RenderSceneTab(window);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    ImGui::SameLine();

    Dock("##right", ImVec2(tokens::InspectorWidth, area.y), [&] { RenderInspector(); });
    ImGui::PopStyleVar();

    if (!ImGui::GetIO().WantTextInput && !autosave_.Found() && !confirm_open_ && !export_open_ && !model_dialog_.IsOpen() && !editor_.pending_move &&
        !(!blueprint && show_browser_ && browser_.HasKeyFocus()) &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false))) {
        if (editor_.graph_focus) DeleteGraphSelection(editor_);
        else DeleteSelected(editor_);
    }
}

void StudioWorkspace::UpdatePreview() {
    if (watching_ && editor_.mode != StudioMode::Train) {
        watching_ = false;
        viewport_.StartAt(edit_camera_);
    }
    if (editor_.mode != StudioMode::Preview) {
        if (preview_.Started()) {
            preview_.Stop();
            brain_.Leave();
            viewport_.StartAt(edit_camera_);
        }
        return;
    }
    editor_.graph_focus = false;
    const bool entering = !preview_.Started();
    if (entering) edit_camera_ = viewport_.camera;
    // Something may still replace the scene, such as an import from another project.
    if (entering || preview_.Revision() != editor_.Revision()) {
        preview_.Start(editor_.project, editor_.Revision());
        viewport_.ShowRobot(preview_.Project(), preview_.Poses());
    }
    brain_.Update(editor_, preview_, config_);
    preview_.Advance(static_cast<double>(ImGui::GetIO().DeltaTime));
    if (preview_.TakeBreakdown()) {
        editor_.toast.Show(Say("physics.started_over"), 8.0f);
    }
}

void StudioWorkspace::RenderPreviewMode() {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1, 1));
    const ImVec2 area = ImGui::GetContentRegionAvail();
    Dock("##left", ImVec2(tokens::HierarchyWidth, area.y), [&] { RenderHierarchyPanel(editor_); });
    ImGui::SameLine();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgViewport);
    ImGui::BeginChild("##preview_view", ImVec2(std::max(160.0f, area.x - tokens::HierarchyWidth - tokens::InspectorWidth - 2), area.y),
                      ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    const ImVec2 origin = ImGui::GetWindowPos();
    const float width = ImGui::GetWindowSize().x;
    viewport_.PreviewFrame(editor_, preview_.Project(), preview_.Poses());
    RenderPreviewHud(origin, width);
    ImGui::EndChild();
    ImGui::SameLine();

    Dock("##right", ImVec2(tokens::InspectorWidth, area.y), [&] {
        const auto ref = core::FindEntity(editor_.project, editor_.selected);
        PanelHeader(Word("live.title"), ref ? core::EntityName(editor_.project, *ref) : "");
        PaddedScroll("##live", [&] { RenderPreviewPanel(editor_, preview_, [&] { brain_.Render(editor_, preview_, config_); }); });
    });
    ImGui::PopStyleVar();
}

void StudioWorkspace::RenderTrainMode() {
    editor_.graph_focus = false;
    train_.Update(editor_, true);
    if (train_.CanWatch()) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1, 1));
        const ImVec2 area = ImGui::GetContentRegionAvail();
        if (!watching_) edit_camera_ = viewport_.camera;
        Dock("##robots", ImVec2(std::max(160.0f, area.x - tokens::TrainRightWidth - 1), area.y),
             [&] { watch_.Render(*train_.Current(), viewport_, config_, !watching_); });
        watching_ = true;
        ImGui::SameLine();
        Dock("##right", ImVec2(tokens::TrainRightWidth, area.y), [&] {
            PanelHeader(Word("card.training"), editor_.project.name);
            PaddedScroll("##train", [&] { train_.Render(editor_, config_, device_); });
        });
        ImGui::PopStyleVar();
        return;
    }
    PaddedScroll("##train", [&] {
        // A column in the middle, as wide as text reads well.
        const float room = ImGui::GetContentRegionAvail().x, width = std::min(room, tokens::ReadingWidth);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (room - width) * 0.5f);
        ImGui::BeginChild("##train_column", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
        train_.Render(editor_, config_, device_);
        ImGui::EndChild();
    });
}

void StudioWorkspace::RenderPreviewHud(ImVec2 origin, float width) {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceSm, 3));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8, origin.y + 8));
    HudPill("##hud_mode", [&] {
        TextColored(TextVariant::Control, tokens::Success, Word("menu.preview_mode"));
        ImGui::SameLine();
        char now[64];
        std::snprintf(now, sizeof(now), "| %u Hz | %.1f s", editor_.project.sim.physics_hz, preview_.Sim() ? preview_.Sim()->Time() : 0.0);
        Text(TextVariant::MonoValue, now);
    });

    if (preview_.Sim()) {
        static constexpr std::array<std::string_view, 4> kSpeeds = {"0.1x", "0.25x", "0.5x", "1x"};
        static constexpr std::array<float, 4> kFactors = {0.1f, 0.25f, 0.5f, 1.0f};
        // Right-aligned with the width it had last frame.
        ImGui::SetCursorScreenPos(ImVec2(origin.x + width - 8 - hud_width_, origin.y + 8));
        HudPill("##hud_play", [&] {
            ControlRow("##controls", {
                [&] {
                    if (Button(preview_.playing ? Word("common.pause") : Word("common.play"), {.variant = ButtonVariant::Success, .size = ButtonSize::Sm, .tooltip = "P"})) {
                        preview_.playing = !preview_.playing;
                    }
                },
                [&] { if (Button(Word("live.reset"), {.size = ButtonSize::Sm, .tooltip = Word("live.reset_tip")})) preview_.Reset(); },
                [&] {
                    int speed = static_cast<int>(std::find(kFactors.begin(), kFactors.end(), preview_.speed) - kFactors.begin());
                    if (FilterPills("##speed", kSpeeds, &speed)) preview_.speed = kFactors[static_cast<size_t>(speed)];
                },
                [&] { ToggleButton(Word("common.follow"), &viewport_.follow, ButtonSize::Sm); },
                [&] { ToggleButton(Word("field.rays"), &viewport_.show_rays, ButtonSize::Sm); },
                [&] { ToggleButton(Word("live.forces"), &viewport_.show_forces, ButtonSize::Sm); },
            });
        });
        hud_width_ = ImGui::GetItemRectSize().x;
    }
    ImGui::PopStyleVar();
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
    // The first tab is about what is selected, the second about the whole project. Their names say so.
    std::string name = editor_.graph_focus ? GraphSelectionName(editor_) : ref ? core::EntityName(editor_.project, *ref) : "";
    if (!editor_.graph_focus && editor_.Selection().size() > 1) name = Word("inspector.selection");
    if (name.empty()) name = editor_.graph_focus ? Word("entity.blueprint") : editor_.selected == kSelectTerrain ? Word("entity.terrain") : Word("entity.environment");
    PanelHeader(Word("inspector.title"), right_tab_ == 0 ? "" : editor_.project.name);
    PaddedScroll(right_tab_ == 0 ? (editor_.graph_focus ? "##node_details" : "##details") : "##settings", [&] {
        const std::string details = Say("inspector.details", {{"name", name}}), end = Say("inspector.details", {{"name", ""}});
        FilterPills("##tabs", std::array<std::string_view, 2>{details, Word("inspector.project_settings")}, &right_tab_, {.max_length = 26, .keep_end = end});
        if (right_tab_ != 0) help_.Marks([&] { RenderSettingsPanel(editor_, device_); });
        else if (editor_.graph_focus) RenderNodeDetails(editor_);
        else RenderDetailsPanel(editor_, &viewport_.Models());
    });
}

void StudioWorkspace::RenderViewport() {
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();

    viewport_.EditFrame(editor_);

    const char* const kToolNames[] = {Word("tool.move"), Word("tool.rotate"), Word("field.scale"), Word("tool.raise"), Word("tool.lower"), Word("tool.smooth"), Word("tool.place_tree"), Word("card.trigger")};
    static constexpr const char* kGlyphs[] = {"M", "R", "S", "+", "-", "~", "T", "V"};

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceSm, 3));
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8, origin.y + 8));
    HudPill("##hud_mode", [&] {
        TextColored(TextVariant::Control, tokens::AccentHover, Word("menu.edit_mode"));
        ImGui::SameLine();
        Text(TextVariant::Label, TextTone::Secondary, Word("tool.mouse"));
    });
    const std::string tool = Say("tool.current", {{"tool", kToolNames[static_cast<size_t>(editor_.tool)]}});
    ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - MeasureText(TextVariant::Control, tool).x - 26, origin.y + 8));
    HudPill("##hud_tool", [&] { Text(TextVariant::Control, tool); });

    ImGui::SetCursorScreenPos(ImVec2(origin.x + 8, origin.y + 48));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::FloatOverlayBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceXs, tokens::SpaceXs));
    ImGui::BeginChild("##tools", ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY);
    for (int i = 0; i < 8; ++i) {
        const auto t = static_cast<EditTool>(i);
        const bool sculpt = t == EditTool::Raise || t == EditTool::Lower || t == EditTool::Smooth;
        ImGui::BeginDisabled(sculpt);  // sculpting arrives in Step 12
        if (ToolButton(kToolNames[i], kGlyphs[i], editor_.tool == t, kToolNames[i])) editor_.tool = t;
        ImGui::EndDisabled();
    }
    Gap(tokens::SpaceXs);
    static constexpr const char* kMirror[] = {"|", "X", "Y", "Z"};
    if (ToolButton("mirror", kMirror[editor_.mirror_axis + 1], editor_.mirror_axis >= 0,
                   Word("tool.mirror_tip"))) {
        editor_.mirror_axis = editor_.mirror_axis == 2 ? -1 : editor_.mirror_axis + 1;
    }
    if (ToolButton("icons", viewport_.show_icons ? "eye" : "eye-off", viewport_.show_icons, Word("tool.icons_tip"))) viewport_.show_icons = !viewport_.show_icons;
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void StudioWorkspace::RenderStatusBar() {
    const std::string trainer = config_.Python().Summary();
    const std::array<std::pair<std::string_view, std::string_view>, 3> left = {{
        {Word("status.project"), editor_.project.name}, {Word("field.physics"), "C++ libmujoco"}, {Word("card.trainer"), trainer}}};
    const std::string rates = std::to_string(editor_.project.sim.physics_hz) + "/" +
                              std::to_string(editor_.project.sim.brain_hz) + " Hz";
    const core::RobotTotals robot = core::TotalsOf(editor_.project);
    const std::string rig = Say("status.rig_value", {{"engines", robot.engines}, {"sensors", robot.sensors}});
    const std::string copied = autosave_.CopyTime(), unsaved = copied.empty() ? Word("common.unsaved") : Say("status.unsaved_copy", {{"time", copied}});
    const std::array<StatusBarRightItem, 3> right = {{
        {Word("status.rig"), rig, tokens::TextPrimary},
        {Word("status.rates"), rates, tokens::TextPrimary},
        {Word("menu.file"), editor_.Dirty() ? std::string_view(unsaved) : Word("common.saved"), editor_.Dirty() ? tokens::Warning : tokens::Success}}};
    StatusBar(left, right);
}

void StudioWorkspace::OpenExportModal() {
    export_open_ = true;
    trained_ = !core::FindBrains(editor_.project.project_dir).empty();
}

void StudioWorkspace::ExportBrn(SDL_Window* window) {
    if (window && editor_.Save()) {
        dialogs_.SaveFile(window, kExportBrn, {{Word("workspace.file.brn"), "brn"}},
                          editor_.project.project_dir + ".brn");
    }
}

void StudioWorkspace::BrowseForMjz(SDL_Window* window) {
    if (window) dialogs_.SaveFile(window, kExportMjz, {{Word("workspace.file.mjz"), "mjz"}}, editor_.project.project_dir + ".mjz");
}

void StudioWorkspace::BrowseForModel(SDL_Window* window) {
    if (window) dialogs_.OpenFile(window, kImportModel, {{Word("workspace.file.model"), "glb;gltf;obj;stl"}}, "");
}

void StudioWorkspace::ImportModel(const std::filesystem::path& file) {
    std::string rel, err;
    if (!ImportModelFile(file, editor_.project.project_dir, rel, err)) {
        editor_.toast.Show(Say("workspace.import_failed", {{"error", err}}), 8.0f);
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
    editor_.toast.Show(core::WithDiskNote(Say("workspace.model_imported", {{"file", std::filesystem::path(rel).filename().string()}}), editor_.project.project_dir), 6.0f);
}

void StudioWorkspace::GreetImported() {
    const auto& p = editor_.project;
    std::set<std::string> heavy;
    const auto look = [&](const auto& items) {
        for (const auto& item : items) {
            const auto model = item.glb_relpath.empty() ? nullptr : viewport_.Models().Get(p.project_dir, item.glb_relpath);
            if (model && IsHeavy(*model)) heavy.insert(std::filesystem::path(item.glb_relpath).filename().string());
        }
    };
    look(p.parts);
    look(p.obstacles);
    std::string text = core::WithDiskNote(Say("workspace.package_imported", {{"project", p.name}}), p.project_dir);
    if (!heavy.empty()) text = Say("workspace.heavy_models", {{"done", text}, {"files", core::ListText(std::vector(heavy.begin(), heavy.end()), 3)}});
    editor_.toast.Show(text, 10.0f);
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
        editor_.toast.Show(Say("workspace.could_not_read", {{"file", rel}}), 6.0f);
    }
}

void StudioWorkspace::RenderConfirmExit() {
    if (!confirm_open_) return;
    const auto leave = [&] {
        autosave_.Clear();
        exit_ = pending_exit_;
        confirm_open_ = false;
        ImGui::CloseCurrentPopup();
    };
    ModalCard("##confirm_exit", Word("common.unsaved"), &confirm_open_, 420,
        [&] { Text(TextVariant::Body, Say("workspace.save_question", {{"project", editor_.project.name}})); },
        [&] {
            if (Button(Word("workspace.save"), {.variant = ButtonVariant::Primary}) && editor_.Save()) leave();
            ImGui::SameLine();
            if (Button(Word("workspace.dont_save"), {.variant = ButtonVariant::Danger})) leave();
            ImGui::SameLine();
            if (Button(Word("common.cancel"))) {
                confirm_open_ = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

void StudioWorkspace::RenderRecovery() {
    if (!autosave_.Found()) return;
    bool open = true;
    ModalCard("##recovery", Word("recovery.title"), &open, 460,
        [&] {
            const auto& copy = *autosave_.Found();
            Paragraph(TextVariant::Body, TextTone::Primary, Say("recovery.about", {{"project", editor_.project.name}, {"time", copy.time}}));
            Gap(tokens::SpaceSm);
            if (copy.saved_since) Notice(NoticeTone::Warning, Word("recovery.saved_since"));
            else Paragraph(TextVariant::Label, TextTone::Secondary, Word("recovery.safe"));
        },
        [&] {
            const auto answer = [&](bool restore) {
                const std::string time = autosave_.Found()->time;
                if (auto copy = autosave_.Answer(restore, editor_.Revision() + 1)) {
                    editor_.Recover(std::move(*copy));
                    browser_.Refresh(editor_.project);
                    editor_.toast.Show(Say("recovery.restored", {{"time", time}}), 6.0f);
                }
                ImGui::CloseCurrentPopup();
            };
            if (Button(Word("recovery.restore"), {.variant = ButtonVariant::Primary})) answer(true);
            ImGui::SameLine();
            if (autosave_.Found() && Button(Word("recovery.discard"), {.variant = ButtonVariant::Danger, .tooltip = Word("recovery.discard_tip")})) answer(false);
            ImGui::SameLine();
            if (autosave_.Found() && Button(Word("recovery.later"), {.tooltip = Word("recovery.later_tip")})) open = false;
        });
    if (!open) exit_ = Exit::ToHub;
}

void StudioWorkspace::HandleShortcuts() {
    if (autosave_.Found() || confirm_open_ || model_dialog_.IsOpen() || editor_.pending_move) {
        editor_.menu_open = true;  // the Esc that closes it is not for the scene
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) editor_.Save();
    if (ImGui::GetIO().WantTextInput) return;
    if (editor_.mode == StudioMode::Preview && ImGui::IsKeyChordPressed(ImGuiKey_P)) preview_.playing = !preview_.playing;
    if (editor_.mode != StudioMode::Edit) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) editor_.Undo();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) editor_.Redo();
    const bool in_browser = editor_.view == WorkspaceView::Scene && show_browser_ && browser_.HasKeyFocus();
    if (!editor_.graph_focus && !export_open_ && !in_browser) HandleSceneKeys(editor_);
}

void StudioWorkspace::HandleDialogs() {
    for (const auto& r : dialogs_.Poll()) {
        if (!r.error.empty()) {
            editor_.toast.Show(Say("error.dialog", {{"error", r.error}}), 6.0f);
            continue;
        }
        std::string err;
        std::filesystem::path path = r.path;
        switch (r.tag) {
            case kImportModel: ImportModel(path); break;
            case kExportBrn:
                if (path.extension() != ".brn") path += ".brn";
                editor_.toast.Show(ExportBrnPackage(editor_.project.project_dir, path, err)
                                       ? core::WithDiskNote(Say("workspace.exported", {{"file", path.filename().string()}}), path)
                                       : Say("workspace.export_failed", {{"error", err}}), 6.0f);
                break;
            case kExportMjz:
                if (path.extension() != ".mjz") path += ".mjz";
                editor_.toast.Show(core::ExportMjz(editor_.project, path, err) ? core::WithDiskNote(Say("workspace.exported", {{"file", path.filename().string()}}), path)
                                                                               : Say("workspace.export_failed", {{"error", err}}), 6.0f);
                break;
            case kImportEnvironment:
            case kImportRobot: {
                const bool env = r.tag == kImportEnvironment;
                if (env ? ImportEnvironmentFrom(path, editor_.project, err)
                        : ImportRobotRigFrom(path, editor_.project, err)) {
                    editor_.Changed();
                    browser_.Refresh(editor_.project);
                    editor_.selected = env ? kSelectEnvironment : kSelectRobot;
                    editor_.toast.Show(core::WithDiskNote(Say(env ? "workspace.environment_imported" : "workspace.robot_imported", {{"project", path.filename().string()}}),
                                                          editor_.project.project_dir), 6.0f);
                } else {
                    editor_.toast.Show(Say("workspace.import_failed", {{"error", err}}), 6.0f);
                }
                break;
            }
        }
    }
}

}  // namespace boron::studio
