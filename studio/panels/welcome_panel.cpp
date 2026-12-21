#include "studio/panels/welcome_panel.h"

#include "studio/serializer.h"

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

std::string MakeInitials(std::string_view name) {
    std::string res;
    bool take_next = true;
    for (unsigned char ch : name) {
        if (std::isalnum(ch)) {
            if (take_next) {
                res.push_back(static_cast<char>(std::toupper(ch)));
                if (res.size() == 2) {
                    return res;
                }
                take_next = false;
            }
        } else {
            take_next = true;
        }
    }
    if (res.size() < 2 && name.size() >= 2) {
        res = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])))) +
              std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(name[1]))));
    }
    return res.empty() ? "AB" : res;
}

template <size_t N>
void CopyStringToBuffer(const std::string& src, std::array<char, N>& dst) {
    std::snprintf(dst.data(), dst.size(), "%s", src.c_str());
}

void PushPrimaryButtonColors() {
    ImGui::PushStyleColor(ImGuiCol_Button, ThemeTokens::AccentBlue);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ThemeTokens::AccentBlueHov);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ThemeTokens::AccentBlueAct);
}

void PopPrimaryButtonColors() {
    ImGui::PopStyleColor(3);
}

}  // namespace

WelcomePanel::WelcomePanel(AppConfigManager& config, const core::BuildInfo& build_info)
    : config_(config), build_info_(build_info) {
    CopyStringToBuffer("My_First_Bot", new_project_name_);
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
        // User canceled dialog cleanly
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->panel->dialog_mutex_);
    ctx->panel->pending_dialogs_.push_back(std::move(result));
}

void WelcomePanel::TriggerNativeFolderDialog(
    SDL_Window* window,
    DialogKind kind,
    const std::string& start_dir) {
    auto& ctx = dialog_contexts_[static_cast<size_t>(kind)];
    const char* default_loc = start_dir.empty() ? nullptr : start_dir.c_str();
    SDL_ShowOpenFolderDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, default_loc, false);
}

void WelcomePanel::TriggerNativePythonFileDialog(SDL_Window* window) {
    auto& ctx = dialog_contexts_[static_cast<size_t>(DialogKind::ChoosePythonExecutable)];
    SDL_ShowOpenFileDialog(&WelcomePanel::OnNativeDialogFinished, &ctx, window, nullptr, 0, nullptr, false);
}

void WelcomePanel::ProcessPendingDialogResults(std::optional<core::ProjectData>& out_opened) {
    std::vector<PendingDialogResult> results;
    {
        std::lock_guard<std::mutex> lock(dialog_mutex_);
        results.swap(pending_dialogs_);
    }

    for (const auto& res : results) {
        if (!res.error_msg.empty()) {
            banner_error_ = "File dialog error: " + res.error_msg;
            continue;
        }
        if (res.chosen_path.empty()) {
            continue;
        }

        switch (res.kind) {
            case DialogKind::OpenExistingProjectDir:
                TryOpenProjectDirectory(res.chosen_path, out_opened);
                break;
            case DialogKind::ChooseNewProjectParentDir:
                CopyStringToBuffer(res.chosen_path, new_project_parent_);
                break;
            case DialogKind::ChooseDefaultProjectsDir:
                CopyStringToBuffer(res.chosen_path, default_projects_buf_);
                config_.SetDefaultProjectsDir(res.chosen_path);
                break;
            case DialogKind::ChoosePythonExecutable:
                CopyStringToBuffer(res.chosen_path, custom_python_buf_);
                config_.SetCustomPythonPath(res.chosen_path);
                break;
        }
    }
}

void WelcomePanel::OpenNewProjectModal(core::ProjectTemplateKind preset_template) {
    new_project_template_ = preset_template;
    if (std::strlen(new_project_parent_.data()) == 0) {
        CopyStringToBuffer(config_.DefaultProjectsDir(), new_project_parent_);
    }
    if (preset_template == core::ProjectTemplateKind::StarterRcPlane) {
        CopyStringToBuffer("Forest_RC_Plane", new_project_name_);
    } else if (std::strlen(new_project_name_.data()) == 0) {
        CopyStringToBuffer("My_First_Bot", new_project_name_);
    }
    modal_error_.clear();
    request_open_new_modal_ = true;
}

