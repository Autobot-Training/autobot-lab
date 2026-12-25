#include "studio/view/viewport.h"

#include "studio/panels/content_browser.h"
#include "studio/panels/scene_panels.h"

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace boron::studio {

namespace tk = ui::tokens;
using core::operator*;

namespace {

glm::vec4 Rgba(const ImVec4& c, float a = 1.0f) { return {c.x, c.y, c.z, a}; }

glm::mat4 ScaleBy(const glm::mat4& m, const glm::vec3& s) { return glm::scale(m, s); }

core::Vec3 Mul(const core::Vec3& a, const core::Vec3& b) { return {a[0] * b[0], a[1] * b[1], a[2] * b[2]}; }

// Scale is negative on mirrored parts; extents never are.
core::Vec3 ScaledExtents(const core::Vec3& half, const core::Vec3& scale) {
    const core::Vec3 e = Mul(half, scale);
    return {std::abs(e[0]), std::abs(e[1]), std::abs(e[2])};
}

ImVec4 TriggerTint(core::TriggerKind k) {
    return k == core::TriggerKind::SpawnPoint ? tk::NodeInputsPin : k == core::TriggerKind::GoalZone ? tk::Success : tk::Danger;
}

// `e` is a robot part or an object outside the robot.
glm::mat4 ShapeModel(const auto& e, const core::Rigid& pose) {
    return ToGlm(pose) * glm::translate(glm::mat4(1.0f), ToGlm(Mul(e.proxy_center, e.transform.scale)));
}

glm::mat4 MeshModel(const auto& e, const core::Rigid& pose) {
    return ScaleBy(ToGlm(pose), ToGlm(e.transform.scale));
}

const glm::vec4 kMissingModel(0.85f, 0.25f, 0.25f, 1.0f);

constexpr float kFocusDistance = 4.0f;  // in radii of what the view focuses on

core::Rigid RigidFromGlm(const glm::mat4& m) {
    core::Rigid out;
    out.pos = FromGlm(glm::vec3(m[3]));
    for (int c = 0; c < 3; ++c) {
        const glm::vec3 axis = glm::normalize(glm::vec3(m[c]));
        for (int r = 0; r < 3; ++r) out.rot[static_cast<size_t>(r)][static_cast<size_t>(c)] = axis[r];
    }
    return out;
}

// What a click selects. With Shift or Cmd/Ctrl it is added to the selection, or taken out.
void ClickInView(Editor& ed, const core::ProjectData& shown, const ScenePoses& poses, const Ray& ray, ModelCache& models) {
    const std::string hit = Viewport::Pick(shown, poses, ray, &models, [&](const std::string& id) { return ed.IsLocked(id); });
    if (!ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl) ed.Select(hit.empty() ? kSelectTerrain : hit);
    else if (!hit.empty()) ed.ToggleSelected(hit);
}

}  // namespace

ScenePoses EditPoses(const core::ProjectData& p) {
    ScenePoses out;
    for (const auto& part : p.parts) out.parts.push_back(*core::EntityFrame(p, part.id));
    for (const auto& o : p.obstacles) out.obstacles.push_back(*core::EntityFrame(p, o.id));
    for (const auto& t : p.triggers) out.triggers.push_back(core::EntityFrame(p, t.id)->pos);
    return out;
}

Viewport::Viewport(SDL_GPUDevice* device) : renderer_(device) {
    box_ = renderer_.Upload(MakeBox());
    sphere_ = renderer_.Upload(MakeSphere());
    cylinder_ = renderer_.Upload(MakeCylinder());
    cone_ = renderer_.Upload(MakeCone());
}

void Viewport::BeginScene(const core::ProjectData& p, uint64_t revision, int view) {
    origin_ = ImGui::GetWindowPos();
    size_ = ImGui::GetWindowSize();
    if (terrain_ == 0 || (revision != terrain_revision_ && terrain_cache_ != p.terrain_heights)) {
        renderer_.Release(terrain_);
        renderer_.Release(grid_);
        terrain_ = renderer_.Upload(MakeTerrain(p));
        grid_ = renderer_.UploadLines(MakeTerrainGrid(p));
        terrain_cache_ = p.terrain_heights;
    }
    terrain_revision_ = revision;
    const float aspect = size_.x / std::max(1.0f, size_.y);
    const ImVec2 px = ImGui::GetIO().DisplayFramebufferScale;
    renderer_.Begin(static_cast<int>(size_.x * std::max(1.0f, px.x)), static_cast<int>(size_.y * std::max(1.0f, px.y)),
                    camera.Projection(aspect) * camera.View(), camera.Eye(), view);
}

void Viewport::DrawShape(core::ProxyShape shape, const core::Vec3& half, const glm::mat4& model, const glm::vec4& color, bool translucent) {
    const auto draw = [&](MeshId mesh, const glm::mat4& m) {
        translucent ? renderer_.Translucent(mesh, m, color) : renderer_.Mesh(mesh, m, color);
    };
    const float r = half[0], hz = half[2];
    switch (shape) {
        case core::ProxyShape::Box: draw(box_, ScaleBy(model, ToGlm(half))); break;
        case core::ProxyShape::Sphere: draw(sphere_, ScaleBy(model, {r, r, r})); break;
        case core::ProxyShape::Cylinder: draw(cylinder_, ScaleBy(model, {r, r, hz})); break;
        case core::ProxyShape::Capsule:
            draw(cylinder_, ScaleBy(model, {r, r, hz}));
            for (float s : {-hz, hz}) draw(sphere_, ScaleBy(glm::translate(model, {0, 0, s}), {r, r, r}));
            break;
    }
}

bool Viewport::DrawModel(const core::ProjectData& p, const std::string& relpath, int node, const glm::mat4& model) {
    const auto source = models_.Get(p.project_dir, relpath);
    GpuModel& gpu = gpu_models_[relpath];
    if (gpu.source != source) {
        for (const auto& prims : gpu.meshes) for (MeshId id : prims) renderer_.Release(id);
        for (TextureId id : gpu.textures) renderer_.ReleaseTexture(id);
        gpu = {source, {}, {}};
        if (source) {
            for (const auto& n : source->nodes) {
                auto& prims = gpu.meshes.emplace_back();
                for (const auto& prim : n.primitives) prims.push_back(renderer_.Upload(prim.mesh));
            }
            for (const auto& image : source->images) {
                gpu.textures.push_back(image.rgba.empty() ? 0 : renderer_.UploadTexture(image.rgba.data(), image.width, image.height));
            }
        }
    }
    if (!source || (node >= 0 && !source->FindNode(node))) return false;
    for (size_t i = 0; i < source->nodes.size(); ++i) {
        const GlbNode& n = source->nodes[i];
        if (node >= 0 && n.index != node) continue;
        const glm::mat4 m = node >= 0 ? model : model * ToGlm(n.pose);
        for (size_t k = 0; k < n.primitives.size(); ++k) {
            const auto& prim = n.primitives[k];
            renderer_.Mesh(gpu.meshes[i][k], m, prim.color,
                           prim.image >= 0 ? gpu.textures[static_cast<size_t>(prim.image)] : 0, prim.alpha_cutoff);
        }
    }
    return true;
}

void Viewport::WireBox(const glm::mat4& model, const core::Vec3& half, const glm::vec4& color, bool on_top) {
    glm::vec3 c[8];
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 s(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1);
        c[i] = glm::vec3(model * glm::vec4(s * ToGlm(half), 1));
    }
    for (int i = 0; i < 8; ++i) {
        for (int bit : {1, 2, 4}) {
            if (!(i & bit)) renderer_.Line(c[i], c[i | bit], color, on_top);
        }
    }
}

