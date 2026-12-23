#include "studio/panels/scene_panels.h"

#include "core/scene_ops.h"
#include "studio/panels/content_browser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <thread>

namespace autobot::studio {

using namespace ui;
using core::EngineKind;
using core::EntityKind;
using core::ProxyShape;
using core::SensorKind;
using core::TriggerKind;
using core::operator+;

namespace {

ImVec4 TriggerColor(TriggerKind kind) {
    switch (kind) {
        case TriggerKind::SpawnPoint: return tokens::NodeInputsPin;
        case TriggerKind::GoalZone: return tokens::Success;
        case TriggerKind::KillZone: break;
    }
    return tokens::Danger;
}

template <typename E, size_t N>
bool EnumSelect(const char* id, const char* label, E* value, const std::array<const char*, N>& names, float width = 130) {
    int idx = static_cast<int>(*value);
    if (!PropertySelect(id, label, &idx, names, width)) return false;
    *value = static_cast<E>(idx);
    return true;
}

// Lists everything in the robot that `id` can move to. The choice goes to `out_parent`.
void ParentSelect(const char* label, const core::ProjectData& p, const std::string& id, std::string* out_parent) {
    std::vector<const char*> names;
    std::vector<std::string> ids;
    const auto add = [&](const auto& items) {
        for (const auto& e : items) {
            if (core::InRobot(p, e.id) && core::CanMove(p, id, e.id)) {
                names.push_back(e.name.c_str());
                ids.push_back(e.id);
            }
        }
    };
    if (core::CanMove(p, id, core::kRobotId)) {
        names.push_back(p.robot_name.c_str());
        ids.emplace_back(core::kRobotId);
    }
    add(p.parts);
    add(p.containers);
    const auto at = std::find(ids.begin(), ids.end(), core::ParentOf(p, id));
    int idx = static_cast<int>(at - ids.begin());
    if (at == ids.end()) {  // not attached to anything yet
        names.push_back("(none)");
        ids.emplace_back();
    }
    if (PropertySelect("parent", label, &idx, names, 150)) *out_parent = ids[static_cast<size_t>(idx)];
}

// Says what the position is relative to.
void InsideRow(const core::ProjectData& p, const std::string& id) {
    if (const auto parent = core::FindEntity(p, core::ParentOf(p, id))) PropertyValue("Inside", core::EntityName(p, *parent));
}

const char* ExtentsLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? "Half Extents (m)" : "Half Extents (before scale)";
}

const char* CenterLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? "Shape Center (m)" : "Shape Center (before scale)";
}

constexpr std::array<const char*, 4> kShapeNames = {"Box", "Sphere", "Capsule", "Cylinder"};

bool TransformRows(core::Transform& t, bool with_scale = true) {
    bool c = PropertyVec3("pos", "Position (m)", t.pos.data());
    c |= PropertyVec3("rot", "Rotation (deg)", t.rot_deg.data(), 0.5f, "%.1f");
    if (with_scale && PropertyVec3("scl", "Scale", t.scale.data())) {
        for (float& s : t.scale) s = std::copysign(std::max(std::abs(s), 0.001f), s);  // negative = mirrored
        c = true;
    }
    return c;
}

bool ExtentRows(const char* label, core::Vec3& half) {
    if (!PropertyVec3("ext", label, half.data())) return false;
    for (float& h : half) h = std::max(h, 0.001f);
    return true;
}

bool ContainerDetails(const core::ProjectData& p, core::Container& box) {
    bool c = false;
    CardBox("##container", "Container", [&] {
        c |= PropertyString("name", "Name", &box.name);
        InsideRow(p, box.id);
        c |= TransformRows(box.transform, false);
        PropertyValue("Items", std::to_string(core::ChildrenOf(p, box.id).size()));
        Text(TextVariant::Label, TextTone::Disabled, "Everything inside moves with it");
    });
    return c;
}

bool TriggerDetails(const core::ProjectData& p, core::TriggerVolume& t) {
    bool c = false;
    CardBox("##trig", "Trigger Volume", [&] {
        c |= PropertyString("name", "Name", &t.name);
        c |= EnumSelect("kind", "Kind", &t.kind, std::array{"Spawn Point", "Goal Zone", "Kill Zone"});
        InsideRow(p, t.id);
        c |= PropertyVec3("pos", "Position (m)", t.pos.data(), 0.05f);
        c |= ExtentRows("Half Extents (m)", t.half_extents);
        if (t.kind == TriggerKind::SpawnPoint) {
            c |= PropertySliderFloat("yaw", "Yaw Jitter", &t.yaw_jitter_deg, 0, 180, "%.0f deg");
            c |= PropertySliderFloat("spd", "Start Speed", &t.initial_speed, 0, 30, "%.1f m/s");
        }
    });
    return c;
}

