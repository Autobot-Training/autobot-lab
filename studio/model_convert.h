#pragma once

#include <filesystem>
#include <string>

namespace autobot::studio {

// Turns a .gltf or .obj into the bytes of one self-contained .glb, with its buffers, materials and
// textures packed in. Only files in the model's own folder (or below it) are read. A missing texture or
// material file does not fail the conversion; the result then loads with GlbModel::missing_textures set.
bool ConvertGltf(const std::filesystem::path& file, std::string& out_glb, std::string& out_error);
bool ConvertObj(const std::filesystem::path& file, std::string& out_glb, std::string& out_error);

}  // namespace autobot::studio