void Viewport::DrawScene(const core::ProjectData& p, const ScenePoses& poses, const std::vector<std::string>& selection) {
    const auto selected = [&](const std::string& id) { return std::find(selection.begin(), selection.end(), id) != selection.end(); };
    renderer_.Mesh(terrain_, glm::mat4(1.0f), glm::vec4(1.0f));
    renderer_.Lines(grid_);

    const glm::vec4 highlight = Rgba(tk::AccentHover);
    for (size_t i = 0; i < p.obstacles.size() && i < poses.obstacles.size(); ++i) {
        const auto& o = p.obstacles[i];
        const core::Vec3 half = ScaledExtents(o.half_extents, o.transform.scale);
        const glm::mat4 m = ShapeModel(o, poses.obstacles[i]);
        const glm::vec4 color = o.mass > 0 ? Rgba(tk::NodeActPin) * glm::vec4(0.8f, 0.8f, 0.8f, 1) : Rgba(tk::BorderHover);
        if (keep_visible_ && Hides(o, poses.obstacles[i], *keep_visible_, camera.Eye())) {
            DrawShape(o.shape, half, m, glm::vec4(glm::vec3(color), 0.25f), true);
        } else if (o.glb_relpath.empty()) {
            DrawShape(o.shape, half, m, color);
        } else if (!DrawModel(p, o.glb_relpath, o.glb_node, MeshModel(o, poses.obstacles[i]))) {
            DrawShape(o.shape, half, m, kMissingModel);
        }
        if (selected(o.id)) WireBox(m, half, highlight, true);
    }
    for (size_t i = 0; i < p.parts.size() && i < poses.parts.size(); ++i) {
        const auto& part = p.parts[i];
        const core::Vec3 half = ScaledExtents(part.half_extents, part.transform.scale);
        const glm::mat4 m = ShapeModel(part, poses.parts[i]);
        if (part.glb_relpath.empty()) {
            DrawShape(part.shape, half, m, part.aero.enabled ? glm::vec4(0.72f, 0.80f, 0.92f, 1) : Rgba(tk::TextPrimary));
        } else if (!DrawModel(p, part.glb_relpath, part.glb_node, MeshModel(part, poses.parts[i]))) {
            DrawShape(part.shape, half, m, kMissingModel);
        }
        if (part.roll != core::RollKind::None && !core::TurnedByHinge(p, part)) {
            // The axes it rolls around stick out a little. They turn with it, which shows it rolling.
            const glm::vec3 reach = part.shape == core::ProxyShape::Sphere ? glm::vec3(half[0])
                                  : part.shape == core::ProxyShape::Box ? ToGlm(half)
                                  : glm::vec3(half[0], half[0], half[2] + (part.shape == core::ProxyShape::Capsule ? half[0] : 0));
            for (int axis = 0; axis < 3; ++axis) {
                if (part.roll != core::RollKind::Free && static_cast<int>(part.roll) != axis + 1) continue;
                glm::vec4 end(0, 0, 0, 1);
                end[axis] = reach[axis] * 1.3f;
                const glm::vec4 start(-glm::vec3(end), 1);
                renderer_.Line(glm::vec3(m * start), glm::vec3(m * end), Rgba(tk::Success), true);
            }
        }
        if (selected(part.id)) WireBox(m, half, highlight, true);
    }
    for (size_t i = 0; i < p.triggers.size() && i < poses.triggers.size(); ++i) {
        const auto& t = p.triggers[i];
        const glm::mat4 m = glm::translate(glm::mat4(1.0f), ToGlm(poses.triggers[i]));
        const ImVec4 tint = TriggerTint(t.kind);
        renderer_.Translucent(box_, ScaleBy(m, ToGlm(t.half_extents)), Rgba(tint, 0.14f));
        WireBox(m, t.half_extents, selected(t.id) ? highlight : Rgba(tint, 0.9f), selected(t.id));
    }

    // A mount may sit in a container, which moves with the part above it.
    const auto frame_of = [&](const std::string& mount_parent) -> std::optional<core::Rigid> {
        core::Rigid offset;
        const core::RobotPart* part = core::OwningPart(p, mount_parent, &offset);
        const size_t i = part ? static_cast<size_t>(part - p.parts.data()) : poses.parts.size();
        if (i >= poses.parts.size()) return std::nullopt;
        return poses.parts[i] * offset;
    };
    for (const auto& id : selection) {
        const auto ref = core::FindEntity(p, id);
        if (!ref || (ref->kind != core::EntityKind::Container && ref->kind != core::EntityKind::Robot)) continue;
        if (const auto box = core::BoundsOf(p, id, poses.parts, poses.obstacles)) {
            const glm::vec3 lo = ToGlm(box->lo), hi = ToGlm(box->hi);
            WireBox(glm::translate(glm::mat4(1.0f), (lo + hi) * 0.5f), FromGlm((hi - lo) * 0.5f), highlight, true);
        } else {
            WireBox(ToGlm(*core::EntityFrame(p, id)), {0.15f, 0.15f, 0.15f}, highlight, true);
        }
    }
    for (size_t i = 0; i < p.engines.size(); ++i) {
        const auto& e = p.engines[i];
        const auto f = frame_of(e.part_id);
        if (!f) continue;
        const glm::vec3 a = ToGlm(f->Apply(e.pos));
        const glm::vec3 d = ToGlm(core::Normalized(f->rot * e.axis));
        renderer_.Line(a - d * 0.12f, a + d * 0.25f, selected(e.id) ? highlight : Rgba(tk::NodeEnginePin), true);
        // An arrow for the push of a thruster, 1 m long at full power.
        if (e.kind != core::EngineKind::Thruster || i >= poses.engine_power.size() || std::abs(poses.engine_power[i]) < 0.01f) continue;
        Arrow(a, a + d * poses.engine_power[i], Rgba(tk::Warning));
    }
    if (show_forces) DrawAir(p, poses);
    if (show_rays) {
        // The selected ones stand out from the others.
        const bool some = std::any_of(p.sensors.begin(), p.sensors.end(), [&](const auto& sensor) { return selected(sensor.id); });
        for (size_t i = 0; i < poses.readings.size(); ++i) DrawRays(poses.readings[i], !some || selected(p.sensors[i].id) ? 1.0f : 0.25f);
    }
    for (const auto& s : p.sensors) {
        const auto f = frame_of(s.part_id);
        if (!f) continue;
        const glm::vec3 a = ToGlm(f->Apply(s.pos));
        const glm::vec3 d = ToGlm(f->rot * (core::MatFromEulerDeg(s.rot_deg) * core::Vec3{1, 0, 0}));
        renderer_.Line(a, a + d * 0.3f, selected(s.id) ? highlight : Rgba(tk::NodeInputsPin), true);
    }
}

