#include "studio/view/viewport.h"

#include "core/graph.h"
#include "core/placing.h"
#include "core/text.h"
#include "studio/panels/content_browser.h"
#include "studio/panels/scene_panels.h"
#include "studio/ui/icons.h"
#include "studio/view/shapes.h"

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace boron::studio {

namespace tk = ui::tokens;
using core::operator*;
using core::Word;

namespace {

glm::vec4 Rgba(const ImVec4& c, float a = 1.0f) { return {c.x, c.y, c.z, a}; }

glm::mat4 ScaleBy(const glm::mat4& m, const glm::vec3& s) { return glm::scale(m, s); }

ImVec4 TriggerTint(core::TriggerKind k) {
    return k == core::TriggerKind::SpawnPoint ? tk::NodeInputsPin : k == core::TriggerKind::GoalZone ? tk::Success : tk::Danger;
}

const glm::vec4 kMissingModel(0.85f, 0.25f, 0.25f, 1.0f);

constexpr float kIconRadius = 11.0f;  // of an engine's or sensor's icon, on screen

constexpr float kAboveHandles = 72.0f;  // clear of the handles of what is selected

bool IsMount(core::EntityKind kind) { return kind == core::EntityKind::Engine || kind == core::EntityKind::Sensor; }

ImVec4 MountTint(core::EntityKind kind) { return kind == core::EntityKind::Engine ? tk::NodeEnginePin : tk::NodeInputsPin; }

// Turns a mesh that points along +Z so that it points along +X.
glm::mat4 AlongX(const glm::mat4& m) {
    return m * glm::mat4({0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 0, 0}, {0, 0, 0, 1});
}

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
    // Comparing the heights takes time, so only when something may have changed.
    const bool other_size = terrain_cache_.size() != p.terrain_heights.size();
    if (terrain_ == 0 || other_size || (revision != terrain_revision_ && terrain_cache_ != p.terrain_heights)) {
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
    const auto mounts = MountsOf(p, poses.parts);
    const float size = MountSize(p, poses.parts);
    for (const auto& m : mounts) {
        const glm::vec4 color = selected(m.id) ? highlight : Rgba(MountTint(m.kind));
        DrawMount(p, m, size, color);
        // Its direction, also when the shape is inside the robot.
        const glm::vec3 a = ToGlm(m.pose.pos), d = ToGlm(m.pose.rot * core::Vec3{1, 0, 0});
        const bool both = m.kind == core::EntityKind::Engine && p.engines[m.index].kind != core::EngineKind::Thruster;
        renderer_.Line(both ? a - d * size * 2.0f : a, a + d * size * 2.0f, color, true);
        // An arrow for the push of a thruster, 1 m long at full power.
        if (both || m.kind != core::EntityKind::Engine || m.index >= poses.engine_power.size() || std::abs(poses.engine_power[m.index]) < 0.01f) continue;
        Arrow(a, a + d * poses.engine_power[m.index], Rgba(tk::Warning));
    }
    if (show_forces) DrawAir(p, poses);
    if (show_rays) {
        // The selected ones stand out from the others.
        const bool some = std::any_of(p.sensors.begin(), p.sensors.end(), [&](const auto& sensor) { return selected(sensor.id); });
        for (size_t i = 0; i < poses.readings.size(); ++i) DrawRays(poses.readings[i], !some || selected(p.sensors[i].id) ? 1.0f : 0.25f);
    }
}

void Viewport::DrawMount(const core::ProjectData& p, const Mount& m, float size, const glm::vec4& color) {
    const glm::mat4 at = ToGlm(m.pose);
    const glm::vec4 dark = color * glm::vec4(0.55f, 0.55f, 0.55f, 1);
    // `x` is the middle along its direction. All measures are shares of `size`.
    const auto tube = [&](float x, float radius, float half_length, const glm::vec4& c) {
        renderer_.Mesh(cylinder_, ScaleBy(AlongX(glm::translate(at, {x * size, 0, 0})), glm::vec3(radius, radius, half_length) * size), c);
    };
    if (m.kind == core::EntityKind::Sensor) {  // a housing with a lens, in front of the surface it sits on
        renderer_.Mesh(box_, ScaleBy(glm::translate(at, {0.35f * size, 0, 0}), glm::vec3(0.35f, 0.6f, 0.45f) * size), color);
        tube(0.8f, 0.3f, 0.1f, dark);
        return;
    }
    switch (p.engines[m.index].kind) {
        case core::EngineKind::Thruster:  // a nozzle that opens to the back: it pushes forward
            renderer_.Mesh(cone_, ScaleBy(AlongX(glm::translate(at, {-size, 0, 0})), glm::vec3(0.7f, 0.7f, 1.6f) * size), dark);
            tube(0.1f, 0.42f, 0.5f, color);
            break;
        case core::EngineKind::Hinge:
            tube(0, 0.22f, 1.1f, dark);
            tube(0, 0.5f, 0.4f, color);
            break;
        case core::EngineKind::Piston:
            tube(-0.5f, 0.4f, 0.6f, color);
            tube(0.5f, 0.18f, 0.7f, dark);
            break;
    }
}

void Viewport::SolidArrow(const core::Rigid& from, float length, float radius, const glm::vec4& color) {
    const glm::mat4 at = ToGlm(from);
    const float head = 4 * radius, shaft = std::max(0.0f, length - head);
    renderer_.Mesh(cylinder_, ScaleBy(AlongX(glm::translate(at, {shaft * 0.5f, 0, 0})), {radius, radius, shaft * 0.5f}), color);
    renderer_.Mesh(cone_, ScaleBy(AlongX(glm::translate(at, {shaft, 0, 0})), {2 * radius, 2 * radius, head}), color);
    Arrow(ToGlm(from.pos), glm::vec3(at * glm::vec4(length, 0, 0, 1)), color);  // also seen through the robot
}

void Viewport::DrawGuide(const core::ProjectData& p, const ScenePoses& still, const Mount& m, float size, float tried) {
    const glm::vec4 line = Rgba(tk::Warning), limit = Rgba(tk::Danger), faint = Rgba(tk::Warning, 0.4f);
    const glm::vec3 at = ToGlm(m.pose.pos), dir = ToGlm(m.pose.rot * core::Vec3{1, 0, 0});
    if (m.kind == core::EntityKind::Sensor) {
        const core::SensorReading seen = LookAround(p, still.parts, still.obstacles, still.triggers, m);
        DrawRays(seen, 1);
        const auto& s = p.sensors[m.index];
        const auto edge = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& c) { renderer_.Line(a, b, c, true); };
        const glm::vec4 rim = Rgba(tk::NodeInputsPin, 0.45f), blind = Rgba(tk::Danger, 0.8f);
        if (s.kind == core::SensorKind::ConeSonar) {
            const glm::mat4 frame = ToGlm(m.pose);
            const float half = glm::radians(std::clamp(s.fov_deg, 0.0f, 360.0f)) * 0.5f;
            for (const float range : {s.min_range, s.max_range}) {
                for (int i = 0; range > 0 && i < 48; ++i) {
                    const auto on = [&](int k) {
                        const float around = glm::two_pi<float>() * static_cast<float>(k) / 48;
                        return glm::vec3(frame * glm::vec4(range * glm::vec3(std::cos(half), std::sin(half) * std::cos(around), std::sin(half) * std::sin(around)), 1));
                    };
                    edge(on(i), on(i + 1), range == s.max_range ? rim : blind);
                }
            }
            return;
        }
        if (s.kind == core::SensorKind::ObjectTracker) return;
        if (s.kind == core::SensorKind::DepthGrid) {  // the frame of its picture
            const size_t columns = std::min(core::GridOf(s)[0], kEditGridSide), rows = seen.rays.size() / columns;
            const auto side = [&](size_t from, size_t to) {
                edge(at + ToGlm(seen.rays[from].dir) * s.max_range, at + ToGlm(seen.rays[to].dir) * s.max_range, rim);
                if (s.min_range > 0) edge(at + ToGlm(seen.rays[from].dir) * s.min_range, at + ToGlm(seen.rays[to].dir) * s.min_range, blind);
            };
            for (const size_t r : {size_t{0}, rows - 1}) for (size_t c = 0; c + 1 < columns; ++c) side(r * columns + c, r * columns + c + 1);
            for (const size_t c : {size_t{0}, columns - 1}) for (size_t r = 0; r + 1 < rows; ++r) side(r * columns + c, (r + 1) * columns + c);
            return;
        }
        for (size_t i = 0; i + 1 < seen.rays.size(); ++i) {
            const auto& a = seen.rays[i];
            const auto& b = seen.rays[i + 1];
            edge(at + ToGlm(a.dir) * a.distance, at + ToGlm(b.dir) * b.distance, rim);
            if (s.min_range > 0) edge(at + ToGlm(a.dir) * s.min_range, at + ToGlm(b.dir) * s.min_range, blind);
        }
        return;
    }
    const auto& e = p.engines[m.index];
    if (e.kind == core::EngineKind::Thruster) {
        SolidArrow(m.pose, size * 9, size * 0.22f, line);
        return;
    }
    const bool limited = e.range_min < e.range_max;
    if (e.kind == core::EngineKind::Piston) {
        // `m` is where it is now, so the line starts from where it is at 0.
        const float low = limited ? e.range_min : -size * 8, high = limited ? e.range_max : size * 8;
        const glm::vec3 side = ToGlm(m.pose.rot * core::Vec3{0, 1, 0}) * size * 1.2f, up = ToGlm(m.pose.rot * core::Vec3{0, 0, 1}) * size * 1.2f;
        renderer_.Line(at + dir * low, at + dir * high, line, true);
        const auto tick = [&](float x, const glm::vec4& c) {
            renderer_.Line(at + dir * x - side, at + dir * x + side, c, true);
            renderer_.Line(at + dir * x - up, at + dir * x + up, c, true);
        };
        if (limited) for (const float x : {low, high}) tick(x, limit);
        else for (const float x : {low, high}) Arrow(at, at + dir * x, line);
        tick(tried, line);
        return;
    }
    renderer_.Line(at - dir * size * 6.0f, at + dir * size * 6.0f, line, true);
    // The arc starts where the moved part is, seen from the axis.
    glm::vec3 zero = ToGlm(m.pose.rot * core::Vec3{0, 1, 0});
    if (const auto* part = core::OwningPart(p, m.id)) {
        const glm::vec3 to = glm::vec3(ShapeModel(*part, still.parts[static_cast<size_t>(part - p.parts.data())])[3]) - at;
        const glm::vec3 across = to - dir * glm::dot(to, dir);
        if (glm::length(across) > size * 0.2f) zero = glm::normalize(across);
    }
    const float radius = size * 6, low = limited ? e.range_min : -180, high = limited ? e.range_max : 180;
    const auto on = [&](float deg) { return at + radius * glm::vec3(glm::rotate(glm::mat4(1.0f), glm::radians(deg), dir) * glm::vec4(zero, 0)); };
    const int steps = std::max(8, static_cast<int>((high - low) / 5));
    for (int i = 0; i < steps; ++i) {
        const float a = low + (high - low) * static_cast<float>(i) / static_cast<float>(steps), b = low + (high - low) * static_cast<float>(i + 1) / static_cast<float>(steps);
        renderer_.Line(on(a), on(b), line, true);
        renderer_.Line(at, on(b), Rgba(tk::Warning, 0.15f), true);
    }
    if (limited) for (const float deg : {low, high}) renderer_.Line(at, on(deg), limit, true);
    renderer_.Line(at, on(0), faint, true);
    renderer_.Line(at, on(tried), line, true);
}

std::optional<ImVec2> Viewport::IconAt(std::string_view id) const {
    for (const auto& icon : icons_) if (icon.id == id) return icon.at;
    return std::nullopt;
}

std::string Viewport::IconUnder(ImVec2 mouse, const Editor& ed) const {
    for (const auto& icon : icons_) {
        const float dx = mouse.x - icon.at.x, dy = mouse.y - icon.at.y;
        if (dx * dx + dy * dy <= kIconRadius * kIconRadius && !ed.IsLocked(icon.id)) return icon.id;
    }
    return {};
}

void Viewport::PlaceIcons(const Editor& ed, const core::ProjectData& p, const ScenePoses& poses) {
    icons_.clear();
    if (!show_icons || ed.tool > EditTool::Scale) return;
    const float size = MountSize(p, poses.parts);
    const glm::mat4 view_proj = camera.Projection(size_.x / std::max(1.0f, size_.y)) * camera.View();
    for (const auto& m : MountsOf(p, poses.parts)) {
        const glm::vec4 clip = view_proj * glm::vec4(ToGlm(m.pose.pos), 1);
        if (clip.w <= 0) continue;  // behind the camera
        const ImVec2 foot(origin_.x + (clip.x / clip.w + 1) * 0.5f * size_.x, origin_.y + (1 - clip.y / clip.w) * 0.5f * size_.y);
        if (foot.x < origin_.x || foot.y < origin_.y || foot.x > origin_.x + size_.x || foot.y > origin_.y + size_.y) continue;
        // Above the shape, however near that is.
        const float shape = size * size_.y / (2 * std::tan(glm::radians(25.0f)) * clip.w);
        const float above = ed.selected == m.id && ed.CanUseHandles() ? kAboveHandles : 0;
        ImVec2 at(foot.x, foot.y - std::max(above, std::min(shape * 1.2f, 70.0f) + kIconRadius + 6));
        // Those in the same place stand side by side.
        for (size_t i = 0; i < icons_.size(); ++i) {
            const ImVec2 other = icons_[i].at;
            if (std::hypot(at.x - other.x, at.y - other.y) >= 2 * kIconRadius) continue;
            at.x = other.x + 2 * kIconRadius + 1;
            at.y = other.y;
            i = static_cast<size_t>(-1);  // it may now cover one that was checked before
        }
        const bool engine = m.kind == core::EntityKind::Engine;
        icons_.push_back({m.id, engine ? p.engines[m.index].name : p.sensors[m.index].name,
                          EntityIcon(m.kind, engine ? static_cast<int>(p.engines[m.index].kind) : static_cast<int>(p.sensors[m.index].kind)), MountTint(m.kind), at, foot});
    }
}

void Viewport::DrawIcons(const Editor& ed, const core::ProjectData& p) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const auto& icon : icons_) {
        const bool selected = ed.IsSelected(icon.id);
        const float alpha = ed.IsLocked(icon.id) ? 0.4f : 1.0f;
        const auto color = [&](ImVec4 c) {
            c.w *= alpha;
            return c;
        };
        const ImVec4 tint = color(selected ? tk::AccentHover : icon.color);
        dl->AddLine(ImVec2(icon.at.x, icon.at.y + kIconRadius), icon.foot, ImGui::GetColorU32(ImVec4(tint.x, tint.y, tint.z, tint.w * 0.6f)));
        dl->AddCircleFilled(icon.at, kIconRadius, ImGui::GetColorU32(color(tk::FloatOverlayBg)));
        dl->AddCircle(icon.at, kIconRadius, ImGui::GetColorU32(tint), 0, selected ? 2.0f : 1.0f);
        ui::DrawIcon(dl, ui::AssetIconName(icon.icon), icon.at, tk::TreeIconSize, tint);
        if (ed.mount_problems.contains(icon.id) && core::FindEntity(p, icon.id)) {
            ui::DrawIcon(dl, "alert-triangle", ImVec2(icon.at.x + kIconRadius, icon.at.y - kIconRadius), 11, tk::Warning);
        }
    }
}