bool WelcomePanel::TryOpenProjectDirectory(
    const std::string& dir_path,
    std::optional<core::ProjectData>& out_opened) {
    core::ProjectData loaded;
    std::string err;
    if (!LoadProjectFromDisk(dir_path, loaded, err)) {
        banner_error_ = err;
        config_.RefreshDiskStatus();
        return false;
    }

    banner_error_.clear();
    config_.TouchRecentProject(loaded.name, loaded.project_dir, loaded.RigSummaryLabel());
    out_opened = std::move(loaded);
    return true;
}

std::optional<core::ProjectData> WelcomePanel::Render(
    SDL_Window* window,
    const StudioFonts& fonts,
    std::string_view gpu_driver) {
    std::optional<core::ProjectData> opened_project;
    ProcessPendingDialogResults(opened_project);
    if (opened_project.has_value()) {
        return opened_project;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    constexpr ImGuiWindowFlags kHostFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

    if (ImGui::Begin("##AutobotWelcomeHub", nullptr, kHostFlags)) {
        ImGui::PopStyleVar(3);

        constexpr float kFooterHeight = 36.0f;
        constexpr float kSidebarWidth = 220.0f;
        const float body_height = std::max(100.0f, vp->Size.y - kFooterHeight);

        // Left Sidebar
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
        if (ImGui::BeginChild("##WelcomeSidebar", ImVec2(kSidebarWidth, body_height), ImGuiChildFlags_Borders)) {
            RenderSidebar(fonts);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 0.0f);

        // Main Content Pane
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgPanel);
        if (ImGui::BeginChild("##WelcomeContent", ImVec2(0.0f, body_height), ImGuiChildFlags_None)) {
            ImGui::SetCursorPos(ImVec2(24.0f, 20.0f));
            ImGui::BeginGroup();

            if (!banner_error_.empty()) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.32f, 0.11f, 0.13f, 0.90f));
                if (ImGui::BeginChild("##WelcomeErrorBanner", ImVec2(-24.0f, 38.0f), ImGuiChildFlags_Borders)) {
                    ImGui::SetCursorPos(ImVec2(12.0f, 9.0f));
                    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.74f, 1.0f), "%s", banner_error_.c_str());
                    ImGui::SameLine(ImGui::GetWindowWidth() - 72.0f);
                    if (ImGui::SmallButton("Dismiss")) {
                        banner_error_.clear();
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::Spacing();
            }

            switch (active_tab_) {
                case SidebarTab::Projects:
                    RenderProjectsTab(window, fonts, opened_project);
                    break;
                case SidebarTab::Templates:
                    RenderTemplatesTab(fonts);
                    break;
                case SidebarTab::PythonEnv:
                    RenderPythonEnvTab(window, fonts);
                    break;
            }

            ImGui::EndGroup();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Bottom Health & Hardware Footer
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
        if (ImGui::BeginChild("##WelcomeFooter", ImVec2(0.0f, kFooterHeight), ImGuiChildFlags_Borders)) {
            RenderFooter(fonts, gpu_driver);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        RenderNewProjectModal(window, fonts, opened_project);
    } else {
        ImGui::PopStyleVar(3);
    }
    ImGui::End();

    return opened_project;
}

