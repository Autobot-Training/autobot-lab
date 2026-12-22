#include "studio/panels/welcome_panel.h"

#include "core/scene_ops.h"
#include "studio/package.h"
#include "studio/serializer.h"
#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"
#include "studio/ui/typography.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_misc.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace autobot::studio {

namespace {

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](unsigned char a, unsigned char b) {
            return std::tolower(a) == std::tolower(b);
        });
    return it != haystack.end();
}

template <size_t N>
void CopyStringToBuffer(const std::string& src, std::array<char, N>& dst) {
    std::snprintf(dst.data(), dst.size(), "%s", src.c_str());
}

ui::ProjectThumbKind ResolveThumbKind(const RecentProjectEntry& entry) noexcept {
    if (entry.is_imported) {
        return ui::ProjectThumbKind::WindyCanyon;
    }
    if (entry.template_id == "starter_rc_plane" || entry.template_id == "aerial_rc_flight") {
        return ui::ProjectThumbKind::AerialFlight;
    }
    if (entry.template_id == "ground_rover_maze") {
        return ui::ProjectThumbKind::GroundRobot;
    }
    return ui::ProjectThumbKind::EmptySandbox;
}

core::ProjectTemplateKind TemplateKindFromIndex(int idx) noexcept {
    switch (idx) {
        case 0: return core::ProjectTemplateKind::StarterRcPlane;
        case 1: return core::ProjectTemplateKind::GroundRoverMaze;
        case 2:
        default: return core::ProjectTemplateKind::EmptyArena;
    }
}

int IndexFromTemplateKind(core::ProjectTemplateKind kind) noexcept {
    switch (kind) {
        case core::ProjectTemplateKind::StarterRcPlane:  return 0;
        case core::ProjectTemplateKind::GroundRoverMaze: return 1;
        case core::ProjectTemplateKind::EmptyArena:
        case core::ProjectTemplateKind::BlankImportGlb:
        default: return 2;
    }
}

}  // namespace

WelcomePanel::WelcomePanel(AppConfigManager& config, const core::BuildInfo& build_info)
    : config_(config), build_info_(build_info) {
    CopyStringToBuffer("RC_Plane_Forest_A_to_B", new_project_name_);
    CopyStringToBuffer(config_.DefaultProjectsDir(), new_project_parent_);
    CopyStringToBuffer(config_.CustomPythonPath(), custom_python_buf_);
    CopyStringToBuffer(config_.DefaultProjectsDir(), default_projects_buf_);

    for (size_t i = 0; i < dialog_contexts_.size(); ++i) {
        dialog_contexts_[i].panel = this;
        dialog_contexts_[i].kind = static_cast<DialogKind>(i);
    }
}

void SDLCALL WelcomePanel::OnNativeDialogFinished(
    void* userdata,
    const char* const* filelist,
    int filter) {
    (void)filter;
    auto* ctx = static_cast<DialogCallbackContext*>(userdata);
    if (!ctx || !ctx->panel) {
        return;
    }

    PendingDialogResult result{};
    result.kind = ctx->kind;

    if (filelist == nullptr) {
        result.error_msg = SDL_GetError();
    } else if (filelist[0] != nullptr) {
        result.chosen_path = filelist[0];
    } else {
        return;  // Clean user cancel
    }

    std::lock_guard<std::mutex> lock(ctx->panel->dialog_mutex_);
    ctx->panel->pending_dialogs_.push_back(std::move(result));
}

void WelcomePanel::TriggerNativeFolderDialog(
    SDL_Window* window,
    DialogKind kind,
    const std::string& start_dir) {
    if (!window) {
        toast_.Show("Folder picker unavailable in headless mode");
        return;
    }
    auto& ctx = dialog_contexts_[static_cast<size_t>(kind)];
    const char* default_loc = start_dir.empty() ? nullptr : start_dir.c_str();
    SDL_ShowOpenFolderDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, default_loc, false);
}

void WelcomePanel::TriggerNativeFileDialog(
    SDL_Window* window,
    DialogKind kind,
    bool alab_filter) {
    if (!window) {
        toast_.Show("File picker unavailable in headless mode");
        return;
    }
    static constexpr SDL_DialogFileFilter kAlabFilters[] = {
        {"Autobot Lab Package (.alab)", "alab;zip"},
        {"All Files", "*"},
    };
    auto& ctx = dialog_contexts_[static_cast<size_t>(kind)];
    if (alab_filter) {
        const char* start = config_.DefaultProjectsDir().empty() ? nullptr : config_.DefaultProjectsDir().c_str();
        SDL_ShowOpenFileDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, kAlabFilters, 2, start, false);
    } else {
        SDL_ShowOpenFileDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, nullptr, 0, nullptr, false);
    }
}

