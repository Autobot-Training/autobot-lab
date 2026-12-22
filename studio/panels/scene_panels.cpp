#include "studio/panels/scene_panels.h"

#include "core/scene_ops.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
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

struct BuiltinAsset {
    const char* tag;
    const char* name;
    ImVec4 color;
    EntityKind entity;
    int sub;
};

const std::array<BuiltinAsset, 14> kAssets = {{
    {"PROXY", "Cylinder_Tree", tokens::TextSecondary, EntityKind::Obstacle, static_cast<int>(ProxyShape::Cylinder)},
    {"PROXY", "Box", tokens::TextSecondary, EntityKind::Obstacle, static_cast<int>(ProxyShape::Box)},
    {"PROXY", "Sphere", tokens::TextSecondary, EntityKind::Obstacle, static_cast<int>(ProxyShape::Sphere)},
    {"TRIGGER", "Spawn_A", tokens::NodeInputsPin, EntityKind::Trigger, static_cast<int>(TriggerKind::SpawnPoint)},
    {"TRIGGER", "Goal_B", tokens::Success, EntityKind::Trigger, static_cast<int>(TriggerKind::GoalZone)},
    {"TRIGGER", "Kill_Zone", tokens::Danger, EntityKind::Trigger, static_cast<int>(TriggerKind::KillZone)},
    {"PART", "Box_Part", tokens::TextPrimary, EntityKind::Part, 0},
    {"ENGINE", "Thruster", tokens::NodeEnginePin, EntityKind::Engine, static_cast<int>(EngineKind::Thruster)},
    {"ENGINE", "Hinge", tokens::NodeEnginePin, EntityKind::Engine, static_cast<int>(EngineKind::Hinge)},
    {"ENGINE", "Piston", tokens::NodeEnginePin, EntityKind::Engine, static_cast<int>(EngineKind::Piston)},
    {"SENSOR", "RayFan", tokens::NodeInputsPin, EntityKind::Sensor, static_cast<int>(SensorKind::RayFan)},
    {"SENSOR", "ConeSonar", tokens::NodeInputsPin, EntityKind::Sensor, static_cast<int>(SensorKind::ConeSonar)},
    {"SENSOR", "Doppler_Radar", tokens::NodeInputsPin, EntityKind::Sensor, static_cast<int>(SensorKind::DopplerRadar)},
    {"SENSOR", "Altimeter", tokens::NodeInputsPin, EntityKind::Sensor, static_cast<int>(SensorKind::Altimeter)},
}};

// The part new mounts go on: the selected part, or the part the selected mount belongs to.
std::string ContextPart(const Editor& ed) {
    const auto ref = core::FindEntity(ed.project, ed.selected);
    if (ref) {
        if (ref->kind == EntityKind::Part) return ed.selected;
        if (ref->kind == EntityKind::Engine) return ed.project.engines[ref->index].part_id;
        if (ref->kind == EntityKind::Sensor) return ed.project.sensors[ref->index].part_id;
    }
    return ed.project.parts.empty() ? std::string() : ed.project.parts.front().id;
}

