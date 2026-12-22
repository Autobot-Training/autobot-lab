#include "studio/model_import.h"

#include "core/scene_ops.h"
#include "studio/package.h"

#include <algorithm>
#include <cctype>

namespace autobot::studio {

namespace fs = std::filesystem;

namespace {

bool IsGlb(const fs::path& file) {
    std::string ext = file.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".glb";
}

void FitBox(core::RobotPart& part, const glm::vec3& lo, const glm::vec3& hi, float unit) {
    part.shape = core::ProxyShape::Box;
    // Half extents are scaled by the part, so the 1 mm floor for flat meshes is in model units.
    part.half_extents = FromGlm(glm::max((hi - lo) * 0.5f, glm::vec3(0.001f / unit)));
    part.proxy_center = FromGlm((lo + hi) * 0.5f);
}

// Keeps the author's origin unless it lies outside the model, which would put it far from the robot.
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

bool ImportGlbFile(const fs::path& source, const std::string& project_dir, std::string& out_relpath, std::string& out_error) {
    if (!IsGlb(source)) {
        out_error = "Only .glb files can be imported. Export your model as binary glTF (.glb)";
        return false;
    }
    GlbModel check;
    return LoadGlb(source, check, out_error) && CopyIntoAssets(source, project_dir, out_relpath, out_error);
}

std::vector<std::string> ListModels(const std::string& project_dir) {
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path root(project_dir);
    for (fs::recursive_directory_iterator it(root / "assets", fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fec;
        if (it->is_regular_file(fec) && IsGlb(it->path())) out.push_back(it->path().lexically_relative(root).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string AddModel(core::ProjectData& p, const GlbModel& model, const std::string& relpath, const AddModelOptions& opt) {
    const float unit = std::max(opt.unit_scale, 1e-6f);
    const std::string stem = fs::path(relpath).stem().string();

    if (opt.role == ModelRole::Scenery) {
        const std::string id = core::AddObstacle(p, core::ProxyShape::Box, opt.ground_pos);
        core::Obstacle& o = p.obstacles.back();
        o.name = core::MakeUniqueName(p, stem);
        o.glb_relpath = relpath;
        o.half_extents = FromGlm(glm::max((model.hi - model.lo) * 0.5f, glm::vec3(0.001f / unit)));
        o.transform.scale = {unit, unit, unit};
        o.transform.pos = {opt.ground_pos[0], opt.ground_pos[1], opt.ground_pos[2] + o.half_extents[2] * unit};
        core::MoveEntity(p, id, opt.parent_id);
        return id;
    }

    if (opt.role == ModelRole::Robot) {
        ClearRobot(p);
        p.robot_name = stem;
    }
    const glm::vec3 shift = Recenter(model);
    const bool new_robot = p.parts.empty();
    std::string attach;
    if (!new_robot) attach = core::FindEntity(p, opt.parent_id) && core::InRobot(p, opt.parent_id) ? opt.parent_id : p.parts.front().id;

    const auto add = [&](const std::string& name, const std::string& parent, const core::Rigid& pose, int node,
                         const glm::vec3& lo, const glm::vec3& hi) {
        core::RobotPart part;
        part.id = core::MakeUniqueId(p, "part");
        part.name = core::MakeUniqueName(p, name);
        part.parent_id = parent;
        part.glb_relpath = relpath;
        part.glb_node = node;
        part.transform.pos = {pose.pos[0] * unit, pose.pos[1] * unit, pose.pos[2] * unit};
        part.transform.rot_deg = core::EulerDegFromMat(pose.rot);
        part.transform.scale = {unit, unit, unit};
        part.mass = parent.empty() ? 1.0f : 0.1f;
        FitBox(part, lo, hi, unit);
        part.order = core::NextOrder(p);
        p.parts.push_back(part);
        return part.id;
    };

    if (!opt.split || model.nodes.size() < 2) {
        return add(stem, attach, {{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, FromGlm(shift)}, -1, model.lo, model.hi);
    }

    // The largest top-level mesh becomes the body; other top-level meshes hang off it.
    size_t body = 0;
    float best = -1;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        if (model.nodes[i].parent < 0 && Volume(model.nodes[i]) > best) {
            best = Volume(model.nodes[i]);
            body = i;
        }
    }
    std::vector<std::string> ids(model.nodes.size());
    const auto add_node = [&](size_t i, const std::string& parent, core::Rigid local) {
        ids[i] = add(model.nodes[i].name, parent, local, model.nodes[i].index, model.nodes[i].lo, model.nodes[i].hi);
    };
    core::Rigid root = model.nodes[body].pose;
    root.pos = FromGlm(ToGlm(root.pos) + shift);
    add_node(body, attach, root);
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        if (i == body) continue;
        const size_t up = model.nodes[i].parent < 0 ? body : static_cast<size_t>(model.nodes[i].parent);
        const core::Rigid& base = model.nodes[up].pose;
        const core::Rigid& pose = model.nodes[i].pose;
        add_node(i, ids[up], {core::operator*(core::Transposed(base.rot), pose.rot), base.ApplyInverse(pose.pos)});
    }
    return ids[body];
}

}  // namespace autobot::studio
