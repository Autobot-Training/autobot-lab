#include "studio/panels/welcome_panel.h"

#include "core/scene_compiler.h"
#include "core/scene_ops.h"
#include "core/text.h"
#include "studio/file_dialogs.h"
#include "studio/package.h"
#include "studio/serializer.h"
#include "studio/ui/theme.h"
#include "studio/ui/tokens.h"
#include "studio/ui/typography.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_misc.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace boron::studio {

using core::Say;
using core::Word;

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

// Everything the hub knows about a starter template. A new one only needs a line here, with the keys of its texts.
struct StarterTemplate {
    core::ProjectTemplateKind kind;
    std::string_view title;
    std::string_view description;
    const char* project_name;  // suggested for the new project
    std::array<std::string_view, 2> chips;
};
constexpr std::array<StarterTemplate, 3> kStarterTemplates = {{
    {core::ProjectTemplateKind::StarterRcPlane, "hub.template.plane", "hub.template.plane_about", "RC_Plane_Forest_A_to_B", {"hub.template.one_thruster", "hub.template.three_hinges"}},
    {core::ProjectTemplateKind::GroundRoverMaze, "hub.template.rover", "hub.template.rover_about", "Ground_Rover_Maze", {"hub.template.two_wheels", "hub.template.lidar"}},
    {core::ProjectTemplateKind::EmptyArena, "hub.template.blank", "hub.template.blank_about", "Empty_Terrain_Sandbox", {"hub.template.no_robot"}},
}};

}  // namespace

WelcomePanel::WelcomePanel(AppConfigManager& config, const core::BuildInfo& build_info)
    : config_(config), build_info_(build_info), trainings_(config.TrainingsDir()) {
    CopyStringToBuffer("RC_Plane_Forest_A_to_B", new_project_name_);
    CopyStringToBuffer(config_.DefaultProjectsDir(), new_project_parent_);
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
        toast_.Show(Word("hub.no_folder_picker"));
        return;
    }
    if (const auto path = FileDialogs::TakeAnswer()) {
        const std::lock_guard<std::mutex> lock(dialog_mutex_);
        PendingDialogResult answer;
        answer.kind = kind;
        answer.chosen_path = *path;
        pending_dialogs_.push_back(std::move(answer));
        return;
    }
    auto& ctx = dialog_contexts_[static_cast<size_t>(kind)];
    const char* default_loc = start_dir.empty() ? nullptr : start_dir.c_str();
    SDL_ShowOpenFolderDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, default_loc, false);
}

void WelcomePanel::TriggerNativeFileDialog(
    SDL_Window* window,
    DialogKind kind,
    bool brn_filter) {
    if (!window) {
        toast_.Show(Word("hub.no_file_picker"));
        return;
    }
    const SDL_DialogFileFilter kBrnFilters[] = {
        {Word("hub.file.brn"), "brn;zip"},
        {Word("hub.file.all"), "*"},
    };
    if (const auto path = FileDialogs::TakeAnswer()) {
        const std::lock_guard<std::mutex> lock(dialog_mutex_);
        PendingDialogResult answer;
        answer.kind = kind;
        answer.chosen_path = *path;
        pending_dialogs_.push_back(std::move(answer));
        return;
    }
    auto& ctx = dialog_contexts_[static_cast<size_t>(kind)];
    if (brn_filter) {
        const char* start = config_.DefaultProjectsDir().empty() ? nullptr : config_.DefaultProjectsDir().c_str();
        SDL_ShowOpenFileDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, kBrnFilters, 2, start, false);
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
            banner_error_ = Say("error.dialog", {{"error", res.error_msg}});
            continue;
        }
        if (res.chosen_path.empty()) {
            continue;
        }

        switch (res.kind) {
            case DialogKind::OpenExistingProjectDir:
                TryOpenProjectDirectory(res.chosen_path, false, out_opened);
                break;
            case DialogKind::ImportBrnPackage: {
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
                toast_.Show(Word("hub.folder_updated"));
                break;
            case DialogKind::ChoosePythonExecutable:
                python_.Add(config_, res.chosen_path);
                break;
        }
    }
}