void WelcomePanel::ProcessPendingDialogResults(std::optional<core::ProjectData>& out_opened) {
    std::vector<PendingDialogResult> results;
    {
        std::lock_guard<std::mutex> lock(dialog_mutex_);
        results.swap(pending_dialogs_);
    }

    for (const auto& res : results) {
        if (!res.error_msg.empty()) {
            banner_error_ = "Dialog error: " + res.error_msg;
            continue;
        }
        if (res.chosen_path.empty()) {
            continue;
        }

        switch (res.kind) {
            case DialogKind::OpenExistingProjectDir:
                TryOpenProjectDirectory(res.chosen_path, false, out_opened);
                break;
            case DialogKind::ImportAlabPackage: {
                std::error_code ec;
                const std::filesystem::path chosen(res.chosen_path);
                if (std::filesystem::is_directory(chosen, ec) && !ec) {
                    TryOpenProjectDirectory(res.chosen_path, true, out_opened);
                } else {
                    ImportPackage(res.chosen_path, out_opened);
                }
                break;
            }
            case DialogKind::ChooseNewProjectParentDir:
                CopyStringToBuffer(res.chosen_path, new_project_parent_);
                break;
            case DialogKind::ChooseDefaultProjectsDir:
                CopyStringToBuffer(res.chosen_path, default_projects_buf_);
                config_.SetDefaultProjectsDir(res.chosen_path);
                toast_.Show("Updated default projects folder");
                break;
            case DialogKind::ChoosePythonExecutable:
                CopyStringToBuffer(res.chosen_path, custom_python_buf_);
                config_.SetCustomPythonPath(res.chosen_path);
                toast_.Show("Updated Python interpreter");
                break;
        }
    }
}

void WelcomePanel::OpenNewProjectModal(core::ProjectTemplateKind preset_template) {
    new_template_idx_ = IndexFromTemplateKind(preset_template);
    if (std::strlen(new_project_parent_.data()) == 0) {
        CopyStringToBuffer(config_.DefaultProjectsDir(), new_project_parent_);
    }
    switch (preset_template) {
        case core::ProjectTemplateKind::StarterRcPlane:
            CopyStringToBuffer("RC_Plane_Forest_A_to_B", new_project_name_);
            break;
        case core::ProjectTemplateKind::GroundRoverMaze:
            CopyStringToBuffer("Ground_Rover_Maze", new_project_name_);
            break;
        case core::ProjectTemplateKind::EmptyArena:
        case core::ProjectTemplateKind::BlankImportGlb:
            CopyStringToBuffer("Empty_Terrain_Sandbox", new_project_name_);
            break;
    }
    modal_error_.clear();
    new_modal_open_ = true;
}

bool WelcomePanel::TryOpenProjectDirectory(
    const std::string& dir_path,
    bool mark_imported,
    std::optional<core::ProjectData>& out_opened) {
    core::ProjectData loaded;
    std::string err;
    if (!LoadProjectFromDisk(dir_path, loaded, err)) {
        banner_error_ = err;
        config_.RefreshDiskStatus();
        return false;
    }

    banner_error_.clear();
    config_.TouchRecentProject(
        loaded.name,
        loaded.project_dir,
        loaded.RigSummaryLabel(),
        loaded.template_id,
        loaded.sim.parallel_instances,
        mark_imported,
        loaded.trainer.algo);
    out_opened = std::move(loaded);
    return true;
}

bool WelcomePanel::ImportPackage(
    const std::string& archive_path,
    std::optional<core::ProjectData>& out_opened) {
    core::ProjectData unpacked;
    std::string err;
    if (!ImportAlabPackage(archive_path, config_.DefaultProjectsDir(), unpacked, err)) {
        banner_error_ = err;
        return false;
    }
    return TryOpenProjectDirectory(unpacked.project_dir, true, out_opened);
}

