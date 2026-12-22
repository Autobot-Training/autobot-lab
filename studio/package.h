#pragma once

#include "core/scene_data.h"

#include <filesystem>
#include <string>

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
