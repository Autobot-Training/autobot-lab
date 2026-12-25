#pragma once

#include "studio/glb_model.h"
#include "studio/model_check.h"

#include <filesystem>
#include <string>
#include <vector>

namespace boron::studio {

// Checks that a .glb, .gltf, .obj or .stl is usable and copies it into <project>/assets/. A .gltf or .obj
// becomes one .glb there, with its textures inside. `out_relpath` is relative to
// the project. A different file with the same name is kept, and the new one gets a suffix.
bool ImportModelFile(const std::filesystem::path& source, const std::string& project_dir, std::string& out_relpath, std::string& out_error,
                     const ImportLimits& limits = LimitsOfThisComputer());

// Every model in <project>/assets/ and its subfolders, as project-relative paths.
std::vector<std::string> ListModels(const std::string& project_dir);

struct AddModelOptions {
    float unit_scale = 1.0f;            // metres per model unit
    bool split = false;                 // one object per mesh, keeping the file's hierarchy
    std::string parent_id;              // where it goes, empty = the environment
    core::Vec3 ground_pos = {0, 0, 0};  // where its base stands
};

// Adds the model as plain 3D objects and returns the id of the top one, which is a container when the
// file has several top-level meshes. Collision boxes are fitted to the meshes.
std::string AddModel(core::ProjectData& p, const GlbModel& model, const std::string& relpath, const AddModelOptions& opt);

// Projects from before schema 4 centred each object's mesh on it. Moves the object to the mesh's own
// origin instead, without a visible change. Objects whose file cannot be read are left for later.
void UncenterMeshes(core::ProjectData& p);

}  // namespace boron::studio