std::optional<core::ProjectData> WelcomePanel::Render(
    SDL_Window* window,
    std::string_view gpu_driver) {
    std::optional<core::ProjectData> opened_project;
    ProcessPendingDialogResults(opened_project);
    if (opened_project.has_value()) {
        return opened_project;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    constexpr ImGuiWindowFlags kShellFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::tokens::BgVoid);

    if (ImGui::Begin("##AutobotProjectHubShell", nullptr, kShellFlags)) {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);

        // 1. Top App Shell Bar (#menu-bar, 36px — lines 242-307, 1040-1068)
        RenderTopBar(gpu_driver);

        // 2. Center Workspace (#frame-hub — lines 445-531, 1074-1198)
        const float workspace_h = std::max(
            120.0f,
            vp->Size.y - ui::tokens::MenuBarHeight - ui::tokens::StatusBarHeight);

        // Left Sidebar (.hub-sidebar, 220px, BgPanel #1B1F27 — fixed non-scrollable)
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::tokens::BgPanel);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 12.0f));
        if (ImGui::BeginChild("##HubSidebar",
                              ImVec2(ui::tokens::HubSidebarWidth, workspace_h),
                              ImGuiChildFlags_AlwaysUseWindowPadding,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::SetScrollY(0.0f);
            RenderSidebar(window);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // 1px vertical hairline border between sidebar & main
        ImDrawList* shell_dl = ImGui::GetWindowDrawList();
        const float border_x = vp->Pos.x + ui::tokens::HubSidebarWidth;
        const float ws_top   = vp->Pos.y + ui::tokens::MenuBarHeight;
        shell_dl->AddLine(
            ImVec2(border_x - 1.0f, ws_top),
            ImVec2(border_x - 1.0f, ws_top + workspace_h),
            ui::ToImU32(ui::tokens::Border),
            1.0f);

        ImGui::SetCursorScreenPos(ImVec2(border_x, ws_top));

        // Right Main Hub Area (.hub-main, BgVoid #13161B, padding 18px 24px)
        const float main_w = std::max(120.0f, vp->Size.x - ui::tokens::HubSidebarWidth);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::tokens::BgVoid);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 18.0f));
        if (ImGui::BeginChild("##HubMain", ImVec2(main_w, workspace_h),
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
            if (!banner_error_.empty()) {
                ui::ValidationBanner(false, banner_error_);
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
            }

            switch (active_section_) {
                case SidebarSection::RecentProjects:
                case SidebarSection::StarterTemplates:
                    RenderProjectsAndTemplatesMain(window, opened_project);
                    break;
                case SidebarSection::Settings:
                    RenderSettingsMain(window, gpu_driver);
                    break;
                case SidebarSection::Docs:
                    RenderDocsMain();
                    break;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // 3. Bottom Status Bar (#status-bar, 24px — lines 323-338, 1660-1670)
        ImGui::SetCursorScreenPos(ImVec2(vp->Pos.x, ws_top + workspace_h));
        RenderBottomStatusBar(gpu_driver);

        // 4. Modals & Bottom-Right Toast
        RenderNewProjectModal(window, opened_project);
        RenderRenameModal();
        toast_.Render(ImGui::GetIO().DeltaTime);
    } else {
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
    }
    ImGui::End();

    return opened_project;
}

void WelcomePanel::RenderTopBar(std::string_view gpu_driver) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p_min = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p_max(p_min.x + w, p_min.y + ui::tokens::MenuBarHeight);

    dl->AddRectFilled(p_min, p_max, ui::ToImU32(ui::tokens::BgVoid));
    dl->AddLine(ImVec2(p_min.x, p_max.y - 1.0f), ImVec2(p_max.x, p_max.y - 1.0f),
                ui::ToImU32(ui::tokens::Border), 1.0f);

    // Brand icon + title + // version (vertically centered inside MenuBarHeight)
    const float logo_sz = 18.0f;
    const float title_h = ui::MeasureText(ui::TextVariant::HeadingSm, "AUTOBOT LAB").y;
    const float ver_h   = ui::MeasureText(ui::TextVariant::MonoValue, "//").y;

    ImGui::SetCursorScreenPos(ImVec2(p_min.x + 12.0f, std::floor(p_min.y + (ui::tokens::MenuBarHeight - logo_sz) * 0.5f)));
    ui::AppLogoIcon(logo_sz);

    ImGui::SetCursorScreenPos(ImVec2(p_min.x + 12.0f + logo_sz + 8.0f,
                                     std::floor(p_min.y + (ui::tokens::MenuBarHeight - title_h) * 0.5f)));
    ui::Text(ui::TextVariant::HeadingSm, "AUTOBOT LAB");

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x,
                                     std::floor(p_min.y + (ui::tokens::MenuBarHeight - ver_h) * 0.5f)));
    const std::string ver_tag = "// motor_agnostic_rl_v" + std::string(build_info_.version);
    ui::Text(ui::TextVariant::MonoValue, ui::TextTone::Secondary, ver_tag);

    // Right Hardware Readout Pill (line 1067)
    const int fps = static_cast<int>(ImGui::GetIO().Framerate + 0.5f);
    const std::string readout =
        "MuJoCo: Offline | GPU: " + std::string(gpu_driver) + " | " + std::to_string(fps) + " FPS";
    const ImVec2 r_sz = ui::MeasureText(ui::TextVariant::MonoValue, readout);
    const float pill_w = r_sz.x + 18.0f;
    const float pill_h = r_sz.y + 6.0f;
    if (w > pill_w + 260.0f) {
        ImGui::SetCursorScreenPos(ImVec2(p_max.x - pill_w - 10.0f,
                                         std::floor(p_min.y + (ui::tokens::MenuBarHeight - pill_h) * 0.5f)));
        ui::HwReadoutPill(readout);
    }

    ImGui::SetCursorScreenPos(ImVec2(p_min.x, p_max.y));
}