bool Viewport::Hides(const core::Obstacle& o, const core::Rigid& pose, const glm::vec3& robot, const glm::vec3& eye) {
    // An imported model may be a whole building, whose box says little about its walls.
    if (!o.glb_relpath.empty()) return false;
    const glm::vec3 to_eye = eye - robot;
    const float distance = glm::length(to_eye);
    if (distance < 1e-3f) return false;
    // From the robot, which is never inside of it, unlike the camera.
    const Ray ray{robot, to_eye / distance};
    const float hit = RaycastShape(o.shape, ScaledExtents(o.half_extents, o.transform.scale), glm::inverse(ShapeModel(o, pose)), ray);
    return hit > 0 && hit < distance;
}

void Viewport::Arrow(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color) {
    const glm::vec3 back = (from - to) * 0.2f, across = glm::cross(to - from, camera.Eye() - from);
    if (glm::length(back) < 1e-5f) return;
    renderer_.Line(from, to, color, true);
    if (glm::length(across) < 1e-9f) return;  // it points at the camera
    const glm::vec3 side = glm::normalize(across) * glm::length(back) * 0.5f;
    renderer_.Line(to, to + back + side, color, true);
    renderer_.Line(to, to + back - side, color, true);
}

void Viewport::DrawAir(const core::ProjectData& p, const ScenePoses& poses) {
    // 1 m long when it carries the whole robot, so arrows of all robots are easy to compare with their weight.
    float weight = 0;
    for (const auto& part : p.parts) weight += part.mass * 9.81f;
    if (!(weight > 0)) return;
    constexpr float kLongest = 3, kShortest = 0.02f;
    const auto draw = [&](const core::Vec3& at, const core::Vec3& force, const ImVec4& color) {
        const float length = core::Length(force) / weight;
        if (!(length > kShortest)) return;
        const glm::vec3 from = ToGlm(at);
        Arrow(from, from + ToGlm(core::Normalized(force)) * std::min(length, kLongest), Rgba(color));
    };
    for (const auto& air : poses.air) {
        draw(air.at, air.lift, air.stalled ? tk::Danger : tk::ForceVectors);
        draw(air.at, air.drag, tk::NodeInputsPin);
    }
    // The wind blows past above the robot, 1 m long at 5 m/s.
    if (const auto box = core::BoundsOf(p, core::kRobotId, poses.parts, poses.obstacles); box && core::Length(poses.wind) > 0.1f) {
        const glm::vec3 lo = ToGlm(box->lo), hi = ToGlm(box->hi);
        const glm::vec3 above((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, hi.z + 0.3f), half = ToGlm(poses.wind) * 0.1f;
        Arrow(above - half, above + half, Rgba(tk::WindStreak));
    }
}

void Viewport::DrawRays(const core::SensorReading& reading, float strength) {
    const glm::vec3 from = ToGlm(reading.origin);
    const glm::vec4 seen = Rgba(tk::NodeInputsPin, 0.8f * strength), nothing = Rgba(tk::NodeInputsPin, 0.18f * strength);
    const glm::vec4 end = Rgba(tk::Warning, strength);
    for (const auto& ray : reading.rays) {
        const glm::vec3 dir = ToGlm(ray.dir), to = from + dir * ray.distance;
        if (!ray.hit) {
            renderer_.Line(from, to, nothing, glm::vec4(glm::vec3(nothing), 0), false);
            continue;
        }
        renderer_.Line(from, to, seen);
        // A small cross where it hit, about the same size on screen at any distance.
        const float size = 0.006f * glm::length(camera.Eye() - to);
        const glm::vec3 side = glm::normalize(glm::cross(camera.Eye() - to, glm::vec3(0, 0, 1)) + glm::vec3(1e-6f, 0, 0));
        renderer_.Line(to - side * size, to + side * size, end, true);
        renderer_.Line(to - glm::vec3(0, 0, size), to + glm::vec3(0, 0, size), end, true);
    }
}

std::string Viewport::Pick(const core::ProjectData& p, const ScenePoses& poses, const Ray& ray, ModelCache* models,
                           const std::function<bool(const std::string&)>& passes) {
    std::string best;
    float best_t = RaycastTerrain(p, ray);
    if (best_t < 0) best_t = 1e9f;
    const auto keep = [&](const std::string& id, float t) {
        if (t >= 0 && t < best_t && !(passes && passes(id))) {
            best_t = t;
            best = id;
        }
    };
    const auto test = [&](const std::string& id, core::ProxyShape shape, const core::Vec3& half, const glm::mat4& model) {
        keep(id, RaycastShape(shape, half, glm::inverse(model), ray));
    };
    const auto mesh_of = [&](const std::string& relpath) {
        return models && !relpath.empty() ? models->Get(p.project_dir, relpath) : nullptr;
    };
    for (size_t i = 0; i < p.parts.size(); ++i) {
        const auto& part = p.parts[i];
        if (const auto mesh = mesh_of(part.glb_relpath)) {
            keep(part.id, RaycastModel(*mesh, part.glb_node, glm::inverse(MeshModel(part, poses.parts[i])), ray));
            continue;
        }
        test(part.id, part.shape, ScaledExtents(part.half_extents, part.transform.scale), ShapeModel(part, poses.parts[i]));
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        const auto& o = p.obstacles[i];
        if (const auto mesh = mesh_of(o.glb_relpath)) {
            keep(o.id, RaycastModel(*mesh, o.glb_node, glm::inverse(MeshModel(o, poses.obstacles[i])), ray));
            continue;
        }
        test(o.id, o.shape, ScaledExtents(o.half_extents, o.transform.scale), ShapeModel(o, poses.obstacles[i]));
    }
    if (!best.empty()) return best;
    // Trigger volumes are see-through, so they only win when nothing solid is under the cursor.
    for (size_t i = 0; i < p.triggers.size(); ++i) {
        const auto& t = p.triggers[i];
        test(t.id, core::ProxyShape::Box, t.half_extents, glm::translate(glm::mat4(1.0f), ToGlm(poses.triggers[i])));
    }
    return best;
}

OrbitCamera Viewport::FocusOn(const core::ProjectData& p, const ScenePoses& poses, const std::vector<std::string>& ids) const {
    if (ids.empty()) return {};
    if (ids.size() == 1) return FocusOnOne(p, poses, ids.front());
    // Far enough to see all of them.
    glm::vec3 lo(1e9f), hi(-1e9f);
    for (const auto& id : ids) {
        const OrbitCamera one = FocusOnOne(p, poses, id);
        lo = glm::min(lo, one.target - one.distance / kFocusDistance);
        hi = glm::max(hi, one.target + one.distance / kFocusDistance);
    }
    OrbitCamera to = camera;
    to.target = (lo + hi) * 0.5f;
    to.distance = glm::length(hi - lo) * 0.5f * kFocusDistance;
    return to;
}

OrbitCamera Viewport::FocusOnOne(const core::ProjectData& p, const ScenePoses& poses, const std::string& id) const {
    const auto look = [&](const core::Vec3& at, float radius) {
        OrbitCamera to = camera;
        to.target = ToGlm(at);
        to.distance = std::max(0.5f, radius * kFocusDistance);
        return to;
    };
    const auto part_radius = [&](const core::RobotPart& part) { return core::Length(ScaledExtents(part.half_extents, part.transform.scale)); };
    for (size_t i = 0; i < p.parts.size(); ++i) {
        if (p.parts[i].id == id) {
            return look(FromGlm(glm::vec3(ShapeModel(p.parts[i], poses.parts[i])[3])), part_radius(p.parts[i]));
        }
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        const auto& o = p.obstacles[i];
        if (o.id == id) return look(FromGlm(glm::vec3(ShapeModel(o, poses.obstacles[i])[3])), core::Length(ScaledExtents(o.half_extents, o.transform.scale)));
    }
    for (size_t i = 0; i < p.triggers.size(); ++i) {
        if (p.triggers[i].id == id) return look(poses.triggers[i], core::Length(p.triggers[i].half_extents));
    }
    if (const auto ref = core::FindEntity(p, id); ref && (ref->kind == core::EntityKind::Container || ref->kind == core::EntityKind::Robot)) {
        if (const auto box = core::BoundsOf(p, id, poses.parts, poses.obstacles)) {
            const glm::vec3 lo = ToGlm(box->lo), hi = ToGlm(box->hi);
            return look(FromGlm((lo + hi) * 0.5f), glm::length(hi - lo) * 0.5f);
        }
        return look(core::EntityFrame(p, id)->pos, 2.0f);
    }
    return {};
}

bool Viewport::Manipulate(EditTool tool, glm::mat4& m) {
    const glm::mat4 view = camera.View(), proj = camera.Projection(size_.x / std::max(1.0f, size_.y));
    const bool snap = ImGui::GetIO().KeyCtrl;
    const float step = tool == EditTool::Move ? 0.25f : tool == EditTool::Rotate ? 15.0f : 0.1f;
    const float steps[3] = {step, step, step};

    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(origin_.x, origin_.y, size_.x, size_.y);
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::AllowAxisFlip(false);
    const auto op = tool == EditTool::Move ? ImGuizmo::TRANSLATE : tool == EditTool::Rotate ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
    return ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), op, tool == EditTool::Move ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
                             glm::value_ptr(m), nullptr, snap ? steps : nullptr);
}