bool ObstacleDetails(const core::ProjectData& p, core::Obstacle& o) {
    bool c = false;
    CardBox("##obs", "3D Object", [&] {
        c |= PropertyString("name", "Name", &o.name);
        InsideRow(p, o.id);
        c |= TransformRows(o.transform);
        if (!o.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(o.glb_relpath).filename().string());
    });
    CardBox("##obsphys", "Collision Proxy", [&] {
        c |= EnumSelect("shape", "Shape", &o.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(o.transform), o.half_extents);
        c |= PropertyVec3("pc", CenterLabel(o.transform), o.proxy_center.data());
        c |= PropertySliderFloat("mass", "Mass", &o.mass, 0, 100, "%.1f kg");
        Text(TextVariant::Label, TextTone::Disabled, o.mass > 0 ? "Moves and falls" : "0 kg = fixed in place");
    });
    return c;
}

bool PartDetails(const core::ProjectData& p, core::RobotPart& part, std::string* new_parent) {
    bool c = false;
    CardBox("##part", "Part", [&] {
        c |= PropertyString("name", "Name", &part.name);
        ParentSelect("Parent", p, part.id, new_parent);
        c |= TransformRows(part.transform);
        if (!part.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(part.glb_relpath).filename().string());
    });
    CardBox("##partphys", "Mass & Collision", [&] {
        c |= PropertySliderFloat("mass", "Mass", &part.mass, 0.001f, 20, "%.3f kg");
        c |= EnumSelect("shape", "Shape", &part.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(part.transform), part.half_extents);
        c |= PropertyVec3("pc", CenterLabel(part.transform), part.proxy_center.data());
    });
    CardBox("##aero", "Aero Surface", [&] {
        auto& a = part.aero;
        c |= PropertyToggle("on", "Generates Lift", &a.enabled);
        if (!a.enabled) return;
        c |= PropertySliderFloat("area", "Area", &a.area, 0.001f, 2, "%.3f m2");
        c |= PropertySliderFloat("cl0", "CL at 0 deg", &a.cl0, -1, 1);
        c |= PropertySliderFloat("cla", "CL Slope", &a.cl_alpha, 0, 7, "%.2f /rad");
        c |= PropertySliderFloat("cd0", "CD Base", &a.cd0, 0, 0.3f, "%.3f");
        c |= PropertySliderFloat("st", "Stall Angle", &a.stall_deg, 5, 30, "%.0f deg");
        c |= PropertyVec3("ctr", "Aero Center (m)", a.center.data());
        c |= PropertyVec3("chd", "Chord Direction", a.chord_dir.data());
        c |= PropertyVec3("nrm", "Lift Direction", a.normal_dir.data());
    });
    return c;
}

bool EngineDetails(const core::ProjectData& p, core::EngineMount& e, std::string* new_parent) {
    bool c = false;
    CardBox("##eng", "Engine", [&] {
        c |= PropertyString("name", "Name", &e.name);
        if (EnumSelect("kind", "Kind", &e.kind, std::array{"Thruster", "Hinge", "Piston"})) {
            e.hold = 0;  // its unit is different now
            c = true;
        }
        ParentSelect(e.kind == EngineKind::Thruster ? "Pushes" : "Moves", p, e.id, new_parent);
        const bool hinge = e.kind == EngineKind::Hinge;
        c |= PropertySliderFloat("fmax", hinge ? "Max Torque" : "Max Force", &e.max_force, 0.1f, 200, hinge ? "%.1f Nm" : "%.1f N");
        c |= PropertySliderFloat("lag", "Response Lag", &e.lag_alpha, 0.001f, 0.5f, "%.3f s");
        if (e.kind != EngineKind::Thruster) {
            c |= PropertySliderFloat("rmin", "Min", &e.range_min, hinge ? -180.f : -2.f, 0, hinge ? "%.0f deg" : "%.2f m");
            c |= PropertySliderFloat("rmax", "Max", &e.range_max, 0, hinge ? 180.f : 2.f, hinge ? "%.0f deg" : "%.2f m");
            c |= PropertySliderFloat("dmp", "Damping", &e.damping, 0, 2, "%.3f");
            if (e.range_min >= e.range_max) Text(TextVariant::Label, TextTone::Disabled, "Min = Max: no limit");
            const auto* part = core::OwningPart(p, e.id);
            // What it moves takes along everything below, so something must stay behind.
            const bool alone = part && std::none_of(p.parts.begin(), p.parts.end(), [&](const auto& other) {
                for (std::string at = other.id; !at.empty(); at = core::ParentOf(p, at)) if (at == part->id) return false;
                return true;
            });
            if (alone) Text(TextVariant::Label, TextTone::Warning, "Needs a second object in the robot to move against");
        }
        c |= PropertyVec3("pos", "Mount Position (m)", e.pos.data());
        if (PropertyVec3("axis", "Axis", e.axis.data())) c = true;
    });
    return c;
}