void WelcomePanel::RenderSidebar(SDL_Window* window) {
    // Top Navigation Items (.hub-nav { margin-bottom: 2px } — lines 455-473, 1076-1079)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f));
    if (ui::HubNavItem("##nav_recent", "Recent Projects", active_section_ == SidebarSection::RecentProjects)) {
        active_section_ = SidebarSection::RecentProjects;
    }
    if (ui::HubNavItem("##nav_templates", "Starter Templates", active_section_ == SidebarSection::StarterTemplates)) {
        active_section_ = SidebarSection::StarterTemplates;
        scroll_to_templates_ = true;
    }
    if (ui::HubNavItem("##nav_settings", "Settings", active_section_ == SidebarSection::Settings)) {
        active_section_ = SidebarSection::Settings;
    }
    if (ui::HubNavItem("##nav_docs", "Docs & Tutorials", active_section_ == SidebarSection::Docs)) {
        active_section_ = SidebarSection::Docs;
    }
    ImGui::PopStyleVar();

    // Bottom Action Buttons (.hub-footer-btns { gap: 6px; padding-top: 10px } — lines 474, 1080-1084)
    const float btn_h = ui::MeasureText(ui::TextVariant::Control, "+ New Project").y + 10.0f;
    constexpr float kBtnGap = 6.0f;
    constexpr float kTopPad = 10.0f;
    constexpr float kBottomPad = 12.0f;
    const float footer_total_h = kTopPad + 3.0f * btn_h + 2.0f * kBtnGap + kBottomPad;

    const float sep_local_y = std::max(ImGui::GetCursorPosY() + 10.0f,
                                       ImGui::GetWindowHeight() - footer_total_h);
    ImGui::SetCursorPosY(sep_local_y);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 sep_pos = ImGui::GetCursorScreenPos();
    const float inner_w = ImGui::GetContentRegionAvail().x;
    dl->AddLine(sep_pos, ImVec2(sep_pos.x + inner_w, sep_pos.y), ui::ToImU32(ui::tokens::Border), 1.0f);

    ImGui::SetCursorPosY(sep_local_y + kTopPad);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, kBtnGap));

    if (ui::Button("+ New Project", {.variant = ui::ButtonVariant::Primary, .width = -1.0f})) {
        OpenNewProjectModal(core::ProjectTemplateKind::StarterRcPlane);
    }
    if (ui::Button("Open Folder...", {.variant = ui::ButtonVariant::Secondary, .width = -1.0f})) {
        TriggerNativeFolderDialog(window, DialogKind::OpenExistingProjectDir, config_.DefaultProjectsDir());
    }
    if (ui::Button("Import .alab Package", {.variant = ui::ButtonVariant::Secondary, .width = -1.0f})) {
        TriggerNativeFileDialog(window, DialogKind::ImportAlabPackage, true);
    }

    ImGui::PopStyleVar();
}