void WelcomePanel::OpenNewProjectModal(size_t starter) {
    new_template_idx_ = static_cast<int>(starter);
    if (std::strlen(new_project_parent_.data()) == 0) {
        CopyStringToBuffer(config_.DefaultProjectsDir(), new_project_parent_);
    }
    CopyStringToBuffer(kStarterTemplates[starter].project_name, new_project_name_);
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
    if (!ImportBrnPackage(archive_path, config_.DefaultProjectsDir(), unpacked, err)) {
        banner_error_ = err;
        return false;
    }
    imported_ = true;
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

    if (ImGui::Begin("##BoronProjectHubShell", nullptr, kShellFlags)) {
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::tokens::SpaceLg, ui::tokens::SpaceLg));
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::tokens::Space2Xl, ui::tokens::SpaceXl));
        if (ImGui::BeginChild("##HubMain", ImVec2(main_w, workspace_h),
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
            if (!banner_error_.empty()) {
                ui::Notice(ui::NoticeTone::Error, banner_error_);
                ui::Gap(ui::tokens::SpaceMd);
            }

            switch (active_section_) {
                case SidebarSection::RecentProjects:
                    RenderRecentProjectsMain(window, opened_project);
                    break;
                case SidebarSection::StarterTemplates:
                    RenderTemplatesMain();
                    break;
                case SidebarSection::Settings:
                    RenderSettingsMain(window, gpu_driver);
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
    const ui::BarArea bar = ui::DrawBar(ui::tokens::MenuBarHeight, ui::tokens::BgVoid);

    ui::AppBrand(bar, build_info_.version);

    // Right Hardware Readout Pill (line 1067)
    const int fps = static_cast<int>(ImGui::GetIO().Framerate + 0.5f);
    const std::string readout =
        "MuJoCo " + std::string(core::PhysicsVersion()) + " | GPU: " + std::string(gpu_driver) + " | " + std::to_string(fps) + " FPS";
    const ImVec2 r_sz = ui::MeasureText(ui::TextVariant::MonoValue, readout);
    const float pill_w = r_sz.x + 18.0f;
    const float pill_h = r_sz.y + 6.0f;
    if (bar.width > pill_w + 260.0f) {
        ImGui::SetCursorScreenPos(ImVec2(bar.Right() - pill_w - 10.0f,
                                         bar.CenterY(pill_h)));
        ui::HwReadoutPill(readout);
    }

    ImGui::SetCursorScreenPos(bar.Below());
}

void WelcomePanel::RenderSidebar(SDL_Window* window) {
    // Top Navigation Items (.hub-nav { margin-bottom: 2px } — lines 455-473, 1076-1079)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f));
    if (ui::HubNavItem("##nav_recent", Word("hub.recent"), active_section_ == SidebarSection::RecentProjects)) {
        active_section_ = SidebarSection::RecentProjects;
    }
    if (ui::HubNavItem("##nav_templates", Word("hub.templates"), active_section_ == SidebarSection::StarterTemplates)) {
        active_section_ = SidebarSection::StarterTemplates;
    }
    if (ui::HubNavItem("##nav_settings", Word("hub.settings"), active_section_ == SidebarSection::Settings)) {
        active_section_ = SidebarSection::Settings;
    }
    ImGui::PopStyleVar();

    // Bottom Action Buttons (.hub-footer-btns { gap: 6px; padding-top: 10px } — lines 474, 1080-1084)
    const float btn_h = ui::MeasureText(ui::TextVariant::Control, Word("hub.new_project")).y + 10.0f;
    constexpr float kBtnGap = ui::tokens::SpaceSm;
    constexpr float kTopPad = 10.0f;
    constexpr float kBottomPad = ui::tokens::SpaceLg;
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

    if (ui::Button(Word("hub.new_project"), {.variant = ui::ButtonVariant::Primary, .width = -1.0f})) {
        OpenNewProjectModal();
    }
    if (ui::Button(Word("hub.open_folder"), {.variant = ui::ButtonVariant::Secondary, .width = -1.0f})) {
        TriggerNativeFolderDialog(window, DialogKind::OpenExistingProjectDir, config_.DefaultProjectsDir());
    }
    if (ui::Button(Word("hub.import"), {.variant = ui::ButtonVariant::Secondary, .width = -1.0f})) {
        TriggerNativeFileDialog(window, DialogKind::ImportBrnPackage, true);
    }

    ImGui::PopStyleVar();
}

void WelcomePanel::RenderRecentProjectsMain(
    SDL_Window* window,
    std::optional<core::ProjectData>& out_opened) {
    const float avail_w = ImGui::GetContentRegionAvail().x;

    if (const std::string dir = trainings_.Render(); !dir.empty()) watch_ = TryOpenProjectDirectory(dir, false, out_opened);

    // 1. .hub-top Header Row (lines 1087-1100)
    const ImVec2 top_start = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    ui::Text(ui::TextVariant::HeadingLg, Word("hub.recent_title"));
    ui::Gap(2.0f);
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary,
             Word("hub.recent_about"));
    ImGui::EndGroup();
    const float title_bottom = ImGui::GetCursorScreenPos().y;

    const std::array<std::string_view, 3> kFilters = {Word("hub.filter.all"), Word("hub.filter.local"), Word("hub.filter.imported")};
    float filter_bar_w = 8.0f;
    for (const auto& f : kFilters) {
        filter_bar_w += ui::MeasureText(ui::TextVariant::Control, f).x + 18.0f;
    }
    constexpr float kSearchW = 195.0f;
    const float right_controls_w = kSearchW + 8.0f + filter_bar_w;
    const float left_title_w = ui::MeasureText(ui::TextVariant::HeadingLg, Word("hub.recent_title")).x;

    if (avail_w > left_title_w + right_controls_w + 24.0f) {
        ImGui::SetCursorScreenPos(ImVec2(top_start.x + avail_w - right_controls_w, top_start.y + 4.0f));
    } else {
        ui::Gap(ui::tokens::SpaceMd);
    }

    ui::SearchInput("##hub_search", Word("hub.search"), search_buf_.data(), search_buf_.size(), kSearchW);
    ImGui::SameLine(0.0f, ui::tokens::SpaceMd);
    ui::FilterPills("hub_filter_pills", kFilters, &hub_filter_idx_);

    const ImVec2 below = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(below.x, std::max(below.y, title_bottom)));
    ui::Gap(14.0f);

    ui::WrapLayout cards;
    const auto& recents = config_.RecentProjects();
    const std::string_view query(search_buf_.data());
    std::string pending_remove_dir;

    for (size_t i = 0; i < recents.size(); ++i) {
        const auto& entry = recents[i];
        if (hub_filter_idx_ == 1 && entry.is_imported) continue;
        if (hub_filter_idx_ == 2 && !entry.is_imported) continue;
        if (!ContainsCaseInsensitive(entry.name, query) &&
            !ContainsCaseInsensitive(entry.bot_summary, query) &&
            !ContainsCaseInsensitive(entry.project_dir, query)) {
            continue;
        }

        std::string status_txt = Word("hub.status.ready");
        ui::ChipTone status_tone = ui::ChipTone::Green;
        if (!entry.exists_on_disk) {
            status_txt = Word("hub.status.missing");
            status_tone = ui::ChipTone::Red;
        } else if (entry.template_id == "empty_arena" || entry.template_id == "blank_import_glb") {
            status_txt = Word("hub.status.draft");
            status_tone = ui::ChipTone::Neutral;
        } else if (entry.template_id == "ground_rover_maze") {
            status_txt = Word("hub.status.lidar");
            status_tone = ui::ChipTone::Teal;
        } else if (entry.is_imported) {
            status_txt = ".brn";
            status_tone = ui::ChipTone::Amber;
        }

        std::vector<ui::ProjectCardChip> chips;
        if (entry.is_imported) {
            chips.push_back({".brn", ui::ChipTone::Neutral});
        }
        chips.push_back({Say("hub.forks", {{"count", entry.parallel_forks}}), ui::ChipTone::Blue});
        chips.push_back({entry.rl_algo, ui::ChipTone::Neutral});
        chips.push_back({entry.RelativeTimeLabel(), ui::ChipTone::Neutral});

        const std::string card_id = "recent_card_" + std::to_string(i);
        cards.Next(ui::kProjectCardSize.x);
        const bool clicked = ui::ProjectCard(card_id.c_str(), ui::ProjectCardProps{
            .title = entry.name,
            .description = entry.bot_summary,
            .status_chip_text = status_txt,
            .status_chip_tone = status_tone,
            .meta_chips = chips,
        });

        if (clicked) {
            if (entry.exists_on_disk) {
                TryOpenProjectDirectory(entry.project_dir, entry.is_imported, out_opened);
            } else {
                banner_error_ = Say("hub.folder_missing", {{"folder", entry.project_dir}});
            }
        }

        // Right-click context menu on each card (Open, Reveal in OS File Manager, Remove)
        const std::string popup_id = "recent_ctx_" + std::to_string(i);
        ui::ContextMenu(popup_id.c_str(), [&] {
            if (entry.exists_on_disk && ui::MenuItem(Word("hub.open_project"))) {
                TryOpenProjectDirectory(entry.project_dir, entry.is_imported, out_opened);
            }
            if (entry.exists_on_disk && ui::MenuItem(Word("common.rename"))) {
                OpenRenameModal(entry);
            }
            if (ui::MenuItem(Word("hub.reveal"))) {
                ShowFolder(entry.project_dir);
            }
            ImGui::Separator();
            if (ui::MenuItem(Word("hub.remove"))) {
                pending_remove_dir = entry.project_dir;
            }
        });
    }

    cards.Next(ui::kProjectCardSize.x);
    if (ui::DashedActionCard(
            "##dashed_create_new",
            ui::kProjectCardSize,
            "+",
            ui::tokens::Accent,
            Word("hub.create_card"),
            Word("hub.create_card_about"))) {
        OpenNewProjectModal();
    }
    cards.Next(ui::kProjectCardSize.x);
    if (ui::DashedActionCard(
            "##dashed_import_brn",
            ui::kProjectCardSize,
            "v",
            ui::tokens::NodeInputsPin,
            Word("hub.import_card"),
            Word("hub.import_card_about"))) {
        TriggerNativeFileDialog(window, DialogKind::ImportBrnPackage, true);
    }

    if (!pending_remove_dir.empty()) {
        config_.RemoveRecentProject(pending_remove_dir);
    }
    ui::Gap(16.0f);
}

