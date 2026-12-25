#pragma once

#include "studio/view/mesh.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace boron::studio {

struct GlbImage {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // empty when the image could not be read
};

struct GlbPrimitive {
    MeshData mesh;
    glm::vec4 color{1.0f};
    int image = -1;
    float alpha_cutoff = 0.0f;
};

// One mesh-carrying node. Vertices are in the node's own rigid frame, with any node scale baked in.
struct GlbNode {
    int index = 0;    // node index in the file, stored as RobotPart::glb_node
    int parent = -1;  // position in GlbModel::nodes of the nearest ancestor with a mesh
    std::string name;
    core::Rigid pose;  // in the model frame
    std::vector<GlbPrimitive> primitives;
    glm::vec3 lo{0.0f}, hi{0.0f};  // bounds in the node frame
};

// A model file in our axes (+Z up, +X forward). A .glb is converted from +Y up, +Z forward; an .stl is
// taken as it is, because CAD tools already use +Z up.
struct GlbModel {
    std::vector<GlbNode> nodes;
    std::vector<GlbImage> images;
    glm::vec3 lo{0.0f}, hi{0.0f};  // bounds in the model frame
    size_t triangles = 0;
    bool missing_textures = false;  // or colors

    glm::vec3 Center() const { return (lo + hi) * 0.5f; }
    const GlbNode* FindNode(int index) const;
};

// The file types a project keeps, judged by extension. Other formats are converted to .glb on import.
bool IsGlbFile(const std::filesystem::path& file);
bool IsStlFile(const std::filesystem::path& file);
inline bool IsModelFile(const std::filesystem::path& file) { return IsGlbFile(file) || IsStlFile(file); }

// Reads one self-contained .glb or .stl. Files outside it are never opened.
bool LoadModel(const std::filesystem::path& file, GlbModel& out, std::string& out_error);

// Binary or text .stl. Each solid of a text file becomes a node; `name` is used for unnamed ones.
bool ParseStl(std::string_view bytes, const std::string& name, GlbModel& out, std::string& out_error);

bool LoadGlb(const std::filesystem::path& file, GlbModel& out, std::string& out_error);

// Nearest hit along the ray, or negative. `node` = -1 tests the whole model.
float RaycastModel(const GlbModel& model, int node, const glm::mat4& to_local, const Ray& ray, glm::vec3* normal = nullptr);

// Loads project models on first use. Failures are remembered until Forget().
class ModelCache {
public:
    std::shared_ptr<const GlbModel> Get(const std::string& project_dir, const std::string& relpath);
    void Forget(const std::string& relpath) { models_.erase(relpath); }

private:
    std::map<std::string, std::shared_ptr<const GlbModel>> models_;
};

}  // namespace boron::studio