bool Viewport::HandleGroupGizmo(Editor& ed) {
    auto& p = ed.project;
    const auto all = ed.Selection(), tops = core::TopLevelOf(p, all);
    const auto scale_of = [&](const std::string& id) -> core::Vec3* {
        const auto ref = core::FindEntity(p, id);
        if (ref->kind == core::EntityKind::Trigger) return &p.triggers[ref->index].half_extents;
        if (ref->kind == core::EntityKind::Obstacle) return &p.obstacles[ref->index].transform.scale;
        if (ref->kind == core::EntityKind::Part) return &p.parts[ref->index].transform.scale;
        return nullptr;
    };
    const bool scaling = ed.tool == EditTool::Scale;
    if (scaling && std::none_of(all.begin(), all.end(), [&](const auto& id) { return scale_of(id) != nullptr; })) return false;

    if (!ImGuizmo::IsUsing()) {
        // Every edit starts from here, so long drags do not add up rounding errors.
        group_start_.clear();
        glm::vec3 middle(0.0f);
        // Scaling moves what is inside something else too, so everything counts, parents first.
        for (const auto& id : scaling ? core::InDisplayOrder(p, all) : tops) {
            const core::Vec3* scale = scale_of(id);
            group_start_.push_back({id, *core::EntityFrame(p, id), scale ? *scale : core::Vec3{1, 1, 1}});
        }
        for (const auto& id : tops) middle += ToGlm(core::EntityFrame(p, id)->pos) / static_cast<float>(tops.size());
        group_from_ = group_to_ = glm::translate(glm::mat4(1.0f), middle);
    }
    if (!Manipulate(ed.tool, group_to_)) return true;

    float factor = 1;  // the same for every direction: a turned object cannot be stretched along the world's axes
    for (int i = 0; i < 3; ++i) {
        const float s = glm::length(glm::vec3(group_to_[i]));
        if (std::abs(s - 1) > std::abs(factor - 1)) factor = std::max(s, 1e-3f);
    }
    const glm::vec3 pivot(group_from_[3]);
    const glm::mat4 change = group_to_ * glm::inverse(group_from_);
    for (const auto& start : group_start_) {
        if (!core::FindEntity(p, start.id)) continue;
        core::Rigid world = start.world;
        if (scaling) {
            world.pos = FromGlm(pivot + (ToGlm(world.pos) - pivot) * factor);
            if (core::Vec3* scale = scale_of(start.id)) *scale = {start.scale[0] * factor, start.scale[1] * factor, start.scale[2] * factor};
        } else {
            const core::Rigid moved = RigidFromGlm(change * ToGlm(world));
            world.pos = moved.pos;
            if (ed.tool == EditTool::Rotate) world.rot = moved.rot;
        }
        core::SetEntityFrame(p, start.id, world);
    }
    EntityEdited(ed);
    return true;
}

