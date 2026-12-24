#pragma once

#include "core/scene_data.h"

#include <filesystem>
#include <string>

namespace boron::core {

// A project's own two files: project.json and terrain.bin beside it. Models are separate.
bool WriteProjectFiles(const ProjectData& p, const std::filesystem::path& folder, std::string& out_error);
// `out` keeps its project_dir empty.
bool ReadProjectFiles(const std::filesystem::path& json_file, ProjectData& out, std::string& out_error);

}  // namespace boron::core