void WelcomePanel::RenderTemplatesMain() {
    ui::Text(ui::TextVariant::HeadingLg, Word("hub.templates"));
    ui::Gap(2.0f);
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary, Word("hub.templates_about"));
    ui::Gap(14.0f);

    ui::WrapLayout cards;
    for (size_t i = 0; i < kStarterTemplates.size(); ++i) {
        const auto& starter = kStarterTemplates[i];
        std::vector<ui::ProjectCardChip> chips;
        for (const auto text : starter.chips) if (!text.empty()) chips.push_back({Word(text)});
        cards.Next(ui::kProjectCardSize.x);
        if (ui::ProjectCard(("starter_" + std::to_string(i)).c_str(), {
                .title = Word(starter.title),
                .description = Word(starter.description),
                .meta_chips = chips,
                .stamp = {Word("hub.starter"), ui::ChipTone::Blue},
            })) {
            OpenNewProjectModal(i);
        }
    }
    ui::Gap(16.0f);
}

void WelcomePanel::RenderSettingsMain(SDL_Window* window, std::string_view gpu_driver) {
    ui::Text(ui::TextVariant::HeadingLg, Word("hub.settings_title"));
    ui::Gap(3.0f);
    ui::Text(ui::TextVariant::Label, ui::TextTone::Secondary,
             Word("hub.settings_about"));
    ui::Gap(14.0f);

    // Card 1: Python
    ui::CardBox("hub_python_card", Word("card.python"), [&] {
        python_.Render(config_, [&] { TriggerNativeFileDialog(window, DialogKind::ChoosePythonExecutable, false); });
    });

    ui::Gap(10.0f);

    // Card 2: Autosave
    ui::CardBox("hub_autosave_card", Word("hub.autosave"), [&] {
        const std::array<const char*, 4> kNames = {Word("common.off_title"), Word("hub.autosave_30s"), Word("hub.autosave_1m"), Word("hub.autosave_5m")};
        const auto& choices = AppConfigManager::kAutosaveChoices;
        static_assert(kNames.size() == AppConfigManager::kAutosaveChoices.size());
        int now = static_cast<int>(std::find(choices.begin(), choices.end(), config_.AutosaveSeconds()) - choices.begin());
        if (ui::PropertySelect("autosave", Word("hub.safety_copy"), &now, kNames, 180.0f)) config_.SetAutosaveSeconds(choices[static_cast<size_t>(now)]);
        ui::Gap(ui::tokens::SpaceXs);
        ui::Paragraph(ui::TextVariant::Label, ui::TextTone::Secondary,
                      Word("hub.safety_copy_about"));
    });

    ui::Gap(10.0f);

    // Card 3: Native Physics & Graphics Runtime
    ui::CardBox("hub_toolchain_card", Word("hub.toolchain"), [&] {
        ui::PropertyValue(Word("hub.physics_core"), Word("hub.physics_core_value"), ui::tokens::TextPrimary);
        ui::Gap(ui::tokens::SpaceXs);
        ui::PropertyValue(Word("hub.graphics"), std::string(gpu_driver), ui::tokens::Success);
        ui::Gap(ui::tokens::SpaceXs);
        ui::PropertyValue(
            Word("hub.cpu"),
            Say("hub.cpu_value", {{"cores", build_info_.logical_cpu_cores}, {"forks", build_info_.recommended_instances}}),
            ui::tokens::AccentHover);
        ui::Gap(ui::tokens::SpaceXs);
        ui::PropertyValue(Word("hub.archive"), Word("hub.archive_value"));
    });

    ui::Gap(10.0f);

    // Card 4: Workspace & Storage Paths
    ui::CardBox("hub_workspace_card", Word("hub.paths"), [&] {
        ui::Text(ui::TextVariant::Label, Word("hub.default_folder"));
        ui::Gap(ui::tokens::SpaceXs);
        ui::TextField("##default_proj_dir", "~/BoronProjects", default_projects_buf_.data(), default_projects_buf_.size(), 360.0f);
        ImGui::SameLine(0.0f, ui::tokens::SpaceSm);
        if (ui::Button((std::string(Word("common.browse")) + "##projdir").c_str(), {.size = ui::ButtonSize::Sm})) {
            TriggerNativeFolderDialog(window, DialogKind::ChooseDefaultProjectsDir, default_projects_buf_.data());
        }
        ImGui::SameLine(0.0f, ui::tokens::SpaceSm);
        if (ui::Button(Word("hub.save_path"), {.variant = ui::ButtonVariant::Primary, .size = ui::ButtonSize::Sm})) {
            config_.SetDefaultProjectsDir(default_projects_buf_.data());
            toast_.Show(Word("hub.path_saved"));
        }

        ui::Gap(ui::tokens::SpaceMd);
        ui::PropertyValue(Word("hub.recent_index"), config_.ConfigFilePath().string());
        ui::Gap(ui::tokens::SpaceSm);
        if (ui::Button(Word("hub.prune"), {.size = ui::ButtonSize::Sm})) {
            const size_t removed = config_.PruneMissingRecentProjects();
            toast_.Show(Say("hub.pruned", {{"count", removed}}));
        }
    });
}