void WelcomePanel::RenderSidebar(const StudioFonts& fonts) {
    ImGui::SetCursorPos(ImVec2(18.0f, 20.0f));
    ImGui::BeginGroup();

    ImGui::PushFont(fonts.ui_heading);
    ImGui::TextColored(ThemeTokens::AccentBlue, "AUTOBOT LAB");
    ImGui::PopFont();

    ImGui::TextDisabled("Robotics & Brain Studio");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    auto nav_item = [&](const char* label, SidebarTab tab) {
        const bool selected = (active_tab_ == tab);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Header, ThemeTokens::AccentBlueAct);
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ThemeTokens::AccentBlue);
        }
        if (ImGui::Selectable(label, selected, ImGuiSelectableFlags_None, ImVec2(184.0f, 32.0f))) {
            active_tab_ = tab;
        }
        if (selected) {
            ImGui::PopStyleColor(2);
        }
    };

    nav_item("  Projects", SidebarTab::Projects);
    nav_item("  Starter Templates", SidebarTab::Templates);
    nav_item("  Python & Env", SidebarTab::PythonEnv);

    ImGui::EndGroup();

    // Bottom version tag in sidebar
    const float bottom_y = ImGui::GetWindowHeight() - 34.0f;
    if (bottom_y > ImGui::GetCursorPosY()) {
        ImGui::SetCursorPos(ImVec2(18.0f, bottom_y));
        ImGui::TextDisabled("Motor-Agnostic RL  v%.*s",
                            static_cast<int>(build_info_.version.size()),
                            build_info_.version.data());
    }
}

