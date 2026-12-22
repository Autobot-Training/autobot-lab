#include "studio/view/viewport.h"

#include "studio/panels/scene_panels.h"

#include <algorithm>
#include <cmath>

namespace autobot::studio {

namespace tk = ui::tokens;
using core::operator*;

namespace {

glm::vec4 Rgba(const ImVec4& c, float a = 1.0f) { return {c.x, c.y, c.z, a}; }

glm::mat4 ScaleBy(const glm::mat4& m, const glm::vec3& s) { return glm::scale(m, s); }

core::Vec3 ScaledExtents(const core::Vec3& half, const core::Vec3& scale) {
    return {half[0] * scale[0], half[1] * scale[1], half[2] * scale[2]};
}

core::Vec3 Mul(const core::Vec3& a, const core::Vec3& b) { return ScaledExtents(a, b); }

ImVec4 TriggerTint(core::TriggerKind k) {
    return k == core::TriggerKind::SpawnPoint ? tk::NodeInputsPin : k == core::TriggerKind::GoalZone ? tk::Success : tk::Danger;
}

glm::mat4 PartShapeModel(const core::RobotPart& part, const core::Rigid& pose) {
    return ToGlm(pose) * glm::translate(glm::mat4(1.0f), ToGlm(Mul(part.proxy_center, part.transform.scale)));
}

}  // namespace

ScenePoses EditPoses(const core::ProjectData& p) {
    ScenePoses out;
    const core::Rigid root = core::RobotRootPose(p);
    for (const auto& part : p.parts) out.parts.push_back(root * core::PartInRoot(p, part));
    for (const auto& o : p.obstacles) out.obstacles.push_back(core::RigidFrom(o.transform));
    return out;
}

Viewport::Viewport(SDL_GPUDevice* device) : renderer_(device) {
    box_ = renderer_.Upload(MakeBox());
    sphere_ = renderer_.Upload(MakeSphere());
    cylinder_ = renderer_.Upload(MakeCylinder());
    cone_ = renderer_.Upload(MakeCone());
}

void Viewport::BeginScene(const core::ProjectData& p, uint64_t revision) {
    origin_ = ImGui::GetWindowPos();
    size_ = ImGui::GetWindowSize();
    if (terrain_ == 0 || (revision != terrain_revision_ && terrain_cache_ != p.terrain_heights)) {
        renderer_.Release(terrain_);
        terrain_ = renderer_.Upload(MakeTerrain(p));
        terrain_cache_ = p.terrain_heights;
    }
    terrain_revision_ = revision;
    const float aspect = size_.x / std::max(1.0f, size_.y);
    const ImVec2 px = ImGui::GetIO().DisplayFramebufferScale;
    renderer_.Begin(static_cast<int>(size_.x * std::max(1.0f, px.x)), static_cast<int>(size_.y * std::max(1.0f, px.y)),
                    camera.Projection(aspect) * camera.View(), camera.Eye());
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

void Viewport::DrawScene(const core::ProjectData& p, const ScenePoses& poses, const std::string& selected) {
    renderer_.Mesh(terrain_, glm::mat4(1.0f), glm::vec4(1.0f));

    // Grid draped over the terrain: every 8 cells, brighter every 32.
    const int w = static_cast<int>(p.terrain_width), h = static_cast<int>(p.terrain_height);
    if (p.terrain_heights.size() == static_cast<size_t>(w) * static_cast<size_t>(h)) {
        const auto point = [&](int x, int y) {
            return glm::vec3((static_cast<float>(x) - 0.5f * static_cast<float>(w - 1)) * p.terrain_cell_size,
                             (static_cast<float>(y) - 0.5f * static_cast<float>(h - 1)) * p.terrain_cell_size,
                             p.terrain_heights[static_cast<size_t>(y * w + x)] + 0.02f);
        };
        const int step = std::max(8, std::max(w, h) / 32);
        const auto shade = [&](int i) { return glm::vec4(0.62f, 0.70f, 0.82f, i % (step * 4) == 0 ? 0.45f : 0.16f); };
        for (int y = 0; y < h; y += step)
            for (int x = 0; x + 1 < w; ++x) renderer_.Line(point(x, y), point(x + 1, y), shade(y));
        for (int x = 0; x < w; x += step)
            for (int y = 0; y + 1 < h; ++y) renderer_.Line(point(x, y), point(x, y + 1), shade(x));
    }

    const glm::vec4 highlight = Rgba(tk::AccentHover);
    for (size_t i = 0; i < p.obstacles.size() && i < poses.obstacles.size(); ++i) {
        const auto& o = p.obstacles[i];
        const core::Vec3 half = ScaledExtents(o.half_extents, o.transform.scale);
        const glm::mat4 m = ToGlm(poses.obstacles[i]);
        const glm::vec4 color = o.mass > 0 ? Rgba(tk::NodeActPin) * glm::vec4(0.8f, 0.8f, 0.8f, 1) : Rgba(tk::BorderHover);
        DrawShape(o.shape, half, m, color);
        if (o.id == selected) WireBox(m, half, highlight, true);
    }
    for (size_t i = 0; i < p.parts.size() && i < poses.parts.size(); ++i) {
        const auto& part = p.parts[i];
        const core::Vec3 half = ScaledExtents(part.half_extents, part.transform.scale);
        const glm::mat4 m = PartShapeModel(part, poses.parts[i]);
        DrawShape(part.shape, half, m, part.aero.enabled ? glm::vec4(0.72f, 0.80f, 0.92f, 1) : Rgba(tk::TextPrimary));
        if (part.id == selected) WireBox(m, half, highlight, true);
    }
    for (const auto& t : p.triggers) {
        const glm::mat4 m = glm::translate(glm::mat4(1.0f), ToGlm(t.pos));
        const ImVec4 tint = TriggerTint(t.kind);
        renderer_.Translucent(box_, ScaleBy(m, ToGlm(t.half_extents)), Rgba(tint, 0.14f));
        WireBox(m, t.half_extents, t.id == selected ? highlight : Rgba(tint, 0.9f), t.id == selected);
    }

    const auto frame_of = [&](const std::string& part_id) -> std::optional<core::Rigid> {
        for (size_t i = 0; i < p.parts.size() && i < poses.parts.size(); ++i) {
            if (p.parts[i].id == part_id) return poses.parts[i];
        }
        return std::nullopt;
    };
    for (const auto& e : p.engines) {
        const auto f = frame_of(e.part_id);
        if (!f) continue;
        const glm::vec3 a = ToGlm(f->Apply(e.pos));
        const glm::vec3 d = ToGlm(core::Normalized(f->rot * e.axis));
        renderer_.Line(a - d * 0.12f, a + d * 0.25f, e.id == selected ? highlight : Rgba(tk::NodeEnginePin), true);
    }
    for (const auto& s : p.sensors) {
        const auto f = frame_of(s.part_id);
        if (!f) continue;
        const glm::vec3 a = ToGlm(f->Apply(s.pos));
        const glm::vec3 d = ToGlm(f->rot * (core::MatFromEulerDeg(s.rot_deg) * core::Vec3{1, 0, 0}));
        renderer_.Line(a, a + d * 0.3f, s.id == selected ? highlight : Rgba(tk::NodeInputsPin), true);
    }
}

std::string Viewport::Pick(const core::ProjectData& p, const ScenePoses& poses, const Ray& ray) {
    std::string best;
    float best_t = RaycastTerrain(p, ray);
    if (best_t < 0) best_t = 1e9f;
    const auto test = [&](const std::string& id, core::ProxyShape shape, const core::Vec3& half, const glm::mat4& model) {
        const float t = RaycastShape(shape, half, glm::inverse(model), ray);
        if (t >= 0 && t < best_t) {
            best_t = t;
            best = id;
        }
    };
    for (size_t i = 0; i < p.parts.size(); ++i) {
        const auto& part = p.parts[i];
        test(part.id, part.shape, ScaledExtents(part.half_extents, part.transform.scale), PartShapeModel(part, poses.parts[i]));
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        const auto& o = p.obstacles[i];
        test(o.id, o.shape, ScaledExtents(o.half_extents, o.transform.scale), ToGlm(poses.obstacles[i]));
    }
    if (!best.empty()) return best;
    // Trigger volumes are see-through, so they only win when nothing solid is under the cursor.
    for (const auto& t : p.triggers) {
        test(t.id, core::ProxyShape::Box, t.half_extents, glm::translate(glm::mat4(1.0f), ToGlm(t.pos)));
    }
    return best;
}

void Viewport::Focus(const core::ProjectData& p, const ScenePoses& poses, const std::string& id) {
    const auto look = [&](const core::Vec3& at, float radius) {
        camera.target = ToGlm(at);
        camera.distance = std::max(0.5f, radius * 4.0f);
    };
    for (size_t i = 0; i < p.parts.size(); ++i) {
        if (p.parts[i].id == id || (id == kSelectRobot && i == 0)) {
            look(poses.parts[i].pos, id == kSelectRobot ? 0.8f : core::Length(p.parts[i].half_extents));
            return;
        }
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        if (p.obstacles[i].id == id) return look(poses.obstacles[i].pos, core::Length(p.obstacles[i].half_extents));
    }
    for (const auto& t : p.triggers) {
        if (t.id == id) return look(t.pos, core::Length(t.half_extents));
    }
    camera = OrbitCamera{};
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
        PlaceAsset(ed, *static_cast<const AssetDrop*>(payload->Data), FromGlm(at));
    }
    ImGui::EndDragDropTarget();
}

void Viewport::EditFrame(Editor& ed) {
    auto& p = ed.project;
    ScenePoses poses = EditPoses(p);
    if (!framed_) {
        framed_ = true;
        camera.target = poses.parts.empty() ? glm::vec3(0, 0, 1) : ToGlm(poses.parts.front().pos);
        camera.distance = poses.parts.empty() ? 40.0f : 6.0f;
    }
    BeginScene(p, ed.Revision());

    ImGui::SetCursorScreenPos(origin_);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##view", ImVec2(std::max(1.0f, size_.x), std::max(1.0f, size_.y)));
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float aspect = size_.x / std::max(1.0f, size_.y);
    std::optional<Ray> ray;
    if (hovered) {
        ray = camera.RayAt({2 * (mouse.x - origin_.x) / size_.x - 1, 1 - 2 * (mouse.y - origin_.y) / size_.y}, aspect);
    }
    HandleDrop(ed, ray);
    HandleCamera(hovered);

    if (ray && !ImGui::GetIO().KeyAlt && ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        const float t = RaycastTerrain(p, *ray);
        const core::Vec3 ground = FromGlm(ray->origin + ray->dir * std::max(t, 0.0f));
        if (ed.tool == EditTool::PlaceTree) {
            if (t >= 0) {
                ed.selected = core::AddObstacle(p, core::ProxyShape::Cylinder, ground);
                ed.Changed();
            }
        } else if (ed.tool == EditTool::Trigger) {
            if (t >= 0) {
                ed.selected = core::AddTrigger(p, core::TriggerKind::GoalZone, {ground[0], ground[1], ground[2] + 2});
                ed.Changed();
            }
        } else if (ed.tool == EditTool::Move || ed.tool == EditTool::Rotate || ed.tool == EditTool::Scale) {
            const std::string hit = Pick(p, poses, *ray);
            ed.selected = hit.empty() ? kSelectTerrain : hit;
        }
    }
    if (hovered && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F, false)) Focus(p, poses, ed.selected);

    poses = EditPoses(p);  // an edit above may have added entities
    DrawScene(p, poses, ed.selected);
    if (const ImTextureID tex = renderer_.TextureId()) {
        ImGui::GetWindowDrawList()->AddImage(tex, origin_, ImVec2(origin_.x + size_.x, origin_.y + size_.y));
    }
}

}  // namespace autobot::studio