bool SensorDetails(const core::ProjectData& p, core::SensorMount& s, std::string* new_parent) {
    bool c = false;
    CardBox("##sens", "Sensor", [&] {
        c |= PropertyString("name", "Name", &s.name);
        c |= EnumSelect("kind", "Kind", &s.kind, std::array{"RayFan", "ConeSonar", "DopplerRadar", "Altimeter"});
        ParentSelect("Mounted On", p, s.id, new_parent);
        c |= PropertySliderFloat("rng", "Max Range", &s.max_range, 0.5f, 200, "%.1f m");
        c |= PropertySliderFloat("bz", "Blind Zone", &s.min_range, 0, 5, "%.2f m");
        c |= PropertySliderFloat("ns", "Noise Std", &s.noise_std, 0, 0.5f, "%.3f");
        c |= PropertySliderFloat("dr", "Dropout", &s.dropout, 0, 1, "%.2f");
        int hz = static_cast<int>(s.update_hz), rays = static_cast<int>(s.num_rays);
        if (PropertySliderInt("hz", "Update Hz", &hz, 1, 200, "%d Hz")) {
            s.update_hz = static_cast<uint32_t>(hz);
            c = true;
        }
        if (s.kind != SensorKind::Altimeter) {
            if (PropertySliderInt("rays", "Rays", &rays, 1, 128)) {
                s.num_rays = static_cast<uint32_t>(rays);
                c = true;
            }
            c |= PropertySliderFloat("fov", "Field of View", &s.fov_deg, 1, 360, "%.0f deg");
        }
        Gap(2);
        Text(TextVariant::Label, TextTone::Secondary, "GeomGroup Mask");
        c |= GeomGroupMaskRow("mask", &s.geomgroup_mask);
        Text(TextVariant::Label, TextTone::Disabled, "0 terrain, 1 obstacles, 2 robot");
        c |= PropertyVec3("pos", "Mount Position (m)", s.pos.data());
        c |= PropertyVec3("rot", "Rotation (deg)", s.rot_deg.data(), 0.5f, "%.1f");
    });
    return c;
}

void TerrainCard(const Editor& ed) {
    CardBox("##terrain", "Terrain", [&] {
        const auto& p = ed.project;
        PropertyValue("Grid", std::to_string(p.terrain_width) + " x " + std::to_string(p.terrain_height));
        Text(TextVariant::Label, TextTone::Disabled, "Sculpting arrives in Step 12");
    });
}

void EnvironmentCard(Editor& ed) {
    CardBox("##env", "Environment Fields", [&] {
        auto& s = ed.project.sim;
        bool c = PropertySliderFloat("grav", "Gravity", &s.gravity[2], -25, 0, "%.2f");
        c |= PropertyVec3("wind", "Wind (m/s)", s.base_wind.data(), 0.1f, "%.1f");
        c |= PropertySliderFloat("gust", "Gusts", &s.wind_gust_amplitude, 0, 15, "%.1f m/s");
        c |= PropertySliderFloat("temp", "Temp", &s.ambient_temp_celsius, -15, 45, "%.0f C");
        if (c) ed.Changed();
    });
}