void WelcomePanel::RenderProjectsTab(
    SDL_Window* window,
    const StudioFonts& fonts,
    std::optional<core::ProjectData>& out_opened) {
    const float avail_w = ImGui::GetContentRegionAvail().x - 24.0f;

    // Header Row: Title + Primary Actions (Android Studio style)
    ImGui::PushFont(fonts.ui_heading);
    ImGui::TextUnformatted("Projects");
    ImGui::PopFont();

    const float actions_w = 300.0f;
    if (avail_w > actions_w + 130.0f) {
        ImGui::SameLine(24.0f + avail_w - actions_w);
    }

    PushPrimaryButtonColors();
    if (ImGui::Button("+ New Bot Project", ImVec2(154.0f, 32.0f))) {
        OpenNewProjectModal(core::ProjectTemplateKind::EmptyArena);
    }
    PopPrimaryButtonColors();

    ImGui::SameLine();
    if (ImGui::Button("Open Folder...", ImVec2(138.0f, 32.0f))) {
        TriggerNativeFolderDialog(window, DialogKind::OpenExistingProjectDir, config_.DefaultProjectsDir());
    }

    ImGui::Spacing();

    const auto& recents = config_.RecentProjects();
    if (recents.empty()) {
        // First-launch empty state cards
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
        if (ImGui::BeginChild("##EmptyWelcomeState", ImVec2(avail_w, 330.0f), ImGuiChildFlags_Borders)) {
            ImGui::SetCursorPos(ImVec2(28.0f, 28.0f));
            ImGui::BeginGroup();

            ImGui::PushFont(fonts.ui_heading);
            ImGui::TextUnformatted("Welcome to Autobot Lab");
            ImGui::PopFont();
            ImGui::TextColored(
                ThemeTokens::TextMuted,
                "Import a 3D .glb robot, attach motor-agnostic forces & sensors with symmetry,\n"
                "wire a UE4-style neural network Blueprint, and train across CPU threads.");

            ImGui::Dummy(ImVec2(0.0f, 16.0f));

            const float card_w = std::max(180.0f, (avail_w - 84.0f) * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgPanel);

            if (ImGui::BeginChild("##CardCreateFirst", ImVec2(card_w, 155.0f), ImGuiChildFlags_Borders)) {
                ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
                ImGui::BeginGroup();
                ImGui::TextColored(ThemeTokens::AccentBlue, "NEW ROBOT SCENE");
                ImGui::TextUnformatted("Create a Blank Bot Project");
                ImGui::Spacing();
                ImGui::TextDisabled("Start with a clean 3D terrain arena and\nimport your own .glb model.");
                ImGui::Dummy(ImVec2(0.0f, 10.0f));
                PushPrimaryButtonColors();
                if (ImGui::Button("Create New Bot", ImVec2(card_w - 32.0f, 30.0f))) {
                    OpenNewProjectModal(core::ProjectTemplateKind::BlankImportGlb);
                }
                PopPrimaryButtonColors();
                ImGui::EndGroup();
            }
            ImGui::EndChild();

            ImGui::SameLine(0.0f, 16.0f);

            if (ImGui::BeginChild("##CardStarterPlane", ImVec2(card_w, 155.0f), ImGuiChildFlags_Borders)) {
                ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
                ImGui::BeginGroup();
                ImGui::TextColored(ThemeTokens::AccentGreen, "STARTER TEMPLATE");
                ImGui::TextUnformatted("RC Plane Valley Course");
                ImGui::Spacing();
                ImGui::TextDisabled("Pre-rigged RC plane with 1 Thruster,\n3 Wing Hinges, RayFan & wind corridor.");
                ImGui::Dummy(ImVec2(0.0f, 10.0f));
                if (ImGui::Button("Try Starter Course", ImVec2(card_w - 32.0f, 30.0f))) {
                    OpenNewProjectModal(core::ProjectTemplateKind::StarterRcPlane);
                }
                ImGui::EndGroup();
            }
            ImGui::EndChild();

            ImGui::PopStyleColor();
            ImGui::EndGroup();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }

    // Search Filter Bar
    ImGui::SetNextItemWidth(avail_w);
    ImGui::InputTextWithHint("##RecentSearch", "Search recent bot projects by name, summary, or path...",
                             search_buf_.data(), search_buf_.size());
    ImGui::Spacing();

    // Scrollable Recent Projects List
    const std::string_view query(search_buf_.data());
    std::string pending_remove_dir;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
    if (ImGui::BeginChild("##RecentProjectsList", ImVec2(avail_w, -16.0f), ImGuiChildFlags_Borders)) {
        ImGui::SetCursorPos(ImVec2(10.0f, 10.0f));
        ImGui::BeginGroup();

        const float row_w = avail_w - 24.0f;
        int shown_count = 0;

        for (size_t idx = 0; idx < recents.size(); ++idx) {
            const auto& entry = recents[idx];
            if (!ContainsCaseInsensitive(entry.name, query) &&
                !ContainsCaseInsensitive(entry.project_dir, query) &&
                !ContainsCaseInsensitive(entry.bot_summary, query)) {
                continue;
            }
            ++shown_count;

            ImGui::PushID(static_cast<int>(idx));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgPanel);

            if (ImGui::BeginChild("##RecentCard", ImVec2(row_w, 66.0f), ImGuiChildFlags_Borders)) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 win_pos = ImGui::GetWindowPos();

                // Left Thumbnail / Initials Tile (52 x 44)
                const ImVec2 tile_min(win_pos.x + 12.0f, win_pos.y + 11.0f);
                const ImVec2 tile_max(tile_min.x + 52.0f, tile_min.y + 44.0f);
                const ImU32 tile_col = entry.exists_on_disk
                    ? ImGui::ColorConvertFloat4ToU32(ImVec4(0.16f, 0.28f, 0.48f, 1.0f))
                    : ImGui::ColorConvertFloat4ToU32(ImVec4(0.24f, 0.22f, 0.24f, 1.0f));
                dl->AddRectFilled(tile_min, tile_max, tile_col, 5.0f);

                const std::string initials = MakeInitials(entry.name);
                const ImVec2 init_sz = ImGui::CalcTextSize(initials.c_str());
                dl->AddText(
                    ImVec2(tile_min.x + (52.0f - init_sz.x) * 0.5f,
                           tile_min.y + (44.0f - init_sz.y) * 0.5f),
                    ImGui::ColorConvertFloat4ToU32(ThemeTokens::TextPrimary),
                    initials.c_str());

                // Project Name + Rig Summary
                ImGui::SetCursorPos(ImVec2(76.0f, 11.0f));
                ImGui::TextUnformatted(entry.name.c_str());
                ImGui::SameLine();
                if (entry.exists_on_disk) {
                    ImGui::TextColored(ThemeTokens::AccentCyan, "  %s", entry.bot_summary.c_str());
                } else {
                    ImGui::TextColored(ThemeTokens::AccentDanger, "  [Missing on disk]");
                }

                // Path + Relative Time
                ImGui::SetCursorPos(ImVec2(76.0f, 35.0f));
                ImGui::PushFont(fonts.mono);
                ImGui::TextDisabled("%s", entry.project_dir.c_str());
                ImGui::PopFont();

                // Right-side Quick Actions
                const std::string rel_time = entry.RelativeTimeLabel();
                const float right_block_w = 215.0f;
                ImGui::SetCursorPos(ImVec2(std::max(320.0f, row_w - right_block_w), 19.0f));

                ImGui::TextDisabled("%s", rel_time.c_str());
                ImGui::SameLine();

                ImGui::BeginDisabled(!entry.exists_on_disk);
                if (ImGui::SmallButton("Open")) {
                    TryOpenProjectDirectory(entry.project_dir, out_opened);
                }
                ImGui::EndDisabled();

                ImGui::SameLine();
                if (ImGui::SmallButton("Reveal")) {
                    const std::string url = "file://" + entry.project_dir;
                    SDL_OpenURL(url.c_str());
                }

                ImGui::SameLine();
                if (ImGui::SmallButton("X")) {
                    pending_remove_dir = entry.project_dir;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopID();
        }

        if (shown_count == 0) {
            ImGui::Spacing();
            ImGui::TextDisabled("No recent projects match \"%s\".", search_buf_.data());
        }

        ImGui::EndGroup();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    if (!pending_remove_dir.empty()) {
        config_.RemoveRecentProject(pending_remove_dir);
    }
}

void WelcomePanel::RenderTemplatesTab(const StudioFonts& fonts) {
    const float avail_w = ImGui::GetContentRegionAvail().x - 24.0f;

    ImGui::PushFont(fonts.ui_heading);
    ImGui::TextUnformatted("Starter Templates");
    ImGui::PopFont();
    ImGui::TextDisabled("Each template creates a self-contained 1-scene project folder on disk.");
    ImGui::Spacing();

    auto draw_template_row = [&](const char* title,
                                 const char* tag,
                                 ImVec4 tag_col,
                                 const char* desc,
                                 core::ProjectTemplateKind kind) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
        if (ImGui::BeginChild(title, ImVec2(avail_w, 96.0f), ImGuiChildFlags_Borders)) {
            ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
            ImGui::BeginGroup();
            ImGui::TextColored(tag_col, "[%s]", tag);
            ImGui::SameLine();
            ImGui::TextUnformatted(title);
            ImGui::Spacing();
            ImGui::TextDisabled("%s", desc);
            ImGui::EndGroup();

            ImGui::SetCursorPos(ImVec2(avail_w - 154.0f, 32.0f));
            PushPrimaryButtonColors();
            const std::string btn = std::string("Use Template##") + title;
            if (ImGui::Button(btn.c_str(), ImVec2(134.0f, 32.0f))) {
                OpenNewProjectModal(kind);
            }
            PopPrimaryButtonColors();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::Spacing();
    };

    draw_template_row(
        "Starter RC Plane Valley Course",
        "RECOMMENDED DEMO",
        ThemeTokens::AccentGreen,
        "Sculpted canyon heightfield, crosswind gusts, A-to-B Trigger Zones, 1 Thruster, 3 Wing Hinges & Nose RayFan.",
        core::ProjectTemplateKind::StarterRcPlane);

    draw_template_row(
        "Blank Terrain + Import .glb Model",
        "CUSTOM ROBOT",
        ThemeTokens::AccentBlue,
        "Flat 128x128 heightfield ready to import your own single-mesh or hierarchical .glb robot.",
        core::ProjectTemplateKind::BlankImportGlb);

    draw_template_row(
        "Empty Physics Arena",
        "MINIMAL",
        ThemeTokens::AccentCyan,
        "Clean flat arena with Spawn Point A and Goal Zone B for building test courses from scratch.",
        core::ProjectTemplateKind::EmptyArena);
}

void WelcomePanel::RenderPythonEnvTab(SDL_Window* window, const StudioFonts& fonts) {
    const float avail_w = ImGui::GetContentRegionAvail().x - 24.0f;

    ImGui::PushFont(fonts.ui_heading);
    ImGui::TextUnformatted("Python Trainer & Hardware Environment");
    ImGui::PopFont();
    ImGui::TextDisabled("Autobot Lab runs physics natively in C++ and RL training in a crash-isolated Python worker.");
    ImGui::Spacing();

    const auto& py = config_.PythonStatus();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ThemeTokens::BgCanvas);
    if (ImGui::BeginChild("##EnvStatusCard", ImVec2(avail_w, 138.0f), ImGuiChildFlags_Borders)) {
        ImGui::SetCursorPos(ImVec2(16.0f, 14.0f));
        ImGui::BeginGroup();

        const ImVec4 status_col = (py.python_found && py.torch_found)
            ? ThemeTokens::AccentGreen
            : (py.python_found ? ThemeTokens::AccentAmber : ThemeTokens::AccentDanger);

        ImGui::TextColored(status_col, "%s", py.SummaryLabel().c_str());
        ImGui::PushFont(fonts.mono);
        ImGui::TextDisabled("Interpreter: %s",
                            py.executable_path.empty() ? "(none detected)" : py.executable_path.c_str());
        ImGui::PopFont();
        ImGui::Spacing();
        ImGui::Text("CPU Hardware: %u Logical Cores  ->  Default Parallel Instances: %u (reserves 2 cores for 60 FPS UI)",
                    build_info_.logical_cpu_cores,
                    build_info_.recommended_instances);

        ImGui::Spacing();
        if (ImGui::Button("Re-Check Python Environment")) {
            config_.ProbePythonEnvironment();
        }
        ImGui::EndGroup();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Spacing();
    ImGui::TextUnformatted("Custom Python Executable (optional .venv / Conda override):");
    ImGui::SetNextItemWidth(avail_w - 190.0f);
    ImGui::InputTextWithHint("##CustomPyInput", "/path/to/.venv/bin/python3",
                             custom_python_buf_.data(), custom_python_buf_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse...##Py", ImVec2(88.0f, 0.0f))) {
        TriggerNativePythonFileDialog(window);
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply##Py", ImVec2(86.0f, 0.0f))) {
        config_.SetCustomPythonPath(custom_python_buf_.data());
    }

    ImGui::Spacing();
    ImGui::TextUnformatted("Default Projects Directory:");
    ImGui::SetNextItemWidth(avail_w - 190.0f);
    ImGui::InputText("##DefaultProjDir", default_projects_buf_.data(), default_projects_buf_.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse...##Dir", ImVec2(88.0f, 0.0f))) {
        TriggerNativeFolderDialog(window, DialogKind::ChooseDefaultProjectsDir, default_projects_buf_.data());
    }
    ImGui::SameLine();
    if (ImGui::Button("Save##Dir", ImVec2(86.0f, 0.0f))) {
        config_.SetDefaultProjectsDir(default_projects_buf_.data());
    }
}

void WelcomePanel::RenderNewProjectModal(
    SDL_Window* window,
    const StudioFonts& fonts,
    std::optional<core::ProjectData>& out_opened) {
    if (request_open_new_modal_) {
        ImGui::OpenPopup("Create New Bot Project");
        request_open_new_modal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(580.0f, 415.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Create New Bot Project", nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::TextUnformatted("Project Name:");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##NewProjName", new_project_name_.data(), new_project_name_.size());

        ImGui::Spacing();
        ImGui::TextUnformatted("Save Location (Parent Folder):");
        ImGui::SetNextItemWidth(-102.0f);
        ImGui::InputText("##NewProjParent", new_project_parent_.data(), new_project_parent_.size());
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(94.0f, 0.0f))) {
            TriggerNativeFolderDialog(window, DialogKind::ChooseNewProjectParentDir, new_project_parent_.data());
        }

        const std::string slug = SanitizeProjectFolderSlug(new_project_name_.data());
        const std::filesystem::path full_target =
            std::filesystem::path(new_project_parent_.data()) / (slug.empty() ? "Untitled_Bot" : slug);

        ImGui::PushFont(fonts.mono);
        ImGui::TextDisabled("Folder: %s", full_target.string().c_str());
        ImGui::PopFont();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextUnformatted("Starting Setup:");

        auto radio_option = [&](const char* label, core::ProjectTemplateKind kind) {
            if (ImGui::RadioButton(label, new_project_template_ == kind)) {
                new_project_template_ = kind;
            }
        };

        radio_option("Starter RC Plane Course (1 Thruster, 3 Wing Hinges, RayFan, valley wind)",
                     core::ProjectTemplateKind::StarterRcPlane);
        radio_option("Blank Terrain + Import .glb Robot",
                     core::ProjectTemplateKind::BlankImportGlb);
        radio_option("Empty Physics Arena (Spawn A + Goal B)",
                     core::ProjectTemplateKind::EmptyArena);

        if (!modal_error_.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(ThemeTokens::AccentDanger, "%s", modal_error_.c_str());
        }

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 48.0f);
        ImGui::Separator();
        ImGui::Spacing();

        const float right_x = ImGui::GetWindowWidth() - 236.0f;
        ImGui::SetCursorPosX(right_x);

        if (ImGui::Button("Cancel", ImVec2(104.0f, 30.0f))) {
            modal_error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();

        PushPrimaryButtonColors();
        if (ImGui::Button("Create Project", ImVec2(114.0f, 30.0f))) {
            if (slug.empty()) {
                modal_error_ = "Please enter a valid project name.";
            } else {
                core::ProjectData created;
                std::string err;
                if (CreateNewProjectOnDisk(
                        full_target,
                        new_project_name_.data(),
                        new_project_template_,
                        build_info_.recommended_instances,
                        created,
                        err)) {
                    config_.SetDefaultProjectsDir(new_project_parent_.data());
                    config_.TouchRecentProject(created.name, created.project_dir, created.RigSummaryLabel());
                    out_opened = std::move(created);
                    modal_error_.clear();
                    ImGui::CloseCurrentPopup();
                } else {
                    modal_error_ = err;
                }
            }
        }
        PopPrimaryButtonColors();

        ImGui::EndPopup();
    }
}

void WelcomePanel::RenderFooter(const StudioFonts& fonts, std::string_view gpu_driver) {
    (void)fonts;
    const auto& py = config_.PythonStatus();
    const ImVec4 dot_col = (py.python_found && py.torch_found)
        ? ThemeTokens::AccentGreen
        : (py.python_found ? ThemeTokens::AccentAmber : ThemeTokens::AccentDanger);

    ImGui::SetCursorPos(ImVec2(16.0f, 9.0f));
    ImGui::TextColored(dot_col, "●");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", py.SummaryLabel().c_str());

    const std::string hw_badge =
        "GPU: " + std::string(gpu_driver) + "  •  " +
        std::to_string(build_info_.logical_cpu_cores) + " Cores (" +
        std::to_string(build_info_.recommended_instances) + " Default Instances)";
    const float badge_w = ImGui::CalcTextSize(hw_badge.c_str()).x;
    const float right_x = ImGui::GetWindowWidth() - badge_w - 18.0f;
    if (right_x > ImGui::GetCursorPosX() + 16.0f) {
        ImGui::SameLine(right_x);
        ImGui::TextColored(ThemeTokens::AccentCyan, "%s", hw_badge.c_str());
    }
}

}  // namespace autobot::studio