bool Viewport::HandleGizmo(Editor& ed) {
    if (ed.tool > EditTool::Scale || !ed.CanUseHandles()) return false;
    if (ImGui::GetIO().KeyAlt && !ImGuizmo::IsUsing()) return false;  // Alt + drag orbits
    if (ed.Selection().size() > 1) return HandleGroupGizmo(ed) && (ImGuizmo::IsOver() || ImGuizmo::IsUsing());
    auto& p = ed.project;
    const std::string& id = ed.selected;
    const auto ref = core::FindEntity(p, id);
    const auto frame = core::EntityFrame(p, id);
    if (!ref || !frame) return false;

    core::Vec3* scale = nullptr;
    if (ref->kind == core::EntityKind::Trigger) scale = &p.triggers[ref->index].half_extents;
    if (ref->kind == core::EntityKind::Obstacle) scale = &p.obstacles[ref->index].transform.scale;
    if (ref->kind == core::EntityKind::Part) scale = &p.parts[ref->index].transform.scale;
    if (ed.tool == EditTool::Scale && !scale) return false;
    if (ed.tool == EditTool::Rotate && ref->kind == core::EntityKind::Trigger) return false;

    const bool scaling = ed.tool == EditTool::Scale;
    glm::mat4 m = ToGlm(*frame);
    if (scaling) m = ScaleBy(m, glm::abs(ToGlm(*scale)));
    if (Manipulate(ed.tool, m)) {
        if (scaling) {
            for (int i = 0; i < 3; ++i) {
                float& s = (*scale)[static_cast<size_t>(i)];
                s = std::copysign(std::max(glm::length(glm::vec3(m[i])), 1e-4f), s);
            }
        } else {
            core::Rigid world = RigidFromGlm(m);
            if (ed.tool == EditTool::Move) world.rot = frame->rot;
            core::SetEntityFrame(p, id, world);
        }
        EntityEdited(ed);
    }
    return ImGuizmo::IsOver() || ImGuizmo::IsUsing();
}

