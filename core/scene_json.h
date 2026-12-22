#pragma once

#include "core/scene_data.h"

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace autobot::core {

inline constexpr int kProjectSchemaVersion = 3;  // 3: containers and sibling order

// `project_dir` and the heightfield samples are not part of the JSON document.
nlohmann::json ProjectToJson(const ProjectData& project);

// Accepts schema v1 and v2. Missing keys keep their defaults; wrong types and newer schemas are errors.
bool ProjectFromJson(const nlohmann::json& doc, ProjectData& out_project, std::string& out_error);

}  // namespace autobot::core