void WelcomePanel::RenderProjectsAndTemplatesMain(
    SDL_Window* window,
    std::optional<core::ProjectData>& out_opened) {
    const float avail_w = ImGui::GetContentRegionAvail().x;

    // 1. .hub-top Header Row (lines 1087-1100)
    const ImVec2 top_start = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    ui::Text(ui::TextVariant::HeadingLg, "Recent Projects (1 Project = 1 Scene)");
    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary,
             "Native C++20 libmujoco · CPU-First PyTorch PPO/SAC");
    ImGui::EndGroup();

    static constexpr std::array<std::string_view, 3> kFilters = {"All", "Local", "Imported"};
    float filter_bar_w = 8.0f;
    for (const auto& f : kFilters) {
        filter_bar_w += ui::MeasureText(ui::TextVariant::Control, f).x + 18.0f;
    }
    constexpr float kSearchW = 195.0f;
    const float right_controls_w = kSearchW + 8.0f + filter_bar_w;
    const float left_title_w = ui::MeasureText(ui::TextVariant::HeadingLg, "Recent Projects (1 Project = 1 Scene)").x;

    if (avail_w > left_title_w + right_controls_w + 24.0f) {
        ImGui::SetCursorScreenPos(ImVec2(top_start.x + avail_w - right_controls_w, top_start.y + 4.0f));
    } else {
        ImGui::Dummy(ImVec2(0.0f, 8.0f));
    }

    ui::SearchInput("##hub_search", "Search projects...", search_buf_.data(), search_buf_.size(), kSearchW);
    ImGui::SameLine(0.0f, 8.0f);
    ui::FilterPills("hub_filter_pills", kFilters, &hub_filter_idx_);

    ImGui::Dummy(ImVec2(0.0f, 14.0f));

    // 2. 3-Column .proj-grid (lines 484-519, 1102-1189)
    constexpr float kGridGap = 12.0f;
    const int cols = (avail_w >= 660.0f) ? 3 : ((avail_w >= 430.0f) ? 2 : 1);
    const float card_w = std::floor((avail_w - kGridGap * static_cast<float>(cols - 1)) / static_cast<float>(cols));

    const auto& recents = config_.RecentProjects();
    const std::string_view query(search_buf_.data());
    std::string pending_remove_dir;

    int grid_slot = 0;
    auto advance_grid_slot = [&]() {
        ++grid_slot;
        if (grid_slot % cols != 0) {
            ImGui::SameLine(0.0f, kGridGap);
        } else {
            ImGui::Dummy(ImVec2(0.0f, kGridGap));
        }
    };

    for (size_t i = 0; i < recents.size(); ++i) {
        const auto& entry = recents[i];
        if (hub_filter_idx_ == 1 && entry.is_imported) continue;
        if (hub_filter_idx_ == 2 && !entry.is_imported) continue;
        if (!ContainsCaseInsensitive(entry.name, query) &&
            !ContainsCaseInsensitive(entry.bot_summary, query) &&
            !ContainsCaseInsensitive(entry.project_dir, query)) {
            continue;
        }

        std::string status_txt = "READY";
        ui::ChipTone status_tone = ui::ChipTone::Green;
        if (!entry.exists_on_disk) {
            status_txt = "MISSING";
            status_tone = ui::ChipTone::Red;
        } else if (entry.template_id == "empty_arena" || entry.template_id == "blank_import_glb") {
            status_txt = "DRAFT";
            status_tone = ui::ChipTone::Neutral;
        } else if (entry.template_id == "ground_rover_maze") {
            status_txt = "LiDAR [16]";
            status_tone = ui::ChipTone::Teal;
        } else if (entry.is_imported) {
            status_txt = ".alab";
            status_tone = ui::ChipTone::Amber;
        }

        std::vector<ui::ProjectCardChip> chips;
        if (entry.is_imported) {
            chips.push_back({".alab", ui::ChipTone::Neutral});
        }
        chips.push_back({std::to_string(entry.parallel_forks) + " Forks", ui::ChipTone::Blue});
        chips.push_back({entry.rl_algo, ui::ChipTone::Neutral});
        chips.push_back({entry.RelativeTimeLabel(), ui::ChipTone::Neutral});

        const std::string card_id = "recent_card_" + std::to_string(i);
        const bool clicked = ui::ProjectCard(card_id.c_str(), ui::ProjectCardProps{
            .title = entry.name,
            .description = entry.bot_summary,
            .status_chip_text = status_txt,
            .status_chip_tone = status_tone,
            .thumb_kind = ResolveThumbKind(entry),
            .meta_chips = chips,
            .width = card_w,
        });

        if (clicked) {
            if (entry.exists_on_disk) {
                TryOpenProjectDirectory(entry.project_dir, entry.is_imported, out_opened);
            } else {
                banner_error_ = "Project folder missing on disk: " + entry.project_dir;
            }
        }

        // Right-click context menu on each card (Open, Reveal in OS File Manager, Remove)
        const std::string popup_id = "recent_ctx_" + std::to_string(i);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            ImGui::OpenPopup(popup_id.c_str());
        }
        if (ImGui::BeginPopup(popup_id.c_str())) {
            if (entry.exists_on_disk && ImGui::MenuItem("Open Project")) {
                TryOpenProjectDirectory(entry.project_dir, entry.is_imported, out_opened);
            }
            if (entry.exists_on_disk && ImGui::MenuItem("Rename")) {
                OpenRenameModal(entry);
            }
            if (ImGui::MenuItem("Reveal in Finder / Explorer")) {
                const std::string url = "file://" + entry.project_dir;
                SDL_OpenURL(url.c_str());
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Remove from Recent")) {
                pending_remove_dir = entry.project_dir;
            }
            ImGui::EndPopup();
        }

        advance_grid_slot();
    }

    // Two dashed action cards inside .proj-grid (lines 1178-1188, matching 210px ProjectCard height)
    if (ui::DashedActionCard(
            "##dashed_create_new",
            ImVec2(card_w, 210.0f),
            "+",
            ui::tokens::Accent,
            "+ Create New Project from Template",
            "Initialize 1-scene project folder")) {
        OpenNewProjectModal(core::ProjectTemplateKind::StarterRcPlane);
    }
    advance_grid_slot();

    if (ui::DashedActionCard(
            "##dashed_import_alab",
            ImVec2(card_w, 210.0f),
            "v",
            ui::tokens::NodeInputsPin,
            "Import .alab Project",
            "Unpack portable archive via miniz")) {
        TriggerNativeFileDialog(window, DialogKind::ImportAlabPackage, true);
    }
    if (grid_slot % cols != 0) {
        ImGui::NewLine();
    }

    if (!pending_remove_dir.empty()) {
        config_.RemoveRecentProject(pending_remove_dir);
    }

    ImGui::Dummy(ImVec2(0.0f, 20.0f));

    // 3. Starter Templates Section (.tpl-grid — lines 1191-1196)
    if (scroll_to_templates_) {
        ImGui::SetScrollHereY(0.15f);
        scroll_to_templates_ = false;
    }

    ui::Text(ui::TextVariant::CardTitle, "Starter Templates");
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    struct StarterTplSpec {
        const char* id;
        const char* title;
        const char* desc;
        core::ProjectTemplateKind kind;
    };
    static constexpr std::array<StarterTplSpec, 3> kStarterTemplates = {{
        {"tpl_aerial_rc",
         "Aerial RC Flight",
         "Pre-rigged plane .glb with 1 Thruster, 3 Wing Hinges, and aerodynamic drag callback.",
         core::ProjectTemplateKind::StarterRcPlane},
        {"tpl_ground_rover",
         "Ground Rover Maze",
         "Differential-drive chassis with RayFan LiDAR and cylinder obstacle course.",
         core::ProjectTemplateKind::GroundRoverMaze},
        {"tpl_blank_scene",
         "Blank 1-Scene Project",
         "Flat terrain with Spawn A, Goal B, and empty actuator/sensor slots.",
         core::ProjectTemplateKind::EmptyArena},
    }};

    for (size_t t = 0; t < kStarterTemplates.size(); ++t) {
        if (t > 0 && static_cast<int>(t) % cols != 0) {
            ImGui::SameLine(0.0f, kGridGap);
        } else if (t > 0) {
            ImGui::Dummy(ImVec2(0.0f, kGridGap));
        }

        if (ui::TemplateCard(
                kStarterTemplates[t].id,
                kStarterTemplates[t].title,
                kStarterTemplates[t].desc,
                card_w)) {
            OpenNewProjectModal(kStarterTemplates[t].kind);
        }
    }

    ImGui::Dummy(ImVec2(0.0f, 16.0f));
}

