#pragma once

#include "core/scene_data.h"

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace boron::core {

// 3: containers and sibling order. 4: the robot is optional and has its own pose.
// 5: each blueprint input pin names its own source. 6: every part has its own touch rules.
inline constexpr int kProjectSchemaVersion = 6;

// `project_dir` and the heightfield samples are not part of the JSON document.
nlohmann::json ProjectToJson(const ProjectData& project);

// Accepts older schemas. Missing keys keep their defaults; wrong types and newer schemas are errors.
bool ProjectFromJson(const nlohmann::json& doc, ProjectData& out_project, std::string& out_error);

}  // namespace boron::core