void Viewport::HandleCamera(bool hovered) {
    const ImGuiIO& io = ImGui::GetIO();
    if (hovered && io.MouseWheel != 0) camera.Zoom(io.MouseWheel);
    for (int b : {ImGuiMouseButton_Right, ImGuiMouseButton_Middle}) {
        if (hovered && ImGui::IsMouseClicked(b)) drag_button_ = b;
    }
    // Alt + left-drag orbits too, for trackpads.
    if (hovered && io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) drag_button_ = ImGuiMouseButton_Left;
    // Movement up to the click is not part of the drag.
    if (drag_button_ < 0 || ImGui::IsMouseClicked(drag_button_)) return;
    if (!ImGui::IsMouseDown(drag_button_)) {
        drag_button_ = -1;
        return;
    }
    if (drag_button_ == ImGuiMouseButton_Middle || io.KeyShift) camera.Pan(io.MouseDelta.x, io.MouseDelta.y, size_.y);
    else camera.Orbit(io.MouseDelta.x, io.MouseDelta.y);
}

void Viewport::HandleDrop(Editor& ed, const std::optional<Ray>& ray) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kAssetPayload); payload && ray) {
        const float t = RaycastTerrain(ed.project, *ray);
        const glm::vec3 at = t >= 0 ? ray->origin + ray->dir * t : camera.target;
        DropAssetInView(ed, *static_cast<const AssetDrop*>(payload->Data), FromGlm(at));
    }
    ImGui::EndDragDropTarget();
}