void WelcomePanel::RenderSettingsMain(SDL_Window* window, std::string_view gpu_driver) {
    ui::Text(ui::TextVariant::HeadingLg, "Global Software, Packages & Workspace");
    ImGui::Dummy(ImVec2(0.0f, 3.0f));
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary,
             "Manage Python RL dependencies, native physics/GPU runtime status, and default project directories.");
    ImGui::Dummy(ImVec2(0.0f, 14.0f));

    // Card 1: Python & RL Packages
    const auto& py = config_.PythonStatus();
    ui::CardBox("hub_python_card", "Python & RL Packages", [&] {
        // Package status chips
        if (py.python_found) {
            ui::Chip("Python " + py.version_string, ui::ChipTone::Green);
        } else {
            ui::Chip("Python 3: Missing", ui::ChipTone::Red);
        }
        ImGui::SameLine(0.0f, 6.0f);
        ui::Chip(py.torch_found ? "torch: Ready" : "torch: Missing",
                 py.torch_found ? ui::ChipTone::Green : ui::ChipTone::Amber);
        ImGui::SameLine(0.0f, 6.0f);
        ui::Chip(py.numpy_found ? "numpy: Ready" : "numpy: Missing",
                 py.numpy_found ? ui::ChipTone::Green : ui::ChipTone::Amber);
        ImGui::SameLine(0.0f, 6.0f);
        ui::Chip(py.onnx_found ? "onnx: Ready" : "onnx: Optional",
                 py.onnx_found ? ui::ChipTone::Teal : ui::ChipTone::Neutral);

        ImGui::Dummy(ImVec2(0.0f, 8.0f));
        ui::PropertyValue(
            "Active Interpreter",
            py.executable_path.empty() ? "(not detected)" : py.executable_path);

        if (!py.torch_found || !py.numpy_found) {
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ui::PropertyValue(
                "Install Required Packages",
                "pip install torch numpy onnx",
                ui::tokens::Warning);
        }

        ImGui::Dummy(ImVec2(0.0f, 8.0f));
        ui::Text(ui::TextVariant::Label, "Custom Python / Virtualenv Executable (optional)");
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ui::SearchInput("##custom_py_path", "/path/to/.venv/bin/python3",
                        custom_python_buf_.data(), custom_python_buf_.size(), 360.0f);
        ImGui::SameLine(0.0f, 6.0f);
        if (ui::Button("Browse...##py", {.size = ui::ButtonSize::Sm})) {
            TriggerNativeFileDialog(window, DialogKind::ChoosePythonExecutable, false);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ui::Button("Apply & Scan", {.variant = ui::ButtonVariant::Primary, .size = ui::ButtonSize::Sm})) {
            config_.SetCustomPythonPath(custom_python_buf_.data());
            toast_.Show("Scanned Python packages");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ui::Button("Auto-Detect", {.size = ui::ButtonSize::Sm})) {
            CopyStringToBuffer("", custom_python_buf_);
            config_.SetCustomPythonPath("");
            toast_.Show("Reset to automatic Python discovery");
        }
    });

    ImGui::Dummy(ImVec2(0.0f, 10.0f));

    // Card 2: Native Physics & Graphics Runtime
    ui::CardBox("hub_toolchain_card", "Native Engine & Compute Toolchain", [&] {
        ui::PropertyValue("Physics Core", "Native C++20 libmujoco (Headless Multi-Threaded)", ui::tokens::TextPrimary);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ui::PropertyValue("Graphics RHI (SDL3 GPU)", std::string(gpu_driver), ui::tokens::Success);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ui::PropertyValue(
            "Host CPU Parallelism",
            std::to_string(build_info_.logical_cpu_cores) + " Logical Cores (" +
                std::to_string(build_info_.recommended_instances) + " Default Training Forks)",
            ui::tokens::AccentHover);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ui::PropertyValue("Portable Archive Format", ".alab (miniz single-file package)");
    });

    ImGui::Dummy(ImVec2(0.0f, 10.0f));

    // Card 3: Workspace & Storage Paths
    ui::CardBox("hub_workspace_card", "Workspace & Storage Paths", [&] {
        ui::Text(ui::TextVariant::Label, "Default Projects Directory");
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ui::SearchInput("##default_proj_dir", "~/AutobotLabProjects",
                        default_projects_buf_.data(), default_projects_buf_.size(), 360.0f);
        ImGui::SameLine(0.0f, 6.0f);
        if (ui::Button("Browse...##projdir", {.size = ui::ButtonSize::Sm})) {
            TriggerNativeFolderDialog(window, DialogKind::ChooseDefaultProjectsDir, default_projects_buf_.data());
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ui::Button("Save Path", {.variant = ui::ButtonVariant::Primary, .size = ui::ButtonSize::Sm})) {
            config_.SetDefaultProjectsDir(default_projects_buf_.data());
            toast_.Show("Saved default projects directory");
        }

        ImGui::Dummy(ImVec2(0.0f, 8.0f));
        ui::PropertyValue("Recent Projects Index", config_.ConfigFilePath().string());
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
        if (ui::Button("Prune Missing Recent Projects", {.size = ui::ButtonSize::Sm})) {
            const size_t removed = config_.PruneMissingRecentProjects();
            toast_.Show("Removed " + std::to_string(removed) + " missing project entries");
        }
    });
}

