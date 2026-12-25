#pragma once

#include "studio/view/mesh.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace boron::studio {

inline constexpr int kMaxShownImage = 4096;  // pixels on the longer side; larger ones are made smaller for display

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
    uint64_t file_bytes = 0;
    bool missing_textures = false;  // or colors
    size_t smaller_images = 0;      // that were larger than kMaxShownImage

    glm::vec3 Center() const { return (lo + hi) * 0.5f; }
    const GlbNode* FindNode(int index) const;
};

// The file types a project keeps, judged by extension. Other formats are converted to .glb on import.
bool IsGlbFile(const std::filesystem::path& file);
bool IsStlFile(const std::filesystem::path& file);
inline bool IsModelFile(const std::filesystem::path& file) { return IsGlbFile(file) || IsStlFile(file); }

// Reads one self-contained .glb or .stl. Files outside it are never opened. Refuses what needs more than
// `memory` bytes, 0 = no limit.
bool LoadModel(const std::filesystem::path& file, GlbModel& out, std::string& out_error, uint64_t memory = 0);
// About what reading a model file of this size takes: the file, its parts, and the meshes made of them.
constexpr uint64_t MemoryToRead(uint64_t file_bytes) { return 4 * file_bytes; }
// Whether that is there. 0 = no limit.
bool FitsInMemory(uint64_t needed, uint64_t memory, std::string& out_error);

// Binary or text .stl. Each solid of a text file becomes a node; `name` is used for unnamed ones.
bool ParseStl(std::string_view bytes, const std::string& name, GlbModel& out, std::string& out_error);

bool LoadGlb(const std::filesystem::path& file, GlbModel& out, std::string& out_error, uint64_t memory = 0);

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
