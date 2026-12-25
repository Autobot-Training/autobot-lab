#include "studio/model_import.h"

#include "core/disk_check.h"
#include "core/scene_ops.h"
#include "studio/model_convert.h"
#include "studio/package.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>

namespace boron::studio {

namespace fs = std::filesystem;

namespace {

void FitBox(core::Obstacle& o, const glm::vec3& lo, const glm::vec3& hi, float unit) {
    o.shape = core::ProxyShape::Box;
    // Half extents are scaled by the object, so the 1 mm floor for flat meshes is in model units.
    o.half_extents = FromGlm(glm::max((hi - lo) * 0.5f, glm::vec3(0.001f / unit)));
    o.proxy_center = FromGlm((lo + hi) * 0.5f);
}

// Keeps the author's origin unless it lies outside the model, which would put its handles far away.
glm::vec3 Recenter(const GlbModel& m) {
    const glm::vec3 margin = (m.hi - m.lo) * 0.05f + glm::vec3(1e-4f);
    const bool inside = glm::all(glm::lessThanEqual(m.lo - margin, glm::vec3(0))) && glm::all(glm::greaterThanEqual(m.hi + margin, glm::vec3(0)));
    return inside ? glm::vec3(0) : -m.Center();
}

float Volume(const GlbNode& n) {
    const glm::vec3 d = n.hi - n.lo;
    return d.x * d.y * d.z;
}

}  // namespace

bool ImportModelFile(const fs::path& source, const std::string& project_dir, std::string& out_relpath, std::string& out_error,
                     const ImportLimits& limits) {
    const std::string name = source.filename().string();
    std::error_code size_error;
    const uint64_t bytes_of_file = fs::file_size(source, size_error);
    if (!size_error) {
        out_error = TooLargeFile(name, bytes_of_file, limits);
        if (!out_error.empty() || !FitsInMemory(MemoryToRead(bytes_of_file), limits.memory, out_error)) return false;
    }
    std::string ext = source.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".gltf" || ext == ".obj") {
        std::string bytes;
        if (!(ext == ".obj" ? ConvertObj : ConvertGltf)(source, bytes, out_error)) return false;
        out_error = TooLargeFile(name, bytes.size(), limits);
        std::error_code ec;
        if (!out_error.empty() || !core::HasRoom(fs::temp_directory_path(ec), bytes.size() + core::kSpareDisk, out_error)) return false;
        const fs::path dir = fs::temp_directory_path(ec) / ("boron_import_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(dir, ec);
        const fs::path glb = dir / (source.stem().string() + ".glb");
        std::ofstream file(glb, std::ios::binary);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        file.close();
        const bool ok = file && ImportModelFile(glb, project_dir, out_relpath, out_error, limits);
        if (!file) out_error = "Could not write the converted model. Is the disk full?";
        fs::remove_all(dir, ec);
        return ok;
    }
    if (!IsModelFile(source)) {
        out_error = "Only .glb, .gltf, .obj and .stl files can be imported. Export your model as one of those";
        return false;
    }
    GlbModel check;
    if (!LoadModel(source, check, out_error, limits.memory)) return false;
    out_error = TooManyTriangles(name, check.triangles, limits);
    return out_error.empty() && CopyIntoAssets(source, project_dir, out_relpath, out_error);
}

std::vector<std::string> ListModels(const std::string& project_dir) {
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path root(project_dir);
    for (fs::recursive_directory_iterator it(root / "assets", fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (it->is_regular_file(fec) && IsModelFile(it->path())) out.push_back(it->path().lexically_relative(root).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string AddModel(core::ProjectData& p, const GlbModel& model, const std::string& relpath, const AddModelOptions& opt) {
    const float unit = std::max(opt.unit_scale, 1e-6f);
    const std::string stem = fs::path(relpath).stem().string();
    const glm::vec3 shift = Recenter(model);
    const core::Vec3 base = {opt.ground_pos[0], opt.ground_pos[1], opt.ground_pos[2] - (model.lo.z + shift.z) * unit};
    const auto scaled = [&](const core::Rigid& r) { return core::Rigid{r.rot, FromGlm(ToGlm(r.pos) * unit)}; };

    const auto add = [&](const std::string& name, const std::string& parent, const core::Rigid& pose, int node,
                         const glm::vec3& lo, const glm::vec3& hi) {
        core::Obstacle o;
        o.id = core::MakeUniqueId(p, "obs");
        o.name = core::MakeUniqueName(p, name);
        o.parent_id = parent;
        o.glb_relpath = relpath;
        o.glb_node = node;
        o.transform = {pose.pos, core::EulerDegFromMat(pose.rot), {unit, unit, unit}};
        FitBox(o, lo, hi, unit);
        o.order = core::NextOrder(p);
        p.obstacles.push_back(o);
        return o.id;
    };
    const auto finish = [&](const std::string& id) {
        core::MoveEntity(p, id, opt.parent_id);
        return id;
    };
    const auto in_world = [&](const core::Rigid& pose) {  // of a top-level piece
        core::Rigid r = scaled({pose.rot, FromGlm(ToGlm(pose.pos) + shift)});
        r.pos = FromGlm(ToGlm(r.pos) + ToGlm(base));
        return r;
    };
    if (!opt.split || model.nodes.size() < 2) {
        return finish(add(stem, "", in_world({}), -1, model.lo, model.hi));
    }

    // Biggest top-level mesh first: it is most likely the body, and leads the list.
    std::vector<size_t> top;
    for (size_t i = 0; i < model.nodes.size(); ++i) if (model.nodes[i].parent < 0) top.push_back(i);
    std::stable_sort(top.begin(), top.end(), [&](size_t a, size_t b) { return Volume(model.nodes[a]) > Volume(model.nodes[b]); });
    std::string group;
    if (top.size() > 1) {
        group = core::AddContainer(p, "");
        p.containers.back().name = core::MakeUniqueName(p, stem);
        p.containers.back().transform.pos = base;
    }
    std::vector<std::string> ids(model.nodes.size());
    for (size_t i : top) {
        const GlbNode& n = model.nodes[i];
        ids[i] = add(n.name, group, in_world(n.pose), n.index, n.lo, n.hi);
        if (!group.empty()) core::SetEntityFrame(p, ids[i], in_world(n.pose));
    }
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const GlbNode& n = model.nodes[i];
        if (n.parent < 0) continue;
        const size_t up = static_cast<size_t>(n.parent);
        const core::Rigid& from = model.nodes[up].pose;
        ids[i] = add(n.name, ids[up], scaled({core::operator*(core::Transposed(from.rot), n.pose.rot), from.ApplyInverse(n.pose.pos)}), n.index, n.lo, n.hi);
    }
    return finish(group.empty() ? ids[top.front()] : group);
}

void UncenterMeshes(core::ProjectData& p) {
    ModelCache models;
    for (auto& o : p.obstacles) {
        if (!o.mesh_centered || !IsSafeRelativePath(o.glb_relpath)) continue;
        const auto model = models.Get(p.project_dir, o.glb_relpath);
        if (!model) continue;
        const glm::vec3 c = model->Center();
        const core::Vec3 offset = FromGlm(c * ToGlm(o.transform.scale));
        o.transform.pos = core::operator-(o.transform.pos, core::operator*(core::MatFromEulerDeg(o.transform.rot_deg), offset));
        o.proxy_center = FromGlm(c);
        o.mesh_centered = false;
    }
}

}  // namespace boron::studio