void WelcomePanel::RenderDocsMain() {
    ui::Text(ui::TextVariant::HeadingLg, "Architecture & Design Specifications");
    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary,
             "Local specification files governing the native C++20 physics core, UI design system, and PyTorch RL trainer.");
    ImGui::Dummy(ImVec2(0.0f, 14.0f));

    const float avail_w = ImGui::GetContentRegionAvail().x;
    struct DocItem {
        const char* id;
        const char* title;
        const char* desc;
        const char* rel_path;
    };
    static constexpr std::array<DocItem, 5> kDocs = {{
        {"doc_arch", "ai/ARCHITECTURE.md",
         "Master system specification: C++20 libmujoco core, SDL3 Metal/Vulkan RHI, Shared Memory IPC, and milestones.",
         "ai/ARCHITECTURE.md"},
        {"doc_ctx", "ai/CONTEXT.md",
         "Settled architectural decisions, mjsSite off-center wrench math, aerodynamics, and batched PPO loss.",
         "ai/CONTEXT.md"},
        {"doc_ui", "ai/UI_UX_SPEC.md",
         "Authoritative mapping of design tokens, UE4 Slate components, precision rigging, and Blueprint feature pins.",
         "ai/UI_UX_SPEC.md"},
        {"doc_product", "docs/design/autobot_lab_product_ui.html",
         "Interactive prototype of the whole product: every screen and mode.",
         "docs/design/autobot_lab_product_ui.html"},
        {"doc_library", "docs/design/autobot_lab_component_library_design_system.html",
         "Component library: design tokens and every reusable UI element.",
         "docs/design/autobot_lab_component_library_design_system.html"},
    }};

    for (const auto& d : kDocs) {
        if (ui::TemplateCard(d.id, d.title, d.desc, avail_w)) {
            std::error_code ec;
            const auto abs_path = std::filesystem::weakly_canonical(d.rel_path, ec);
            if (!ec && std::filesystem::exists(abs_path, ec)) {
                const std::string url = "file://" + abs_path.string();
                SDL_OpenURL(url.c_str());
            }
            toast_.Show(std::string("Opened ") + d.rel_path);
        }
        ImGui::Dummy(ImVec2(0.0f, 10.0f));
    }
}