bool RobotDetails(core::ProjectData& p) {
    bool c = false;
    CardBox("##robot", "Robot", [&] {
        c |= PropertyString("name", "Name", &p.robot_name);
        c |= TransformRows(p.robot_pose, false);
        float mass = 0;
        for (const auto& part : p.parts) mass += part.mass;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f kg", mass);
        PropertyValue("Total Mass", buf);
        PropertyValue("Parts", std::to_string(p.parts.size()));
        PropertyValue("Engines", std::to_string(p.engines.size()));
        PropertyValue("Sensors", std::to_string(p.sensors.size()));
        if (p.parts.empty()) Text(TextVariant::Label, TextTone::Warning, "Drag 3D objects onto it in the Hierarchy");
        else Text(TextVariant::Label, TextTone::Disabled, "Training starts at the spawn point");
    });
    return c;
}

}  // namespace

void EntityEdited(Editor& ed) {
    core::SyncPartner(ed.project, ed.selected, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
    ed.Changed();
}

void RequestMove(Editor& ed, const PendingMove& move) {
    auto& p = ed.project;
    if (core::CanMove(p, move.id, move.parent) && core::InRobot(p, move.id) && !core::InRobot(p, move.parent) &&
        !core::MountsWithin(p, move.id).empty()) {
        ed.pending_move = move;
    } else if (core::MoveEntity(p, move.id, move.parent, move.before)) {
        EntityEdited(ed);
    }
}

void RenderMovePrompt(Editor& ed) {
    if (!ed.pending_move) return;
    const auto& p = ed.project;
    const PendingMove move = *ed.pending_move;
    const auto ref = core::FindEntity(p, move.id);
    const auto mounts = core::MountsWithin(p, move.id);
    if (!ref || mounts.empty()) {  // changed meanwhile
        ed.pending_move.reset();
        return;
    }
    size_t engines = 0;
    for (const auto& m : mounts) engines += core::FindEntity(p, m)->kind == EntityKind::Engine;
    const auto count = [](size_t n, const char* noun) { return std::to_string(n) + " " + noun + (n == 1 ? "" : "s"); };
    const size_t sensors = mounts.size() - engines;
    const std::string what = !sensors ? count(engines, "engine") : !engines ? count(sensors, "sensor")
                                      : count(engines, "engine") + " and " + count(sensors, "sensor");
    bool open = true;
    ModalCard("##leave_robot", "Take it out of the robot?", &open, 420,
        [&] {
            Text(TextVariant::Body, core::EntityName(p, *ref) + " has " + what + ".");
            Text(TextVariant::Body, TextTone::Secondary, "Engines and sensors only work on the robot. Taking it out removes them.");
        },
        [&] {
            if (Button("Take Out", {.variant = ButtonVariant::Danger})) {
                if (core::MoveEntity(ed.project, move.id, move.parent, move.before)) EntityEdited(ed);
                open = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (Button("Cancel")) {
                open = false;
                ImGui::CloseCurrentPopup();
            }
        });
    if (!open) ed.pending_move.reset();
}

void DeleteSelected(Editor& ed) {
    if (core::RemoveEntity(ed.project, ed.selected)) {
        ed.selected = kSelectEnvironment;
        ed.Changed();
    }
}

namespace {

constexpr const char* kEntityPayload = "AUTOBOT_ENTITY";

struct HierarchyRow {
    std::string id;
    std::string label;
    ImVec4 dot;
    int depth = 0;
    std::string parent;       // empty at the top of the environment
    std::string next;         // the sibling below, empty if last
    std::string first_child;  // empty unless the children are showing
    FolderArrow arrow = FolderArrow::None;
};

HierarchyRow EntityRow(const core::ProjectData& p, const std::string& id) {
    HierarchyRow row;
    row.id = id;
    const auto ref = *core::FindEntity(p, id);
    row.label = core::EntityName(p, ref);
    switch (ref.kind) {
        case EntityKind::Container: row.dot = tokens::Warning; break;
        case EntityKind::Trigger: row.dot = TriggerColor(p.triggers[ref.index].kind); break;
        case EntityKind::Obstacle: row.dot = tokens::TextDisabled; break;
        case EntityKind::Robot: row.dot = tokens::AccentHover; break;
        case EntityKind::Part: row.dot = tokens::TextPrimary; break;
        case EntityKind::Engine: row.dot = tokens::NodeEnginePin; break;
        case EntityKind::Sensor: row.dot = tokens::NodeInputsPin; break;
    }
    return row;
}

// Adds the children of `parent`, and theirs, in display order. Returns how many direct ones there are.
size_t AddRows(const Editor& ed, std::vector<HierarchyRow>& rows, const std::string& parent, int depth) {
    const auto children = core::ChildrenOf(ed.project, parent);
    for (size_t i = 0; i < children.size(); ++i) {
        const size_t at = rows.size();
        rows.push_back(EntityRow(ed.project, children[i]));
        rows[at].depth = depth;
        rows[at].parent = parent;
        rows[at].next = i + 1 < children.size() ? children[i + 1] : "";
        if (ed.collapsed.contains(children[i])) {
            if (!core::ChildrenOf(ed.project, children[i]).empty()) rows[at].arrow = FolderArrow::Closed;
        } else if (AddRows(ed, rows, children[i], depth + 1) > 0) {
            rows[at].arrow = FolderArrow::Open;
            rows[at].first_child = rows[at + 1].id;
        }
    }
    return children.size();
}

std::vector<HierarchyRow> BuildRows(const Editor& ed) {
    const auto top = [&](const char* id, std::string label, const ImVec4& dot) {
        HierarchyRow row;
        row.id = id;
        row.label = std::move(label);
        row.dot = dot;
        row.arrow = ed.collapsed.contains(id) ? FolderArrow::Closed : FolderArrow::Open;
        return row;
    };
    std::vector<HierarchyRow> rows = {top(kSelectEnvironment, "Environment", tokens::GroupFrozenBorder)};
    if (rows[0].arrow == FolderArrow::Open) {
        rows.push_back(top(kSelectTerrain, "Terrain", tokens::GridMajor));
        rows.back().depth = 1;
        rows.back().arrow = FolderArrow::None;
        AddRows(ed, rows, "", 1);
    }
    if (ed.project.has_robot) {
        const size_t robot = rows.size();
        const std::string& name = ed.project.robot_name;
        rows.push_back(top(kSelectRobot, name == "Robot" ? name : "Robot " + name, tokens::AccentHover));
        if (core::ChildrenOf(ed.project, kSelectRobot).empty()) rows[robot].arrow = FolderArrow::None;
        else if (rows[robot].arrow == FolderArrow::Open) AddRows(ed, rows, kSelectRobot, 1);
    }
    return rows;
}

struct DropSpot {
    enum class Mark : uint8_t { Before, After, Inside };
    std::string parent;
    std::string before;
    Mark mark = Mark::Inside;
};

// What is being dragged over the hierarchy: a row of it, or an asset from the Content Browser.
struct Dragged {
    std::string id;                  // empty for an asset
    std::optional<AssetDrop> asset;
    EntityKind kind;

    bool Fits(const core::ProjectData& p, const std::string& parent) const {
        return asset ? core::CanHold(p, kind, parent) : core::CanMove(p, id, parent);
    }
    const char* PayloadType() const { return asset ? kAssetPayload : kEntityPayload; }
};

std::optional<Dragged> CurrentDrag(const core::ProjectData& p) {
    const ImGuiPayload* held = ImGui::GetDragDropPayload();
    if (held && held->IsDataType(kAssetPayload)) {
        const auto& asset = *static_cast<const AssetDrop*>(held->Data);
        return Dragged{{}, asset, AssetKind(asset)};
    }
    if (held && held->IsDataType(kEntityPayload)) {
        const std::string id = static_cast<const char*>(held->Data);
        if (const auto ref = core::FindEntity(p, id)) return Dragged{id, {}, ref->kind};
    }
    return std::nullopt;
}

// Where it lands when dropped on `row` at `f` (0 = top edge, 1 = bottom edge): above it, below it
// or inside it. Falls back to a neighbouring choice when the obvious one is not possible.
std::optional<DropSpot> FindDropSpot(const core::ProjectData& p, const HierarchyRow& row, const Dragged& drag, float f) {
    using Mark = DropSpot::Mark;
    std::vector<DropSpot> options;
    if (drag.kind == EntityKind::Robot) return DropSpot{};  // it has only one place
    if (row.id == kSelectEnvironment || row.id == kSelectTerrain) {
        const auto first = core::ChildrenOf(p, "");
        if (row.id == kSelectTerrain) options = {{"", first.empty() ? "" : first.front(), Mark::After}};
        else options = {{"", "", Mark::Inside}};
    } else if (row.id == kSelectRobot) {
        options = {{kSelectRobot, "", Mark::Inside}};
        // An engine or sensor needs an object to sit on.
        if (!p.parts.empty()) options.push_back({core::ParentForNew(p, EntityKind::Engine, kSelectRobot), "", Mark::Inside});
    } else {
        const DropSpot above{row.parent, row.id, Mark::Before}, inside{row.id, "", Mark::Inside};
        const DropSpot below = row.first_child.empty() ? DropSpot{row.parent, row.next, Mark::After}
                                                       : DropSpot{row.id, row.first_child, Mark::After};
        if (f < 0.25f) options = {above, inside};
        else if (f > 0.75f) options = {below, inside};
        else options = {inside, f < 0.5f ? above : below};
    }
    for (const auto& s : options) if (drag.Fits(p, s.parent)) return s;
    return std::nullopt;
}

void ShowWhyNot(const Dragged& drag, const std::string& row) {
    if (drag.id == row && !drag.asset) return;  // still over itself
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    if (drag.kind == EntityKind::Trigger) Tooltip("Triggers go in the Environment, or in a Container there");
    if (drag.kind >= EntityKind::Engine) Tooltip("Engines and sensors go on an object inside the Robot");
}

// Carries out a drop. Runs after the rows are drawn.
void Drop(Editor& ed, const Dragged& drag, const DropSpot& spot) {
    if (drag.asset) {
        PlaceAsset(ed, *drag.asset, {spot.parent, spot.before, {}});
        return;
    }
    ed.Select(drag.id);
    ed.revealed.clear();  // show it in its new place
    RequestMove(ed, {drag.id, spot.parent, spot.before});
}

void DrawDropMark(const DropSpot& spot, const HierarchyRow& row, ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 color = ToImU32(tokens::AccentHover);
    if (spot.mark == DropSpot::Mark::Inside) {
        dl->AddRect(a, b, color, tokens::RadiusSm, 0, 1.5f);
        return;
    }
    const float y = spot.mark == DropSpot::Mark::Before ? a.y : b.y;
    const int depth = row.depth + (spot.parent == row.id ? 1 : 0);
    const float x = a.x + 6 + 14.0f * static_cast<float>(depth);
    dl->AddCircleFilled(ImVec2(x, y), 3, color);
    dl->AddLine(ImVec2(x, y), ImVec2(b.x, y), color, 2);
}

}  // namespace

void RenderHierarchyPanel(Editor& ed) {
    auto& p = ed.project;
    PanelHeader("Hierarchy", p.name);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(tokens::SpaceMd, tokens::SpaceMd));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
    ImGui::BeginChild("##tree", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);

    // A new selection, for example from the 3D view, opens the rows above it.
    const bool reveal = ed.selected != ed.revealed;
    if (reveal) {
        ed.revealed = ed.selected;
        if (core::FindEntity(p, ed.selected)) {
            for (std::string at = core::ParentOf(p, ed.selected); !at.empty(); at = core::ParentOf(p, at)) ed.collapsed.erase(at);
            ed.collapsed.erase(core::InRobot(p, ed.selected) ? kSelectRobot : kSelectEnvironment);
        } else if (ed.selected == kSelectTerrain) {
            ed.collapsed.erase(kSelectEnvironment);
        }
    }

    // Changes wait until every row is drawn.
    std::function<void()> action;
    bool rename_shown = false;
    for (const HierarchyRow& row : BuildRows(ed)) {
        ImGui::PushID(row.id.c_str());
        const bool renaming = ed.renaming == row.id;
        if (renaming) ImGui::SetNextItemAllowOverlap();
        bool toggled = false;
        if (HierarchyTreeRow("##row", renaming ? "" : row.label, row.depth, row.dot, !ed.graph_focus && ed.selected == row.id, row.arrow, &toggled)) {
            ed.Select(row.id);
            ed.revealed = row.id;
        }
        if (toggled && !ed.collapsed.erase(row.id)) ed.collapsed.insert(row.id);
        if (reveal && ed.selected == row.id && !ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const auto ref = core::FindEntity(p, row.id);

        if (ref && ref->kind != EntityKind::Robot && !renaming && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kEntityPayload, row.id.c_str(), row.id.size() + 1);
            ImGui::TextUnformatted(row.label.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto drag = CurrentDrag(p)) {
                const float f = (ImGui::GetIO().MousePos.y - a.y) / std::max(1.0f, b.y - a.y);
                if (const auto spot = FindDropSpot(p, row, *drag, f)) {
                    if (drag->kind != EntityKind::Robot) DrawDropMark(*spot, row, a, b);
                    if (ImGui::AcceptDragDropPayload(drag->PayloadType(), ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
                        action = [&ed, drag = *drag, spot = *spot] { Drop(ed, drag, spot); };
                    }
                } else {
                    ShowWhyNot(*drag, row.id);
                }
                // Resting on a closed row opens it, to reach what is inside.
                if (ed.drag_over != row.id) {
                    ed.drag_over = row.id;
                    ed.drag_over_since = ImGui::GetTime();
                } else if (row.arrow == FolderArrow::Closed && ImGui::GetTime() - ed.drag_over_since > 0.6) {
                    ed.collapsed.erase(row.id);
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (ref) ContextMenu("##ctx", [&] {
            ed.Select(row.id);
            ed.revealed = row.id;
            if (MenuItem("Rename")) {
                action = [&ed, id = row.id, name = core::EntityName(p, *ref)] {
                    ed.renaming = id;
                    ed.rename_text = name;
                    ed.rename_focus = true;
                };
            }
            if (ref->kind >= EntityKind::Part && MenuItem("Mirror")) {
                action = [&ed, id = row.id] {
                    const std::string twin = core::MirrorEntity(ed.project, id, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
                    if (twin.empty()) {
                        ed.toast.Show("Already mirrored");
                    } else {
                        ed.selected = twin;
                        ed.Changed();
                    }
                };
            }
            if (MenuItem("Delete")) action = [&ed] { DeleteSelected(ed); };
        });
        if (renaming) {
            rename_shown = true;
            const ImVec2 next = ImGui::GetCursorScreenPos();
            const float x = a.x + HierarchyLabelOffset(row.depth) - 4;  // clear of the dot
            ImGui::SetCursorScreenPos(ImVec2(x, std::floor((a.y + b.y - ImGui::GetFrameHeight()) * 0.5f)));
            if (InlineRename("##rename", &ed.rename_text, &ed.rename_focus, std::max(60.0f, b.x - x))) {
                action = [&ed, id = row.id] {
                    ed.renaming.clear();
                    if (core::RenameEntity(ed.project, id, ed.rename_text)) ed.Changed();
                };
            }
            ImGui::SetCursorScreenPos(next);
        }
        ImGui::PopID();
    }
    if (!rename_shown) ed.renaming.clear();  // its row is gone or hidden
    // The empty space below the rows is the environment: click to select nothing, drop to add there.
    if (ImGui::InvisibleButton("##empty", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x), std::max(28.0f, ImGui::GetContentRegionAvail().y)))) {
        ed.Select(kSelectEnvironment);
        ed.revealed = kSelectEnvironment;
    }
    if (ImGui::BeginDragDropTarget()) {
        ed.drag_over.clear();
        if (const auto drag = CurrentDrag(p); drag && drag->Fits(p, "")) {
            if (ImGui::AcceptDragDropPayload(drag->PayloadType())) action = [&ed, drag = *drag] { Drop(ed, drag, {}); };
        } else if (drag) {
            ShowWhyNot(*drag, "");
        }
        ImGui::EndDragDropTarget();
    }
    // Dragging near the top or bottom scrolls a long list.
    if (CurrentDrag(p) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        const float y = ImGui::GetIO().MousePos.y, top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowSize().y;
        const float step = 400.0f * ImGui::GetIO().DeltaTime;
        if (y < top + 24) ImGui::SetScrollY(ImGui::GetScrollY() - step);
        else if (y > bottom - 24) ImGui::SetScrollY(ImGui::GetScrollY() + step);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    if (action) action();
}

void RenderDetailsPanel(Editor& ed) {
    auto& p = ed.project;
    const auto ref = core::FindEntity(p, ed.selected);
    if (!ref) {
        if (ed.selected == kSelectTerrain) TerrainCard(ed);
        EnvironmentCard(ed);
        return;
    }

    ImGui::PushID(ed.selected.c_str());
    bool changed = false;
    std::string new_parent;  // applied once the panel is done reading the entity
    switch (ref->kind) {
        case EntityKind::Container: changed = ContainerDetails(p, p.containers[ref->index]); break;
        case EntityKind::Trigger: changed = TriggerDetails(p, p.triggers[ref->index]); break;
        case EntityKind::Obstacle: changed = ObstacleDetails(p, p.obstacles[ref->index]); break;
        case EntityKind::Robot: changed = RobotDetails(p); break;
        case EntityKind::Part: changed = PartDetails(p, p.parts[ref->index], &new_parent); break;
        case EntityKind::Engine: changed = EngineDetails(p, p.engines[ref->index], &new_parent); break;
        case EntityKind::Sensor: changed = SensorDetails(p, p.sensors[ref->index], &new_parent); break;
    }
    if (!new_parent.empty()) changed = core::MoveEntity(p, ed.selected, new_parent) || changed;
    if (changed) EntityEdited(ed);
    if (Button("Delete", {.variant = ButtonVariant::Danger, .size = ButtonSize::Sm})) DeleteSelected(ed);
    ImGui::PopID();
}

void RenderSettingsPanel(Editor& ed) {
    auto& p = ed.project;
    bool c = false;
    const auto slider_u = [&](const char* id, const char* label, uint32_t* v, int lo, int hi, const char* fmt = "%d") {
        int i = static_cast<int>(*v);
        if (PropertySliderInt(id, label, &i, lo, hi, fmt)) {
            *v = static_cast<uint32_t>(i);
            c = true;
        }
    };
    CardBox("##compute", "Compute", [&] {
        const int cores = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        slider_u("n", "Instances", &p.sim.parallel_instances, 1, cores * 4);
        c |= PropertyToggle("prio", "Keep UI Smooth", &p.sim.ui_friendly_priority);
        slider_u("phz", "Physics Hz", &p.sim.physics_hz, 50, 2000);
        slider_u("bhz", "Brain Hz", &p.sim.brain_hz, 1, 200);
        p.sim.brain_hz = std::min(p.sim.brain_hz, p.sim.physics_hz);
        PropertyValue("Steps per Action", std::to_string(p.sim.physics_hz / std::max(1u, p.sim.brain_hz)));
        c |= PropertySliderFloat("ep", "Max Episode", &p.sim.max_episode_sec, 1, 300, "%.0f s");
    });
    CardBox("##ppo", "Trainer", [&] {
        auto& t = p.trainer;
        int algo = t.algo == "SAC";
        if (PropertySelect("algo", "Algorithm", &algo, std::array{"PPO", "SAC"}, 90)) {
            t.algo = algo ? "SAC" : "PPO";
            c = true;
        }
        int opt = t.optimizer == "AdamW";
        if (PropertySelect("opt", "Optimizer", &opt, std::array{"Adam", "AdamW"}, 90)) {
            t.optimizer = opt ? "AdamW" : "Adam";
            c = true;
        }
        slider_u("bs", "Batch Size", &t.batch_size, 64, 16384);
        slider_u("mb", "Mini-Batch", &t.mini_batch, 16, 2048);
        slider_u("epc", "Epochs", &t.epochs, 1, 20);
        c |= PropertySliderFloat("lr", "Learn Rate", &t.learning_rate, 1e-5f, 1e-2f, "%.5f");
        c |= PropertySliderFloat("gam", "Gamma", &t.gamma, 0.8f, 0.9999f, "%.4f");
        c |= PropertySliderFloat("ent", "Entropy", &t.entropy_coef, 0, 0.1f, "%.4f");
    });
    CardBox("##rew", "Reward Tuner", [&] {
        auto& r = p.rewards;
        c |= PropertySliderFloat("prog", "Progress", &r.progress, 0, 5);
        c |= PropertySliderFloat("goal", "Goal Bonus", &r.goal_bonus, 0, 200, "+%.0f");
        c |= PropertySliderFloat("alive", "Alive", &r.alive, 0, 1);
        c |= PropertySliderFloat("crash", "Crash Pen", &r.crash_penalty, 0, 100, "-%.0f");
        c |= PropertySliderFloat("clr", "Clearance", &r.clearance, 0, 1);
        c |= PropertySliderFloat("att", "Attitude Pen", &r.attitude_penalty, 0, 1, "-%.2f");
        c |= PropertySliderFloat("eff", "Effort Pen", &r.effort_penalty, 0, 0.2f, "-%.3f");
        c |= PropertySliderFloat("smo", "Smoothness", &r.smoothness_penalty, 0, 0.2f, "-%.3f");
        c |= PropertySliderFloat("tim", "Time Pen", &r.time_penalty, 0, 0.1f, "-%.3f");
        c |= PropertyToggle("cot", "Crash on Terrain", &r.crash_on_terrain);
    });
    if (c) ed.Changed();
}

}  // namespace autobot::studio
