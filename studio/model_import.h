#pragma once

#include "studio/glb_model.h"

#include <filesystem>
#include <string>
#include <vector>

namespace autobot::studio {

// Checks that a .glb is usable and copies it into <project>/assets/. `out_relpath` is relative to
// the project. A different file with the same name is kept, and the new one gets a suffix.
bool ImportGlbFile(const std::filesystem::path& source, const std::string& project_dir, std::string& out_relpath, std::string& out_error);

// Every .glb in <project>/assets/ and its subfolders, as project-relative paths.
std::vector<std::string> ListModels(const std::string& project_dir);

enum class ModelRole : uint8_t { Robot, Part, Scenery };

struct AddModelOptions {
    ModelRole role = ModelRole::Robot;
    float unit_scale = 1.0f;           // metres per model unit
    bool split = false;                // one robot part per mesh node, keeping the file's hierarchy
    std::string parent_id;             // Part: what it attaches to. Scenery: the container it goes in
    core::Vec3 ground_pos = {0, 0, 0};  // Scenery: where its base stands
};

// Adds the model to the scene and returns the id of the new root entity. Collision boxes are fitted
// to the mesh. Robot replaces the current parts, engines and sensors.
std::string AddModel(core::ProjectData& p, const GlbModel& model, const std::string& relpath, const AddModelOptions& opt);

}  // namespace autobot::studio