void WelcomePanel::RenderNewProjectModal(
    SDL_Window* window,
    std::optional<core::ProjectData>& out_opened) {
    if (!new_modal_open_) {
        return;
    }

    ui::ModalCard(
        "Create New Project",
        "Create New 1-Scene Project",
        &new_modal_open_,
        540.0f,
        [&] {
            ui::Text(ui::TextVariant::CardTitle, "1. Project Identity & Folder");
            ImGui::Dummy(ImVec2(0.0f, 6.0f));

            ui::Text(ui::TextVariant::Label, "Project Name");
            ImGui::Dummy(ImVec2(0.0f, 3.0f));
            ui::SearchInput("##new_proj_name", "RC_Plane_Forest_A_to_B",
                            new_project_name_.data(), new_project_name_.size(), -1.0f);

            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ui::Text(ui::TextVariant::Label, "Parent Directory");
            ImGui::Dummy(ImVec2(0.0f, 3.0f));
            ui::SearchInput("##new_proj_parent", "~/AutobotLabProjects",
                            new_project_parent_.data(), new_project_parent_.size(), 412.0f);
            ImGui::SameLine(0.0f, 6.0f);
            if (ui::Button("Browse...##modal_dir", {.size = ui::ButtonSize::Sm, .width = 88.0f})) {
                TriggerNativeFolderDialog(window, DialogKind::ChooseNewProjectParentDir, new_project_parent_.data());
            }

            const std::string slug = SanitizeProjectFolderSlug(new_project_name_.data());
            const std::filesystem::path target_dir =
                std::filesystem::path(new_project_parent_.data()) / (slug.empty() ? "Untitled_Bot" : slug);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ui::KeyValueReadout("Target:", target_dir.string(), ui::tokens::NodeInputsPin);

            ImGui::Dummy(ImVec2(0.0f, 12.0f));
            ui::Text(ui::TextVariant::CardTitle, "2. Starter Template");
            ImGui::Dummy(ImVec2(0.0f, 6.0f));

            static constexpr std::array<std::string_view, 3> kTplTabs = {
                "Aerial RC Flight",
                "Ground Rover Maze",
                "Blank 1-Scene Project",
            };
            ui::FilterPills("modal_tpl_pills", kTplTabs, &new_template_idx_);

            if (!modal_error_.empty()) {
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                ui::ValidationBanner(false, modal_error_);
            }
        },
        [&] {
            ui::Chip("1 Project = 1 Scene", ui::ChipTone::Blue);
            const float right_x = ImGui::GetWindowWidth() - 224.0f;
            if (right_x > ImGui::GetCursorPosX() + 12.0f) {
                ImGui::SameLine(right_x);
            } else {
                ImGui::SameLine();
            }

            if (ui::Button("Cancel", {.width = 84.0f})) {
                new_modal_open_ = false;
                modal_error_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, 8.0f);

            if (ui::Button("Create Project", {.variant = ui::ButtonVariant::Primary, .width = 116.0f})) {
                const std::string slug = SanitizeProjectFolderSlug(new_project_name_.data());
                if (slug.empty()) {
                    modal_error_ = "Please enter a valid project name.";
                } else {
                    const std::filesystem::path target_dir =
                        std::filesystem::path(new_project_parent_.data()) / slug;
                    core::ProjectData created;
                    std::string err;
                    if (CreateNewProjectOnDisk(
                            target_dir,
                            new_project_name_.data(),
                            TemplateKindFromIndex(new_template_idx_),
                            build_info_.recommended_instances,
                            created,
                            err)) {
                        config_.SetDefaultProjectsDir(new_project_parent_.data());
                        config_.TouchRecentProject(
                            created.name,
                            created.project_dir,
                            created.RigSummaryLabel(),
                            created.template_id,
                            created.sim.parallel_instances,
                            false,
                            "PPO");
                        out_opened = std::move(created);
                        new_modal_open_ = false;
                        modal_error_.clear();
                        ImGui::CloseCurrentPopup();
                    } else {
                        modal_error_ = err;
                    }
                }
            }
        });
}

void WelcomePanel::OpenRenameModal(const RecentProjectEntry& entry) {
    rename_dir_ = entry.project_dir;
    rename_text_ = entry.name;
    rename_error_.clear();
    rename_open_ = rename_focus_ = true;
}

void WelcomePanel::RenderRenameModal() {
    if (!rename_open_) {
        return;
    }
    bool apply = false;
    ui::ModalCard(
        "Rename Project", "Rename Project", &rename_open_, 380.0f,
        [&] {
            if (ui::InlineRename("##rename_project", &rename_text_, &rename_focus_, -1.0f)) {
                apply = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
            }
            if (!rename_error_.empty()) {
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                ui::ValidationBanner(false, rename_error_);
            }
        },
        [&] {
            apply |= ui::Button("Rename", {.variant = ui::ButtonVariant::Primary, .width = 84.0f});
            ImGui::SameLine(0.0f, 8.0f);
            if (ui::Button("Cancel", {.width = 84.0f})) {
                rename_open_ = false;
                ImGui::CloseCurrentPopup();
            }
            if (apply && RenameProjectOnDisk(rename_dir_, rename_text_, rename_error_)) {
                config_.RenameRecentProject(rename_dir_, core::TrimName(rename_text_));
                rename_open_ = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

void WelcomePanel::RenderBottomStatusBar(std::string_view gpu_driver) {
    const auto& py = config_.PythonStatus();
    const std::string py_short = py.python_found
        ? (py.torch_found ? ("PyTorch CPU (" + py.version_string + ")") : ("Python " + py.version_string + " (no torch)"))
        : "Python Missing";
    const ImVec4 py_col = (py.python_found && py.torch_found)
        ? ui::tokens::Success
        : (py.python_found ? ui::tokens::Warning : ui::tokens::Danger);

    const std::array<std::pair<std::string_view, std::string_view>, 2> left_items = {{
        {"Workspace", "Project Hub"},
        {"Physics", "C++ libmujoco"},
    }};

    const std::string cores_str = std::to_string(build_info_.logical_cpu_cores);
    const std::string forks_str = std::to_string(build_info_.recommended_instances);
    const std::string forks_ratio = forks_str + "/" + cores_str;
    const std::string recents_str = std::to_string(config_.RecentProjects().size());

    const std::array<ui::StatusBarRightItem, 4> right_items = {{
        {"Trainer", py_short, py_col},
        {"Projects", recents_str, ui::tokens::TextPrimary},
        {"Default Forks", forks_ratio, ui::tokens::AccentHover},
        {"GPU", gpu_driver, ui::tokens::Success},
    }};

    ui::StatusBar(left_items, right_items);
}

}  // namespace autobot::studio