void Viewport::ShowImage() {
    if (const ImTextureID tex = renderer_.ViewTexture()) {
        ImGui::GetWindowDrawList()->AddImage(tex, origin_, ImVec2(origin_.x + size_.x, origin_.y + size_.y));
    }
}

std::optional<Ray> Viewport::MouseRay(bool* clicked) {
    ImGui::SetCursorScreenPos(origin_);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##view", ImVec2(std::max(1.0f, size_.x), std::max(1.0f, size_.y)));
    *clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) return std::nullopt;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    return camera.RayAt({2 * (mouse.x - origin_.x) / size_.x - 1, 1 - 2 * (mouse.y - origin_.y) / size_.y},
                        size_.x / std::max(1.0f, size_.y));
}

void Viewport::ShowRobot(const core::ProjectData& p, const ScenePoses& poses) {
    framed_ = true;
    followed_.reset();
    if (!poses.parts.empty()) glide_.Start(camera, FocusOn(p, poses, {kSelectRobot}));
}

void Viewport::PreviewFrame(Editor& ed, const core::ProjectData& p, const ScenePoses& poses) {
    glide_.Step(camera, std::min(ImGui::GetIO().DeltaTime, 0.05f));
    if (!poses.parts.empty()) {
        const core::Vec3 at = poses.parts.front().pos;
        if (follow && followed_) {
            const glm::vec3 moved = ToGlm(at) - ToGlm(*followed_);
            camera.target += moved;
            glide_.Shift(moved);
        }
        followed_ = at;
    }
    BeginScene(p, ed.Revision());
    ShowImage();
    bool clicked = false;
    const std::optional<Ray> ray = MouseRay(&clicked);
    HandleCamera(ray.has_value());
    if (drag_button_ >= 0 || (ray && ImGui::GetIO().MouseWheel != 0)) glide_.Stop();
    if (ray && clicked && !ImGui::GetIO().KeyAlt) {
        ClickInView(ed, p, poses, *ray, models_);
    }
    if (ray && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyMods == ImGuiMod_None && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        auto ids = ed.Selection();
        const bool any = !ids.empty();
        std::erase_if(ids, [&](const auto& id) { return !core::FindEntity(p, id); });  // hidden, so there is nothing to see
        if (!any || !ids.empty()) {
            follow = core::InRobot(p, ed.selected);  // looking at something else, it should not move away
            glide_.Start(camera, FocusOn(p, poses, ids));
        }
    }
    DrawScene(p, poses, ed.Selection());
}

OrbitCamera Viewport::WatchCamera(const core::ProjectData& p, const ScenePoses& start) const {
    OrbitCamera to = start.parts.empty() ? OrbitCamera{} : FocusOn(p, start, {kSelectRobot});
    to.distance *= 2.5f;  // what is around the robot matters as much
    to.yaw = camera.yaw;
    to.pitch = std::max(camera.pitch, 0.8f);  // rather from above, where less is in the way
    return to;
}

void Viewport::StartWatching(const core::ProjectData& p, const ScenePoses& start) {
    framed_ = true;
    followed_.reset();
    drag_view_ = drag_button_ = -1;
    watch_start_ = start.parts.empty() ? glm::vec3(0) : ToGlm(start.parts.front().pos);
    glide_.Start(camera, WatchCamera(p, start));
}

