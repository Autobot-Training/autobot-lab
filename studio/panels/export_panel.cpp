#include "studio/panels/export_panel.h"

#include "studio/file_dialogs.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>

namespace boron::studio {

using namespace ui;
namespace fs = std::filesystem;

namespace {

constexpr float kModalWidth = 760.0f;

void SectionTitle(std::string_view text) {
    Text(TextVariant::CardTitle, TextTone::Secondary, ToUppercaseAscii(text));
}

std::string SizeLabel(std::uintmax_t bytes) {
    char buf[32];
    if (bytes < 1024) std::snprintf(buf, sizeof(buf), "%d B", static_cast<int>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

std::string FolderLabel(const fs::path& dir) {
    std::error_code ec;
    int files = 0;
    std::uintmax_t bytes = 0;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (it->is_regular_file(fec)) {
            ++files;
            bytes += it->file_size(fec);
        }
    }
    return std::to_string(files) + (files == 1 ? " file, " : " files, ") + SizeLabel(bytes);
}

void TreeLine(const char* name, const std::string& size, const char* note) {
    Text(TextVariant::MonoValue, std::string("  ") + name);
    ImGui::SameLine(170);
    Text(TextVariant::MonoValue, TextTone::Secondary, size);
    ImGui::SameLine(320);
    Text(TextVariant::MonoValue, TextTone::Disabled, note);
}

void FolderTree(const Editor& ed) {
    const fs::path dir = ed.project.project_dir;
    const auto file = [&](const char* name) {
        std::error_code ec;
        const auto n = fs::file_size(dir / name, ec);
        return ec ? std::string("not saved") : SizeLabel(n);
    };
    const std::string terrain = "// " + std::to_string(ed.project.terrain_width) + "x" +
                                std::to_string(ed.project.terrain_height) + " heightfield";
    CardBox("##tree", "", [&] {
        Text(TextVariant::MonoValue, dir.filename().string() + "/");
        TreeLine("project.json", file("project.json"), "// scene, rig, blueprint, rewards");
        TreeLine("terrain.bin", file("terrain.bin"), terrain.c_str());
        TreeLine("assets/", FolderLabel(dir / "assets"), "// local 3D models");
        TreeLine("checkpoints/", FolderLabel(dir / "checkpoints"), "// trained weights");
        TreeLine("exports/", FolderLabel(dir / "exports"), "// exported brains, not in the .brn");
    });
}

// Returns true when the action button is pressed. `unavailable` disables it and says why.
bool ExportCard(const char* id, const char* title, const char* text, const char* button, float width,
                ButtonVariant variant, const char* unavailable = nullptr) {
    bool clicked = false;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tokens::BgElevated);
    ImGui::PushStyleColor(ImGuiCol_Border, tokens::Border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11, 11));
    ImGui::BeginChild(id, ImVec2(width, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    Text(TextVariant::HeadingSm, title);
    Text(TextVariant::Label, TextTone::Secondary, unavailable ? unavailable : text);
    clicked = Button(button, {.variant = variant, .size = ButtonSize::Sm, .disabled = unavailable != nullptr});
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    return clicked;
}

bool ReuseRow(const char* id, const char* title, std::initializer_list<const char*> chips, ChipTone tone) {
    ImGui::PushID(id);
    bool clicked = false;
    CardBox("##reuse", "", [&] {
        const float width = ImGui::GetContentRegionAvail().x;
        Text(TextVariant::HeadingSm, title);
        ImGui::SameLine(width - 62);
        clicked = Button("Browse", {.size = ButtonSize::Sm});
        bool first = true;
        for (const char* chip : chips) {
            if (!first) ImGui::SameLine(0, tokens::SpaceXs);
            first = false;
            Chip(chip, tone);
        }
    });
    ImGui::PopID();
    return clicked;
}

}  // namespace

void RenderExportModal(Editor& ed, bool* open, bool trained, const ExportActions& actions) {
    if (!*open) return;
    const bool dirty = ed.Dirty();
    ModalCard("##export_modal", "Project Package, Export & Reuse", open, kModalWidth,
        [&] {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(tokens::SpaceMd, 7));
            SectionTitle("1. Self-Contained Project Folder");
            FolderTree(ed);
            if (Button("Save Project", {.variant = ButtonVariant::Primary, .size = ButtonSize::Sm})) ed.Save();
            ImGui::SameLine();
            if (Button("Open Folder", {.size = ButtonSize::Sm})) {
                if (const std::string error = ShowFolder(ed.project.project_dir); !error.empty()) ed.toast.Show("Could not open folder: " + error, 5.0f);
            }

            Gap(3);
            SectionTitle("2. Export");
            const float third = (ImGui::GetContentRegionAvail().x - 16) / 3;
            if (ExportCard("##brn", "Studio Package", "Whole project in one file.", "Export .brn",
                           third, ButtonVariant::Primary) && actions.export_brn) {
                actions.export_brn();
            }
            ImGui::SameLine();
            if (ExportCard("##mjz", "Native MuJoCo", "Physics only, no 3D models.", "Export .mjz", third,
                           ButtonVariant::Secondary) && actions.export_mjz) {
                actions.export_mjz();
            }
            ImGui::SameLine();
            if (ExportCard("##brain", "Standalone Brain", "Runs without Boron.", "Export Brain", third,
                           ButtonVariant::Secondary, trained ? nullptr : "Train the robot first.") && actions.export_brain) {
                *open = false;  // one window at a time
                ImGui::CloseCurrentPopup();
                actions.export_brain();
            }

            Gap(3);
            SectionTitle("3. Reuse From Another Project");
            if (ReuseRow("env", "Import Environment from Project...", {"Terrain", "Obstacles", "Wind", "Triggers"},
                         ChipTone::Teal) && actions.import_environment) {
                actions.import_environment();
            }
            if (ReuseRow("rig", "Import Robot Rig from Project...", {"Parts", "Engine", "Sensor"},
                         ChipTone::Orange) && actions.import_robot) {
                actions.import_robot();
            }
            Text(TextVariant::Label, TextTone::Disabled, "Replaces what this project has now. You can undo it.");
            ImGui::PopStyleVar();
        },
        [&] {
            Chip(dirty ? "Unsaved changes" : "Saved", dirty ? ChipTone::Amber : ChipTone::Green);
            ImGui::SameLine(kModalWidth - 72);
            if (Button("Done", {.variant = ButtonVariant::Primary})) {
                *open = false;
                ImGui::CloseCurrentPopup();
            }
        });
}

}  // namespace boron::studio
