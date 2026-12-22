#pragma once

#include "core/scene_data.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace autobot::studio {

// Zips the saved project folder (minus exports/ and temporary files) into a single .alab archive.
// The caller saves the project first.
bool ExportAlabPackage(
    const std::filesystem::path& project_dir,
    const std::filesystem::path& out_file,
    std::string& out_error);

// Unpacks an archive into a new, uniquely named folder under `dest_parent` and loads it.
// Archives are untrusted: entries that would escape the folder are rejected.
bool ImportAlabPackage(
    const std::filesystem::path& archive,
    const std::filesystem::path& dest_parent,
    core::ProjectData& out_project,
    std::string& out_error);

// True for a plain path that stays inside the folder it is joined to.
bool IsSafeRelativePath(std::string_view path);

// Copies a file into <project>/assets/ and returns its project-relative path. An identical file is
// reused; a different one with the same name is kept, and the new one gets a suffix.
bool CopyIntoAssets(const std::filesystem::path& file, const std::filesystem::path& project_dir,
                    std::string& out_relpath, std::string& out_error);

// Model files the project uses that are not in its folder.
std::vector<std::string> MissingModels(const core::ProjectData& project);

// Removes every part, engine and sensor, and the blueprint nodes that used them.
void ClearRobot(core::ProjectData& project);

// Replaces terrain, triggers, obstacles, gravity, wind and temperature with those of another project
// folder. `project` is unchanged on failure; the caller saves.
bool ImportEnvironmentFrom(
    const std::filesystem::path& source_dir,
    core::ProjectData& project,
    std::string& out_error);

// Replaces robot parts, engines and sensors with those of another project folder and drops blueprint
// nodes that pointed at the old robot. `project` is unchanged on failure; the caller saves.
bool ImportRobotRigFrom(
    const std::filesystem::path& source_dir,
    core::ProjectData& project,
    std::string& out_error);

}  // namespace autobot::studio