void Viewport::DragMount(Editor& ed) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !core::FindEntity(ed.project, dragged_mount_)) {
        dragged_mount_.clear();
        return;
    }
    if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4)) return;
    auto& p = ed.project;
    const auto* part = core::OwningPart(p, dragged_mount_);
    if (!part) return;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const Ray ray = camera.RayAt({2 * (mouse.x - origin_.x) / size_.x - 1, 1 - 2 * (mouse.y - origin_.y) / size_.y}, size_.x / std::max(1.0f, size_.y));
    // A hinge or piston moves the part it is on, so it does not change to another one by accident.
    const auto ref = core::FindEntity(p, dragged_mount_);
    const bool stays = ref->kind == core::EntityKind::Engine && p.engines[ref->index].kind != core::EngineKind::Thruster;
    const PartHit hit = PartUnder(p, ray, [&](const std::string& id) { return stays ? id == part->id : !ed.IsLocked(id); });
    if (hit.id.empty()) return;  // beside the robot it stays where it was
    if (hit.id != part->id) {
        // Back on the part it came from, it takes its old place in the Hierarchy again.
        if (hit.id == mount_home_.part) core::MoveEntity(p, dragged_mount_, mount_home_.parent, mount_home_.before);
        else core::MoveEntity(p, dragged_mount_, hit.id);
        ed.revealed.clear();  // its row is somewhere else now
    }
    core::PlaceOnSurface(p, dragged_mount_, FromGlm(ray.origin + ray.dir * hit.surface.distance), FromGlm(hit.surface.normal), !ImGui::GetIO().KeyShift);
    EntityEdited(ed);
}