void TreeRow(Editor& ed, const std::string& id, const std::string& label, int indent, const ImVec4& dot, bool deletable) {
    ImGui::PushID(id.c_str());
    if (HierarchyTreeRow("##row", label, indent, dot, ed.selected == id)) ed.selected = id;
    if (deletable && ImGui::BeginPopupContextItem("##ctx")) {
        ed.selected = id;
        if (ImGui::MenuItem("Mirror", nullptr, false, core::FindEntity(ed.project, id)->kind >= EntityKind::Part)) {
            const std::string twin = core::MirrorEntity(ed.project, id, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
            if (twin.empty()) {
                ed.toast.Show("Already mirrored, or the root part");
            } else {
                ed.selected = twin;
                ed.Changed();
            }
        }
        if (ImGui::MenuItem("Delete", "Del")) DeleteSelected(ed);
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

std::string WithBadge(const std::string& name, const std::string& partner) {
    return partner.empty() ? name : name + "  <>";
}

template <typename E, size_t N>
bool EnumSelect(const char* id, const char* label, E* value, const std::array<const char*, N>& names, float width = 130) {
    int idx = static_cast<int>(*value);
    if (!PropertySelect(id, label, &idx, names, width)) return false;
    *value = static_cast<E>(idx);
    return true;
}

bool PartSelect(const char* id, const char* label, const core::ProjectData& p, std::string* part_id,
                const std::string& exclude, bool allow_none) {
    std::vector<const char*> names;
    std::vector<std::string> ids;
    if (allow_none) {
        names.push_back("(none)");
        ids.emplace_back();
    }
    for (const auto& part : p.parts) {
        if (part.id != exclude) {
            names.push_back(part.name.c_str());
            ids.push_back(part.id);
        }
    }
    int idx = static_cast<int>(std::find(ids.begin(), ids.end(), *part_id) - ids.begin());
    if (names.empty() || !PropertySelect(id, label, &idx, names, 150)) return false;
    *part_id = ids[static_cast<size_t>(idx)];
    return true;
}

const char* ExtentsLabel(const core::Transform& t) {
    return t.scale == core::Vec3{1, 1, 1} ? "Half Extents (m)" : "Half Extents (before scale)";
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

bool TriggerDetails(core::TriggerVolume& t) {
    bool c = false;
    CardBox("##trig", "Trigger Volume", [&] {
        c |= PropertyString("name", "Name", &t.name);
        c |= EnumSelect("kind", "Kind", &t.kind, std::array{"Spawn Point", "Goal Zone", "Kill Zone"});
        c |= PropertyVec3("pos", "Position (m)", t.pos.data(), 0.05f);
        c |= ExtentRows("Half Extents (m)", t.half_extents);
        if (t.kind == TriggerKind::SpawnPoint) {
            c |= PropertySliderFloat("yaw", "Yaw Jitter", &t.yaw_jitter_deg, 0, 180, "%.0f deg");
            c |= PropertySliderFloat("spd", "Start Speed", &t.initial_speed, 0, 30, "%.1f m/s");
        }
    });
    return c;
}

bool ObstacleDetails(core::Obstacle& o) {
    bool c = false;
    CardBox("##obs", "Obstacle", [&] {
        c |= PropertyString("name", "Name", &o.name);
        c |= TransformRows(o.transform);
        if (!o.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(o.glb_relpath).filename().string());
    });
    CardBox("##obsphys", "Collision Proxy", [&] {
        c |= EnumSelect("shape", "Shape", &o.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(o.transform), o.half_extents);
        c |= PropertySliderFloat("mass", "Mass", &o.mass, 0, 100, "%.1f kg");
        Text(TextVariant::Label, TextTone::Disabled, o.mass > 0 ? "Moves and falls" : "0 kg = fixed in place");
    });
    return c;
}

bool PartDetails(const core::ProjectData& p, core::RobotPart& part) {
    bool c = false;
    CardBox("##part", "Robot Part", [&] {
        c |= PropertyString("name", "Name", &part.name);
        if (!part.parent_id.empty()) {
            std::string parent = part.parent_id;
            if (PartSelect("parent", "Parent", p, &parent, part.id, false)) {
                // Refuse a parent that is one of this part's own descendants.
                bool cycle = false;
                for (const auto* q = core::FindPart(p, parent); q; q = core::FindPart(p, q->parent_id)) {
                    cycle = cycle || q->id == part.id;
                }
                if (!cycle) {
                    part.parent_id = parent;
                    c = true;
                }
            }
        }
        c |= TransformRows(part.transform);
        if (!part.glb_relpath.empty()) PropertyValue("Mesh", std::filesystem::path(part.glb_relpath).filename().string());
    });
    CardBox("##partphys", "Mass & Collision", [&] {
        c |= PropertySliderFloat("mass", "Mass", &part.mass, 0.001f, 20, "%.3f kg");
        c |= EnumSelect("shape", "Shape", &part.shape, kShapeNames);
        c |= ExtentRows(ExtentsLabel(part.transform), part.half_extents);
        c |= PropertyVec3("pc", part.transform.scale == core::Vec3{1, 1, 1} ? "Shape Center (m)" : "Shape Center (before scale)", part.proxy_center.data());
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

bool EngineDetails(const core::ProjectData& p, core::EngineMount& e) {
    bool c = false;
    CardBox("##eng", "Just Engine", [&] {
        c |= PropertyString("name", "Name", &e.name);
        c |= EnumSelect("kind", "Kind", &e.kind, std::array{"Thruster", "Hinge", "Piston"});
        c |= PartSelect("part", e.kind == EngineKind::Thruster ? "Pushes" : "Moves", p, &e.part_id, "", false);
        const bool hinge = e.kind == EngineKind::Hinge;
        c |= PropertySliderFloat("fmax", hinge ? "Max Torque" : "Max Force", &e.max_force, 0.1f, 200, hinge ? "%.1f Nm" : "%.1f N");
        c |= PropertySliderFloat("lag", "Response Lag", &e.lag_alpha, 0.001f, 0.5f, "%.3f s");
        if (e.kind != EngineKind::Thruster) {
            c |= PropertySliderFloat("rmin", "Min", &e.range_min, hinge ? -180.f : -2.f, 0, hinge ? "%.0f deg" : "%.2f m");
            c |= PropertySliderFloat("rmax", "Max", &e.range_max, 0, hinge ? 180.f : 2.f, hinge ? "%.0f deg" : "%.2f m");
            c |= PropertySliderFloat("dmp", "Damping", &e.damping, 0, 2, "%.3f");
            if (e.range_min >= e.range_max) Text(TextVariant::Label, TextTone::Disabled, "Min = Max: no limit");
            const auto* part = core::FindPart(p, e.part_id);
            if (part && part->parent_id.empty()) {
                Text(TextVariant::Label, TextTone::Warning, "Needs a child part to move");
            }
        }
        c |= PropertyVec3("pos", "Mount Position (m)", e.pos.data());
        if (PropertyVec3("axis", "Axis", e.axis.data())) c = true;
    });
    return c;
}

bool SensorDetails(const core::ProjectData& p, core::SensorMount& s) {
    bool c = false;
    CardBox("##sens", "Just Sensor", [&] {
        c |= PropertyString("name", "Name", &s.name);
        c |= EnumSelect("kind", "Kind", &s.kind, std::array{"RayFan", "ConeSonar", "DopplerRadar", "Altimeter"});
        c |= PartSelect("part", "Mounted On", p, &s.part_id, "", false);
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
        ImGui::Dummy(ImVec2(0, 2));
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

}  // namespace

void EntityEdited(Editor& ed) {
    core::SyncPartner(ed.project, ed.selected, ed.mirror_axis < 0 ? 1 : ed.mirror_axis);
    ed.Changed();
}

void DeleteSelected(Editor& ed) {
    if (core::RemoveEntity(ed.project, ed.selected)) {
        ed.selected = kSelectEnvironment;
        ed.Changed();
    }
}

void RenderHierarchyPanel(Editor& ed) {
    const auto& p = ed.project;
    PanelHeader("Hierarchy", p.name);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
    ImGui::BeginChild("##tree", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    TreeRow(ed, kSelectEnvironment, "Environment", 0, tokens::GroupFrozenBorder, false);
    TreeRow(ed, kSelectTerrain, "Terrain", 1, tokens::GridMajor, false);
    // Iterate by index and copy each entry: a row's context menu can add or delete entities.
    for (size_t i = 0; i < p.triggers.size(); ++i) {
        const auto t = p.triggers[i];
        TreeRow(ed, t.id, t.name, 1, TriggerColor(t.kind), true);
    }
    for (size_t i = 0; i < p.obstacles.size(); ++i) {
        const auto o = p.obstacles[i];
        TreeRow(ed, o.id, o.name, 1, tokens::TextDisabled, true);
    }
    TreeRow(ed, kSelectRobot, "Robot " + p.robot_name, 0, tokens::TextPrimary, false);
    // Children directly under their parent. Anything unreachable (a broken parent link) goes last.
    std::vector<std::pair<core::RobotPart, int>> rows;
    std::vector<bool> placed(p.parts.size());
    const std::function<void(size_t, int)> place = [&](size_t i, int depth) {
        if (placed[i]) return;
        placed[i] = true;
        rows.emplace_back(p.parts[i], depth);
        for (size_t k = 0; k < p.parts.size(); ++k) {
            if (p.parts[k].parent_id == p.parts[i].id) place(k, std::min(depth + 1, 12));
        }
    };
    for (size_t i = 0; i < p.parts.size(); ++i) if (p.parts[i].parent_id.empty()) place(i, 1);
    for (size_t i = 0; i < p.parts.size(); ++i) place(i, 1);
    for (const auto& [part, depth] : rows) {
        TreeRow(ed, part.id, WithBadge(part.name, part.symmetry_partner_id), depth, tokens::TextPrimary, true);
    }
    for (size_t i = 0; i < p.engines.size(); ++i) {
        const auto e = p.engines[i];
        TreeRow(ed, e.id, WithBadge(e.name, e.symmetry_partner_id), 1, tokens::NodeEnginePin, true);
    }
    for (size_t i = 0; i < p.sensors.size(); ++i) {
        const auto s = p.sensors[i];
        TreeRow(ed, s.id, WithBadge(s.name, s.symmetry_partner_id), 1, tokens::NodeInputsPin, true);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void RenderDetailsPanel(Editor& ed) {
    auto& p = ed.project;
    const auto ref = core::FindEntity(p, ed.selected);
    if (!ref) {
        if (ed.selected == kSelectRobot) {
            CardBox("##robot", "Robot", [&] {
                if (PropertyString("name", "Name", &p.robot_name)) ed.Changed();
                float mass = 0;
                for (const auto& part : p.parts) mass += part.mass;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.3f kg", mass);
                PropertyValue("Total Mass", buf);
                PropertyValue("Parts", std::to_string(p.parts.size()));
                PropertyValue("Engines", std::to_string(p.engines.size()));
                PropertyValue("Sensors", std::to_string(p.sensors.size()));
            });
        }
        if (ed.selected == kSelectTerrain) TerrainCard(ed);
        EnvironmentCard(ed);
        return;
    }

    ImGui::PushID(ed.selected.c_str());
    bool changed = false;
    switch (ref->kind) {
        case EntityKind::Trigger: changed = TriggerDetails(p.triggers[ref->index]); break;
        case EntityKind::Obstacle: changed = ObstacleDetails(p.obstacles[ref->index]); break;
        case EntityKind::Part: changed = PartDetails(p, p.parts[ref->index]); break;
        case EntityKind::Engine: changed = EngineDetails(p, p.engines[ref->index]); break;
        case EntityKind::Sensor: changed = SensorDetails(p, p.sensors[ref->index]); break;
    }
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

void PlaceAsset(Editor& ed, const AssetDrop& asset, const core::Vec3& ground_pos) {
    auto& p = ed.project;
    if (asset.kind == -1) {
        ed.pending_model = asset.glb;
        ed.pending_model_pos = ground_pos;
        return;
    }
    if (asset.kind < 0 || asset.kind >= static_cast<int>(kAssets.size())) return;
    const BuiltinAsset& a = kAssets[static_cast<size_t>(asset.kind)];
    const std::string part = ContextPart(ed);
    switch (a.entity) {
        case EntityKind::Obstacle: ed.selected = core::AddObstacle(p, static_cast<ProxyShape>(a.sub), ground_pos); break;
        case EntityKind::Trigger:
            ed.selected = core::AddTrigger(p, static_cast<TriggerKind>(a.sub), ground_pos + core::Vec3{0, 0, 1});
            break;
        case EntityKind::Part: ed.selected = core::AddPart(p, part); break;
        case EntityKind::Engine: ed.selected = core::AddEngine(p, static_cast<EngineKind>(a.sub), part); break;
        case EntityKind::Sensor: ed.selected = core::AddSensor(p, static_cast<SensorKind>(a.sub), part); break;
    }
    ed.Changed();
}

void RenderAssetStrip(Editor& ed, const std::vector<std::string>& glb_assets, const std::function<void()>& on_import_glb) {
    PanelHeader("Asset Browser", "Click to add, or drag into the 3D view");
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 0));
    ImGui::BeginChild("##assets", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
    const auto tile = [&](const AssetDrop& drop, const char* tag, const ImVec4& color, const std::string& name) {
        ImGui::PushID(name.c_str());
        const float w = std::max(tokens::AssetTileMinWidth, MeasureText(TextVariant::MonoChip, name).x + 14);
        const ImVec2 size(w, std::min(tokens::AssetTileHeight, ImGui::GetContentRegionAvail().y));
        const bool clicked = AssetTile("##tile", tag, color, name, size);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(kAssetPayload, &drop, sizeof(drop));
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
        ImGui::SameLine();
        return clicked;
    };
    if (AssetTile("##import", "IMPORT", tokens::AccentHover, "+ 3D Model", ImVec2(tokens::AssetTileMinWidth, std::min(tokens::AssetTileHeight, ImGui::GetContentRegionAvail().y)))) {
        if (on_import_glb) on_import_glb();
    }
    ImGui::SameLine();
    for (const auto& rel : glb_assets) {
        AssetDrop drop;
        drop.kind = -1;
        if (rel.size() >= sizeof(drop.glb)) continue;
        std::memcpy(drop.glb, rel.c_str(), rel.size() + 1);
        if (tile(drop, ".GLB", tokens::TextSecondary, std::filesystem::path(rel).filename().string())) {
            PlaceAsset(ed, drop, ed.view_ground);
        }
    }
    for (size_t i = 0; i < kAssets.size(); ++i) {
        AssetDrop drop;
        drop.kind = static_cast<int>(i);
        if (tile(drop, kAssets[i].tag, kAssets[i].color, kAssets[i].name)) PlaceAsset(ed, drop, ed.view_ground);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

}  // namespace autobot::studio