void WelcomePanel::RenderNewProjectModal(
    SDL_Window* window,
    std::optional<core::ProjectData>& out_opened) {
    if (!new_modal_open_) {
        return;
    }

    ui::ModalCard(
        "Create New Project",
        Word("hub.create.title"),
        &new_modal_open_,
        540.0f,
        [&] {
            ui::Text(ui::TextVariant::CardTitle, Word("hub.create.identity"));
            ui::Gap(ui::tokens::SpaceSm);

            ui::Text(ui::TextVariant::Label, Word("hub.create.name"));
            ui::Gap(3.0f);
            ui::TextField("##new_proj_name", "RC_Plane_Forest_A_to_B", new_project_name_.data(), new_project_name_.size(), -1.0f);

            ui::Gap(ui::tokens::SpaceMd);
            ui::Text(ui::TextVariant::Label, Word("hub.create.parent"));
            ui::Gap(3.0f);
            ui::TextField("##new_proj_parent", "~/BoronProjects", new_project_parent_.data(), new_project_parent_.size(), 412.0f);
            ImGui::SameLine(0.0f, ui::tokens::SpaceSm);
            if (ui::Button((std::string(Word("common.browse")) + "##modal_dir").c_str(), {.size = ui::ButtonSize::Sm, .width = 88.0f})) {
                TriggerNativeFolderDialog(window, DialogKind::ChooseNewProjectParentDir, new_project_parent_.data());
            }

            const std::string slug = SanitizeProjectFolderSlug(new_project_name_.data());
            const std::filesystem::path target_dir =
                std::filesystem::path(new_project_parent_.data()) / (slug.empty() ? "Untitled_Bot" : slug);
            ui::Gap(ui::tokens::SpaceXs);
            ui::KeyValueReadout(Word("hub.create.target"), target_dir.string(), ui::tokens::NodeInputsPin);

            ui::Gap(ui::tokens::SpaceLg);
            ui::Text(ui::TextVariant::CardTitle, Word("hub.create.template"));
            ui::Gap(ui::tokens::SpaceSm);

            std::array<std::string_view, kStarterTemplates.size()> titles;
            std::transform(kStarterTemplates.begin(), kStarterTemplates.end(), titles.begin(), [](const auto& t) { return Word(t.title); });
            const std::string_view suggested = kStarterTemplates[static_cast<size_t>(new_template_idx_)].project_name;
            if (ui::FilterPills("modal_tpl_pills", titles, &new_template_idx_) && suggested == new_project_name_.data()) {
                CopyStringToBuffer(kStarterTemplates[static_cast<size_t>(new_template_idx_)].project_name, new_project_name_);
            }

            if (!modal_error_.empty()) {
                ui::Gap(ui::tokens::SpaceMd);
                ui::Notice(ui::NoticeTone::Error, modal_error_);
            }
        },
        [&] {
            ui::Chip(Word("hub.create.one_scene"), ui::ChipTone::Blue);
            const float right_x = ImGui::GetWindowWidth() - 224.0f;
            if (right_x > ImGui::GetCursorPosX() + 12.0f) {
                ImGui::SameLine(right_x);
            } else {
                ImGui::SameLine();
            }

            if (ui::Button(Word("common.cancel"), {.width = 84.0f})) {
                new_modal_open_ = false;
                modal_error_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, ui::tokens::SpaceMd);

            if (ui::Button(Word("hub.create.create"), {.variant = ui::ButtonVariant::Primary, .width = 116.0f})) {
                const std::string slug = SanitizeProjectFolderSlug(new_project_name_.data());
                if (slug.empty()) {
                    modal_error_ = Word("hub.create.name_needed");
                } else {
                    const std::filesystem::path target_dir =
                        std::filesystem::path(new_project_parent_.data()) / slug;
                    core::ProjectData created;
                    std::string err;
                    if (CreateNewProjectOnDisk(
                            target_dir,
                            new_project_name_.data(),
                            kStarterTemplates[static_cast<size_t>(new_template_idx_)].kind,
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
        "Rename Project", Word("hub.rename_title"), &rename_open_, 380.0f,
        [&] {
            if (ui::InlineRename("##rename_project", &rename_text_, &rename_focus_, -1.0f)) {
                apply = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
                if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    rename_open_ = false;
                    ImGui::CloseCurrentPopup();
                }
            }
            if (!rename_error_.empty()) {
                ui::Gap(ui::tokens::SpaceMd);
                ui::Notice(ui::NoticeTone::Error, rename_error_);
            }
        },
        [&] {
            apply |= ui::Button(Word("common.rename"), {.variant = ui::ButtonVariant::Primary, .width = 84.0f});
            ImGui::SameLine(0.0f, ui::tokens::SpaceMd);
            if (ui::Button(Word("common.cancel"), {.width = 84.0f})) {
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
    const std::string py_short = config_.Python().Summary();
    const ImVec4 py_col = config_.Python().Active() ? ui::tokens::Success : ui::tokens::Warning;

    const std::array<std::pair<std::string_view, std::string_view>, 2> left_items = {{
        {Word("status.workspace"), Word("status.hub")},
        {Word("field.physics"), "C++ libmujoco"},
    }};

    const std::string cores_str = std::to_string(build_info_.logical_cpu_cores);
    const std::string forks_str = std::to_string(build_info_.recommended_instances);
    const std::string forks_ratio = forks_str + "/" + cores_str;
    const std::string recents_str = std::to_string(config_.RecentProjects().size());

    const std::array<ui::StatusBarRightItem, 4> right_items = {{
        {Word("card.trainer"), py_short, py_col},
        {Word("status.projects"), recents_str, ui::tokens::TextPrimary},
        {Word("status.forks"), forks_ratio, ui::tokens::AccentHover},
        {"GPU", gpu_driver, ui::tokens::Success},
    }};

    ui::StatusBar(left_items, right_items);
}

}  // namespace boron::studio