void Viewport::StartMountDrag(const core::ProjectData& p, const std::string& id) {
    dragged_mount_ = id;
    const auto* part = core::OwningPart(p, id);
    const std::string parent = core::ParentOf(p, id);
    const auto siblings = core::ChildrenOf(p, parent);
    const auto at = std::find(siblings.begin(), siblings.end(), id);
    mount_home_ = {part ? part->id : std::string(), parent, at == siblings.end() || at + 1 == siblings.end() ? std::string() : *(at + 1)};
}

Viewport::PartHit Viewport::PartUnder(const core::ProjectData& p, const Ray& ray, const std::function<bool(const std::string&)>& allowed) {
    const core::ActiveScene shown(p);
    const auto poses = EditPoses(*shown);
    PartHit best;
    for (size_t i = 0; i < (*shown).parts.size(); ++i) {
        const std::string& id = (*shown).parts[i].id;
        if (allowed && !allowed(id)) continue;
        const SurfaceHit hit = RaycastPart(*shown, i, poses.parts[i], ray, &models_);
        if (hit.distance >= 0 && (best.id.empty() || hit.distance < best.surface.distance)) best = {id, hit};
    }
    return best;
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
    const float size = MountSize(p, poses.parts);
    for (const auto& m : MountsOf(p, poses.parts)) {
        const float middle = m.kind == core::EntityKind::Sensor ? 0.45f : 0.0f;
        test(m.id, core::ProxyShape::Box, {(1 - middle) * size, 0.6f * size, 0.6f * size}, glm::translate(ToGlm(m.pose), {middle * size, 0, 0}));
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
    const auto look = [&](const core::Vec3& at, float radius, float nearest = 0.5f) {
        OrbitCamera to = camera;
        to.target = ToGlm(at);
        to.distance = std::max(nearest, radius * kFocusDistance);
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
    for (const auto& m : MountsOf(p, poses.parts)) if (m.id == id) return look(m.pose.pos, 5 * MountSize(p, poses.parts), 0.05f);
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
        const auto& asset = *static_cast<const AssetDrop*>(payload->Data);
        if (IsMount(AssetKind(asset))) {
            // On the part under the mouse, where it was dropped.
            auto& p = ed.project;
            const PartHit on = PartUnder(p, *ray);
            if (!on.id.empty()) {
                const size_t before = p.engines.size() + p.sensors.size();
                PlaceAsset(ed, asset, {on.id, {}, {}});
                if (p.engines.size() + p.sensors.size() > before) {
                    core::PlaceOnSurface(p, ed.selected, FromGlm(ray->origin + ray->dir * on.surface.distance), FromGlm(on.surface.normal), true);
                    ed.Changed();
                }
                ImGui::EndDragDropTarget();
                return;
            }
        }
        const float t = RaycastTerrain(ed.project, *ray);
        const glm::vec3 at = t >= 0 ? ray->origin + ray->dir * t : camera.target;
        DropAssetInView(ed, asset, FromGlm(at));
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
    // An icon under the mouse goes before the handles, which may cross it.
    const bool in_view = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const std::string icon = in_view && !ImGuizmo::IsUsing() && drag_button_ < 0 ? IconUnder(ImGui::GetIO().MousePos, ed) : "";
    if (!dragged_mount_.empty()) DragMount(ed);
    ImGuizmo::Enable(icon.empty());
    const bool on_gizmo = dragged_mount_.empty() && HandleGizmo(ed) && icon.empty();
    ImGuizmo::Enable(true);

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
            const bool add = ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl;
            if (!icon.empty()) {
                if (add) ed.ToggleSelected(icon);
                else ed.Select(icon);
            } else {
                const core::ActiveScene shown(p);
                ScenePoses now = EditPoses(*shown);
                core::MoveByEngine(*shown, ed.selected, ed.Tried(), now.parts);
                ClickInView(ed, *shown, now, *ray, models_);
            }
            const auto hit = core::FindEntity(p, ed.selected);
            if (!add && hit && IsMount(hit->kind) && ed.CanUseHandles()) StartMountDrag(p, ed.selected);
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
    const ScenePoses still = &*shown == &p ? poses : EditPoses(*shown);
    ScenePoses now = still;
    core::MoveByEngine(*shown, ed.selected, ed.Tried(), now.parts);
    if (problems_revision_ != ed.Revision() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        problems_revision_ = ed.Revision();
        ed.mount_problems = MountProblems(*shown, still.parts, &models_);
        ed.problems.next_look = 0;
    }
    DrawScene(*shown, now, ed.Selection());
    const float size = MountSize(*shown, still.parts);
    for (const auto& m : MountsOf(*shown, still.parts)) if (ed.IsSelected(m.id)) DrawGuide(*shown, still, m, size, ed.Tried());
    PlaceIcons(ed, *shown, now);
    DrawIcons(ed, *shown);
    if (!icon.empty() && dragged_mount_.empty()) {
        const auto found = std::find_if(icons_.begin(), icons_.end(), [&](const auto& i) { return i.id == icon; });
        const auto problem = ed.mount_problems.find(icon);
        if (found != icons_.end()) ui::Tooltip((found->name + "\n" + (problem == ed.mount_problems.end() ? Word("mount.drag_tip") : problem->second)).c_str());
    }
}

}  // namespace boron::studio