bool Viewport::WatchFrame(const core::ProjectData& p, uint64_t revision, const ScenePoses& poses, int view) {
    if (view == 0) glide_.Step(camera, std::min(ImGui::GetIO().DeltaTime, 0.05f));
    const OrbitCamera shared = camera;
    if (!poses.parts.empty()) {
        keep_visible_ = ToGlm(poses.parts.front().pos);
        if (follow) camera.target += *keep_visible_ - watch_start_;
    }
    BeginScene(p, revision, view);
    ShowImage();
    DrawScene(p, poses, {});
    camera = shared;
    keep_visible_.reset();

    bool clicked = false;
    const bool hovered = MouseRay(&clicked).has_value();
    // The view where a drag began keeps it, also when the mouse moves over another one.
    if (drag_view_ < 0 ? hovered : drag_view_ == view) {
        HandleCamera(hovered);
        drag_view_ = drag_button_ >= 0 ? view : -1;
        if (drag_button_ >= 0 || ImGui::GetIO().MouseWheel != 0) glide_.Stop();
    }
    return hovered && !ImGui::GetIO().KeyAlt && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
}

void Viewport::EditFrame(Editor& ed) {
    auto& p = ed.project;
    ScenePoses poses = EditPoses(p);
    if (!framed_) {
        framed_ = true;
        if (!poses.parts.empty()) camera = FocusOn(p, poses, {kSelectRobot});
    }
    glide_.Step(camera, std::min(ImGui::GetIO().DeltaTime, 0.05f));  // still a glide after a slow frame
    BeginScene(p, ed.Revision());
    ShowImage();  // drawn first, so the handles sit on top
    // Before the button below: the handles only react while no widget is hovered.
    const bool on_gizmo = HandleGizmo(ed);

    bool clicked = false;
    std::optional<Ray> ray;
    // Left out while on a handle: ImGuizmo will not grab one if any widget was hovered last frame.
    if (!on_gizmo) ray = MouseRay(&clicked);
    const bool hovered = ray.has_value();
    const float aspect = size_.x / std::max(1.0f, size_.y);
    if (!on_gizmo) HandleDrop(ed, ray);
    HandleCamera(hovered || on_gizmo);
    // Taking hold of the camera or a handle ends a focus move.
    if (drag_button_ >= 0 || ImGuizmo::IsUsing() || (hovered && ImGui::GetIO().MouseWheel != 0)) glide_.Stop();

    if (ray && clicked && !ImGui::GetIO().KeyAlt) {
        const float t = RaycastTerrain(p, *ray);
        const core::Vec3 ground = FromGlm(ray->origin + ray->dir * std::max(t, 0.0f));
        if (ed.tool == EditTool::PlaceTree) {
            if (t >= 0) {
                const std::string parent = core::ParentForNew(p, core::EntityKind::Trigger, ed.selected);  // never on an object
                ed.selected = core::AddObstacle(p, core::ProxyShape::Cylinder, ground);
                core::MoveEntity(p, ed.selected, parent);
                ed.Changed();
            }
        } else if (ed.tool == EditTool::Trigger) {
            if (t >= 0) {
                const std::string parent = core::ParentForNew(p, core::EntityKind::Trigger, ed.selected);
                ed.selected = core::AddTrigger(p, core::TriggerKind::GoalZone, {ground[0], ground[1], ground[2] + 2});
                core::MoveEntity(p, ed.selected, parent);
                ed.Changed();
            }
        } else if (ed.tool == EditTool::Move || ed.tool == EditTool::Rotate || ed.tool == EditTool::Scale) {
            const core::ActiveScene shown(p);
            ClickInView(ed, *shown, EditPoses(*shown), *ray, models_);
        }
    }
    poses = EditPoses(p);  // an edit above may have added or moved entities
    if ((hovered || on_gizmo) && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyMods == ImGuiMod_None) {
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) ed.focus_view = true;
        if (ImGui::IsKeyPressed(ImGuiKey_W, false)) ed.tool = EditTool::Move;
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) ed.tool = EditTool::Rotate;
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) ed.tool = EditTool::Scale;
    }
    if (std::exchange(ed.focus_view, false)) glide_.Start(camera, FocusOn(p, poses, ed.Selection()));
    const Ray center = camera.RayAt({0, 0}, aspect);
    const float ground = RaycastTerrain(p, center);
    ed.view_ground = FromGlm(ground >= 0 ? center.origin + center.dir * ground
                                         : glm::vec3(camera.target.x, camera.target.y, TerrainHeightAt(p, camera.target.x, camera.target.y)));
    const core::ActiveScene shown(p);
    DrawScene(*shown, &*shown == &p ? poses : EditPoses(*shown), ed.Selection());
}

}  // namespace boron::studio
