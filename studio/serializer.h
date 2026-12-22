#pragma once

#include "core/scene_data.h"

#include <filesystem>
#include <string>

namespace autobot::studio {

std::string SanitizeProjectFolderSlug(std::string_view raw_name);

bool CreateNewProjectOnDisk(
    const std::filesystem::path& project_dir,
    const std::string& display_name,
    core::ProjectTemplateKind template_kind,
    uint32_t recommended_instances,
    core::ProjectData& out_project,
    std::string& out_error);

bool SaveProjectToDisk(
    const core::ProjectData& project,
    std::string& out_error);

bool LoadProjectFromDisk(
    const std::filesystem::path& dir_or_file,
    core::ProjectData& out_project,
    std::string& out_error);

// Changes the name stored in a saved project. The folder keeps its name.
bool RenameProjectOnDisk(
    const std::filesystem::path& project_dir,
    std::string_view new_name,
    std::string& out_error);

}  // namespace autobot::studio
